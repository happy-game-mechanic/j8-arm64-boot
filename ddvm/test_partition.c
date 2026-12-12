#include "partition.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void entry(uint8_t *mbr, unsigned slot, uint8_t type, uint32_t first, uint32_t count) {
    uint8_t *p=mbr+446u+slot*16u; p[0]=0u; p[4]=type; put32(p+8u,first); put32(p+12u,count);
}
int main(void) {
    uint8_t disk[128u*512u]; ddvm_block_device d; uint32_t first=0,count=0;
    memset(disk,0,sizeof(disk)); assert(ddvm_block_device_init(&d,disk,sizeof(disk)));
    disk[510]=0x55u; disk[511]=0xaau;
    entry(disk,0,0x0cu,1u,20u); entry(disk,1,DDVM_MBR_PARTITION_LINUX,32u,64u);
    assert(ddvm_mbr_find_linux_partition(&d,&first,&count));
    assert(first==32u && count==64u);
    /* Missing signature, malformed range, overlap, duplicate Linux, and GPT protective MBR. */
    disk[510]=0u; assert(!ddvm_mbr_find_linux_partition(&d,&first,&count)); disk[510]=0x55u;
    put32(disk+446u+16u+12u,UINT32_MAX);
    assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    put32(disk+446u+16u+12u,64u); put32(disk+446u+12u,40u);
    assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    put32(disk+446u+12u,20u); entry(disk,2,DDVM_MBR_PARTITION_LINUX,100u,10u);
    assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    memset(disk+446u,0,64u); entry(disk,0,0xeeu,1u,127u);
    assert(!ddvm_mbr_find_linux_partition(&d,&first,&count));
    puts("DDVM MBR partition tests passed");
    return 0;
}
