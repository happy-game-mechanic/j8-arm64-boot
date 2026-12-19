package org.droiddiag.app

import android.net.Network
import java.io.Closeable
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.HttpURLConnection
import java.net.URL
import java.net.SocketException
import java.util.concurrent.atomic.AtomicLong

/**
 * Bounded IPv4 UDP/TCP host proxy between four DDVM virtual NICs and
 * explicitly selected Android Network instances. This is not an Ethernet
 * bridge and does not implement DHCP, DNS, or raw 802.11.
 */
internal class AndroidUdpBridge(
    private val selectedNetwork: (Int) -> Network?,
    private val setLink: (Int, Boolean) -> Boolean,
    private val dequeueTx: (Int) -> ByteArray?,
    private val receiveRx: (Int, ByteArray) -> Boolean,
    private val log: (String) -> Unit
) : Closeable {
    companion object {
        private const val INTERFACE_COUNT = 4
        private const val MAX_FRAME = 1518
        private const val MAX_UDP_PAYLOAD = 1472
        private const val MAX_FLOWS_PER_INTERFACE = 16
    }

    private data class FlowKey(val remoteIp: String, val remotePort: Int, val guestPort: Int)
    private class InterfaceStats {
        val txPackets = AtomicLong()
        val rxPackets = AtomicLong()
        val txErrors = AtomicLong()
        val rxErrors = AtomicLong()
        val droppedPackets = AtomicLong()
    }
    private data class Flow(
        val socket: DatagramSocket,
        val guestIp: Int,
        val guestPort: Int,
        @Volatile var guestMac: ByteArray,
        @Volatile var active: Boolean = true,
        @Volatile var lastActivityNanos: Long = System.nanoTime()
    )

    @Volatile private var running = false
    private val workers = mutableListOf<Thread>()

    @Synchronized
    fun start() {
        if (running) return
        running = true
        repeat(INTERFACE_COUNT) { interfaceId ->
            workers += Thread({ runInterface(interfaceId) }, "DDVM-UDP-vNIC-$interfaceId").apply {
                isDaemon = true
                start()
            }
        }
    }

    @Synchronized
    override fun close() {
        if (!running) return
        running = false
        workers.forEach { it.interrupt() }
        workers.toList().forEach { worker ->
            if (worker !== Thread.currentThread()) {
                try { worker.join(250) } catch (_: InterruptedException) {
                    Thread.currentThread().interrupt()
                }
            }
        }
        workers.clear()
    }

    private fun guestIp(interfaceId: Int): Int = 0x0a4d0002 + interfaceId

    private fun runInterface(interfaceId: Int) {
        val flows = LinkedHashMap<FlowKey, Flow>()
        var boundNetwork: Network? = null
        var linkUp = false
        var lastProbeNanos = 0L
        var lastInternetProbeNanos = 0L
        var lastStatsNanos = System.nanoTime()
        val stats = InterfaceStats()
        val tcpProxy = AndroidTcpProxy(interfaceId, receiveRx, log)
        var internetState = "NOT TESTED"

        fun closeFlows() {
            tcpProxy.reset()
            flows.values.forEach {
                it.active = false
                it.socket.close()
            }
            flows.clear()
        }

        fun probeInternet(network: Network): String {
            lastInternetProbeNanos = System.nanoTime()
            var connection: HttpURLConnection? = null
            return try {
                connection = network.openConnection(
                    URL("https://connectivitycheck.gstatic.com/generate_204")
                ) as HttpURLConnection
                connection.connectTimeout = 5000
                connection.readTimeout = 5000
                connection.instanceFollowRedirects = false
                connection.requestMethod = "GET"
                val status = connection.responseCode
                if (status == 204) "PASS" else "FAIL (HTTP $status)"
            } catch (failure: Exception) {
                "FAIL (${failure.javaClass.simpleName}: ${failure.message ?: "no detail"})"
            } finally {
                connection?.disconnect()
            }
        }

        fun probeNetwork(network: Network): Boolean {
            lastProbeNanos = System.nanoTime()
            val probe = DatagramSocket(null)
            return try {
                network.bindSocket(probe)
                probe.bind(InetSocketAddress(0))
                true
            } catch (_: Exception) {
                false
            } finally {
                probe.close()
            }
        }
        fun updateLink(value: Boolean) {
            if (linkUp != value) {
                val applied = setLink(interfaceId, value)
                linkUp = value && applied
            }
        }

        try {
            while (running) {
                val requestedNetwork = selectedNetwork(interfaceId)
                if (requestedNetwork != boundNetwork) {
                    closeFlows()
                    updateLink(false)
                    boundNetwork = requestedNetwork
                    if (requestedNetwork != null) {
                        updateLink(probeNetwork(requestedNetwork))
                        log("NIC$interfaceId BIND $requestedNetwork · LINK ${if (linkUp) "UP" else "DOWN"}")
                        internetState = probeInternet(requestedNetwork)
                        log("NIC$interfaceId INTERNET $internetState")
                    } else {
                        internetState = "NOT BOUND"
                        log("NIC$interfaceId UNBOUND · LINK DOWN")
                    }
                } else if (requestedNetwork != null &&
                    System.nanoTime() - lastProbeNanos >= 2_000_000_000L) {
                    if (!probeNetwork(requestedNetwork)) {
                        closeFlows()
                        updateLink(false)
                    } else {
                        updateLink(true)
                    }
                    log("NIC$interfaceId LINK ${if (linkUp) "UP" else "DOWN"}")
                }

                tcpProxy.expireIdle()
                val staleFlows = flows.entries.iterator()
                while (staleFlows.hasNext()) {
                    val flow = staleFlows.next().value
                    if (System.nanoTime() - flow.lastActivityNanos >= 120_000_000_000L) {
                        flow.active = false
                        flow.socket.close()
                        staleFlows.remove()
                    }
                }

                if (!linkUp || boundNetwork == null) {
                    Thread.sleep(40)
                    continue
                }

                if (requestedNetwork != null &&
                    System.nanoTime() - lastInternetProbeNanos >= 30_000_000_000L) {
                    val nextInternetState = probeInternet(requestedNetwork)
                    if (nextInternetState != internetState) {
                        internetState = nextInternetState
                        log("NIC$interfaceId INTERNET $internetState")
                    }
                }

                val now = System.nanoTime()
                if (now - lastStatsNanos >= 10_000_000_000L) {
                    log("NIC$interfaceId STATS TX=${stats.txPackets.get()} RX=${stats.rxPackets.get()} DROP=${stats.droppedPackets.get()} TX_ERR=${stats.txErrors.get()} RX_ERR=${stats.rxErrors.get()} INTERNET=$internetState")
                    lastStatsNanos = now
                }

                val frame = dequeueTx(interfaceId)
                if (frame == null) {
                    Thread.sleep(4)
                    continue
                }
                if (frame.size in 14..MAX_FRAME) {
                    try {
                        processFrame(interfaceId, boundNetwork!!, frame, flows, stats, tcpProxy)
                        stats.txPackets.incrementAndGet()
                    } catch (failure: Exception) {
                        stats.txErrors.incrementAndGet()
                        log("NIC$interfaceId TX_ERROR ${failure.javaClass.simpleName}: ${failure.message ?: "no detail"}")
                    }
                } else {
                    stats.droppedPackets.incrementAndGet()
                }
            }
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
        } finally {
            closeFlows()
            tcpProxy.close()
            updateLink(false)
        }
    }

    private fun processFrame(
        interfaceId: Int, network: Network, frame: ByteArray, flows: MutableMap<FlowKey, Flow>, stats: InterfaceStats,
        tcpProxy: AndroidTcpProxy
    ) {
        val type=((frame[12].toInt() and 255) shl 8) or (frame[13].toInt() and 255)
        when(type) {
            0x0806 -> {
                val reply=AndroidUdpPacketCodec.buildGatewayArpReply(interfaceId,frame) ?: return
                if(receiveRx(interfaceId,reply)) stats.rxPackets.incrementAndGet() else {
                    stats.droppedPackets.incrementAndGet(); stats.rxErrors.incrementAndGet()
                }
            }
            0x0800 -> processIpv4(interfaceId,network,frame,flows,stats,tcpProxy)
        }
    }

    private fun processIpv4(
        interfaceId: Int, network: Network, frame: ByteArray, flows: MutableMap<FlowKey, Flow>, stats: InterfaceStats,
        tcpProxy: AndroidTcpProxy
    ) {
        val d = AndroidUdpPacketCodec.parseIpv4Udp(interfaceId, frame)
        if (d == null) {
            val tcp = AndroidTcpPacketCodec.parseIpv4Tcp(interfaceId, frame) ?: return
            tcpProxy.handle(network, tcp)
            return
        }
        val remote=InetAddress.getByAddress(d.remoteIp)
        val key=FlowKey(remote.hostAddress ?: return,d.remotePort,d.guestPort)
        var flow=flows[key]
        if(flow==null) {
            if(flows.size>=MAX_FLOWS_PER_INTERFACE) return
            val socket=DatagramSocket(null)
            try {
                network.bindSocket(socket); socket.bind(InetSocketAddress(0)); socket.soTimeout=250
                flow=Flow(socket,d.guestIp,d.guestPort,d.guestMac); flows[key]=flow
                startReceiver(interfaceId,key,flow,d.remoteIp,stats)
            } catch(failure:Exception) { socket.close(); throw failure }
        } else flow.guestMac=d.guestMac
        val active=flow ?: return
        active.lastActivityNanos=System.nanoTime()
        active.socket.send(DatagramPacket(d.payload,d.payload.size,remote,d.remotePort))
    }

    private fun startReceiver(interfaceId: Int, key: FlowKey, flow: Flow, remoteIp: ByteArray, stats: InterfaceStats) {
        Thread({
            val buffer = ByteArray(65507)
            while (running && flow.active && !flow.socket.isClosed) {
                try {
                    val packet = DatagramPacket(buffer, buffer.size)
                    flow.socket.receive(packet)
                    if (!flow.active || packet.length > MAX_UDP_PAYLOAD ||
                        !packet.address.address.contentEquals(remoteIp) ||
                        packet.port != key.remotePort) continue
                    flow.lastActivityNanos = System.nanoTime()
                    val reply = AndroidUdpPacketCodec.buildUdpReply(
                        flow.guestMac, flow.guestIp, flow.guestPort,
                        remoteIp, key.remotePort, packet.data.copyOf(packet.length)
                    )
                    if (receiveRx(interfaceId, reply)) stats.rxPackets.incrementAndGet() else {
                        stats.droppedPackets.incrementAndGet()
                        stats.rxErrors.incrementAndGet()
                    }
                } catch (_: java.net.SocketTimeoutException) {
                    // Recheck bridge and socket state.
                } catch (_: SocketException) {
                    break
                } catch (failure: Exception) {
                    log("NIC$interfaceId RX_ERROR ${failure.javaClass.simpleName}: ${failure.message ?: "no detail"}")
                    break
                }
            }
        }, "DDVM-UDP-RX-" + interfaceId + "-" + key.guestPort).apply {
            isDaemon = true
            start()
        }
    }

}
