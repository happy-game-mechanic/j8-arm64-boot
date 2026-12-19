#include "machine.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DISK_SECTORS = 1024u, PARTITION_START = 16u,
       PARTITION_SECTORS = 512u, FS_BYTES = 256u * 1024u };

static void put16(uint8_t *p, uint16_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
    p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void make_ext2(uint8_t *fs) {
    memset(fs,0,FS_BYTES);
    uint8_t *sb=fs+1024u,*gd=fs+2048u;
    put32(sb,16u); put32(sb+4u,256u); put32(sb+12u,248u);
    put32(sb+16u,6u); put32(sb+20u,1u); put32(sb+32u,255u);
    put32(sb+36u,255u); put32(sb+40u,16u);
    put16(sb+56u,DDVM_EXT2_SUPER_MAGIC); put16(sb+58u,1u);
    put16(sb+60u,1u); put32(sb+76u,1u); put32(sb+84u,11u);
    put16(sb+88u,128u); put32(sb+96u,2u);
    put32(gd,3u); put32(gd+4u,4u); put32(gd+8u,5u);
    put16(gd+12u,248u); put16(gd+14u,6u); put16(gd+16u,1u);
    for(uint32_t b=1u;b<=7u;++b) fs[3u*1024u+(b-1u)/8u]|=(uint8_t)(1u<<((b-1u)%8u));
    for(uint32_t b=255u;b<8192u;++b) fs[3u*1024u+b/8u]|=(uint8_t)(1u<<(b%8u));
    for(uint32_t b=0u;b<10u;++b) fs[4u*1024u+b/8u]|=(uint8_t)(1u<<(b%8u));
    for(uint32_t b=16u;b<8192u;++b) fs[4u*1024u+b/8u]|=(uint8_t)(1u<<(b%8u));
    uint8_t *root=fs+5u*1024u+128u;
    put16(root,0x41edu); put32(root+4u,1024u); put16(root+26u,2u);
    put32(root+28u,2u); put32(root+40u,7u);
    uint8_t *dir=fs+7u*1024u;
    put32(dir,2u); put16(dir+4u,12u); dir[6]=1u; dir[7]=2u; dir[8]='.';
    put32(dir+12u,2u); put16(dir+16u,1012u); dir[18]=2u; dir[19]=2u;
    dir[20]='.'; dir[21]='.';
}

typedef struct { char bytes[8192]; size_t length; } guest_output;
typedef struct { char bytes[8192]; size_t length; } uart_output;

static bool capture_uart(void *context, uint8_t value) {
    uart_output *out = (uart_output *)context;
    if (!out || out->length + 1u >= sizeof(out->bytes)) return false;
    out->bytes[out->length++] = (char)value;
    out->bytes[out->length] = '\0';
    return true;
}

static void send_uart_text(ddvm_machine *machine, const char *text) {
    for (size_t i = 0u; text[i] != '\0'; ++i) {
        uint64_t steps = 0u;
        while (machine->uart.rx_ready && machine->running && steps < 1000000u) {
            assert(ddvm_machine_step(machine));
            ++steps;
        }
        assert(machine->running && !machine->uart.rx_ready);
        assert(ddvm_machine_uart_receive(machine, (uint8_t)text[i]));
        steps = 0u;
        while (machine->uart.rx_ready && machine->running && steps < 1000000u) {
            assert(ddvm_machine_step(machine));
            ++steps;
        }
        assert(machine->running && !machine->uart.rx_ready);
    }
}

static bool capture_output(void *context,uint32_t fd,const uint8_t *data,size_t length) {
    guest_output *out=(guest_output *)context;
    if(!out||fd!=1u||length>sizeof(out->bytes)-out->length)return false;
    memcpy(out->bytes+out->length,data,length);out->length+=length;return true;
}

static uint16_t raw16(const uint8_t *p) {
    return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0]<<8)|p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3]; }
