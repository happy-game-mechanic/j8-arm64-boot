#include "ext2.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void p16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void p32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void image_make(uint8_t*x,size_t n,uint32_t bs){
 uint32_t first=bs==1024u?1u:0u,log=bs==1024u?0u:(bs==2048u?1u:2u);
 uint8_t*s=x+1024u,*g=x+(size_t)(first+1u)*bs;memset(x,0,n);
 p32(s,16);p32(s+4,64);p32(s+12,50);p32(s+16,12);p32(s+20,first);
 p32(s+24,log);p32(s+32,64u-first);p32(s+40,16);p16(s+56,DDVM_EXT2_SUPER_MAGIC);
 p32(s+76,1);p32(s+84,11);p16(s+88,128);p32(g,3);p32(g+4,4);p32(g+8,5);
 p16(g+12,50);p16(g+14,12);p16(g+16,1);x[(size_t)5u*bs]=0x5a;
}
int main(void){
 uint8_t disk[256u*1024u],buf[4096];ddvm_block_device d;ddvm_ext2_fs f;ddvm_ext2_group g;
 const uint32_t sizes[]={1024u,2048u,4096u};
 for(size_t i=0;i<3u;i++){
  image_make(disk,sizeof disk,sizes[i]);assert(ddvm_block_device_init(&d,disk,sizeof disk));
  memset(&f,0,sizeof f);assert(ddvm_ext2_mount(&f,&d));assert(f.block_size==sizes[i]&&f.group_count==1);
  assert(f.inode_count==16&&f.block_count==64);assert(ddvm_ext2_read_group(&f,0,&g));
  assert(g.block_bitmap==3&&g.inode_bitmap==4&&g.inode_table==5);
  assert(ddvm_ext2_read_block(&f,5,buf,sizeof buf)&&buf[0]==0x5a);
  assert(!ddvm_ext2_read_block(&f,64,buf,sizeof buf));assert(!ddvm_ext2_read_block(&f,5,buf,512));
  assert(!ddvm_ext2_read_group(&f,1,&g));
 }
 image_make(disk,sizeof disk,1024u);assert(ddvm_block_device_init(&d,disk,sizeof disk));
 p16(disk+1024u+56u,0);memset(&f,0,sizeof f);assert(!ddvm_ext2_mount(&f,&d)&&!f.mounted);
 image_make(disk,sizeof disk,1024u);p32(disk+1024u+96u,0x80000000u);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk,1024u);p32(disk+1024u+32u,0);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk,1024u);p32(disk+1024u+4u,0xffffffffu);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk,1024u);p32(disk+1024u+76u,2u);assert(!ddvm_ext2_mount(&f,&d));
 puts("DDVM ext2 read-only mount tests: PASS");return 0;
}
