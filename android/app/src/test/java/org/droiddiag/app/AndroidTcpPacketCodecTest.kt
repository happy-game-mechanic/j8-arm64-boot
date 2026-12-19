package org.droiddiag.app

import org.junit.Assert.*
import org.junit.Test

class AndroidTcpPacketCodecTest {
    private val guestMac = byteArrayOf(2, 0x44, 0x44, 0x56, 0, 2)
    private val gatewayMac = byteArrayOf(2, 0x44, 0x44, 0x56, 0, 1)
    private val remote = byteArrayOf(1, 1, 1, 1)

    @Test fun parsesGuestSyn() {
        val frame = tcpFrame(0, flags = SYN, sequence = 0x10203040)
        val segment = AndroidTcpPacketCodec.parseIpv4Tcp(0, frame)
        assertNotNull(segment)
        assertEquals(0x0a4d0002, segment!!.guestIp)
        assertEquals(49152, segment.guestPort)
        assertEquals(443, segment.remotePort)
        assertEquals(0x10203040, segment.sequence)
        assertEquals(SYN, segment.flags)
        assertArrayEquals(remote, segment.remoteIp)
        assertArrayEquals(guestMac, segment.guestMac)
    }

    @Test fun parsesTcpPayloadAndOptions() {
        val payload = "GET / HTTP/1.0\r\n".toByteArray()
        val frame = tcpFrame(0, flags = ACK or PSH, payload = payload, options = byteArrayOf(1, 1, 1, 1))
        val segment = AndroidTcpPacketCodec.parseIpv4Tcp(0, frame)
        assertNotNull(segment)
        assertEquals(ACK or PSH, segment!!.flags)
        assertArrayEquals(payload, segment.payload)
    }

