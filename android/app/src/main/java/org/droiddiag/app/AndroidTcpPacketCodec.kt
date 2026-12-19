package org.droiddiag.app

/**
 * Pure IPv4/TCP packet codec for the DDVM host-side TCP proxy.
 *
 * It validates guest-originated TCP segments and creates TCP segments addressed
 * back to the guest. Socket/session state and sequence translation live in the
 * bridge, not in this codec.
 */
internal object AndroidTcpPacketCodec {
    private const val ETH_IPV4 = 0x0800
    private const val IP_TCP = 6
    private const val GATEWAY_IP = 0x0a4d0001
    private const val MAX_TCP_PAYLOAD = 1460
    private val gatewayMac = byteArrayOf(2, 0x44, 0x44, 0x56, 0, 1)
    private var nextIpId = 1

    internal data class TcpSegment(
        val guestIp: Int,
        val guestMac: ByteArray,
        val guestPort: Int,
        val remoteIp: ByteArray,
        val remotePort: Int,
        val sequence: Int,
        val acknowledgement: Int,
        val flags: Int,
        val window: Int,
        val payload: ByteArray
    )

    /**
     * Parses an IPv4/TCP Ethernet frame sent by the selected guest vNIC.
     * Returns null for malformed, fragmented, misaddressed, or bad-checksum frames.
     */
    fun parseIpv4Tcp(interfaceId: Int, frame: ByteArray): TcpSegment? {
        if (interfaceId !in 0..3 || frame.size < 14 + 20 + 20 ||
            read16(frame, 12) != ETH_IPV4 ||
            !frame.copyOfRange(0, 6).contentEquals(gatewayMac)) return null

        val ip = 14
        val versionAndLength = frame[ip].toInt() and 255
        if (versionAndLength ushr 4 != 4) return null
        val ipHeaderLength = (versionAndLength and 15) * 4
        if (ipHeaderLength !in 20..60 || frame.size < ip + ipHeaderLength) return null

        val totalLength = read16(frame, ip + 2)
        if (totalLength < ipHeaderLength + 20 || totalLength > frame.size - ip) return null
        val fragment = read16(frame, ip + 6)
        if (fragment and 0xbfff != 0 ||
            (frame[ip + 8].toInt() and 255) <= 1 ||
            (frame[ip + 9].toInt() and 255) != IP_TCP ||
            read32(frame, ip + 12) != guestIp(interfaceId) ||
            checksum(frame, ip, ipHeaderLength) != 0) return null

        val tcp = ip + ipHeaderLength
        val tcpLength = totalLength - ipHeaderLength
        val tcpHeaderLength = ((frame[tcp + 12].toInt() and 255) ushr 4) * 4
        if (tcpHeaderLength !in 20..60 || tcpHeaderLength > tcpLength) return null
        if (tcpChecksum(frame, ip, tcp, tcpLength) != 0) return null

        val sourcePort = read16(frame, tcp)
        val destinationPort = read16(frame, tcp + 2)
        if (sourcePort == 0 || destinationPort == 0) return null

        return TcpSegment(
            guestIp = read32(frame, ip + 12),
            guestMac = frame.copyOfRange(6, 12),
            guestPort = sourcePort,
            remoteIp = frame.copyOfRange(ip + 16, ip + 20),
            remotePort = destinationPort,
            sequence = read32(frame, tcp + 4),
            acknowledgement = read32(frame, tcp + 8),
            flags = frame[tcp + 13].toInt() and 255,
            window = read16(frame, tcp + 14),
            payload = frame.copyOfRange(tcp + tcpHeaderLength, tcp + tcpLength)
        )
    }

