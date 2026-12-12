#include "ext2.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void p16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void p32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void image_make(uint8_t*x,size_t n){
 uint8_t*s=x+1024,*g=x+2048;memset(x,0,n);p32(s,16);p32(s+4,64);p32(s+12,50);p32(s+16,12);
 p32(s+20,1);p32(s+32,63);p32(s+40,16);p16(s+56,DDVM_EXT2_SUPER_MAGIC);
 p32(s+76,1);p32(s+84,11);p16(s+88,128);p32(g,3);p32(g+4,4);p32(g+8,5);
 p16(g+12,50);p16(g+14,12);p16(g+16,1);x[5*1024]=0x5a;
}
int main(void){
 uint8_t disk[128*1024],buf[4096];ddvm_block_device d;ddvm_ext2_fs f;ddvm_ext2_group g;
 image_make(disk,sizeof disk);assert(ddvm_block_device_init(&d,disk,sizeof disk));
 memset(&f,0,sizeof f);assert(ddvm_ext2_mount(&f,&d));assert(f.block_size==1024&&f.group_count==1);
 assert(f.inode_count==16&&f.block_count==64);assert(ddvm_ext2_read_group(&f,0,&g));
 assert(g.block_bitmap==3&&g.inode_bitmap==4&&g.inode_table==5);
 assert(ddvm_ext2_read_block(&f,5,buf,sizeof buf)&&buf[0]==0x5a);
 assert(!ddvm_ext2_read_block(&f,64,buf,sizeof buf));assert(!ddvm_ext2_read_block(&f,5,buf,512));
 assert(!ddvm_ext2_read_group(&f,1,&g));
 p16(disk+1024+56,0);memset(&f,0,sizeof f);assert(!ddvm_ext2_mount(&f,&d)&&!f.mounted);
 image_make(disk,sizeof disk);p32(disk+1024+96,0x80000000u);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk);p32(disk+1024+32,0);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk);p32(disk+1024+4,0xffffffffu);assert(!ddvm_ext2_mount(&f,&d));
 puts("DDVM ext2 read-only mount tests: PASS");return 0;
}