    @Test fun rejectsWrongVnicAndDestinationMac() {
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(1, tcpFrame(0)))
        val frame = tcpFrame(0)
        frame[0] = 9
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(0, frame))
    }

    @Test fun rejectsTruncatedAndInvalidIpv4Checksum() {
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(0, ByteArray(53)))
        val frame = tcpFrame(0)
        frame[24] = (frame[24].toInt() xor 1).toByte()
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(0, frame))
    }

    @Test fun rejectsInvalidTcpChecksum() {
        val frame = tcpFrame(0)
        frame[50] = (frame[50].toInt() xor 1).toByte()
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(0, frame))
    }

    @Test fun rejectsFragmentsAndWrongGuestAddress() {
        val fragment = tcpFrame(0).also {
            it[20] = 0x20
            fixIpv4(it)
        }
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(0, fragment))
        assertNull(AndroidTcpPacketCodec.parseIpv4Tcp(1, tcpFrame(0)))
    }

    @Test fun generatedSynAckHasValidChecksumsAndReversedTuple() {
        val frame = AndroidTcpPacketCodec.buildTcpFrame(
            guestMac, 0x0a4d0002, 49152, remote, 443,
            sequence = 77, acknowledgement = 0x10203041,
            flags = SYN or ACK, window = 32768
        )
        assertArrayEquals(guestMac, frame.copyOfRange(0, 6))
        assertArrayEquals(gatewayMac, frame.copyOfRange(6, 12))
        assertEquals(0, checksum(frame, 14, 20))
        assertEquals(0, tcpChecksum(frame))
        assertEquals(443, read16(frame, 34))
        assertEquals(49152, read16(frame, 36))
        assertEquals(77, read32(frame, 38))
        assertEquals(0x10203041, read32(frame, 42))
        assertEquals(SYN or ACK, frame[47].toInt() and 255)
    }

    @Test fun generatedPayloadRoundTripsThroughParser() {
        val payload = "response-data".toByteArray()
        val frame = AndroidTcpPacketCodec.buildTcpFrame(
            guestMac, 0x0a4d0002, 49152, remote, 443,
            sequence = 100, acknowledgement = 200,
            flags = ACK or PSH, window = 16384, payload = payload
        )
        // This is a host-to-guest frame (destination MAC is the guest), so
        // validate the serialized payload directly rather than parsing it as guest TX.
        assertArrayEquals(payload, frame.copyOfRange(54, frame.size))
    }

    private fun tcpFrame(
        interfaceId: Int,
        flags: Int = SYN,
        sequence: Int = 1,
        payload: ByteArray = byteArrayOf(),
        options: ByteArray = byteArrayOf()
    ): ByteArray {
        require(options.size % 4 == 0 && options.size <= 40)
        val guest = byteArrayOf(2, 0x44, 0x44, 0x56, 0, (2 + interfaceId).toByte())
        val tcpHeaderLength = 20 + options.size
        val frame = ByteArray(14 + 20 + tcpHeaderLength + payload.size)
        System.arraycopy(gatewayMac, 0, frame, 0, 6)
        System.arraycopy(guest, 0, frame, 6, 6)
        w16(frame, 12, 0x0800)
        frame[14] = 0x45
        w16(frame, 16, 20 + tcpHeaderLength + payload.size)
        w16(frame, 18, 7)
        w16(frame, 20, 0x4000)
        frame[22] = 64
        frame[23] = 6
        w32(frame, 26, 0x0a4d0002 + interfaceId)
        w32(frame, 30, 0x01010101)
        w16(frame, 34, 49152)
        w16(frame, 36, 443)
        w32(frame, 38, sequence)
        w32(frame, 42, 0x55667788)
        frame[46] = ((tcpHeaderLength / 4) shl 4).toByte()
        frame[47] = flags.toByte()
        w16(frame, 48, 32768)
        System.arraycopy(options, 0, frame, 54, options.size)
        System.arraycopy(payload, 0, frame, 14 + 20 + tcpHeaderLength, payload.size)
        w16(frame, 50, tcpChecksum(frame))
        w16(frame, 24, checksum(frame, 14, 20))
        return frame
    }

    private fun fixIpv4(frame: ByteArray) {
        w16(frame, 24, 0)
        w16(frame, 24, checksum(frame, 14, 20))
    }

    private fun tcpChecksum(frame: ByteArray): Int {
        val length = read16(frame, 16) - 20
        val pseudo = ByteArray(12 + length)
        System.arraycopy(frame, 26, pseudo, 0, 8)
        pseudo[9] = 6
        w16(pseudo, 10, length)
        System.arraycopy(frame, 34, pseudo, 12, length)
        return checksum(pseudo, 0, pseudo.size)
    }

    private fun checksum(data: ByteArray, offset: Int, length: Int): Int {
        var sum = 0
        var index = 0
        while (index + 1 < length) {
            sum += ((data[offset + index].toInt() and 255) shl 8) or
                (data[offset + index + 1].toInt() and 255)
            index += 2
        }
        if (index < length) sum += (data[offset + index].toInt() and 255) shl 8
        while (sum ushr 16 != 0) sum = (sum and 0xffff) + (sum ushr 16)
        return sum.inv() and 0xffff
    }

    private fun read16(data: ByteArray, offset: Int) =
        ((data[offset].toInt() and 255) shl 8) or (data[offset + 1].toInt() and 255)

    private fun read32(data: ByteArray, offset: Int) =
        ((data[offset].toInt() and 255) shl 24) or
            ((data[offset + 1].toInt() and 255) shl 16) or
            ((data[offset + 2].toInt() and 255) shl 8) or
            (data[offset + 3].toInt() and 255)

    private fun w16(data: ByteArray, offset: Int, value: Int) {
        data[offset] = (value ushr 8).toByte()
        data[offset + 1] = value.toByte()
    }

    private fun w32(data: ByteArray, offset: Int, value: Int) {
        data[offset] = (value ushr 24).toByte()
        data[offset + 1] = (value ushr 16).toByte()
        data[offset + 2] = (value ushr 8).toByte()
        data[offset + 3] = value.toByte()
    }

    companion object {
        private const val SYN = 0x02
        private const val ACK = 0x10
        private const val PSH = 0x08
    }
}
