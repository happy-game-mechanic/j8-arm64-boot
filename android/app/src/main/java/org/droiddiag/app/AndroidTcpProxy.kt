package org.droiddiag.app

import android.net.Network
import java.io.Closeable
import java.io.IOException
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketException
import java.util.concurrent.atomic.AtomicInteger

/**
 * Bounded per-vNIC TCP stream proxy. It terminates the guest TCP connection
 * and creates a separate Android Network-bound socket to the remote endpoint;
 * it is deliberately not a raw TCP/IP or Ethernet bridge.
 */
internal class AndroidTcpProxy(
    private val interfaceId: Int,
    private val receiveRx: (Int, ByteArray) -> Boolean,
    private val log: (String) -> Unit
) : Closeable {
    companion object {
        private const val MAX_SESSIONS = 16
        private const val MAX_PAYLOAD = 536
        private const val IDLE_TIMEOUT_NANOS = 120_000_000_000L
        private const val CONNECT_TIMEOUT_MS = 5_000
        private const val FLAG_FIN = 0x01
        private const val FLAG_SYN = 0x02
        private const val FLAG_RST = 0x04
        private const val FLAG_PSH = 0x08
        private const val FLAG_ACK = 0x10
        private val initialSequence = AtomicInteger((System.nanoTime() xor 0x5a17c3) .toInt())
    }

    private data class Key(val remote: String, val remotePort: Int, val guestPort: Int)
    private val sessions = LinkedHashMap<Key, Session>()
    @Volatile private var closed = false

    @Synchronized
    fun handle(network: Network, segment: AndroidTcpPacketCodec.TcpSegment) {
        if (closed || segment.flags and FLAG_RST != 0) {
            sessions.remove(key(segment))?.close()
            return
        }
        val key = key(segment)
        var session = sessions[key]
        if (session == null) {
            if (segment.flags and FLAG_SYN == 0 || segment.flags and FLAG_ACK != 0 ||
                sessions.size >= MAX_SESSIONS) return
            session = Session(key, network, segment)
            sessions[key] = session
            session.start()
            return
        }
        session.onGuestSegment(segment)
    }

    @Synchronized
    fun expireIdle() {
        val now = System.nanoTime()
        val iterator = sessions.entries.iterator()
        while (iterator.hasNext()) {
            val session = iterator.next().value
            if (now - session.lastActivityNanos >= IDLE_TIMEOUT_NANOS || session.finished) {
                iterator.remove()
                session.close()
            }
        }
    }

    @Synchronized
    fun reset() {
        sessions.values.forEach { it.close() }
        sessions.clear()
    }

    @Synchronized
    override fun close() {
        if (closed) return
        closed = true
        reset()
    }

    private fun key(segment: AndroidTcpPacketCodec.TcpSegment) =
        Key(segment.remoteIp.joinToString(".") { (it.toInt() and 255).toString() },
            segment.remotePort, segment.guestPort)

    private inner class Session(
        private val key: Key,
        private val network: Network,
        syn: AndroidTcpPacketCodec.TcpSegment
    ) : Closeable {
        private val guestIp = syn.guestIp
        @Volatile private var guestMac = syn.guestMac
        private val remoteIp = syn.remoteIp
        private val remotePort = syn.remotePort
        private val guestPort = syn.guestPort
        private var guestNext = syn.sequence + 1
        private val hostInitial = initialSequence.getAndAdd(0x10001)
        private var hostNext = hostInitial
        private var hostAcknowledged = hostInitial
        private var guestWindow = syn.window
        @Volatile var lastActivityNanos = System.nanoTime()
            private set
        @Volatile var finished = false
            private set
        @Volatile private var ready = false
        @Volatile private var established = false
        @Volatile private var socket: Socket? = null
        private var output: java.io.OutputStream? = null
        private var remoteFinSent = false

        fun start() {
            Thread({
                val connected = try {
                    network.socketFactory.createSocket().also {
                        it.tcpNoDelay = true
                        it.connect(InetSocketAddress(InetAddress.getByAddress(remoteIp), remotePort), CONNECT_TIMEOUT_MS)
                    }
                } catch (failure: Exception) {
                    log("NIC$interfaceId TCP CONNECT_FAIL $key: ${failure.message ?: failure.javaClass.simpleName}")
                    send(FLAG_RST or FLAG_ACK, hostNext, guestNext)
                    finish()
                    return@Thread
                }
                synchronized(this) {
                    if (finished) {
                        connected.close()
                        return@synchronized
                    }
                    socket = connected
                    output = connected.getOutputStream()
                    ready = true
                    send(FLAG_SYN or FLAG_ACK, hostInitial, guestNext)
                    hostNext = hostInitial + 1
                    lastActivityNanos = System.nanoTime()
                }
                if (finished) return@Thread
                Thread({ readRemote(connected) }, "DDVM-TCP-RX-$interfaceId-$guestPort").apply {
                    isDaemon = true
                    start()
                }
            }, "DDVM-TCP-CONNECT-$interfaceId-$guestPort").apply {
                isDaemon = true
                start()
            }
        }

        @Synchronized
        fun onGuestSegment(segment: AndroidTcpPacketCodec.TcpSegment) {
            if (finished) return
            guestMac = segment.guestMac
            lastActivityNanos = System.nanoTime()
            if (!ready) return
            if (segment.flags and FLAG_SYN != 0) {
                send(FLAG_SYN or FLAG_ACK, hostInitial, guestNext)
                return
            }
            if (segment.flags and FLAG_ACK != 0) {
                val acknowledged = segment.acknowledgement
                val advance = acknowledged - hostAcknowledged
                val outstanding = hostNext - hostAcknowledged
                if (advance in 0..outstanding) hostAcknowledged = acknowledged
                guestWindow = segment.window
                if (acknowledged == hostNext) established = true
                (this as java.lang.Object).notifyAll()
            }
            if (!established) return

            if (segment.payload.isNotEmpty()) {
                when {
                    segment.sequence == guestNext -> {
                        try {
                            output?.write(segment.payload)
                            output?.flush()
                            guestNext += segment.payload.size
                        } catch (failure: IOException) {
                            send(FLAG_RST or FLAG_ACK, hostNext, guestNext)
                            finish()
                            return
                        }
                        send(FLAG_ACK, hostNext, guestNext)
                    }
                    sequenceBefore(segment.sequence, guestNext) -> send(FLAG_ACK, hostNext, guestNext)
                    else -> send(FLAG_ACK, hostNext, guestNext)
                }
            }
            if (segment.flags and FLAG_FIN != 0) {
                val finSequence = segment.sequence + segment.payload.size
                if (finSequence == guestNext) {
                    guestNext++
                    try { socket?.shutdownOutput() } catch (_: Exception) { }
                }
                send(FLAG_ACK, hostNext, guestNext)
            }
        }

        private fun readRemote(connected: Socket) {
            val buffer = ByteArray(MAX_PAYLOAD)
            try {
                val input = connected.getInputStream()
                while (!finished) {
                    val allowed = synchronized(this) {
                        while (!finished &&
                            (!established || guestWindow == 0 ||
                                hostNext - hostAcknowledged >= guestWindow)) {
                            (this as java.lang.Object).wait(250)
                        }
                        if (finished) 0 else
                            minOf(MAX_PAYLOAD, guestWindow - (hostNext - hostAcknowledged))
                    }
                    if (allowed <= 0) continue
                    val count = input.read(buffer, 0, allowed)
                    if (count < 0) break
                    if (count == 0) continue
                    val stopped = synchronized(this) {
                        if (finished) true else {
                            send(FLAG_ACK or FLAG_PSH, hostNext, guestNext, buffer.copyOf(count))
                            hostNext += count
                            lastActivityNanos = System.nanoTime()
                            false
                        }
                    }
                    if (stopped) break
                }
                synchronized(this) {
                    if (!finished && !remoteFinSent) {
                        send(FLAG_FIN or FLAG_ACK, hostNext, guestNext)
                        hostNext++
                        remoteFinSent = true
                        lastActivityNanos = System.nanoTime()
                    }
                }
            } catch (_: SocketException) {
                // Closing the socket is the normal way to stop this reader.
            } catch (failure: Exception) {
                if (!finished) log("NIC$interfaceId TCP RX_ERROR $key: ${failure.message ?: failure.javaClass.simpleName}")
            }
        }

        @Synchronized
        private fun send(flags: Int, sequence: Int, acknowledgement: Int, payload: ByteArray = byteArrayOf()) {
            if (finished && flags and FLAG_RST == 0) return
            val frame = AndroidTcpPacketCodec.buildTcpFrame(
                guestMac, guestIp, guestPort, remoteIp, remotePort,
                sequence, acknowledgement, flags, 32768, payload
            )
            if (!receiveRx(interfaceId, frame)) {
                log("NIC$interfaceId TCP RX_INJECT_FAIL $key")
            }
        }

        @Synchronized
        private fun finish() {
            if (finished) return
            finished = true
            (this as java.lang.Object).notifyAll()
            try { socket?.close() } catch (_: Exception) { }
            socket = null
            output = null
        }

        override fun close() = finish()
    }

    private fun sequenceBefore(a: Int, b: Int): Boolean = (a - b) < 0
}
