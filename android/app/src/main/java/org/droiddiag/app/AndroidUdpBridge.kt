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
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

/**
 * Bounded IPv4/UDP-only bridge between the four DDVM virtual NICs and
 * explicitly selected Android Network instances. This is not an Ethernet
 * bridge and does not implement DHCP, DNS, TCP, or raw 802.11.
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
        private const val GATEWAY_IP = 0x0a4d0001
        private const val ETH_IPV4 = 0x0800
        private const val ETH_ARP = 0x0806
        private const val IP_UDP = 17
        private val GATEWAY_MAC = byteArrayOf(0x02, 0x44, 0x44, 0x56, 0x00, 0x01)
        private val nextIpId = AtomicInteger(1)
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
        var internetState = "NOT TESTED"

        fun closeFlows() {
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
                        processFrame(interfaceId, boundNetwork!!, frame, flows, stats)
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
            updateLink(false)
        }
    }

    private fun processFrame(
        interfaceId: Int, network: Network, frame: ByteArray, flows: MutableMap<FlowKey, Flow>, stats: InterfaceStats
    ) {
        when (read16(frame, 12)) {
            ETH_ARP -> processArp(interfaceId, frame, stats)
            ETH_IPV4 -> processIpv4(interfaceId, network, frame, flows, stats)
        }
    }

    private fun processArp(interfaceId: Int, frame: ByteArray, stats: InterfaceStats) {
        if (frame.size < 42 || read16(frame, 14) != 1 || read16(frame, 16) != ETH_IPV4 ||
            (frame[18].toInt() and 0xff) != 6 || (frame[19].toInt() and 0xff) != 4 ||
            read16(frame, 20) != 1) return
        val senderMac = frame.copyOfRange(22, 28)
        val senderIp = read32(frame, 28)
        if (senderIp != guestIp(interfaceId) || read32(frame, 38) != GATEWAY_IP ||
            !senderMac.contentEquals(frame.copyOfRange(6, 12))) return

        val reply = ByteArray(42)
        copy(frame, 6, reply, 0, 6)
        copy(GATEWAY_MAC, 0, reply, 6, 6)
        write16(reply, 12, ETH_ARP)
        write16(reply, 14, 1)
        write16(reply, 16, ETH_IPV4)
        reply[18] = 6
        reply[19] = 4
        write16(reply, 20, 2)
        copy(GATEWAY_MAC, 0, reply, 22, 6)
        write32(reply, 28, GATEWAY_IP)
        copy(senderMac, 0, reply, 32, 6)
        write32(reply, 38, senderIp)
        if (receiveRx(interfaceId, reply)) stats.rxPackets.incrementAndGet() else {
            stats.droppedPackets.incrementAndGet()
            stats.rxErrors.incrementAndGet()
        }
    }

    private fun processIpv4(
        interfaceId: Int, network: Network, frame: ByteArray, flows: MutableMap<FlowKey, Flow>, stats: InterfaceStats
    ) {
        if (frame.size < 34 || !frame.copyOfRange(0, 6).contentEquals(GATEWAY_MAC)) return
        val ip = 14
        val versionIhl = frame[ip].toInt() and 0xff
        if ((versionIhl ushr 4) != 4) return
        val headerLength = (versionIhl and 0x0f) * 4
        if (headerLength !in 20..60 || frame.size < ip + headerLength) return
        val totalLength = read16(frame, ip + 2)
        if (totalLength < headerLength + 8 || totalLength > frame.size - ip) return
        val fragment = read16(frame, ip + 6)
        if ((fragment and 0xbfff) != 0 || (frame[ip + 8].toInt() and 0xff) <= 1 || checksum(frame, ip, headerLength) != 0) return
        if ((frame[ip + 9].toInt() and 0xff) != IP_UDP) return

        val sourceIp = read32(frame, ip + 12)
        if (sourceIp != guestIp(interfaceId)) return
        val destinationIp = frame.copyOfRange(ip + 16, ip + 20)
        val udp = ip + headerLength
        val udpLength = read16(frame, udp + 4)
        val ipPayloadLength = totalLength - headerLength
        if (udpLength < 8 || udpLength != ipPayloadLength || udpLength - 8 > MAX_UDP_PAYLOAD) return

        val checksumField = read16(frame, udp + 6)
        if (checksumField != 0 && udpChecksum(frame, ip, udp, udpLength) != 0) return
        val guestPort = read16(frame, udp)
        val remotePort = read16(frame, udp + 2)
        if (guestPort == 0 || remotePort == 0) return

        val remoteAddress = InetAddress.getByAddress(destinationIp)
        val key = FlowKey(remoteAddress.hostAddress ?: return, remotePort, guestPort)
        var flow = flows[key]
        if (flow == null) {
            if (flows.size >= MAX_FLOWS_PER_INTERFACE) return
            val socket = DatagramSocket(null)
            try {
                network.bindSocket(socket)
                socket.bind(InetSocketAddress(0))
                socket.soTimeout = 250
                flow = Flow(socket, sourceIp, guestPort, frame.copyOfRange(6, 12))
                flows[key] = flow
                startReceiver(interfaceId, key, flow, destinationIp, stats)
            } catch (failure: Exception) {
                socket.close()
                throw failure
            }
        } else {
            flow.guestMac = frame.copyOfRange(6, 12)
        }

        val activeFlow = flow ?: return
        val payload = frame.copyOfRange(udp + 8, udp + udpLength)
        activeFlow.lastActivityNanos = System.nanoTime()
        activeFlow.socket.send(DatagramPacket(payload, payload.size, remoteAddress, remotePort))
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
                    val reply = buildUdpReply(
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

    private fun buildUdpReply(
        guestMac: ByteArray, guestIp: Int, guestPort: Int,
        remoteIp: ByteArray, remotePort: Int, payload: ByteArray
    ): ByteArray {
        val frame = ByteArray(14 + 20 + 8 + payload.size)
        copy(guestMac, 0, frame, 0, 6)
        copy(GATEWAY_MAC, 0, frame, 6, 6)
        write16(frame, 12, ETH_IPV4)
        val ip = 14
        frame[ip] = 0x45
        write16(frame, ip + 2, 20 + 8 + payload.size)
        write16(frame, ip + 4, nextIpId.getAndIncrement() and 0xffff)
        write16(frame, ip + 6, 0x4000)
        frame[ip + 8] = 64
        frame[ip + 9] = IP_UDP.toByte()
        copy(remoteIp, 0, frame, ip + 12, 4)
        write32(frame, ip + 16, guestIp)
        write16(frame, ip + 10, checksum(frame, ip, 20))

        val udp = ip + 20
        write16(frame, udp, remotePort)
        write16(frame, udp + 2, guestPort)
        write16(frame, udp + 4, 8 + payload.size)
        copy(payload, 0, frame, udp + 8, payload.size)
        var sum = pseudoHeaderSum(remoteIp, intToBytes(guestIp), IP_UDP, 8 + payload.size)
        sum += checksumSum(frame, udp, 8 + payload.size)
        write16(frame, udp + 6, finishChecksum(sum).let { if (it == 0) 0xffff else it })
        return frame
    }

    private fun udpChecksum(frame: ByteArray, ip: Int, udp: Int, length: Int): Int {
        val source = frame.copyOfRange(ip + 12, ip + 16)
        val destination = frame.copyOfRange(ip + 16, ip + 20)
        return finishChecksum(
            pseudoHeaderSum(source, destination, IP_UDP, length) + checksumSum(frame, udp, length)
        )
    }

    private fun pseudoHeaderSum(source: ByteArray, destination: ByteArray, protocol: Int, length: Int): Int =
        checksumSum(source, 0, source.size) + checksumSum(destination, 0, destination.size) +
            protocol + length

    private fun checksum(data: ByteArray, offset: Int, length: Int): Int =
        finishChecksum(checksumSum(data, offset, length))

    private fun checksumSum(data: ByteArray, offset: Int, length: Int): Int {
        var sum = 0
        var index = 0
        while (index + 1 < length) {
            sum += ((data[offset + index].toInt() and 0xff) shl 8) or
                (data[offset + index + 1].toInt() and 0xff)
            index += 2
        }
        if (index < length) sum += (data[offset + index].toInt() and 0xff) shl 8
        return sum
    }

    private fun finishChecksum(initial: Int): Int {
        var sum = initial
        while (sum ushr 16 != 0) sum = (sum and 0xffff) + (sum ushr 16)
        return sum.inv() and 0xffff
    }

    private fun intToBytes(value: Int): ByteArray =
        byteArrayOf((value ushr 24).toByte(), (value ushr 16).toByte(),
            (value ushr 8).toByte(), value.toByte())

    private fun read16(data: ByteArray, offset: Int): Int =
        ((data[offset].toInt() and 0xff) shl 8) or (data[offset + 1].toInt() and 0xff)

    private fun read32(data: ByteArray, offset: Int): Int =
        ((data[offset].toInt() and 0xff) shl 24) or
            ((data[offset + 1].toInt() and 0xff) shl 16) or
            ((data[offset + 2].toInt() and 0xff) shl 8) or
            (data[offset + 3].toInt() and 0xff)

    private fun write16(data: ByteArray, offset: Int, value: Int) {
        data[offset] = (value ushr 8).toByte()
        data[offset + 1] = value.toByte()
    }

    private fun write32(data: ByteArray, offset: Int, value: Int) {
        data[offset] = (value ushr 24).toByte()
        data[offset + 1] = (value ushr 16).toByte()
        data[offset + 2] = (value ushr 8).toByte()
        data[offset + 3] = value.toByte()
    }

    private fun copy(source: ByteArray, sourceOffset: Int, destination: ByteArray,
                     destinationOffset: Int, length: Int) {
        System.arraycopy(source, sourceOffset, destination, destinationOffset, length)
    }
}
