package org.droiddiag.app

/** Pure ARP and IPv4/UDP packet codec; independent of Android APIs. */
internal object AndroidUdpPacketCodec {
    private const val ETH_IPV4=0x0800
    private const val ETH_ARP=0x0806
    private const val IP_UDP=17
    private const val GATEWAY_IP=0x0a4d0001
    private const val MAX_UDP_PAYLOAD=1472
    private val gatewayMac=byteArrayOf(2,0x44,0x44,0x56,0,1)
    private var nextIpId=1
    internal data class UdpDatagram(val guestIp:Int,val guestMac:ByteArray,val guestPort:Int,val remoteIp:ByteArray,val remotePort:Int,val payload:ByteArray)

    @Synchronized fun buildGatewayArpReply(id:Int,frame:ByteArray):ByteArray? {
        if(id !in 0..3 || frame.size<42 || read16(frame,12)!=ETH_ARP || read16(frame,14)!=1 ||
            read16(frame,16)!=ETH_IPV4 || (frame[18].toInt() and 255)!=6 || (frame[19].toInt() and 255)!=4 || read16(frame,20)!=1) return null
        val mac=frame.copyOfRange(22,28); val ip=read32(frame,28)
        if(ip!=guestIp(id) || read32(frame,38)!=GATEWAY_IP || !mac.contentEquals(frame.copyOfRange(6,12))) return null
        return ByteArray(42).also { r ->
            copy(frame,6,r,0,6); copy(gatewayMac,0,r,6,6); write16(r,12,ETH_ARP); write16(r,14,1)
            write16(r,16,ETH_IPV4); r[18]=6; r[19]=4; write16(r,20,2); copy(gatewayMac,0,r,22,6)
            write32(r,28,GATEWAY_IP); copy(mac,0,r,32,6); write32(r,38,ip)
        }
    }

    fun parseIpv4Udp(id:Int,frame:ByteArray):UdpDatagram? {
        if(id !in 0..3 || frame.size<34 || !frame.copyOfRange(0,6).contentEquals(gatewayMac)) return null
        val ip=14; val vi=frame[ip].toInt() and 255
        if(vi ushr 4!=4) return null
        val ihl=(vi and 15)*4
        if(ihl !in 20..60 || frame.size<ip+ihl) return null
        val total=read16(frame,ip+2)
        if(total<ihl+8 || total>frame.size-ip) return null
        val frag=read16(frame,ip+6)
        if(frag and 0xbfff!=0 || (frame[ip+8].toInt() and 255)<=1 || checksum(frame,ip,ihl)!=0) return null
        if((frame[ip+9].toInt() and 255)!=IP_UDP || read32(frame,ip+12)!=guestIp(id)) return null
        val dst=frame.copyOfRange(ip+16,ip+20); val udp=ip+ihl
        val len=read16(frame,udp+4)
        if(len<8 || len!=total-ihl || len-8>MAX_UDP_PAYLOAD) return null
        val csum=read16(frame,udp+6)
        if(csum!=0 && udpChecksum(frame,ip,udp,len)!=0) return null
        val gp=read16(frame,udp); val rp=read16(frame,udp+2)
        if(gp==0 || rp==0) return null
        return UdpDatagram(read32(frame,ip+12),frame.copyOfRange(6,12),gp,dst,rp,frame.copyOfRange(udp+8,udp+len))
    }

    @Synchronized fun buildUdpReply(gmac:ByteArray,gip:Int,gport:Int,rip:ByteArray,rport:Int,payload:ByteArray):ByteArray {
        require(gmac.size==6 && rip.size==4 && payload.size<=MAX_UDP_PAYLOAD)
        val f=ByteArray(42+payload.size); copy(gmac,0,f,0,6); copy(gatewayMac,0,f,6,6); write16(f,12,ETH_IPV4)
        val ip=14; f[ip]=0x45; write16(f,ip+2,28+payload.size); write16(f,ip+4,nextIpId++ and 65535)
        write16(f,ip+6,0x4000); f[ip+8]=64; f[ip+9]=IP_UDP.toByte(); copy(rip,0,f,ip+12,4)
        write32(f,ip+16,gip); write16(f,ip+10,checksum(f,ip,20))
        val u=ip+20; write16(f,u,rport); write16(f,u+2,gport); write16(f,u+4,8+payload.size); copy(payload,0,f,u+8,payload.size)
        val sum=pseudo(rip,intBytes(gip),IP_UDP,8+payload.size)+sumBytes(f,u,8+payload.size)
        write16(f,u+6,finish(sum).let{if(it==0)65535 else it}); return f
    }
    private fun guestIp(id:Int)=0x0a4d0002+id
    private fun udpChecksum(f:ByteArray,ip:Int,u:Int,n:Int):Int=finish(pseudo(f.copyOfRange(ip+12,ip+16),f.copyOfRange(ip+16,ip+20),IP_UDP,n)+sumBytes(f,u,n))
    private fun pseudo(a:ByteArray,b:ByteArray,p:Int,n:Int)=sumBytes(a,0,a.size)+sumBytes(b,0,b.size)+p+n
    private fun checksum(d:ByteArray,o:Int,n:Int)=finish(sumBytes(d,o,n))
    private fun sumBytes(d:ByteArray,o:Int,n:Int):Int { var s=0; var i=0; while(i+1<n){s+=((d[o+i].toInt() and 255) shl 8) or (d[o+i+1].toInt() and 255);i+=2};if(i<n)s+=(d[o+i].toInt() and 255) shl 8;return s }
    private fun finish(v:Int):Int { var s=v;while(s ushr 16!=0)s=(s and 65535)+(s ushr 16);return s.inv() and 65535 }
    private fun intBytes(v:Int)=byteArrayOf((v ushr 24).toByte(),(v ushr 16).toByte(),(v ushr 8).toByte(),v.toByte())
    private fun read16(d:ByteArray,o:Int)=((d[o].toInt() and 255) shl 8) or (d[o+1].toInt() and 255)
    private fun read32(d:ByteArray,o:Int)=((d[o].toInt() and 255) shl 24) or ((d[o+1].toInt() and 255) shl 16) or ((d[o+2].toInt() and 255) shl 8) or (d[o+3].toInt() and 255)
    private fun write16(d:ByteArray,o:Int,v:Int){d[o]=(v ushr 8).toByte();d[o+1]=v.toByte()}
    private fun write32(d:ByteArray,o:Int,v:Int){d[o]=(v ushr 24).toByte();d[o+1]=(v ushr 16).toByte();d[o+2]=(v ushr 8).toByte();d[o+3]=v.toByte()}
    private fun copy(s:ByteArray,so:Int,d:ByteArray,doff:Int,n:Int){System.arraycopy(s,so,d,doff,n)}
}
