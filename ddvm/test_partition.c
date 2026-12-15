#include "partition.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void put64(uint8_t *p, uint64_t v) { put32(p,(uint32_t)v); put32(p+4u,(uint32_t)(v>>32)); }
static void mbr_entry(uint8_t *mbr,unsigned slot,uint8_t type,uint32_t first,uint32_t count) {
    uint8_t *p=mbr+446u+slot*16u; p[0]=0u; p[4]=type; put32(p+8u,first); put32(p+12u,count);
}
static uint32_t crc32(const uint8_t *p,size_t n) {
    uint32_t c=0xffffffffu;
    for(size_t i=0;i<n;i++){c^=p[i];for(unsigned b=0;b<8;b++)c=(c>>1)^(0xedb88320u&(uint32_t)-(int32_t)(c&1u));}
    return c^0xffffffffu;
}
static void make_gpt(uint8_t *disk) {
    uint8_t *h=disk+512u, *e=disk+2u*512u;
    uint8_t *backup_entries=disk+126u*512u, *backup=disk+127u*512u;
    static const uint8_t guid[16]={0xafu,0x3du,0xc6u,0x0fu,0x83u,0x84u,0x72u,0x47u,0x8eu,0x79u,0x3du,0x69u,0xd8u,0x47u,0x7du,0xe4u};
    memset(disk,0,128u*512u); disk[510]=0x55u; disk[511]=0xaau;
    mbr_entry(disk,0,0xeeu,1u,127u);
    memcpy(h,"EFI PART",8u); put32(h+8u,0x00010000u); put32(h+12u,92u);
    put64(h+24u,1u); put64(h+32u,127u); put64(h+40u,34u); put64(h+48u,125u);
    for(unsigned i=0;i<16u;i++) h[56u+i]=(uint8_t)(0xa0u+i);
    put64(h+72u,2u); put32(h+80u,4u); put32(h+84u,128u);
    memcpy(e,guid,16u); for(unsigned i=0;i<16u;i++) e[16u+i]=(uint8_t)(i+1u);
    put64(e+32u,40u); put64(e+40u,79u);
    memcpy(backup_entries,e,4u*128u);
    memcpy(backup,"EFI PART",8u); put32(backup+8u,0x00010000u); put32(backup+12u,92u);
    put64(backup+24u,127u); put64(backup+32u,1u);
    put64(backup+40u,34u); put64(backup+48u,125u);
    memcpy(backup+56u,h+56u,16u); put64(backup+72u,126u);
    put32(backup+80u,4u); put32(backup+84u,128u);
    put32(h+88u,crc32(e,4u*128u)); put32(backup+88u,crc32(backup_entries,4u*128u));
    put32(h+16u,crc32(h,92u)); put32(backup+16u,crc32(backup,92u));
}
static void refresh_gpt_crc(uint8_t *disk) {
    uint8_t *h=disk+512u, *e=disk+2u*512u;
    uint8_t *backup_entries=disk+126u*512u, *backup=disk+127u*512u;
    memcpy(backup_entries,e,4u*128u);
    put32(h+88u,crc32(e,4u*128u));
    put32(backup+88u,crc32(backup_entries,4u*128u));
    put32(h+16u,0u); put32(h+16u,crc32(h,92u));
    put32(backup+16u,0u); put32(backup+16u,crc32(backup,92u));
}