static void put_be16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }
static void put_be32(uint8_t *p,uint32_t v) { p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }
static uint16_t ip_checksum(const uint8_t *p,size_t n) { uint32_t sum=0u; for(size_t i=0u;i<n;i+=2u) sum+=(uint32_t)(((uint16_t)p[i]<<8)|p[i+1u]); while(sum>>16) sum=(sum&0xffffu)+(sum>>16); return (uint16_t)~sum; }
static bool output_has(const guest_output *out,const char *needle) { size_t n=strlen(needle); if(!out||n>out->length)return false; for(size_t i=0u;i+n<=out->length;++i) if(memcmp(out->bytes+i,needle,n)==0)return true; return false; }
static void make_arp_reply(uint8_t frame[42]) {
 static const uint8_t guest[6]={2u,0u,0u,0u,0u,1u},host[6]={2u,0xaau,0xbbu,0xccu,0xddu,1u};
 memcpy(frame,guest,6u); memcpy(frame+6u,host,6u); put_be16(frame+12u,0x0806u); put_be16(frame+14u,1u); put_be16(frame+16u,0x0800u);
 frame[18]=6u; frame[19]=4u; put_be16(frame+20u,2u); memcpy(frame+22u,host,6u); put_be32(frame+28u,0x0a4d0001u); memcpy(frame+32u,guest,6u); put_be32(frame+38u,0x0a4d0002u);
}
static size_t make_udp_reply(uint8_t frame[55]) {
 static const uint8_t guest[6]={2u,0u,0u,0u,0u,1u},host[6]={2u,0xaau,0xbbu,0xccu,0xddu,1u}; static const char payload[]="DDVM-UDP-PONG";
 memset(frame,0,55u); memcpy(frame,guest,6u); memcpy(frame+6u,host,6u); put_be16(frame+12u,0x0800u);
 uint8_t *ip=frame+14u; ip[0]=0x45u; put_be16(ip+2u,(uint16_t)(28u+sizeof(payload)-1u)); put_be16(ip+4u,1u); ip[8]=64u; ip[9]=17u; put_be32(ip+12u,0x0a4d0001u); put_be32(ip+16u,0x0a4d0002u); put_be16(ip+10u,ip_checksum(ip,20u));
 uint8_t *udp=ip+20u; put_be16(udp,4243u); put_be16(udp+2u,4242u); put_be16(udp+4u,(uint16_t)(8u+sizeof(payload)-1u)); memcpy(udp+8u,payload,sizeof(payload)-1u);
 return 14u+28u+sizeof(payload)-1u;
}
static void drive_until_tx(ddvm_machine *machine,unsigned iface,uint8_t *frame,size_t capacity,size_t *length) {
 for(uint64_t i=0u;i<2000000u;++i) { if(ddvm_machine_network_dequeue_tx(machine,iface,frame,capacity,length)) return; assert(machine->running&&ddvm_machine_step(machine)); }
 assert(0 && "timed out waiting for guest network transmission");
}
static bool drive_until_gateway_arp(ddvm_machine *machine,unsigned iface,uint8_t *frame,size_t capacity,size_t *length,const guest_output *captured) {
 uint64_t frames=0u,gratuitous=0u,arp_requests=0u,other=0u;
 uint32_t last_sender=0u,last_target=0u; uint16_t last_type=0u,last_op=0u; size_t last_length=0u;
 *length=0u;
 for(uint64_t i=0u;i<2000000u;++i) {
  size_t observed_length=0u;
  if(ddvm_machine_network_dequeue_tx(machine,iface,frame,capacity,&observed_length)) {
   ++frames; last_length=observed_length; last_type=observed_length>=14u?be16(frame+12u):0u;
   last_op=observed_length>=22u&&last_type==0x0806u?be16(frame+20u):0u;
   last_sender=observed_length>=42u&&last_type==0x0806u?be32(frame+28u):0u;
   last_target=observed_length>=42u&&last_type==0x0806u?be32(frame+38u):0u;
   if(last_type==0x0806u&&last_op==1u) ++arp_requests; else ++other;
   if(observed_length>=42u&&last_type==0x0806u&&last_op==1u&&
      last_sender==0x0a4d0002u&&last_target==0x0a4d0002u) { ++gratuitous; continue; }
   fprintf(stderr,"UDP probe TX iface=%u frame=%llu length=%zu ethertype=%04x arp_op=%u sender_ip=%08x target_ip=%08x\\n",
           iface,(unsigned long long)frames,observed_length,last_type,last_op,last_sender,last_target);
   if(observed_length>=42u&&last_type==0x0806u&&last_op==1u&&
      last_sender==0x0a4d0002u&&last_target==0x0a4d0001u) {
    *length=observed_length;
    return true;
   }
   fprintf(stderr,"Unexpected guest TX frame while awaiting gateway ARP; continuing capture.\\n");
  }
  assert(machine->running&&ddvm_machine_step(machine));
 }
 fprintf(stderr,"Gateway ARP timeout: iface=%u frames=%llu gratuitous=%llu arp_requests=%llu other=%llu last_length=%zu last_ethertype=%04x last_arp_op=%u last_sender=%08x last_target=%08x\\n",
         iface,(unsigned long long)frames,(unsigned long long)gratuitous,
         (unsigned long long)arp_requests,(unsigned long long)other,last_length,last_type,last_op,last_sender,last_target);
 if(captured) fprintf(stderr,"Guest output at ARP timeout (%zu bytes):\\n%.*s\\n",
                      captured->length,(int)captured->length,captured->bytes);
 return false;
}
static void drain_startup_gratuitous_arp(ddvm_machine *machine,unsigned iface) {
 uint8_t frame[DDVM_NET_MAX_PACKET_SIZE]; size_t length=0u; unsigned drained=0u;
 while(ddvm_machine_network_dequeue_tx(machine,iface,frame,sizeof(frame),&length)) {
  assert(length>=42u&&be16(frame+12u)==0x0806u&&be16(frame+20u)==1u);
  assert(be32(frame+28u)==0x0a4d0003u&&be32(frame+38u)==0x0a4d0003u);
  ++drained;
 }
 assert(drained>0u&&"expected d1 startup gratuitous ARP before isolation check");
}
static void test_guest_udp_round_trip(ddvm_machine *machine,guest_output *captured) {
 uint8_t frame[DDVM_NET_MAX_PACKET_SIZE]; size_t length=0u;
 drain_startup_gratuitous_arp(machine,1u);
 assert(drive_until_gateway_arp(machine,0u,frame,sizeof(frame),&length,captured) &&
        "timed out waiting for gateway ARP request");
 if (length < 42u || be16(frame+12u) != 0x0806u ||
     be16(frame+20u) != 1u || be32(frame+28u) != 0x0a4d0002u ||
     be32(frame+38u) != 0x0a4d0001u) {
  fprintf(stderr,
          "UDP ARP request diagnostic: length=%zu ethertype=%04x operation=%u sender_ip=%08x target_ip=%08x\n",
          length, length >= 14u ? be16(frame+12u) : 0u,
          length >= 22u ? be16(frame+20u) : 0u,
          length >= 42u ? be32(frame+28u) : 0u,
          length >= 42u ? be32(frame+38u) : 0u);
 }
 assert(length>=42u&&be16(frame+12u)==0x0806u&&be16(frame+20u)==1u);
 assert(be32(frame+28u)==0x0a4d0002u&&be32(frame+38u)==0x0a4d0001u);
 assert(!ddvm_machine_network_dequeue_tx(machine,1u,frame,sizeof(frame),&length));
 uint8_t arp[42]; make_arp_reply(arp); assert(ddvm_machine_network_receive(machine,0u,arp,sizeof(arp))); drive_until_tx(machine,0u,frame,sizeof(frame),&length);
 assert(length>=55u&&be16(frame+12u)==0x0800u); const uint8_t *ip=frame+14u; assert((ip[0]>>4)==4u&&ip[9]==17u&&be32(ip+12u)==0x0a4d0002u&&be32(ip+16u)==0x0a4d0001u);
 const uint8_t *udp=ip+20u; assert(be16(udp)==4242u&&be16(udp+2u)==4243u&&be16(udp+4u)==21u); assert(memcmp(udp+8u,"DDVM-UDP-PING",13u)==0);
 assert(!ddvm_machine_network_dequeue_tx(machine,1u,frame,sizeof(frame),&length));
 uint8_t reply[55]; size_t reply_length=make_udp_reply(reply); assert(ddvm_machine_network_receive(machine,0u,reply,reply_length));
 for(uint64_t i=0u;i<2000000u&&!output_has(captured,"UDP round-trip: PASS\n");++i) assert(machine->running&&ddvm_machine_step(machine));
 assert(output_has(captured,"UDP round-trip: PASS\n")); assert(!ddvm_machine_network_dequeue_tx(machine,1u,frame,sizeof(frame),&length));
}