    /** Builds an IPv4/TCP frame from the host proxy to the guest. */
    @Synchronized
    fun buildTcpFrame(
        guestMac: ByteArray,
        guestIp: Int,
        guestPort: Int,
        remoteIp: ByteArray,
        remotePort: Int,
        sequence: Int,
        acknowledgement: Int,
        flags: Int,
        window: Int,
        payload: ByteArray = byteArrayOf()
    ): ByteArray {
        require(guestMac.size == 6 && remoteIp.size == 4)
        require(guestPort in 1..65535 && remotePort in 1..65535)
        require(flags in 0..255 && window in 0..65535)
        require(payload.size <= MAX_TCP_PAYLOAD)

        val frame = ByteArray(14 + 20 + 20 + payload.size)
        copy(guestMac, 0, frame, 0, 6)
        copy(gatewayMac, 0, frame, 6, 6)
        write16(frame, 12, ETH_IPV4)

        val ip = 14
        frame[ip] = 0x45
        write16(frame, ip + 2, 40 + payload.size)
        write16(frame, ip + 4, nextIpId++ and 0xffff)
        write16(frame, ip + 6, 0x4000)
        frame[ip + 8] = 64
        frame[ip + 9] = IP_TCP.toByte()
        copy(remoteIp, 0, frame, ip + 12, 4)
        write32(frame, ip + 16, guestIp)
        write16(frame, ip + 10, checksum(frame, ip, 20))

        val tcp = ip + 20
        write16(frame, tcp, remotePort)
        write16(frame, tcp + 2, guestPort)
        write32(frame, tcp + 4, sequence)
        write32(frame, tcp + 8, acknowledgement)
        frame[tcp + 12] = 0x50
        frame[tcp + 13] = flags.toByte()
        write16(frame, tcp + 14, window)
        copy(payload, 0, frame, tcp + 20, payload.size)
        val sum = pseudo(remoteIp, intBytes(guestIp), IP_TCP, 20 + payload.size) +
            sumBytes(frame, tcp, 20 + payload.size)
        write16(frame, tcp + 16, finish(sum).let { if (it == 0) 0xffff else it })
        return frame
    }

    private fun guestIp(interfaceId: Int) = 0x0a4d0002 + interfaceId

    private fun tcpChecksum(frame: ByteArray, ip: Int, tcp: Int, length: Int): Int =
        finish(
            pseudo(
                frame.copyOfRange(ip + 12, ip + 16),
                frame.copyOfRange(ip + 16, ip + 20),
                IP_TCP,
                length
            ) + sumBytes(frame, tcp, length)
        )

    private fun pseudo(source: ByteArray, destination: ByteArray, protocol: Int, length: Int): Int =
        sumBytes(source, 0, source.size) + sumBytes(destination, 0, destination.size) +
            protocol + length

    private fun checksum(data: ByteArray, offset: Int, length: Int) =
        finish(sumBytes(data, offset, length))

    private fun sumBytes(data: ByteArray, offset: Int, length: Int): Int {
        var sum = 0
        var index = 0
        while (index + 1 < length) {
            sum += ((data[offset + index].toInt() and 255) shl 8) or
                (data[offset + index + 1].toInt() and 255)
            index += 2
        }
        if (index < length) sum += (data[offset + index].toInt() and 255) shl 8
        return sum
    }

    private fun finish(value: Int): Int {
        var sum = value
        while (sum ushr 16 != 0) sum = (sum and 0xffff) + (sum ushr 16)
        return sum.inv() and 0xffff
    }

    private fun intBytes(value: Int) = byteArrayOf(
        (value ushr 24).toByte(), (value ushr 16).toByte(),
        (value ushr 8).toByte(), value.toByte()
    )

    private fun read16(data: ByteArray, offset: Int) =
        ((data[offset].toInt() and 255) shl 8) or (data[offset + 1].toInt() and 255)

    private fun read32(data: ByteArray, offset: Int) =
        ((data[offset].toInt() and 255) shl 24) or
            ((data[offset + 1].toInt() and 255) shl 16) or
            ((data[offset + 2].toInt() and 255) shl 8) or
            (data[offset + 3].toInt() and 255)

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

    private fun copy(source: ByteArray, sourceOffset: Int, destination: ByteArray, destinationOffset: Int, length: Int) {
        System.arraycopy(source, sourceOffset, destination, destinationOffset, length)
    }
}