static void refresh_header_crc(uint8_t *disk) {
    uint8_t *h=disk+512u;
    const uint32_t size=(uint32_t)h[12u] | ((uint32_t)h[13u]<<8) |
                        ((uint32_t)h[14u]<<16) | ((uint32_t)h[15u]<<24);
    put32(h+16u,0u);
    put32(h+16u,crc32(h,size<=DDVM_BLOCK_SECTOR_SIZE?size:92u));
}
static void gpt_header_integrity_tests(ddvm_block_device *d,uint8_t *disk,
                                      uint32_t *first,uint32_t *count) {
    uint8_t *h=disk+512u;
#define REJECT_HEADER_CHANGE(statement) do { \
    make_gpt(disk); statement; refresh_header_crc(disk); \
    assert(!ddvm_gpt_find_linux_partition(d,first,count)); \
} while (0)
    REJECT_HEADER_CHANGE(put32(h+8u,0x00020000u));
    REJECT_HEADER_CHANGE(put32(h+12u,91u));
    REJECT_HEADER_CHANGE(put32(h+12u,513u));
    REJECT_HEADER_CHANGE(put32(h+20u,1u));
    REJECT_HEADER_CHANGE(put64(h+24u,2u));
    REJECT_HEADER_CHANGE(put64(h+32u,126u));
    REJECT_HEADER_CHANGE(put64(h+40u,127u));
    REJECT_HEADER_CHANGE(put64(h+48u,33u));
    REJECT_HEADER_CHANGE(put64(h+48u,127u));
    REJECT_HEADER_CHANGE(memset(h+56u,0,16u));
    REJECT_HEADER_CHANGE(put64(h+72u,127u));
    REJECT_HEADER_CHANGE(put32(h+80u,0u));
    REJECT_HEADER_CHANGE(put32(h+80u,129u));
    REJECT_HEADER_CHANGE(put32(h+84u,256u));
    /* Bytes outside HeaderSize are reserved in the primary header sector. */
    REJECT_HEADER_CHANGE(h[92u] = 1u);
    /* The primary and backup copies must declare the same header size. */
    REJECT_HEADER_CHANGE(put32(h+12u,96u));
#undef REJECT_HEADER_CHANGE
}


static void gpt_protective_mbr_tests(ddvm_block_device *d,uint8_t *disk,
                                     uint32_t *first,uint32_t *count) {
    uint8_t *mbr = disk;
#define REJECT_MBR_CHANGE(statement) do { \
    make_gpt(disk); statement; \
    assert(!ddvm_gpt_find_linux_partition(d,first,count)); \
} while (0)
    REJECT_MBR_CHANGE(mbr[510u] = 0u);
    REJECT_MBR_CHANGE(mbr[446u+4u] = 0u);
    REJECT_MBR_CHANGE(put32(mbr+446u+8u,2u));
    REJECT_MBR_CHANGE(put32(mbr+446u+12u,126u));
    REJECT_MBR_CHANGE(mbr[446u] = 0x80u);
    REJECT_MBR_CHANGE(mbr_entry(mbr,1u,0x83u,40u,20u));
#undef REJECT_MBR_CHANGE
}

static void gpt_backup_header_tests(ddvm_block_device *d,uint8_t *disk,
                                      uint32_t *first,uint32_t *count) {
    uint8_t *h=disk+127u*512u;
    uint8_t *entries=disk+126u*512u;
#define REJECT_BACKUP_CHANGE(statement) do { \
    make_gpt(disk); statement; \
    assert(!ddvm_gpt_find_linux_partition(d,first,count)); \
} while (0)
    REJECT_BACKUP_CHANGE(h[0] = 0u);
    REJECT_BACKUP_CHANGE(put64(h+24u,126u));
    REJECT_BACKUP_CHANGE(put64(h+32u,2u));
    REJECT_BACKUP_CHANGE(put64(h+40u,35u));
    REJECT_BACKUP_CHANGE(put64(h+48u,124u));
    REJECT_BACKUP_CHANGE(h[56u] ^= 1u);
    REJECT_BACKUP_CHANGE(put64(h+72u,125u));
    REJECT_BACKUP_CHANGE(put32(h+80u,3u));
    REJECT_BACKUP_CHANGE(put32(h+84u,256u));
    REJECT_BACKUP_CHANGE(put32(h+88u,0u));
    REJECT_BACKUP_CHANGE(put32(h+20u,1u));
    /* Reserved bytes beyond the backup HeaderSize must remain zero. */
    REJECT_BACKUP_CHANGE(h[92u] = 1u);
    /* A CRC-valid but mismatched backup HeaderSize is still inconsistent. */
    make_gpt(disk); put32(h+12u,96u); put32(h+16u,0u);
    put32(h+16u,crc32(h,96u));
    assert(!ddvm_gpt_find_linux_partition(d,first,count));
    REJECT_BACKUP_CHANGE(entries[0] ^= 1u);
    make_gpt(disk);
    entries[0] ^= 1u;
    put32(h+88u,crc32(entries,4u*128u));
    put32(h+16u,0u); put32(h+16u,crc32(h,92u));
    assert(!ddvm_gpt_find_linux_partition(d,first,count));
