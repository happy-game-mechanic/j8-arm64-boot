package org.droiddiag.app

import org.junit.Assert.*
import org.junit.Test

class AndroidUdpPacketCodecTest {
    private val guestMac=byteArrayOf(2,0x44,0x44,0x56,0,2)
    private val gatewayMac=byteArrayOf(2,0x44,0x44,0x56,0,1)
    private val remote=byteArrayOf(8,8,8,8)

    @Test fun buildsGatewayArpReply() {
        val r=AndroidUdpPacketCodec.buildGatewayArpReply(0,arp(0))
        assertNotNull(r); assertEquals(2,read16(r!!,20)); assertArrayEquals(gatewayMac,r.copyOfRange(22,28))
        assertEquals(0x0a4d0001,read32(r,28)); assertEquals(0x0a4d0002,read32(r,38))
    }
    @Test fun rejectsWrongArpTargetAndInterface() {
        val bad=arp(0).also{it[41]=2}
        assertNull(AndroidUdpPacketCodec.buildGatewayArpReply(0,bad))
        assertNull(AndroidUdpPacketCodec.buildGatewayArpReply(1,arp(0)))
    }
    @Test fun parsesValidUdpAndPayload() {
        val p="DDVM-UDP-PING".toByteArray(); val d=AndroidUdpPacketCodec.parseIpv4Udp(0,udp(0,p))
        assertNotNull(d); assertEquals(4242,d!!.guestPort); assertEquals(4243,d.remotePort)
        assertArrayEquals(p,d.payload); assertArrayEquals(remote,d.remoteIp); assertArrayEquals(guestMac,d.guestMac)
    }
    @Test fun rejectsTruncatedAndWrongInterfaceAddress() {
        assertNull(AndroidUdpPacketCodec.parseIpv4Udp(0,ByteArray(33)))
        assertNull(AndroidUdpPacketCodec.parseIpv4Udp(1,udp(0,byteArrayOf(1))))
    }
    @Test fun rejectsBadIpv4Checksum() {
        val f=udp(0,byteArrayOf(1)); f[24]=(f[24].toInt() xor 1).toByte()
        assertNull(AndroidUdpPacketCodec.parseIpv4Udp(0,f))
    }
    @Test fun rejectsFragments() {
        val f=udp(0,byteArrayOf(1)); f[20]=0x20; fixIp(f)
        assertNull(AndroidUdpPacketCodec.parseIpv4Udp(0,f))
    }
    @Test fun rejectsBadUdpChecksum() {
        val f=udp(0,byteArrayOf(1,2,3)); f[42]=(f[42].toInt() xor 1).toByte()
        assertNull(AndroidUdpPacketCodec.parseIpv4Udp(0,f))
    }
    @Test fun generatedReplyHasValidChecksums() {
        val p=byteArrayOf(9,8,7,6); val f=AndroidUdpPacketCodec.buildUdpReply(guestMac,0x0a4d0002,4242,remote,4243,p)
        assertEquals(0,checksum(f,14,20)); assertEquals(0,udpChecksum(f,34,8+p.size))
        assertArrayEquals(p,f.copyOfRange(42,f.size))
    }

    private fun arp(id:Int):ByteArray {
        val m=byteArrayOf(2,0x44,0x44,0x56,0,(2+id).toByte())
        return ByteArray(42).also { f ->
            System.arraycopy(m,0,f,0,6);System.arraycopy(m,0,f,6,6);w16(f,12,0x0806);w16(f,14,1);w16(f,16,0x0800)
            f[18]=6;f[19]=4;w16(f,20,1);System.arraycopy(m,0,f,22,6);w32(f,28,0x0a4d0002+id);w32(f,38,0x0a4d0001)
        }
    }
    private fun udp(id:Int,p:ByteArray):ByteArray {
        val m=byteArrayOf(2,0x44,0x44,0x56,0,(2+id).toByte());val f=ByteArray(42+p.size)
        System.arraycopy(gatewayMac,0,f,0,6);System.arraycopy(m,0,f,6,6);w16(f,12,0x0800);f[14]=0x45
        w16(f,16,28+p.size);w16(f,20,1);w16(f,22,0x4000);f[22]=0x40;f[23]=17
        w32(f,26,0x0a4d0002+id);w32(f,30,0x08080808);w16(f,34,4242);w16(f,36,4243);w16(f,38,8+p.size)
        System.arraycopy(p,0,f,42,p.size);w16(f,40,udpChecksum(f,34,8+p.size));w16(f,24,checksum(f,14,20));return f
    }
    private fun fixIp(f:ByteArray){w16(f,24,0);w16(f,24,checksum(f,14,20))}
    private fun udpChecksum(f:ByteArray,o:Int,n:Int):Int {
        val p=ByteArray(12+n);System.arraycopy(f,26,p,0,8);p[9]=17;w16(p,10,n);System.arraycopy(f,o,p,12,n);return checksum(p,0,p.size)
    }
    private fun checksum(d:ByteArray,o:Int,n:Int):Int {
        var s=0;var i=0;while(i+1<n){s+=((d[o+i].toInt() and 255) shl 8) or (d[o+i+1].toInt() and 255);i+=2}
        if(i<n)s+=(d[o+i].toInt() and 255) shl 8;while(s ushr 16!=0)s=(s and 65535)+(s ushr 16);return s.inv() and 65535
    }
    private fun read16(d:ByteArray,o:Int)=((d[o].toInt() and 255) shl 8) or (d[o+1].toInt() and 255)
    private fun read32(d:ByteArray,o:Int)=((d[o].toInt() and 255) shl 24) or ((d[o+1].toInt() and 255) shl 16) or ((d[o+2].toInt() and 255) shl 8) or (d[o+3].toInt() and 255)
    private fun w16(d:ByteArray,o:Int,v:Int){d[o]=(v ushr 8).toByte();d[o+1]=v.toByte()}
    private fun w32(d:ByteArray,o:Int,v:Int){d[o]=(v ushr 24).toByte();d[o+1]=(v ushr 16).toByte();d[o+2]=(v ushr 8).toByte();d[o+3]=v.toByte()}
}
