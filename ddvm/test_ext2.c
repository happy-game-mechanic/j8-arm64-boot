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
static void tree_make(uint8_t *disk, size_t size) {
 const uint32_t bs=1024u; const char payload[]="nested ext2 payload";
 memset(disk,0,size);
 uint8_t *s=disk+1024u,*g=disk+2048u;
 p32(s,16u);p32(s+4u,64u);p32(s+12u,50u);p32(s+16u,12u);p32(s+20u,1u);
 p32(s+24u,0u);p32(s+32u,63u);p32(s+40u,16u);p16(s+56u,DDVM_EXT2_SUPER_MAGIC);
 p32(s+76u,1u);p32(s+84u,11u);p16(s+88u,128u);
 p32(g,3u);p32(g+4u,4u);p32(g+8u,5u);p16(g+12u,50u);p16(g+14u,12u);p16(g+16u,1u);
 uint8_t *root=disk+5u*bs+128u;
 p16(root,DDVM_EXT2_MODE_DIR|0755u);p32(root+4u,bs);p16(root+26u,2u);p32(root+28u,2u);p32(root+40u,6u);
 uint8_t *sub=disk+5u*bs+256u;
 p16(sub,DDVM_EXT2_MODE_DIR|0755u);p32(sub+4u,bs);p16(sub+26u,2u);p32(sub+28u,2u);p32(sub+40u,7u);
 uint8_t *file=disk+5u*bs+384u;
 p16(file,DDVM_EXT2_MODE_REG|0644u);p32(file+4u,(uint32_t)(sizeof(payload)-1u));p16(file+26u,1u);p32(file+28u,2u);p32(file+40u,8u);
 uint8_t *big=disk+5u*bs+512u;
 p16(big,DDVM_EXT2_MODE_REG|0644u);p32(big+4u,1500u);p16(big+26u,1u);p32(big+28u,4u);p32(big+40u,9u);p32(big+44u,10u);
 uint8_t *d=disk+6u*bs;
 p32(d,2u);p16(d+4u,12u);d[6]=1u;d[7]=2u;d[8]='.';
 p32(d+12u,2u);p16(d+16u,12u);d[18]=2u;d[19]=2u;memcpy(d+20u,"..",2u);
 p32(d+24u,3u);p16(d+28u,(uint16_t)(bs-24u));d[30]=3u;d[31]=2u;memcpy(d+32u,"sub",3u);
 d=disk+7u*bs;
 p32(d,3u);p16(d+4u,12u);d[6]=1u;d[7]=2u;d[8]='.';
 p32(d+12u,2u);p16(d+16u,12u);d[18]=2u;d[19]=2u;memcpy(d+20u,"..",2u);
 p32(d+24u,4u);p16(d+28u,12u);d[30]=4u;d[31]=1u;memcpy(d+32u,"data",4u);
 p32(d+36u,5u);p16(d+40u,12u);d[42]=3u;d[43]=1u;memcpy(d+44u,"big",3u);
 p32(d+48u,6u);p16(d+52u,12u);d[54]=3u;d[55]=7u;memcpy(d+56u,"rel",3u);
 p32(d+60u,7u);p16(d+64u,(uint16_t)(bs-60u));d[66]=3u;d[67]=7u;memcpy(d+68u,"abs",3u);
 uint8_t *rel=disk+5u*bs+640u,*abs=disk+5u*bs+768u;
 p16(rel,DDVM_EXT2_MODE_SYMLINK|0777u);p32(rel+4u,4u);p16(rel+26u,1u);memcpy(rel+40u,"data",4u);
 p16(abs,DDVM_EXT2_MODE_SYMLINK|0777u);p32(abs+4u,9u);p16(abs+26u,1u);memcpy(abs+40u,"/sub/data",9u);
 memcpy(disk+8u*bs,payload,sizeof(payload)-1u);
 memset(disk+9u*bs,65,bs);memset(disk+10u*bs,66,bs);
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
 image_make(disk,sizeof disk,1024u);tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&d,disk,sizeof disk));memset(&f,0,sizeof f);assert(ddvm_ext2_mount(&f,&d));
 uint32_t ino=0;assert(ddvm_ext2_lookup(&f,"/sub/data",&ino)&&ino==4u);
 assert(ddvm_ext2_lookup(&f,"/sub/rel",&ino)&&ino==4u);
 assert(ddvm_ext2_lookup(&f,"/sub/abs",&ino)&&ino==4u);
 memset(text,0,sizeof text);assert(ddvm_ext2_read_path(&f,"/sub/rel",0u,text,sizeof text,&got));
 assert(got==19u&&memcmp(text,"nested ext2 payload",19u)==0);
 assert(ddvm_ext2_lookup(&f,"sub/./data",&ino)&&ino==4u);
 assert(!ddvm_ext2_lookup(&f,"/sub/missing",&ino));
 assert(!ddvm_ext2_lookup(&f,"/sub/data/child",&ino));
 char text[64]={0};size_t got=0;assert(ddvm_ext2_read_path(&f,"/sub/data",0u,text,sizeof text,&got));
 assert(got==19u&&memcmp(text,"nested ext2 payload",19u)==0);
 memset(text,0,sizeof text);assert(ddvm_ext2_read_path(&f,"/sub/data",7u,text,5u,&got));
 assert(got==5u&&memcmp(text,"ext2 ",5u)==0);
 assert(ddvm_ext2_read_path(&f,"/sub/data",99u,text,sizeof text,&got)&&got==0u);
 memset(text,0,sizeof text);assert(ddvm_ext2_read_path(&f,"/sub/big",1020u,text,16u,&got)&&got==16u);
 for(size_t i=0;i<4u;i++){assert(text[i]==65);}
 for(size_t i=4u;i<16u;i++){assert(text[i]==66);}
 assert(ddvm_ext2_read_path(&f,"/sub/big",1500u,text,sizeof text,&got)&&got==0u);
 puts("DDVM ext2 inode, directory, path and file-read tests: PASS");return 0;
}