#undef REJECT_BACKUP_CHANGE
}

static void gpt_partition_attribute_tests(ddvm_block_device *d,uint8_t *disk,
                                           uint32_t *first,uint32_t *count) {
    uint8_t *attributes = disk + 2u * 512u + 48u;
    /* The three defined low bits and all type-specific high bits are valid. */
    const uint64_t accepted[] = {
        0u, 1u, 2u, 4u, 7u, 0x0001000000000000ULL,
        0x8000000000000000ULL
    };
    for (unsigned i = 0; i < sizeof(accepted) / sizeof(accepted[0]); ++i) {
        make_gpt(disk); put64(attributes, accepted[i]); refresh_gpt_crc(disk);
        assert(ddvm_gpt_find_linux_partition(d,first,count));
    }
#define REJECT_GPT_ATTRIBUTE(bit) do { \
    make_gpt(disk); put64(attributes, 1ULL << (bit)); refresh_gpt_crc(disk); \
    assert(!ddvm_gpt_find_linux_partition(d,first,count)); \
} while (0)
    REJECT_GPT_ATTRIBUTE(3u);
    REJECT_GPT_ATTRIBUTE(16u);
    REJECT_GPT_ATTRIBUTE(47u);
#undef REJECT_GPT_ATTRIBUTE
}

static void gpt_partition_name_tests(ddvm_block_device *d,uint8_t *disk,
                                      uint32_t *first,uint32_t *count) {
    uint8_t *name = disk + 2u * 512u + 56u;
    /* Valid BMP text and a valid UTF-16 surrogate pair remain accepted. */
    make_gpt(disk); name[0] = 'L'; name[1] = 0u;
    name[2] = 0xe9u; name[3] = 0u;
    refresh_gpt_crc(disk);
    assert(ddvm_gpt_find_linux_partition(d,first,count));
    make_gpt(disk); name[0] = 0x3du; name[1] = 0xd8u;
    name[2] = 0x00u; name[3] = 0xdeu;
    refresh_gpt_crc(disk);
    assert(ddvm_gpt_find_linux_partition(d,first,count));

#define REJECT_GPT_NAME_CHANGE(statement) do { \
    make_gpt(disk); statement; refresh_gpt_crc(disk); \
    assert(!ddvm_gpt_find_linux_partition(d,first,count)); \
} while (0)
    /* Unpaired high/low surrogates, truncated pairs, and bad zero padding. */
    REJECT_GPT_NAME_CHANGE(name[0] = 0x00u; name[1] = 0xd8u);
    REJECT_GPT_NAME_CHANGE(name[0] = 0x00u; name[1] = 0xdeu);
    REJECT_GPT_NAME_CHANGE(name[0] = 0x00u; name[1] = 0xd8u;
                           name[2] = 'X'; name[3] = 0u);
    REJECT_GPT_NAME_CHANGE(name[0] = 'A'; name[1] = 0u;
                           name[2] = 0u; name[3] = 0u;
                           name[4] = 'B'; name[5] = 0u);
#undef REJECT_GPT_NAME_CHANGE
}