static uint32_t raw32(const uint8_t *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|
           ((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void diagnose_inode(const ddvm_ext2_fs *fs,uint32_t number,const char *name) {
    ddvm_ext2_group group;
    ddvm_ext2_inode inode;
    uint8_t raw[4096],bitmap[4096];
    uint32_t gi,bit,block,off;
    uint64_t byteoff;
    bool group_ok,bitmap_ok=false,allocated=false,raw_ok=false;
    if(!fs||!number||number>fs->inode_count) {
        fprintf(stderr,"inode %s: invalid number %u\n",name,number);
        return;
    }
    gi=(number-1u)/fs->inodes_per_group;
    bit=(number-1u)%fs->inodes_per_group;
    group_ok=ddvm_ext2_read_group(fs,gi,&group);
    if(group_ok) {
        bitmap_ok=ddvm_ext2_read_block(fs,group.inode_bitmap,bitmap,sizeof(bitmap));
        if(bitmap_ok) allocated=(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u)))!=0u;
        byteoff=(uint64_t)bit*fs->inode_size;
        block=group.inode_table+(uint32_t)(byteoff/fs->block_size);
        off=(uint32_t)(byteoff%fs->block_size);
        if(off+fs->inode_size<=fs->block_size && block<fs->block_count)
            raw_ok=ddvm_ext2_read_block(fs,block,raw,sizeof(raw));
    } else {
        block=0u; off=0u;
    }
    bool read_ok=ddvm_ext2_read_inode(fs,number,&inode);
    fprintf(stderr,
        "inode %s #%u read=%u group=%u group_ok=%u bitmap_ok=%u allocated=%u raw_ok=%u",
        name,number,read_ok?1u:0u,gi,group_ok?1u:0u,
        bitmap_ok?1u:0u,allocated?1u:0u,raw_ok?1u:0u);
    if(raw_ok) {
        const uint8_t *p=raw+off;
        uint16_t mode=raw16(p);
        uint16_t links=raw16(p+26u);
        uint32_t size=raw32(p+4u);
        uint32_t dtime=raw32(p+20u);
        uint32_t sectors=raw32(p+28u);
        uint32_t flags=raw32(p+32u);
        uint32_t file_acl=raw32(p+104u);
        uint32_t dir_acl=raw32(p+108u);
        fprintf(stderr,
            " mode=%06o size=%u links=%u dtime=%u blocks512=%u flags=%08x file_acl=%u dir_acl=%u",
            (unsigned)mode,size,(unsigned)links,dtime,sectors,flags,file_acl,dir_acl);
        if(links==0u) fputs(" [zero links]",stderr);
        if(dtime!=0u) fputs(" [nonzero deletion time]",stderr);
        if((flags&~0x000304fbu)!=0u) fputs(" [unsupported flags]",stderr);
        if((mode&0xf000u)==0x8000u&&dir_acl!=0u) fputs(" [regular-file dir_acl]",stderr);
        fputs(" blocks:",stderr);
        for(unsigned i=0u;i<15u;i++) fprintf(stderr," %u",raw32(p+40u+i*4u));
    }
    fputc('\n',stderr);
}
static uint8_t *read_file(const char *path,size_t *length) {
    FILE *f=fopen(path,"rb"); if(!f)return NULL;
    if(fseek(f,0,SEEK_END)!=0){fclose(f);return NULL;}
    long n=ftell(f); if(n<52||fseek(f,0,SEEK_SET)!=0){fclose(f);return NULL;}
    uint8_t *data=(uint8_t *)malloc((size_t)n);
    if(!data||fread(data,1u,(size_t)n,f)!=(size_t)n){free(data);fclose(f);return NULL;}
    fclose(f);*length=(size_t)n;return data;
}

int main(int argc,char **argv) {
    assert(argc==3);
    size_t kernel_size=0u, bin_size=0u;
    uint8_t *kernel=read_file(argv[1],&kernel_size);
    uint8_t *bin=read_file(argv[2],&bin_size);
    assert(kernel!=NULL && bin!=NULL);

    uint8_t *disk=(uint8_t *)calloc(DISK_SECTORS,512u);
    uint8_t *ram=(uint8_t *)calloc(1u,DDVM_MACHINE_VB1_RAM_SIZE);
    uint8_t *exec_ram=(uint8_t *)calloc(1u,DDVM_MACHINE_EXEC_RAM_SIZE);
    uint8_t fs[FS_BYTES];
    assert(disk&&ram&&exec_ram);
    make_ext2(fs);
    ddvm_block_device device;
    assert(ddvm_block_device_init(&device,fs,sizeof(fs)));
    ddvm_ext2_fs ext2;
    assert(ddvm_ext2_mount(&ext2,&device));
    assert(ddvm_ext2_create_file(&ext2,"/","DroidDiag.bin",0755u,bin,bin_size,NULL));
    assert(ddvm_ext2_create_file(&ext2,"/","kernel.elf",0644u,kernel,kernel_size,NULL));
    {
        uint32_t source_bin_inode=0u,source_kernel_inode=0u,root_inode=0u;
        bool bin_found=ddvm_ext2_lookup(&ext2,"/DroidDiag.bin",&source_bin_inode);
        bool kernel_found=ddvm_ext2_lookup(&ext2,"/kernel.elf",&source_kernel_inode);
        if(!bin_found || !kernel_found) {
            diagnose_inode(&ext2,11u,"DroidDiag.bin");
            diagnose_inode(&ext2,12u,"kernel.elf");
            ddvm_ext2_inode root_info;
            uint8_t directory[4096];
            if(ddvm_ext2_lookup(&ext2,"/",&root_inode) &&
               ddvm_ext2_read_inode(&ext2,root_inode,&root_info) &&
               ddvm_ext2_read_block(&ext2,root_info.block[0],directory,sizeof(directory))) {
                fprintf(stderr,"Firmware fixture root: inode=%u size=%u links=%u block0=%u block1=%u\n",
                        root_inode,root_info.size,root_info.links_count,
                        root_info.block[0],root_info.block[1]);
                for(uint32_t pos=0u;pos<ext2.block_size;) {
                    uint32_t child=(uint32_t)directory[pos]|
                        ((uint32_t)directory[pos+1u]<<8)|
                        ((uint32_t)directory[pos+2u]<<16)|
                        ((uint32_t)directory[pos+3u]<<24);
                    uint16_t rec=(uint16_t)directory[pos+4u]|
                        (uint16_t)((uint16_t)directory[pos+5u]<<8);
                    uint8_t nl=directory[pos+6u];
                    fprintf(stderr,"  dirent pos=%u inode=%u rec=%u name_len=%u name=%.*s\n",
                            pos,child,rec,nl,(int)nl,(const char *)&directory[pos+8u]);
                    if(rec<8u || (rec&3u) || rec>ext2.block_size-pos) break;
                    pos+=rec;
                }
            }
            fprintf(stderr,"Firmware fixture lookup failure: BIN=%u inode=%u kernel=%u inode=%u\n",
                    bin_found?1u:0u,source_bin_inode,kernel_found?1u:0u,source_kernel_inode);
            return 2;
        }
        fprintf(stderr,"Firmware test fixture: source lookup BIN inode=%u kernel inode=%u\n",
                source_bin_inode,source_kernel_inode);
    }
    memcpy(disk+(size_t)PARTITION_START*512u,fs,sizeof(fs));
    if(memcmp(disk+(size_t)PARTITION_START*512u,fs,sizeof(fs))!=0) {
        fputs("Firmware test fixture: partition copy mismatch\n",stderr);
        return 2;
    }
    disk[510]=0x55u;disk[511]=0xaau;disk[450]=0x83u;
    put32(disk+454u,PARTITION_START);put32(disk+458u,PARTITION_SECTORS);

    /* Validate the exact on-disk boot path before involving the machine. */
    ddvm_block_device disk_device;
    uint32_t detected_start=0u,detected_sectors=0u;
    assert(ddvm_block_device_init(&disk_device,disk,
                                  (size_t)DISK_SECTORS*512u));
    if(!ddvm_mbr_find_linux_partition_index(&disk_device,0u,
                                             &detected_start,&detected_sectors)) {
        fprintf(stderr,"Firmware test preflight: MBR Linux partition detection failed "
                       "(signature=%02x%02x type=%02x start=%u sectors=%u)\n",
                disk[510],disk[511],disk[450],
                (unsigned)(disk[454]|((uint32_t)disk[455]<<8)|
                           ((uint32_t)disk[456]<<16)|((uint32_t)disk[457]<<24)),
                (unsigned)(disk[458]|((uint32_t)disk[459]<<8)|
                           ((uint32_t)disk[460]<<16)|((uint32_t)disk[461]<<24)));
        return 2;
    }
    if(detected_start!=PARTITION_START || detected_sectors!=PARTITION_SECTORS) {
        fprintf(stderr,"Firmware test preflight: unexpected partition bounds "
                       "(start=%u sectors=%u)\n",
                detected_start,detected_sectors);
        return 2;
    }
    ddvm_block_device boot_partition;
    ddvm_ext2_fs boot_fs;
    uint32_t bin_inode=0u,kernel_inode=0u;
    ddvm_ext2_inode bin_info,kernel_info;
    if(!ddvm_block_device_init_view(&boot_partition,&disk_device,
                                     detected_start,detected_sectors)) {
        fputs("Firmware test preflight: partition view initialization failed\n",stderr);
        return 2;
    }
    if(!ddvm_ext2_mount(&boot_fs,&boot_partition)) {
        fputs("Firmware test preflight: ext2 mount failed\n",stderr);
        return 2;
    }
    if(!ddvm_ext2_lookup(&boot_fs,"/DroidDiag.bin",&bin_inode) ||
       !ddvm_ext2_read_inode(&boot_fs,bin_inode,&bin_info) ||
       (bin_info.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG ||
       bin_info.size!=bin_size) {
        fprintf(stderr,"Firmware test preflight: /DroidDiag.bin invalid "
                       "(inode=%u mode=%06o size=%u expected=%zu)\n",
                bin_inode,(unsigned)bin_info.mode,bin_info.size,sizeof(bin));
        return 2;
    }
    if(!ddvm_ext2_lookup(&boot_fs,"/kernel.elf",&kernel_inode) ||
       !ddvm_ext2_read_inode(&boot_fs,kernel_inode,&kernel_info) ||
       (kernel_info.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG ||
       kernel_info.size!=kernel_size) {
        fprintf(stderr,"Firmware test preflight: /kernel.elf invalid "
                       "(inode=%u mode=%06o size=%u expected=%zu)\n",
                kernel_inode,(unsigned)kernel_info.mode,kernel_info.size,kernel_size);
        return 2;
    }
    fprintf(stderr,"Firmware test preflight: MBR/ext2 valid; "
                   "partition=%u+%u sectors BIN=%u bytes kernel=%u bytes\n",
            detected_start,detected_sectors,bin_info.size,kernel_info.size);

    guest_output captured={{0},0u};
    uart_output uart_log={{0},0u};
    ddvm_machine_config config;
    assert(ddvm_machine_config_init_vb1(&config,ram,DDVM_MACHINE_VB1_RAM_SIZE));
    config.block_storage=disk;config.block_storage_size=DISK_SECTORS*512u;
    config.exec_ram=exec_ram;config.exec_ram_size=DDVM_MACHINE_EXEC_RAM_SIZE;
    config.exec_ram_base=DDVM_MACHINE_EXEC_RAM_BASE;
    config.guest_io_context=&captured;config.guest_write=capture_output;
    config.uart_tx_context=&uart_log;config.uart_tx=capture_uart;
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine,&config,DDVM_MACHINE_VB1_RESET_ENTRY));
    assert(ddvm_machine_network_set_link(&machine,0u,true));
    assert(ddvm_machine_network_set_link(&machine,1u,true));
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(ddvm_machine_step(&machine));
    assert(machine.firmware.status==DDVM_FIRMWARE_HANDED_OFF);
    uint64_t bin_steps=0u;
    while(!strstr(uart_log.bytes,"BIN UART> ") && machine.running &&
          bin_steps<3000000u) {
        assert(ddvm_machine_step(&machine));
        ++bin_steps;
    }
    if (strstr(uart_log.bytes,"DDVM HARDWARE DIAGNOSTICS")==NULL) {
        fprintf(stderr,
                "Firmware BIN diagnostic SVC failure: pc=0x%08x "
                "cpsr=0x%08x spsr_svc=0x%08x lr_svc=0x%08x "
                "svc_immediate=0x%08x exception=%u exception_pc=0x%08x "
                "running=%u stop=%u firmware=%u instructions=%llu "
                "uart_bytes=%zu\n",
                machine.cpu.r[15],machine.cpu.cpsr,machine.cpu.spsr[3],
                machine.cpu.banked[3][6],machine.cpu.svc_immediate,
                (unsigned)machine.last_exception,machine.last_exception_address,
                machine.running?1u:0u,(unsigned)machine.stop_reason,
                (unsigned)machine.firmware.status,
                (unsigned long long)machine.cpu.instructions,uart_log.length);
        fprintf(stderr,"Firmware BIN UART capture (%zu bytes):\n%.*s\n",
                uart_log.length,(int)uart_log.length,uart_log.bytes);
    }
    assert(strstr(uart_log.bytes,"DDVM HARDWARE DIAGNOSTICS")!=NULL);
    assert(strstr(uart_log.bytes,"BIOS POST: PASS")!=NULL);
    assert(strstr(uart_log.bytes,"RAM: PASS")!=NULL);
    assert(strstr(uart_log.bytes,"ROM: PASS")!=NULL);
    assert(strstr(uart_log.bytes,"UART: PASS")!=NULL);
    assert(strstr(uart_log.bytes,"GICv2: PASS")!=NULL);
    assert(strstr(uart_log.bytes,"GENERIC TIMER: PASS")!=NULL);
    assert(strstr(uart_log.bytes,"NETWORK: PASS (4 virtual interfaces)")!=NULL);
    assert(strstr(uart_log.bytes,"DISPLAY: NOT IMPLEMENTED")!=NULL);
    assert(strstr(uart_log.bytes,"DIAGNOSTICS COMPLETE")!=NULL);
    send_uart_text(&machine,"elf\n");
    bin_steps=0u;
    while(!machine.exec_program_active && machine.running &&
          bin_steps<3000000u) {
        assert(ddvm_machine_step(&machine));
        ++bin_steps;
    }
    if(!machine.exec_program_active) {
        fprintf(stderr,
                "Firmware kernel launch diagnostic: pc=0x%08x r0=0x%08x "
                "cpsr=0x%08x running=%u stop=%u firmware=%u "
                "boot_loaded=%u device_status=%u target=%u "
                "partition_sectors=%u exec_entry=0x%08x "
                "caller_depth=%u exception=%u exception_pc=0x%08x\n",
                machine.cpu.r[15],machine.cpu.r[0],machine.cpu.cpsr,
                machine.running?1u:0u,(unsigned)machine.stop_reason,
                (unsigned)machine.firmware.status,
                machine.firmware.boot_image_loaded?1u:0u,
                (unsigned)machine.firmware.boot_device_status,
                (unsigned)machine.firmware.boot_target,
                machine.firmware.boot_partition_sector_count,
                machine.exec_entry,machine.caller_context_depth,
                (unsigned)machine.last_exception,
                machine.last_exception_address);
    }
    assert(machine.exec_program_active);
    assert(machine.cpu.r[15]==machine.exec_entry);
    assert(machine.cpu.r[13]>=DDVM_MACHINE_EXEC_RAM_BASE);
    assert(machine.cpu.r[13]<=(uint64_t)DDVM_MACHINE_EXEC_RAM_BASE+DDVM_MACHINE_EXEC_RAM_SIZE);

    ddvm_machine_advance_time_ns(&machine, UINT64_C(123456789));
    static const char input[]="version\nclock\nnettest\n";
    size_t sent=0u;
    for(uint64_t steps=0u;steps<3000000u && machine.exec_program_active;++steps) {
        if(!machine.uart.rx_ready && sent<sizeof(input)-1u) {
            assert(ddvm_machine_uart_receive(&machine,(uint8_t)input[sent++]));
        }
        if (!ddvm_machine_step(&machine)) {
            uint32_t fault_instruction = 0u;
            const uint32_t fault_pc = machine.cpu.r[15];
            const bool fault_instruction_read = ddvm_bus_read(
                &machine.cpu.bus, fault_pc, 4u,
                DDVM_ACCESS_FETCH, &fault_instruction);
            uint32_t failed_instruction = 0u;
            const bool failed_instruction_read = ddvm_bus_read(
                &machine.cpu.bus, machine.last_step_old_pc, 4u,
                DDVM_ACCESS_FETCH, &failed_instruction);
            fprintf(stderr,
                    "Firmware failed instruction: pc=0x%08x "
                    "read=%u opcode=0x%08x\n",
                    machine.last_step_old_pc,
                    failed_instruction_read ? 1u : 0u,
                    failed_instruction);
            fprintf(stderr,
                    "Firmware current instruction: pc=0x%08x "
                    "read=%u opcode=0x%08x bus_fault=%u access=%u "
                    "bus_address=0x%08x\n",
                    fault_pc, fault_instruction_read ? 1u : 0u,
                    fault_instruction, (unsigned)machine.cpu.bus.fault.kind,
                    (unsigned)machine.cpu.bus.fault.access,
                    machine.cpu.bus.fault.address);
            fprintf(stderr,
                    "Firmware fault registers: "
                    "r0=%08x r1=%08x r2=%08x r3=%08x "
                    "r4=%08x r5=%08x r6=%08x r7=%08x "
                    "r8=%08x r9=%08x r10=%08x r11=%08x "
                    "sp=%08x lr=%08x\n",
                    machine.cpu.r[0], machine.cpu.r[1],
                    machine.cpu.r[2], machine.cpu.r[3],
                    machine.cpu.r[4], machine.cpu.r[5],
                    machine.cpu.r[6], machine.cpu.r[7],
                    machine.cpu.r[8], machine.cpu.r[9],
                    machine.cpu.r[10], machine.cpu.r[11],
                    machine.cpu.r[13], machine.cpu.r[14]);
            fprintf(stderr,
                    "Firmware last SVC: number=%u caller_pc=0x%08x "
                    "cpsr=0x%08x spsr_svc=0x%08x lr_svc=0x%08x "
                    "r0=%08x r1=%08x r2=%08x r3=%08x\n",
                    machine.last_syscall_number,machine.last_syscall_address,
                    machine.last_syscall_cpsr,machine.last_syscall_spsr,
                    machine.last_syscall_lr,machine.last_syscall_args[0],
                    machine.last_syscall_args[1],machine.last_syscall_args[2],
                    machine.last_syscall_args[3]);
            fprintf(stderr,
                    "Firmware last instruction transition: old_pc=0x%08x "
                    "old_cpsr=0x%08x new_pc=0x%08x new_cpsr=0x%08x "
                    "spsr_svc=0x%08x lr_svc=0x%08x\n",
                    machine.last_step_old_pc,machine.last_step_old_cpsr,
                    machine.last_step_new_pc,machine.last_step_new_cpsr,
                    machine.last_step_spsr_svc,machine.last_step_lr_svc);
            fprintf(stderr,
                    "Firmware last step exception: type=%u address=0x%08x "
                    "syscall_failure_stage=%u\n",
                    (unsigned)machine.last_step_exception,
                    machine.last_step_exception_address,
                    machine.last_syscall_failure_stage);
            fprintf(stderr,
                    "Firmware last exception return: target=0x%08x "
                    "cpsr=0x%08x spsr=0x%08x lr=0x%08x mode=%u "
                    "succeeded=%u\n",
                    machine.last_exception_return_target,
                    machine.last_exception_return_cpsr,
                    machine.last_exception_return_spsr,
                    machine.last_exception_return_lr,
                    machine.last_exception_return_mode,
                    machine.last_exception_return_succeeded?1u:0u);
            fprintf(stderr,
                    "Firmware kernel execution fault: pc=0x%08x "
                    "cpsr=0x%08x exception=%u exception_pc=0x%08x "
                    "running=%u stop=%u firmware=%u "
                    "exec_active=%u instructions=%llu sent=%zu/%zu\n",
                    machine.cpu.r[15],machine.cpu.cpsr,
                    (unsigned)machine.last_exception,
                    machine.last_exception_address,
                    machine.running?1u:0u,(unsigned)machine.stop_reason,
                    (unsigned)machine.firmware.status,
                    machine.exec_program_active?1u:0u,
                    (unsigned long long)machine.cpu.instructions,
                    sent,sizeof(input)-1u);
            fprintf(stderr,"Firmware kernel UART capture (%zu bytes):\n%.*s\n",
                    uart_log.length,(int)uart_log.length,uart_log.bytes);
            fprintf(stderr,"Firmware kernel guest output (%zu bytes):\n%.*s\n",
                    captured.length,(int)captured.length,captured.bytes);
            assert(0 && "firmware kernel execution fault; see diagnostics");
        }
    }
    assert(sent==sizeof(input)-1u);
    test_guest_udp_round_trip(&machine,&captured);
    send_uart_text(&machine,"return\n");
    for(uint64_t steps=0u;steps<1000000u&&machine.exec_program_active;++steps) assert(machine.running&&ddvm_machine_step(&machine));
    assert(!machine.exec_program_active);
    assert(machine.caller_context_depth==0u);
    uint64_t return_steps=0u;
    while(!strstr(uart_log.bytes,"Kernel returned to BIN.") && machine.running &&
          return_steps<1000000u) {
        assert(ddvm_machine_step(&machine));
        ++return_steps;
    }
    assert(strstr(uart_log.bytes,"Kernel returned to BIN.")!=NULL);
    assert(strstr(uart_log.bytes,"BIN UART> ")!=NULL);
    assert(machine.firmware.status==DDVM_FIRMWARE_HANDED_OFF);
    assert(machine.cpu.r[15]>=DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS);
    assert(machine.cpu.r[15]<(uint64_t)DDVM_MACHINE_VB1_BOOT_IMAGE_LOAD_ADDRESS+bin_size);
    captured.bytes[captured.length]='\0';
    assert(strstr(captured.bytes,"DroidDiag DDVM console")!=NULL);
    assert(strstr(captured.bytes,"TCP/IP stack: PASS (4 interfaces)\n")!=NULL);
    assert(strstr(captured.bytes,"DroidDiag guest 0.1 (ARM32)")!=NULL);
    if (strstr(captured.bytes,"Guest monotonic time: 123 ms\n")==NULL) {
        fprintf(stderr,"Guest clock diagnostic mismatch: counter=%llu frequency=%u\n",
                (unsigned long long)machine.cpu.generic_timer_counter,
                machine.cpu.generic_timer_frequency);
        fprintf(stderr,"Captured guest console (%zu bytes):\n%.*s\n",
                captured.length,(int)captured.length,captured.bytes);
        abort();
    }
    puts("DDVM actual BIN hardware diagnostics, kernel ELF handoff and return: PASS");
    free(bin);free(kernel);free(exec_ram);free(ram);free(disk);
    return 0;
}
