#include "machine.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DISK_SECTORS 256u
#define PARTITION_START 16u
#define PARTITION_SECTORS 128u
#define GPT_PARTITION_START 40u
#define FS_BYTES (64u * 1024u)
typedef struct { const uint8_t *bytes; uint32_t sectors; unsigned reads; } sector_source;
static bool read_source(void *context,uint32_t first,uint32_t count,void *out) {
    sector_source *source=(sector_source *)context;
    if(!source||!out||count==0u||(uint64_t)first+count>source->sectors)return false;
    memcpy(out,source->bytes+(size_t)first*DDVM_BLOCK_SECTOR_SIZE,
           (size_t)count*DDVM_BLOCK_SECTOR_SIZE);
    source->reads++;
    return true;
}

static void put16(uint8_t *p, uint16_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8);
    p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p,(uint32_t)v); put32(p+4u,(uint32_t)(v>>32));
}
static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c=0xffffffffu;
    for(size_t i=0;i<n;i++) {
        c^=p[i];
        for(unsigned b=0;b<8u;b++)
            c=(c>>1)^(0xedb88320u&(uint32_t)-(int32_t)(c&1u));
    }
    return c^0xffffffffu;
}
static void make_ext2(uint8_t *fs) {
    uint8_t *sb=fs+1024u, *gd=fs+2048u;
    memset(fs,0,FS_BYTES);
    put32(sb,16u); put32(sb+4u,64u); put32(sb+12u,57u);
    put32(sb+16u,6u); put32(sb+20u,1u);
    put32(sb+24u,0u); put32(sb+28u,0u);
    put32(sb+32u,63u); put32(sb+36u,63u); put32(sb+40u,16u);
    put16(sb+56u,DDVM_EXT2_SUPER_MAGIC); put16(sb+58u,1u); put16(sb+60u,1u);
    put32(sb+76u,1u); put32(sb+84u,11u); put16(sb+88u,128u);
    put32(sb+96u,2u);
    put32(gd,3u); put32(gd+4u,4u); put32(gd+8u,5u);
    put16(gd+12u,57u); put16(gd+14u,6u); put16(gd+16u,1u);
    for(uint32_t block=1u;block<=6u;block++) {
        uint32_t bit=block-1u;
        fs[3u*1024u+bit/8u]|=(uint8_t)(1u<<(bit%8u));
    }
    for(uint32_t bit=63u;bit<8192u;bit++)
        fs[3u*1024u+bit/8u]|=(uint8_t)(1u<<(bit%8u));
    for(uint32_t bit=0u;bit<10u;bit++)
        fs[4u*1024u+bit/8u]|=(uint8_t)(1u<<(bit%8u));
    for(uint32_t bit=16u;bit<8192u;bit++)
        fs[4u*1024u+bit/8u]|=(uint8_t)(1u<<(bit%8u));
    put16(fs+5u*1024u+128u,0x41edu);
    fs[20u*1024u]=0x5au;
}
static void make_mbr(uint8_t *disk) {
    uint8_t *mbr=disk;
    mbr[510]=0x55u; mbr[511]=0xaau;
    uint8_t *entry=mbr+446u;
    entry[4]=0x83u;
    put32(entry+8u,PARTITION_START);
    put32(entry+12u,PARTITION_SECTORS);
}
static void make_gpt(uint8_t *disk) {
    static const uint8_t linux_guid[16]={
        0xafu,0x3du,0xc6u,0x0fu,0x83u,0x84u,0x72u,0x47u,
        0x8eu,0x79u,0x3du,0x69u,0xd8u,0x47u,0x7du,0xe4u
    };
    uint8_t *mbr=disk, *header=disk+512u, *entries=disk+2u*512u;
    uint8_t *backup_entries=disk+(DISK_SECTORS-2u)*512u;
    uint8_t *backup=disk+(DISK_SECTORS-1u)*512u;
    mbr[510]=0x55u; mbr[511]=0xaau;
    mbr[450]=0xeeu; put32(mbr+454u,1u); put32(mbr+458u,DISK_SECTORS-1u);
    memcpy(header,"EFI PART",8u);
    put32(header+8u,0x00010000u); put32(header+12u,92u);
    put64(header+24u,1u); put64(header+32u,DISK_SECTORS-1u);
    put64(header+40u,34u); put64(header+48u,DISK_SECTORS-3u);
    for(unsigned i=0;i<16u;i++) header[56u+i]=(uint8_t)(0x30u+i);
    put64(header+72u,2u); put32(header+80u,4u); put32(header+84u,128u);
    memcpy(entries,linux_guid,16u);
    for(unsigned i=0;i<16u;i++) entries[16u+i]=(uint8_t)(i+1u);
    put64(entries+32u,GPT_PARTITION_START);
    put64(entries+40u,GPT_PARTITION_START+PARTITION_SECTORS-1u);
    memcpy(backup_entries,entries,4u*128u);
    memcpy(backup,"EFI PART",8u);
    put32(backup+8u,0x00010000u); put32(backup+12u,92u);
    put64(backup+24u,DISK_SECTORS-1u); put64(backup+32u,1u);
    put64(backup+40u,34u); put64(backup+48u,DISK_SECTORS-3u);
    memcpy(backup+56u,header+56u,16u);
    put64(backup+72u,DISK_SECTORS-2u);
    put32(backup+80u,4u); put32(backup+84u,128u);
    put32(header+88u,crc32(entries,4u*128u));
    put32(backup+88u,crc32(backup_entries,4u*128u));
    put32(header+16u,crc32(header,92u));
    put32(backup+16u,crc32(backup,92u));
}
static void verify_partition_mount(bool gpt) {
    uint8_t disk[DISK_SECTORS*512u], fs[FS_BYTES], ram[4096], data[1024];
    memset(disk,0,sizeof(disk)); memset(ram,0,sizeof(ram));
    make_ext2(fs);
    const uint32_t first_sector=gpt?GPT_PARTITION_START:PARTITION_START;
    memcpy(disk+(size_t)first_sector*512u,fs,sizeof(fs));
    if(gpt) make_gpt(disk); else make_mbr(disk);
    const ddvm_machine_config config={
        .ram=ram,.ram_size=sizeof(ram),.block_storage=disk,
        .block_storage_size=sizeof(disk),.ram_base=0x1000u,
        .timer_base=0x4000u,.irqc_base=0x4100u,.uart_base=0x4200u,
        .timer_irq=4u,.uart_irq=5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine,&config,0x1000u));
    assert(machine.filesystem_mounted);
    assert(machine.partition_device.initialized);
    assert(machine.partition_device.sector_count==PARTITION_SECTORS);
    assert(machine.ext2_fs.device==&machine.partition_device);
    assert(ddvm_ext2_read_block(&machine.ext2_fs,20u,data,sizeof(data)));
    assert(data[0]==0x5au);
}
static void verify_dual_partition_root_mount(void) {
    enum { DUAL_SECTORS = 512u, BOOT_START = 16u, ROOT_START = 160u,
           DUAL_PARTITION_SECTORS = 128u };
    uint8_t disk[DUAL_SECTORS*512u], fs[FS_BYTES], ram[4096], data[1024];
    memset(disk,0,sizeof(disk)); memset(ram,0,sizeof(ram));
    /* A stale-looking raw-disk ext2 superblock must not override the MBR root partition. */
    make_ext2(fs); fs[20u*1024u]=0x11u;
    memcpy(disk,fs,sizeof(fs));
    make_ext2(fs);
    memcpy(disk+(size_t)BOOT_START*512u,fs,sizeof(fs));
    fs[20u*1024u]=0xa5u;
    memcpy(disk+(size_t)ROOT_START*512u,fs,sizeof(fs));
    disk[510]=0x55u; disk[511]=0xaau;
    uint8_t *mbr=disk+446u;
    mbr[4]=0x83u; put32(mbr+8u,BOOT_START); put32(mbr+12u,DUAL_PARTITION_SECTORS);
    mbr+=16u; mbr[4]=0x83u; put32(mbr+8u,ROOT_START); put32(mbr+12u,DUAL_PARTITION_SECTORS);
    const ddvm_machine_config config={
        .ram=ram,.ram_size=sizeof(ram),.block_storage=disk,
        .block_storage_size=sizeof(disk),
        .root_partition_index=1u,.ram_base=0x1000u,
        .timer_base=0x4000u,.irqc_base=0x4100u,.uart_base=0x4200u,
        .timer_irq=4u,.uart_irq=5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine,&config,0x1000u));
    assert(machine.filesystem_mounted && machine.partition_device.initialized);
    assert(machine.partition_device.parent_first_sector==ROOT_START);
    assert(machine.partition_device.sector_count==DUAL_PARTITION_SECTORS);
    assert(machine.ext2_fs.device==&machine.partition_device);
    assert(ddvm_ext2_read_block(&machine.ext2_fs,20u,data,sizeof(data)));
    assert(data[0]==0xa5u);
}
static void verify_streaming_partition_mount(void) {
    uint8_t disk[DISK_SECTORS*512u], fs[FS_BYTES], ram[4096], data[1024], write_data[512]={0};
    memset(disk,0,sizeof(disk)); memset(ram,0,sizeof(ram)); make_ext2(fs);
    memcpy(disk+(size_t)PARTITION_START*512u,fs,sizeof(fs)); make_mbr(disk);
    sector_source source={disk,DISK_SECTORS,0u};
    const ddvm_machine_config config={
        .ram=ram,.ram_size=sizeof(ram),.block_sector_count=DISK_SECTORS,
        .block_read_context=&source,.block_read=read_source,.ram_base=0x1000u,
        .timer_base=0x4000u,.irqc_base=0x4100u,.uart_base=0x4200u,
        .timer_irq=4u,.uart_irq=5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine,&config,0x1000u));
    assert(machine.filesystem_mounted && machine.partition_device.initialized);
    assert(machine.partition_device.parent==&machine.block_device);
    assert(machine.partition_device.parent_first_sector==PARTITION_START);
    assert(machine.block_device.capacity_bytes==(uint64_t)DISK_SECTORS*512u);
    assert(machine.partition_device.capacity_bytes==(uint64_t)PARTITION_SECTORS*512u);
    assert(machine.ext2_fs.device==&machine.partition_device);
    assert(ddvm_ext2_read_block(&machine.ext2_fs,20u,data,sizeof(data)));
    assert(data[0]==0x5au && source.reads>0u);
    assert(!ddvm_block_write(&machine.partition_device,0u,1u,write_data));
    assert(!ddvm_block_read(&machine.partition_device,PARTITION_SECTORS,1u,data));
}
static void verify_unpartitioned_mount(void) {
    uint8_t disk[FS_BYTES],ram[4096];
    make_ext2(disk); memset(ram,0,sizeof(ram));
    const ddvm_machine_config config={
        .ram=ram,.ram_size=sizeof(ram),.block_storage=disk,
        .block_storage_size=sizeof(disk),.ram_base=0x1000u,
        .timer_base=0x4000u,.irqc_base=0x4100u,.uart_base=0x4200u,
        .timer_irq=4u,.uart_irq=5u
    };
    ddvm_machine machine;
    assert(ddvm_machine_init(&machine,&config,0x1000u));
    assert(machine.filesystem_mounted);
    assert(!machine.partition_device.initialized);
    assert(machine.ext2_fs.device==&machine.block_device);
}
int main(void) {
    verify_unpartitioned_mount();
    verify_partition_mount(false);
    verify_partition_mount(true);
    verify_dual_partition_root_mount();
    verify_streaming_partition_mount();
    puts("DDVM direct, indexed dual-MBR, GPT and callback-streamed ext2 partition mounts: PASS");
    return 0;
}