static void gpt_integrity_tests(ddvm_block_device *d,uint8_t *disk,
                                uint32_t *first,uint32_t *count) {
    uint8_t *entries=disk+2u*512u;
    /* Duplicate unique GUID across distinct partition types. */
    make_gpt(disk);
    memset(entries+128u,0,128u); entries[128u]=0x11u;
    memcpy(entries+144u,entries+16u,16u);
    put64(entries+160u,90u); put64(entries+168u,100u);
    refresh_gpt_crc(disk);
    assert(!ddvm_gpt_find_linux_partition(d,first,count));

    /* Two non-overlapping Linux filesystem entries are ambiguous. */
    make_gpt(disk); memcpy(entries+128u,entries,16u);
    for(unsigned i=0;i<16u;i++) entries[144u+i]=(uint8_t)(0x80u+i);
    put64(entries+160u,90u); put64(entries+168u,100u);
    refresh_gpt_crc(disk);
    assert(!ddvm_gpt_find_linux_partition(d,first,count));

    /* Different partition types still cannot overlap. */
    make_gpt(disk); memset(entries+128u,0,128u); entries[128u]=0x11u;
    for(unsigned i=0;i<16u;i++) entries[144u+i]=(uint8_t)(0x80u+i);
    put64(entries+160u,60u); put64(entries+168u,90u);
    refresh_gpt_crc(disk);
    assert(!ddvm_gpt_find_linux_partition(d,first,count));

    /* An unused entry must contain no residual metadata. */
    make_gpt(disk); entries[128u+32u]=1u; refresh_gpt_crc(disk);
    assert(!ddvm_gpt_find_linux_partition(d,first,count));
}
int main(void) {
    uint8_t disk[128u*512u]; ddvm_block_device d; uint32_t first=0,count=0;
    memset(disk,0,sizeof(disk)); assert(ddvm_block_device_init(&d,disk,sizeof(disk)));
    disk[510]=0x55u; disk[511]=0xaau;
    mbr_entry(disk,0,0x0cu,1u,20u); mbr_entry(disk,1,DDVM_MBR_PARTITION_LINUX,32u,64u);
    assert(ddvm_mbr_find_linux_partition(&d,&first,&count)); assert(first==32u&&count==64u);
    disk[510]=0u; assert(!ddvm_mbr_find_linux_partition(&d,&first,&count)); disk[510]=0x55u;
    put32(disk+446u+16u+12u,UINT32_MAX); assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    put32(disk+446u+16u+12u,64u); put32(disk+446u+12u,40u);
    assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    put32(disk+446u+12u,20u); mbr_entry(disk,2,DDVM_MBR_PARTITION_LINUX,100u,10u);
    assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    memset(disk,0,sizeof(disk)); disk[510]=0x55u; disk[511]=0xaau;
    mbr_entry(disk,0,DDVM_MBR_PARTITION_LINUX,2048u,262144u);
    mbr_entry(disk,1,DDVM_MBR_PARTITION_LINUX,264192u,100000u);
    assert(ddvm_mbr_find_linux_partition_index(&d,0u,&first,&count));
    assert(first==2048u&&count==262144u);
    assert(ddvm_mbr_find_linux_partition_index(&d,1u,&first,&count));
    assert(first==264192u&&count==100000u);
    assert(!ddvm_mbr_find_linux_partition_index(&d,2u,&first,&count));
    mbr_entry(disk,1,DDVM_MBR_PARTITION_LINUX,200000u,100000u);
    assert(!ddvm_mbr_find_linux_partition_index(&d,1u,&first,&count));
    make_gpt(disk);
    assert(ddvm_gpt_find_linux_partition(&d,&first,&count)); assert(first==40u&&count==40u);
    gpt_protective_mbr_tests(&d,disk,&first,&count);
    disk[512u+16u]^=1u; assert(!ddvm_gpt_find_linux_partition(&d,&first,&count));
    make_gpt(disk); disk[2u*512u+32u]^=1u; assert(!ddvm_gpt_find_linux_partition(&d,&first,&count));
    make_gpt(disk); put64(disk+2u*512u+32u,UINT64_MAX); 
    put32(disk+512u+88u,crc32(disk+2u*512u,4u*128u)); put32(disk+512u+16u,0u);
    put32(disk+512u+16u,crc32(disk+512u,92u));
    assert(!ddvm_gpt_find_linux_partition(&d,&first,&count));
    gpt_integrity_tests(&d,disk,&first,&count);
    gpt_partition_name_tests(&d,disk,&first,&count);
    gpt_partition_attribute_tests(&d,disk,&first,&count);
    gpt_backup_header_tests(&d,disk,&first,&count);
    gpt_header_integrity_tests(&d,disk,&first,&count);
    puts("DDVM MBR/GPT partition tests passed"); return 0;
}
