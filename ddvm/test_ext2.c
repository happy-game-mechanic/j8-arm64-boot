#include "ext2.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void p16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void p32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void mark_inode(uint8_t *disk,uint32_t ino){uint32_t bit=ino-1u;disk[4u*1024u+bit/8u]|=(uint8_t)(1u<<(bit%8u));}
static void mark_block(uint8_t *disk,uint32_t block){uint32_t bit=block-1u;disk[3u*1024u+bit/8u]|=(uint8_t)(1u<<(bit%8u));}
static void acl_header_make(uint8_t *disk,uint32_t block){uint8_t *p=disk+(size_t)block*1024u;p32(p,0xea020000u);p32(p+4u,1u);p32(p+8u,1u);}
static uint32_t g32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint16_t g16(const uint8_t*p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static void test_finalize_accounting(uint8_t *disk){
 uint8_t *sb=disk+1024u;uint32_t block_count=g32(sb+4u),inode_count=g32(sb);
 uint32_t first=g32(sb+20u),bs=1024u<<g32(sb+24u);
 uint32_t bpg=g32(sb+32u),ipg=g32(sb+40u),rev=g32(sb+76u);
 uint32_t first_inode=rev?g32(sb+84u):11u;
 uint32_t groups=(block_count-first+bpg-1u)/bpg;
 uint64_t total_free_blocks=0u,total_free_inodes=0u;
 uint8_t *descriptors=disk+(size_t)(first+1u)*bs;
 for(uint32_t group=0u;group<groups;group++){
  uint8_t *gd=descriptors+(size_t)group*32u;
  uint32_t bb=g32(gd),ib=g32(gd+4u),it=g32(gd+8u);
  uint64_t block_start=(uint64_t)first+(uint64_t)group*bpg;
  uint64_t inode_start=(uint64_t)group*ipg;
  uint32_t valid_blocks=(uint32_t)((block_count-block_start)>bpg?bpg:(block_count-block_start));
  uint32_t valid_inodes=(uint32_t)((inode_count-inode_start)>ipg?ipg:(inode_count-inode_start));
  if(group==0u)for(uint32_t ino=1u;ino<first_inode&&ino<=valid_inodes;ino++){
   uint32_t bit=ino-1u;disk[(size_t)ib*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
  }
  uint32_t free_blocks=0u,free_inodes=0u,dirs=0u;
  for(uint32_t bit=0u;bit<valid_blocks;bit++)
   if(!(disk[(size_t)bb*bs+bit/8u]&(uint8_t)(1u<<(bit%8u))))++free_blocks;
  for(uint32_t bit=0u;bit<valid_inodes;bit++){
   if(!(disk[(size_t)ib*bs+bit/8u]&(uint8_t)(1u<<(bit%8u)))){++free_inodes;continue;}
   uint64_t byte_offset=(uint64_t)bit*g16(sb+88u);
   uint32_t table_block=it+(uint32_t)(byte_offset/bs),offset=(uint32_t)(byte_offset%bs);
   if((g16(disk+(size_t)table_block*bs+offset)&0xf000u)==0x4000u)++dirs;
  }
  p16(gd+12u,(uint16_t)free_blocks);p16(gd+14u,(uint16_t)free_inodes);p16(gd+16u,(uint16_t)dirs);
  total_free_blocks+=free_blocks;total_free_inodes+=free_inodes;
 }
 p32(sb+12u,(uint32_t)total_free_blocks);p32(sb+16u,(uint32_t)total_free_inodes);
}
static void image_make(uint8_t*x,size_t n,uint32_t bs){
 uint32_t first=bs==1024u?1u:0u,log=bs==1024u?0u:(bs==2048u?1u:2u);
 uint8_t*s=x+1024u,*g=x+(size_t)(first+1u)*bs;memset(x,0,n);
 p32(s,16);p32(s+4,64);p32(s+12,50);p32(s+16,12);p32(s+20,first);
 p32(s+24,log);p32(s+28,log);p32(s+32,64u-first);p32(s+36,64u-first);p32(s+40,16);p16(s+56,DDVM_EXT2_SUPER_MAGIC);p16(s+58,1u);p16(s+60,1u);
 p32(s+76,1);p32(s+84,11);p16(s+88,128);p32(g,3);p32(g+4,4);p32(g+8,5);
 p16(g+12,50);p16(g+14,12);p16(g+16,1);
 {uint8_t*bm=x+(size_t)3u*bs,*im=x+(size_t)4u*bs;for(uint32_t b=3u;b<=6u;b++){uint32_t bit=b-first;bm[bit/8u]|=(uint8_t)(1u<<(bit%8u));}for(uint32_t b=first;b<=first+1u;b++){uint32_t bit=b-first;bm[bit/8u]|=(uint8_t)(1u<<(bit%8u));}for(uint32_t bit=64u-first;bit<bs*8u;bit++)bm[bit/8u]|=(uint8_t)(1u<<(bit%8u));for(uint32_t bit=16u;bit<bs*8u;bit++)im[bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 x[(size_t)5u*bs]=0x5a;test_finalize_accounting(x);
}
static void tree_make(uint8_t *disk, size_t size) {
 const uint32_t bs=1024u; const char payload[]="nested ext2 payload";
 memset(disk,0,size);
 uint8_t *s=disk+1024u,*g=disk+2048u;
 p32(s,16u);p32(s+4u,64u);p32(s+12u,50u);p32(s+16u,12u);p32(s+20u,1u);
 p32(s+24u,0u);p32(s+28u,0u);p32(s+32u,63u);p32(s+36u,63u);p32(s+40u,16u);p16(s+56u,DDVM_EXT2_SUPER_MAGIC);p16(s+58u,1u);p16(s+60u,1u);
 p32(s+76u,1u);p32(s+84u,11u);p16(s+88u,128u);p32(s+96u,2u);
 p32(g,3u);p32(g+4u,4u);p32(g+8u,5u);p16(g+12u,50u);p16(g+14u,12u);p16(g+16u,1u);
 for(uint32_t ino=2u;ino<=7u;ino++)mark_inode(disk,ino);
 for(uint32_t block=1u;block<=10u;block++)mark_block(disk,block);
 {uint8_t*bm=disk+3u*bs,*im=disk+4u*bs;for(uint32_t bit=63u;bit<bs*8u;bit++)bm[bit/8u]|=(uint8_t)(1u<<(bit%8u));for(uint32_t bit=16u;bit<bs*8u;bit++)im[bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 uint8_t *root=disk+5u*bs+128u;
 p16(root,DDVM_EXT2_MODE_DIR|0755u);p32(root+4u,bs);p16(root+26u,3u);p32(root+28u,2u);p32(root+40u,6u);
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
 memset(disk+9u*bs,65,bs);memset(disk+10u*bs,66,bs);test_finalize_accounting(disk);
}

static void edge_inode(uint8_t *disk,uint32_t ino,uint16_t mode,uint32_t size,
                       uint32_t blocks512,uint32_t direct0,uint32_t direct1){
 const uint32_t bs=1024u;uint8_t *p=disk+5u*bs+(size_t)(ino-1u)*128u;
 memset(p,0,128u);p16(p,mode);p32(p+4u,size);p16(p+26u,(mode&DDVM_EXT2_MODE_TYPE)==DDVM_EXT2_MODE_DIR?2u:1u);
 p32(p+28u,blocks512);p32(p+40u,direct0);p32(p+44u,direct1);mark_inode(disk,ino);
}
static void edge_fast(uint8_t *disk,uint32_t ino,const char *target){
 size_t n=strlen(target);uint8_t *p=disk+5u*1024u+(size_t)(ino-1u)*128u;
 edge_inode(disk,ino,DDVM_EXT2_MODE_SYMLINK|0777u,(uint32_t)n,0u,0u,0u);
 memcpy(p+40u,target,n);
}
static void edge_slow(uint8_t *disk,uint32_t ino,const uint8_t *target,size_t n,uint32_t block){
 edge_inode(disk,ino,DDVM_EXT2_MODE_SYMLINK|0777u,(uint32_t)n,2u,block,0u);
 memcpy(disk+(size_t)block*1024u,target,n);
}
static void edge_dirent(uint8_t *dir,size_t *pos,uint32_t ino,const char *name,uint8_t type,uint16_t rec){
 size_t n=strlen(name);p32(dir+*pos,ino);p16(dir+*pos+4u,rec);
 dir[*pos+6u]=(uint8_t)n;dir[*pos+7u]=type;memcpy(dir+*pos+8u,name,n);*pos+=rec;
}
static void symlink_edge_tests(void){
 static const char payload[]="nested ext2 payload";
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode ino;
 memset(disk,0,sizeof disk);
 uint8_t *sb=disk+1024u,*gd=disk+2048u;
 p32(sb,24u);p32(sb+4u,64u);p32(sb+12u,50u);p32(sb+16u,18u);
 p32(sb+20u,1u);p32(sb+24u,0u);p32(sb+28u,0u);p32(sb+32u,63u);p32(sb+36u,63u);p32(sb+40u,24u);
 p16(sb+56u,DDVM_EXT2_SUPER_MAGIC);p16(sb+58u,1u);p16(sb+60u,1u);p32(sb+76u,1u);p32(sb+84u,11u);p16(sb+88u,128u);p32(sb+96u,2u);
 p32(gd,3u);p32(gd+4u,4u);p32(gd+8u,5u);p16(gd+12u,50u);p16(gd+14u,18u);p16(gd+16u,1u);
 for(uint32_t block=1u;block<=15u;block++)mark_block(disk,block);
 {uint8_t*bm=disk+3u*1024u,*im=disk+4u*1024u;for(uint32_t bit=63u;bit<8192u;bit++)bm[bit/8u]|=(uint8_t)(1u<<(bit%8u));for(uint32_t bit=24u;bit<8192u;bit++)im[bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 edge_inode(disk,2u,DDVM_EXT2_MODE_DIR|0755u,1024u,2u,8u,0u);
 p16(disk+5u*1024u+1u*128u+26u,3u);
 edge_inode(disk,3u,DDVM_EXT2_MODE_DIR|0755u,1024u,2u,9u,0u);
 edge_inode(disk,4u,DDVM_EXT2_MODE_REG|0644u,19u,2u,10u,0u);
 edge_inode(disk,5u,DDVM_EXT2_MODE_REG|0644u,1500u,4u,11u,12u);
 edge_fast(disk,6u,"data");edge_fast(disk,7u,"/sub/data");
 edge_slow(disk,8u,(const uint8_t*)"data",4u,13u);
 edge_slow(disk,9u,(const uint8_t*)"/sub/data",9u,14u);
 edge_fast(disk,10u,"chain2");edge_fast(disk,11u,"data");
 edge_fast(disk,12u,"loop2");edge_fast(disk,13u,"loop1");
 {const uint8_t malformed[3]={'d',0,'a'};edge_slow(disk,14u,malformed,3u,15u);}
 edge_inode(disk,15u,DDVM_EXT2_MODE_SYMLINK|0777u,0u,0u,0u,0u);edge_fast(disk,16u,"sub");
 edge_inode(disk,17u,DDVM_EXT2_MODE_SYMLINK|0777u,61u,0u,0u,0u);
 memcpy(disk+10u*1024u,payload,19u);memset(disk+11u*1024u,65u,1024u);memset(disk+12u*1024u,66u,1024u);
 uint8_t *root=disk+8u*1024u;size_t pos=0u;
 edge_dirent(root,&pos,2u,".",2u,12u);edge_dirent(root,&pos,2u,"..",2u,12u);
 edge_dirent(root,&pos,3u,"sub",2u,12u);edge_dirent(root,&pos,16u,"subdir",7u,(uint16_t)(1024u-pos));
 uint8_t *sub=disk+9u*1024u;pos=0u;
 edge_dirent(sub,&pos,3u,".",2u,12u);edge_dirent(sub,&pos,2u,"..",2u,12u);
 edge_dirent(sub,&pos,4u,"data",1u,12u);edge_dirent(sub,&pos,5u,"big",1u,12u);
 edge_dirent(sub,&pos,6u,"rel",7u,12u);edge_dirent(sub,&pos,7u,"abs",7u,12u);
 edge_dirent(sub,&pos,8u,"relslow",7u,16u);edge_dirent(sub,&pos,9u,"absslow",7u,16u);
 edge_dirent(sub,&pos,10u,"chain1",7u,16u);edge_dirent(sub,&pos,11u,"chain2",7u,16u);
 edge_dirent(sub,&pos,12u,"loop1",7u,16u);edge_dirent(sub,&pos,13u,"loop2",7u,16u);
 edge_dirent(sub,&pos,14u,"badnul",7u,16u);edge_dirent(sub,&pos,0u,"",0u,(uint16_t)(1024u-pos));
 disk[15u*1024u]='d';disk[15u*1024u+1u]=0u;disk[15u*1024u+2u]='a';
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_read_inode(&fs,15u,&ino));
 assert(!ddvm_ext2_read_inode(&fs,17u,&ino));
 uint32_t found_ino=0u;char out[64]={0};size_t got=0u;
 assert(ddvm_ext2_lookup(&fs,"/sub/relslow",&found_ino)&&found_ino==4u);
 assert(ddvm_ext2_lookup(&fs,"/sub/absslow",&found_ino)&&found_ino==4u);
 assert(ddvm_ext2_lookup(&fs,"/sub/chain1",&found_ino)&&found_ino==4u);
 assert(ddvm_ext2_lookup(&fs,"/subdir/data",&found_ino)&&found_ino==4u);
 assert(ddvm_ext2_read_path(&fs,"/sub/relslow",0u,out,sizeof out,&got)&&got==19u&&memcmp(out,payload,19u)==0);
 memset(out,0,sizeof out);
 assert(ddvm_ext2_read_path(&fs,"/sub/absslow",0u,out,sizeof out,&got)&&got==19u&&memcmp(out,payload,19u)==0);
 assert(!ddvm_ext2_lookup(&fs,"/sub/loop1",&found_ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/badnul",&found_ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/empty",&found_ino));
}

static bool bytes_contain(const uint8_t *data,size_t size,const char *needle,size_t length){
 if(length>size)return false;
 for(size_t i=0u;i<=size-length;i++)if(memcmp(data+i,needle,length)==0)return true;
 return false;
}
static void malformed_directory_case(uint32_t block,uint32_t offset,uint32_t field,uint32_t value){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);uint8_t *entry=disk+(size_t)block*1024u+offset;
 if(block==6u&&offset==36u){
  p16(entry-12u+4u,12u);p32(entry,16u);p16(entry+4u,988u);
  entry[6]=1u;entry[7]=2u;entry[8]='x';
 }
 if(field==0u)p16(entry+4u,(uint16_t)value);
 else if(field==1u)entry[6]=(uint8_t)value;
 else if(field==2u)entry[7]=(uint8_t)value;
 else if(field==3u)p32(entry,value);
 else if(field==4u)entry[8]=(uint8_t)value;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));
 memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 uint32_t ino=0u;size_t written=0u;
 const char *lookup_path=block==6u?"/sub":"/sub/data";
 const char *list_path=block==6u?"/":"/sub";
 assert(!ddvm_ext2_lookup(&fs,lookup_path,&ino));
 assert(!ddvm_ext2_list_path(&fs,list_path,(char*)listing,sizeof listing,&written));
 assert(written==0u);
}
static void directory_inode_size_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode ino;uint32_t found=0u;
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_read_inode(&fs,2u,&ino)&&ino.size==1024u);
 assert(ddvm_ext2_read_inode(&fs,3u,&ino)&&ino.size==1024u);
 p32(disk+5u*1024u+128u+4u,0u);
 assert(!ddvm_ext2_read_inode(&fs,2u,&ino));
 assert(!ddvm_ext2_lookup(&fs,"/",&found));
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 p32(disk+5u*1024u+256u+4u,1023u);
 assert(!ddvm_ext2_read_inode(&fs,3u,&ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&found));
}
static void directory_data_block_completeness_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode ino;uint32_t found=0u;
 tree_make(disk,sizeof disk);p32(disk+5u*1024u+128u+40u,0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_read_inode(&fs,2u,&ino));
 assert(!ddvm_ext2_lookup(&fs,"/",&found));
 tree_make(disk,sizeof disk);p32(disk+5u*1024u+256u+40u,0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_read_inode(&fs,3u,&ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&found));
}
static void directory_validation_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;size_t written=0u;
 tree_make(disk,sizeof disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));
 memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 assert(written>0u&&bytes_contain(listing,written,"sub\n",4u));
 written=0u;assert(ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
 assert(written>0u&&bytes_contain(listing,written,"data\n",5u));
 malformed_directory_case(6u,0u,0u,0u);
 malformed_directory_case(6u,0u,0u,8u);
 malformed_directory_case(6u,0u,0u,10u);
 malformed_directory_case(6u,0u,0u,2048u);
 malformed_directory_case(6u,36u,0u,0u);
 malformed_directory_case(7u,24u,0u,8u);
 malformed_directory_case(6u,24u,1u,255u);
 malformed_directory_case(6u,24u,2u,8u);
 malformed_directory_case(6u,24u,3u,17u);
 malformed_directory_case(6u,24u,4u,'/');
 malformed_directory_case(7u,24u,4u,0u);
 tree_make(disk,sizeof disk);p32(disk+5u*1024u+128u+4u,1023u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));uint32_t ino=0u;
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
}

static void directory_topology_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 tree_make(disk,sizeof disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));
 memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub/data",&ino)&&ino==4u);
 assert(ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);p32(disk+6u*1024u,3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);p32(disk+6u*1024u+12u,3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);p32(disk+7u*1024u,4u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
}
static void directory_special_entry_count_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 /* Missing live dot entry. */
 tree_make(disk,sizeof disk);p32(disk+6u*1024u,0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 /* Missing live dot-dot entry. */
 tree_make(disk,sizeof disk);p32(disk+6u*1024u+12u,0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 /* Duplicate dot entry (the former "sub" name is changed to another live dot). */
 tree_make(disk,sizeof disk);p32(disk+6u*1024u+24u,2u);
 disk[6u*1024u+30u]=1u;disk[6u*1024u+32u]='.';
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
}
static void duplicate_directory_name_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 /* Duplicate the live "sub" name in the root directory. */
 tree_make(disk,sizeof disk);p16(disk+6u*1024u+28u,12u);
 p32(disk+6u*1024u+36u,3u);p16(disk+6u*1024u+40u,988u);
 disk[6u*1024u+42u]=3u;disk[6u*1024u+43u]=2u;memcpy(disk+6u*1024u+44u,"sub",3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 /* Duplicate the live "data" name in a nested directory. */
 tree_make(disk,sizeof disk);p16(disk+7u*1024u+64u,12u);
 p32(disk+7u*1024u+72u,4u);p16(disk+7u*1024u+76u,952u);
 disk[7u*1024u+78u]=4u;disk[7u*1024u+79u]=1u;memcpy(disk+7u*1024u+80u,"data",4u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
}
static void inode_allocation_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;uint32_t number=0u;size_t written=0u;char listing[2048];
 tree_make(disk,sizeof disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 disk[4u*1024u+((4u-1u)/8u)]&=(uint8_t)~(1u<<((4u-1u)%8u));
 assert(!ddvm_ext2_read_inode(&fs,4u,&inode));assert(!ddvm_ext2_lookup(&fs,"/sub/data",&number));
 assert(!ddvm_ext2_list_path(&fs,"/sub",listing,sizeof listing,&written)&&written==0u);
}
static void inode_pointer_validation_tests(void){
 uint8_t disk[256u*1024u],out[32];ddvm_block_device dev;ddvm_ext2_fs fs;
 ddvm_ext2_inode inode;uint32_t number=0u;size_t got=0u;
 tree_make(disk,sizeof disk);
 /* A nonzero direct pointer beyond EOF must still be allocated and in range. */
 p32(disk+5u*1024u+3u*128u+40u+4u*4u,20u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&number));
 tree_make(disk,sizeof disk);
 p32(disk+5u*1024u+3u*128u+40u+4u*4u,64u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_read_path(&fs,"/sub/data",0u,out,sizeof out,&got));
}
static void duplicate_direct_indirect_data_pointer_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 /* A single-indirect data pointer may not duplicate direct block 8. */
 p32(raw+4u,13u*1024u);p32(raw+28u,8u);p32(raw+40u+12u*4u,11u);
 mark_block(disk,11u);p32(disk+11u*1024u,8u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A distinct data block remains valid even when its payload resembles a
    block pointer. Payload bytes must not be parsed as indirect metadata. */
 p32(disk+11u*1024u,13u);mark_block(disk,13u);p32(disk+13u*1024u,8u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void duplicate_direct_block_pointer_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 ddvm_ext2_inode inode;uint32_t number=0u;size_t written=0u;char listing[2048];
 tree_make(disk,sizeof disk);
 uint8_t *raw=disk+5u*1024u+3u*128u;
 /* Keep sector accounting internally consistent: the same allocated block
    is nevertheless not a valid target for two direct pointers. */
 p32(raw+28u,4u);p32(raw+44u,8u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&number));
 assert(!ddvm_ext2_list_path(&fs,"/sub",listing,sizeof listing,&written)&&written==0u);
}
static void indirect_block_allocation_tests(void){
 uint8_t disk[256u*1024u],out[16];ddvm_block_device dev;ddvm_ext2_fs fs;
 size_t got=0u;
 tree_make(disk,sizeof disk);
 uint8_t *inode=disk+5u*1024u+3u*128u;
 p32(inode+4u,13u*1024u);p32(inode+28u,28u);p32(inode+40u+12u*4u,11u);
 mark_block(disk,11u);mark_block(disk,12u);p32(disk+11u*1024u,12u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));memset(out,0,sizeof out);
 assert(ddvm_ext2_read_path(&fs,"/sub/data",12u*1024u,out,sizeof out,&got));
 assert(got==sizeof out);
 disk[3u*1024u+((11u-1u)/8u)]&=(uint8_t)~(1u<<((11u-1u)%8u));
 assert(!ddvm_ext2_read_path(&fs,"/sub/data",12u*1024u,out,sizeof out,&got));
 tree_make(disk,sizeof disk);inode=disk+5u*1024u+3u*128u;
 p32(inode+4u,13u*1024u);p32(inode+28u,28u);p32(inode+40u+12u*4u,11u);
 mark_block(disk,11u);mark_block(disk,12u);p32(disk+11u*1024u,12u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 disk[3u*1024u+((12u-1u)/8u)]&=(uint8_t)~(1u<<((12u-1u)%8u));
 assert(!ddvm_ext2_read_path(&fs,"/sub/data",12u*1024u,out,sizeof out,&got));
}
static void duplicate_indirect_tree_metadata_pointer_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;p32(raw+4u,(12u+256u+256u*256u+1u)*1024u);
 /* Block 11 is a double-indirect leaf and is illegally reused as a triple-indirect middle node. */
 p32(raw+28u,18u);p32(raw+40u+13u*4u,13u);p32(raw+40u+14u*4u,14u);
 mark_block(disk,11u);mark_block(disk,12u);mark_block(disk,13u);
 mark_block(disk,14u);mark_block(disk,15u);mark_block(disk,16u);mark_block(disk,17u);mark_block(disk,18u);
 p32(disk+13u*1024u,11u);p32(disk+11u*1024u,16u);p32(disk+11u*1024u+4u,18u);
 p32(disk+14u*1024u,11u);p32(disk+15u*1024u,17u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A distinct middle block and leaf retain valid, non-overlapping trees. */
 p32(disk+14u*1024u,12u);p32(disk+12u*1024u,15u);p32(raw+28u,18u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void acl_block_header_validation_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 /* A structurally valid, single-owner ext2 xattr block is accepted. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+104u,13u);p32(raw+28u,4u);mark_block(disk,13u);acl_header_make(disk,13u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Reject an invalid magic value. */
 p32(disk+13u*1024u,0u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Zero references are invalid; shared references are covered by E4 ownership tests. */
 p32(disk+13u*1024u,0xea020000u);p32(disk+13u*1024u+4u,0u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 p32(disk+13u*1024u+4u,2u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Exactly one block is required; all four reserved header words must be zero. */
 p32(disk+13u*1024u+4u,1u);p32(disk+13u*1024u+8u,0u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 p32(disk+13u*1024u+8u,1u);p32(disk+13u*1024u+16u,1u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* h_hash is a defined field and may be nonzero; an empty list terminates at 32. */
 p32(disk+13u*1024u+16u,0u);p32(disk+13u*1024u+12u,0x12345678u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A well-formed entry has a padded name, terminator, and disjoint value area. */
 {uint8_t*x=disk+13u*1024u;p32(x+12u,0u);x[32]=1u;x[33]=1u;
  p16(x+34u,1020u);p32(x+40u,1u);x[48]='a';x[52]=0u;x[1020]='v';}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Distinct attribute names are valid; duplicate (index,name) pairs are not. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);
  x[32]=1u;x[33]=1u;x[48]='a';x[52]=1u;x[53]=1u;x[68]='b';}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;x[68]='a';}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Reject invalid name index, unterminated list, out-of-range and overlapping values. */
 {uint8_t*x=disk+13u*1024u;x[33]=0u;}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;x[33]=1u;p16(x+34u,1024u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;p16(x+34u,1016u);p32(x+40u,16u);x[48]=0u;}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Zero-length values use the canonical zero offset and remain valid. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=1u;x[33]=1u;x[48]='a';}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A zero-length value must not carry a misleading nonzero offset. */
 {uint8_t*x=disk+13u*1024u;p16(x+34u,1020u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Nonempty values may be adjacent, but may not intrude into the entry list. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);
  x[32]=1u;x[33]=1u;p16(x+34u,1000u);p32(x+40u,4u);x[48]='a';
  x[52]=1u;x[53]=1u;p16(x+54u,1004u);p32(x+60u,4u);x[68]='b';
  memcpy(x+1000u,"abcdwxyz",8u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;p16(x+34u,48u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Two nonempty value ranges must not overlap, even by one byte. */
 {uint8_t*x=disk+13u*1024u;p16(x+34u,1000u);p16(x+54u,1003u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* POSIX ACL namespaces 2 and 3 legitimately use an empty attribute name. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);
  x[32]=0u;x[33]=2u;p16(x+34u,1008u);p32(x+40u,16u);p32(x+1008u,1u);
  p16(x+1012u,1u);p16(x+1014u,7u);p16(x+1016u,4u);p16(x+1018u,5u);
  p16(x+1020u,32u);p16(x+1022u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Access and default ACL keys are distinct namespaces despite empty names. */
 {uint8_t*x=disk+13u*1024u;x[48]=0u;x[49]=3u;p16(x+50u,992u);
  p32(x+56u,16u);p32(x+60u,0u);p32(x+992u,1u);
  p16(x+996u,1u);p16(x+998u,7u);p16(x+1000u,4u);p16(x+1002u,5u);
  p16(x+1004u,32u);p16(x+1006u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 {uint8_t*ino=disk+5u*1024u+3u*128u;p16(ino,DDVM_EXT2_MODE_DIR|0755u);p32(ino+4u,1024u);p16(ino+26u,2u);}
 test_finalize_accounting(disk);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Keep the default-ACL value disjoint from later access-ACL fixtures. */
 {uint8_t*x=disk+13u*1024u;p16(x+50u,80u);p32(x+80u,1u);}
 {uint8_t*ino=disk+5u*1024u+3u*128u;p16(ino,DDVM_EXT2_MODE_REG|0644u);p32(ino+4u,19u);p16(ino+26u,1u);}
 /* ACL values require ext2 ACL version 1. */
 {uint8_t*x=disk+13u*1024u;p32(x+1008u,2u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*ino=disk+5u*1024u+3u*128u;p16(ino,DDVM_EXT2_MODE_REG|0644u);}
 /* Unknown ACL tags and truncated ID-bearing entries are rejected. */
 {uint8_t*x=disk+13u*1024u;x[48]=0u;x[49]=0u;p16(x+34u,88u);p32(x+40u,8u);
  p32(x+88u,1u);p16(x+92u,0x7777u);p16(x+94u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;p16(x+92u,2u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* ACL namespace entries cannot have zero-length values. */
 {uint8_t*x=disk+13u*1024u;p16(x+34u,0u);p32(x+40u,0u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A minimal ACL requires user-object, group-object, and other entries. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,88u);p32(x+40u,16u);p32(x+88u,1u);
  p16(x+92u,1u);p16(x+94u,7u);p16(x+96u,4u);p16(x+98u,5u);p16(x+100u,32u);p16(x+102u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Default ACLs are directory-only; access ACLs remain valid on regular files. */
 {uint8_t*x=disk+13u*1024u;x[33]=3u;}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*ino=disk+5u*1024u+3u*128u;p16(ino,DDVM_EXT2_MODE_DIR|0755u);p32(ino+4u,1024u);p16(ino+26u,2u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;uint8_t*ino=disk+5u*1024u+3u*128u;
  x[33]=2u;p16(ino,DDVM_EXT2_MODE_REG|0644u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Access ACLs are also valid on directories. */
 {uint8_t*ino=disk+5u*1024u+3u*128u;p16(ino,DDVM_EXT2_MODE_DIR|0755u);p32(ino+4u,1024u);p16(ino+26u,2u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Neither access nor default ACLs are valid on symbolic links. */
 {uint8_t*ino=disk+5u*1024u+3u*128u;p16(ino,DDVM_EXT2_MODE_SYMLINK|0777u);p32(ino+4u,19u);p16(ino+26u,1u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;uint8_t*ino=disk+5u*1024u+3u*128u;
  x[33]=3u;p16(ino,DDVM_EXT2_MODE_SYMLINK|0777u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;uint8_t*ino=disk+5u*1024u+3u*128u;
  x[33]=2u;p16(ino,DDVM_EXT2_MODE_REG|0644u);p32(ino+4u,19u);p16(ino+26u,1u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A named user requires a mask entry in addition to the three base entries. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,80u);p32(x+40u,28u);p32(x+80u,1u);
  p16(x+84u,1u);p16(x+86u,7u);p16(x+88u,2u);p16(x+90u,7u);p32(x+92u,42u);
  p16(x+96u,4u);p16(x+98u,7u);p16(x+100u,16u);p16(x+102u,7u);p16(x+104u,32u);p16(x+106u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Reject an ACL missing its mandatory other entry. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,88u);p32(x+40u,8u);p32(x+88u,1u);p16(x+92u,1u);p16(x+94u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Named entries without a mask are invalid even when base entries exist. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,80u);p32(x+40u,24u);p32(x+80u,1u);
  p16(x+84u,1u);p16(x+86u,7u);p16(x+88u,2u);p16(x+90u,7u);p32(x+92u,42u);
  p16(x+96u,4u);p16(x+98u,7u);p16(x+100u,32u);p16(x+102u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* ACL permissions are limited to rwx bits. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,88u);p32(x+40u,8u);p32(x+88u,1u);p16(x+92u,1u);p16(x+94u,8u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Empty names are not valid in ordinary user attributes. */
 {uint8_t*x=disk+13u*1024u;x[33]=1u;}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Repeating the empty ACL key in the same namespace is still a duplicate. */
 {uint8_t*x=disk+13u*1024u;x[33]=2u;x[49]=2u;}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* External value blocks and nonzero reserved header words are unsupported. */
 {uint8_t*x=disk+13u*1024u;p32(x+36u,1u);p32(x+28u,0u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 {uint8_t*x=disk+13u*1024u;p32(x+36u,0u);p32(x+28u,1u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Canonical ACL ordering rejects group-object before user-object. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,88u);p32(x+40u,8u);p32(x+88u,1u);p16(x+92u,4u);p16(x+94u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Named user IDs must be strictly increasing within their ordered section. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,80u);p32(x+40u,32u);p32(x+80u,1u);
  p16(x+84u,1u);p16(x+86u,7u);p16(x+88u,2u);p16(x+90u,7u);p32(x+92u,9u);
  p16(x+96u,2u);p16(x+98u,7u);p32(x+100u,9u);
  p16(x+104u,4u);p16(x+106u,7u);p16(x+108u,32u);p16(x+110u,7u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A repeated singleton ACL entry is invalid. */
 {uint8_t*x=disk+13u*1024u;memset(x+32u,0,992u);x[32]=0u;x[33]=2u;
  p16(x+34u,80u);p32(x+40u,12u);p32(x+80u,1u);
  p16(x+84u,1u);p16(x+86u,7u);p16(x+88u,1u);p16(x+90u,5u);}
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void acl_shared_block_ownership_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *owner,*other;
 tree_make(disk,sizeof disk);owner=disk+5u*1024u+3u*128u;other=disk+5u*1024u+4u*128u;
 p32(owner+104u,13u);p32(owner+28u,4u);
 p32(other+104u,13u);p32(other+28u,6u);
 mark_block(disk,13u);acl_header_make(disk,13u);p32(disk+13u*1024u+4u,2u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 assert(ddvm_ext2_read_inode(&fs,5u,&inode));
 p32(disk+13u*1024u+4u,1u);test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 p32(disk+13u*1024u+4u,3u);test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 p32(disk+13u*1024u+4u,2u);p32(other+104u,0u);p32(other+40u,13u);p32(other+44u,0u);p32(other+28u,2u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void acl_block_indirect_alias_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 /* The ACL block must not alias an indirect tree's data block. */
 p32(raw+4u,13u*1024u);p32(raw+28u,6u);p32(raw+40u,0u);
 p32(raw+40u+12u*4u,11u);p32(raw+104u,12u);
 mark_block(disk,11u);mark_block(disk,12u);p32(disk+11u*1024u,12u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A separate allocated ACL block is a valid control. */
 p32(raw+104u,13u);mark_block(disk,13u);acl_header_make(disk,13u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void acl_block_filesystem_metadata_alias_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 /* Block 2 contains the primary group descriptor table and cannot hold ACL data. */
 p32(raw+104u,2u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Block 3 is the block bitmap and is likewise reserved filesystem metadata. */
 p32(raw+104u,3u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* An ordinary allocated data block remains a valid ACL target. */
 p32(raw+104u,13u);mark_block(disk,13u);acl_header_make(disk,13u);p32(raw+28u,4u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void acl_block_cross_inode_alias_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *owner,*other;
 /* An ACL block cannot also be another inode's direct data block. */
 tree_make(disk,sizeof disk);owner=disk+5u*1024u+3u*128u;other=disk+5u*1024u+4u*128u;
 p32(owner+4u,13u*1024u);p32(owner+40u,0u);p32(owner+28u,6u);p32(owner+40u+12u*4u,11u);
 p32(owner+104u,13u);mark_block(disk,11u);mark_block(disk,12u);mark_block(disk,13u);acl_header_make(disk,13u);
 p32(disk+11u*1024u,12u);
 p32(other+40u,13u);p32(other+44u,0u);p32(other+28u,2u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* The same collision must be found through another inode's indirect tree. */
 tree_make(disk,sizeof disk);owner=disk+5u*1024u+3u*128u;other=disk+5u*1024u+4u*128u;
 p32(owner+4u,13u*1024u);p32(owner+40u,0u);p32(owner+28u,6u);p32(owner+40u+12u*4u,11u);
 p32(owner+104u,13u);mark_block(disk,11u);mark_block(disk,12u);mark_block(disk,13u);acl_header_make(disk,13u);
 p32(disk+11u*1024u,12u);
 p32(other+40u,0u);p32(other+44u,0u);p32(other+28u,4u);
 p32(other+40u+12u*4u,14u);mark_block(disk,14u);p32(disk+14u*1024u,13u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Removing the other inode's pointer restores a valid independent ACL block. */
 p32(other+40u+12u*4u,0u);p32(other+28u,0u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void duplicate_indirect_tree_data_pointer_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;p32(raw+4u,(12u+256u+256u*256u+1u)*1024u);
 /* Double-indirect and triple-indirect trees must not alias data block 16. */
 p32(raw+28u,14u);p32(raw+40u+13u*4u,13u);p32(raw+40u+14u*4u,14u);
 mark_block(disk,11u);mark_block(disk,12u);mark_block(disk,13u);
 mark_block(disk,14u);mark_block(disk,15u);mark_block(disk,16u);
 p32(disk+13u*1024u,11u);p32(disk+11u*1024u,16u);
 p32(disk+14u*1024u,12u);p32(disk+12u*1024u,15u);p32(disk+15u*1024u,16u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Separate allocated data blocks across the two trees are valid. */
 p32(disk+15u*1024u,17u);mark_block(disk,17u);p32(raw+28u,16u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void duplicate_triple_indirect_cross_branch_data_pointer_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;p32(raw+4u,(12u+256u+256u*256u+256u*256u+1u)*1024u);
 /* Triple-indirect root 13 has two middle branches whose leaves alias data block 16. */
 p32(raw+28u,14u);p32(raw+40u+14u*4u,13u);
 mark_block(disk,11u);mark_block(disk,12u);mark_block(disk,13u);
 mark_block(disk,14u);mark_block(disk,15u);mark_block(disk,16u);
 p32(disk+13u*1024u,11u);p32(disk+13u*1024u+4u,12u);
 p32(disk+11u*1024u,14u);p32(disk+12u*1024u,15u);
 p32(disk+14u*1024u,16u);p32(disk+15u*1024u,16u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Distinct allocated data blocks across the same branches remain valid. */
 p32(disk+15u*1024u,17u);mark_block(disk,17u);p32(raw+28u,16u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void duplicate_indirect_cross_branch_data_pointer_tests(void){
 uint8_t disk[1024u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);
 /* Expand the fixture to 1024 blocks so its 525 KiB file is geometrically valid. */
 p32(disk+1024u+4u,1024u);p32(disk+1024u+12u,48u);
 p32(disk+1024u+32u,1023u);p32(disk+1024u+36u,1023u);
 p16(disk+2048u+12u,48u);
 raw=disk+5u*1024u+3u*128u;
 /* Double-indirect root 13 has two distinct leaf blocks which alias data block 14. */
 p32(raw+4u,525u*1024u);p32(raw+28u,12u);p32(raw+40u+13u*4u,13u);
 mark_block(disk,11u);mark_block(disk,12u);mark_block(disk,13u);mark_block(disk,14u);
 p32(disk+13u*1024u,11u);p32(disk+13u*1024u+4u,12u);
 p32(disk+11u*1024u,14u);p32(disk+12u*1024u,14u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Distinct allocated data blocks in those branches remain valid. */
 p32(disk+12u*1024u,15u);mark_block(disk,15u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void duplicate_indirect_sibling_pointer_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,6u);p32(raw+40u+12u*4u,11u);
 mark_block(disk,11u);mark_block(disk,12u);
 p32(disk+11u*1024u,12u);p32(disk+11u*1024u+4u,12u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void indirect_pointer_cycle_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+28u,6u);p32(raw+40u+13u*4u,11u);mark_block(disk,11u);p32(disk+11u*1024u,11u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+28u,4u);p32(raw+40u,11u);p32(raw+40u+12u*4u,11u);mark_block(disk,11u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void inode_block_accounting_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 /* A direct data block in a 1 KiB filesystem consumes two 512-byte sectors. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;p32(raw+28u,0u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A non-sector-aligned i_blocks value is invalid for this block size. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;p32(raw+28u,3u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Indirect metadata and its data block must both be included. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,2u);p32(raw+40u+12u*4u,11u);
 mark_block(disk,11u);p32(disk+11u*1024u,12u);mark_block(disk,12u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Sparse files and fast symlinks retain their valid zero-block cases. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,0u);p32(raw+40u,0u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+5u*128u;
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,6u,&inode));
}
static void indirect_tree_integrity_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 /* Validate an indirect data pointer even when it is not the block being read. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,28u);p32(raw+40u+12u*4u,11u);
 mark_block(disk,11u);p32(disk+11u*1024u+4u*4u,20u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* Validate every child in a double-indirect tree, including unused entries. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,28u);p32(raw+40u+13u*4u,11u);
 mark_block(disk,11u);mark_block(disk,12u);p32(disk+11u*1024u,12u);
 p32(disk+12u*1024u+9u*4u,20u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 /* A valid sparse indirect tree remains accepted. */
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,28u);p32(raw+40u+12u*4u,11u);
 mark_block(disk,11u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}
static void data_block_allocation_tests(void){
 uint8_t disk[256u*1024u],out[64],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 size_t got=0u,written=0u;uint32_t number=0u;
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_read_path(&fs,"/sub/data",0u,out,sizeof out,&got)&&got==19u);
 disk[3u*1024u+((8u-1u)/8u)]&=(uint8_t)~(1u<<((8u-1u)%8u));
 assert(!ddvm_ext2_read_path(&fs,"/sub/data",0u,out,sizeof out,&got));
 tree_make(disk,sizeof disk);
 disk[3u*1024u+((7u-1u)/8u)]&=(uint8_t)~(1u<<((7u-1u)%8u));
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&number));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
 assert(written==0u);
}
static void reserved_bad_block_inode_entry_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 tree_make(disk,sizeof disk);mark_inode(disk,1u);
 uint8_t*reserved=disk+5u*1024u;p16(reserved,DDVM_EXT2_MODE_REG|0600u);p16(reserved+26u,1u);
 uint8_t*root=disk+6u*1024u;p16(root+28u,12u);
 p32(root+36u,1u);p16(root+40u,988u);root[42]=3u;root[43]=1u;memcpy(root+44u,"bad",3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/bad",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 assert(written==0u);
}
static void duplicate_directory_inode_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 /* A directory inode cannot have two names in the same parent directory. */
 tree_make(disk,sizeof disk);
 uint8_t*root=disk+6u*1024u;
 p16(root+28u,12u);p32(root+36u,3u);p16(root+40u,988u);
 root[42]=4u;root[43]=2u;memcpy(root+44u,"sub2",4u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
}
static void directory_parent_reference_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 /* A nested directory's '..' entry must point to the directory that names it. */
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub",&ino)&&ino==3u);
 assert(ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);p32(disk+7u*1024u+12u,3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
}
static void directory_link_count_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 /* A directory needs at least its own '.' and parent '..' links. */
 tree_make(disk,sizeof disk);p16(disk+5u*1024u+2u*128u+26u,1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 /* The root directory is subject to the same lower bound. */
 tree_make(disk,sizeof disk);p16(disk+5u*1024u+1u*128u+26u,1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 /* Two links remain valid for a directory with no child directories. */
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub",&ino)&&ino==3u);
 assert(ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
 /* The root has one child directory and therefore requires exactly three links. */
 tree_make(disk,sizeof disk);p16(disk+5u*1024u+1u*128u+26u,2u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);p16(disk+5u*1024u+1u*128u+26u,4u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 /* A nested directory with no child directories also requires exactly two links. */
 tree_make(disk,sizeof disk);p16(disk+5u*1024u+2u*128u+26u,3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
}
static void inode_lifetime_metadata_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 ddvm_ext2_inode inode;uint32_t number=0u;size_t written=0u;
 for(unsigned which=0u;which<2u;which++){
  tree_make(disk,sizeof disk);
  uint8_t *file=disk+5u*1024u+3u*128u;
  if(which==0u)p16(file+26u,0u);else p32(file+20u,1u);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(ddvm_ext2_mount(&fs,&dev));
  assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
  assert(!ddvm_ext2_lookup(&fs,"/sub/data",&number));
  assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
  assert(written==0u);
 }
}
static void inode_flag_validation_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 ddvm_ext2_inode inode;uint32_t number=0u;size_t written=0u;
 /* Flags that do not change the classic i_block mapping remain readable. */
 tree_make(disk,sizeof disk);p32(disk+5u*1024u+3u*128u+32u,0x000004fbu);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
 assert(ddvm_ext2_lookup(&fs,"/sub/data",&number)&&number==4u);
 /* Directory-only synchronization and top-directory hints are harmless. */
 tree_make(disk,sizeof disk);p32(disk+5u*1024u+2u*128u+32u,0x00030000u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,3u,&inode));
 /* Compression, indexed/alternate mappings, and unknown flags are unsupported. */
 const uint32_t bad[]={0x00000004u,0x00000200u,0x00000800u,0x00001000u,
  0x00002000u,0x00004000u,0x00008000u,0x00040000u,0x00080000u,
  0x00200000u,0x00400000u,0x80000000u,0x40000000u};
 for(size_t i=0u;i<sizeof(bad)/sizeof(bad[0]);i++){
  tree_make(disk,sizeof disk);p32(disk+5u*1024u+3u*128u+32u,bad[i]);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
  assert(!ddvm_ext2_lookup(&fs,"/sub/data",&number));
  assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
  assert(written==0u);
 }
}
static void directory_inode_consistency_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 tree_make(disk,sizeof disk);disk[6u*1024u+24u+7u]=1u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);disk[7u*1024u+24u+7u]=2u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);disk[7u*1024u+24u+7u]=0u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub/data",&ino)&&ino==4u);
 written=0u;assert(ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
 assert(bytes_contain(listing,written,"data\n",5u));
 tree_make(disk,sizeof disk);p32(disk+7u*1024u+24u,16u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
}

static void bitmap_accounting_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 /* An allocated data-block bit may not disagree with the descriptor free count. */
 tree_make(disk,sizeof disk);disk[3u*1024u]&=(uint8_t)~(1u<<7u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* An allocated inode bit may not disagree with the descriptor free count. */
 tree_make(disk,sizeof disk);disk[4u*1024u]&=(uint8_t)~(1u<<6u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Reserved inode 1 must be allocated, even when the free counters are adjusted. */
 tree_make(disk,sizeof disk);disk[4u*1024u]&=(uint8_t)~1u;
 p16(disk+2048u+14u,(uint16_t)(g16(disk+2048u+14u)+1u));
 p32(disk+1024u+16u,g32(disk+1024u+16u)+1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Used-directory accounting must match allocated inode types exactly. */
 tree_make(disk,sizeof disk);p16(disk+2048u+16u,1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void group_descriptor_accounting_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 /* Baseline descriptor counters agree with the superblock and group capacity. */
 image_make(disk,sizeof disk,1024u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 /* Free blocks cannot exceed the actual block-group capacity. */
 image_make(disk,sizeof disk,1024u);p16(disk+2048u+12u,64u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Free inodes cannot exceed the group's inode capacity. */
 image_make(disk,sizeof disk,1024u);p16(disk+2048u+14u,17u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Used-directory count cannot exceed the number of allocated inodes. */
 image_make(disk,sizeof disk,1024u);p16(disk+2048u+16u,5u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Group free counters must sum to the superblock totals. */
 image_make(disk,sizeof disk,1024u);p32(disk+1024u+12u,49u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 image_make(disk,sizeof disk,1024u);p32(disk+1024u+16u,11u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void group_metadata_allocation_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 image_make(disk,sizeof disk,1024u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 image_make(disk,sizeof disk,1024u);disk[3u*1024u]&=(uint8_t)~(1u<<2u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 image_make(disk,sizeof disk,1024u);disk[3u*1024u]&=(uint8_t)~(1u<<3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 image_make(disk,sizeof disk,1024u);disk[3u*1024u]&=(uint8_t)~(1u<<4u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 image_make(disk,sizeof disk,1024u);disk[3u*1024u]&=(uint8_t)~(1u<<5u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void group_bitmap_padding_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 image_make(disk,sizeof disk,1024u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 /* Block bitmap padding bits beyond the final group's real blocks are reserved. */
 image_make(disk,sizeof disk,1024u);disk[3u*1024u+8u]&=(uint8_t)~1u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Inode bitmap padding bits beyond the final group's real inodes are reserved. */
 image_make(disk,sizeof disk,1024u);disk[4u*1024u+2u]&=(uint8_t)~1u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void reserved_and_primary_metadata_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);p32(disk+1024u+8u,63u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 tree_make(disk,sizeof disk);p32(disk+1024u+8u,64u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);disk[3u*1024u]&=(uint8_t)~(1u<<0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);disk[3u*1024u]&=(uint8_t)~(1u<<1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void multi_group_make(uint8_t *disk,bool sparse){
 const uint32_t bs=1024u;tree_make(disk,256u*1024u);
 uint8_t *s=disk+1024u,*gd=disk+2048u;
 p32(s,48u);p32(s+4u,190u);p32(s+12u,sparse?169u:167u);p32(s+16u,42u);
 p32(s+32u,63u);p32(s+36u,63u);p32(s+40u,16u);p32(s+100u,sparse?1u:0u);
 p16(gd+12u,53u);p16(gd+14u,10u);p16(gd+16u,1u);
 p32(gd+32u,66u);p32(gd+36u,67u);p32(gd+40u,68u);
 p16(gd+44u,57u);p16(gd+46u,16u);p16(gd+48u,0u);
 p32(gd+64u,129u);p32(gd+68u,130u);p32(gd+72u,131u);
 p16(gd+76u,sparse?59u:57u);p16(gd+78u,16u);p16(gd+80u,0u);
 for(uint32_t bit=0u;bit<6u;bit++)disk[66u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 for(uint32_t bit=16u;bit<bs*8u;bit++)disk[67u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 for(uint32_t bit=2u;bit<6u;bit++)disk[129u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 if(!sparse){for(uint32_t bit=0u;bit<2u;bit++)disk[129u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));}
 for(uint32_t bit=16u;bit<bs*8u;bit++)disk[130u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 for(uint32_t bit=63u;bit<bs*8u;bit++){
  disk[66u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
  disk[129u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 }
 for(uint32_t bit=16u;bit<bs*8u;bit++)disk[67u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u)),disk[130u*bs+bit/8u]|=(uint8_t)(1u<<(bit%8u));
 test_finalize_accounting(disk);
}
static void reserved_gdt_resize_inode_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 /* Ordinary ext2 images have no reserved GDT area and remain mountable. */
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 /* RESIZE_INODE requires reserved-GDT and inode-7 pointer semantics we do not implement. */
 tree_make(disk,sizeof disk);p32(disk+1024u+92u,0x00000010u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* A nonzero reserved-GDT count is rejected even if the feature flag is absent. */
 tree_make(disk,sizeof disk);p16(disk+1024u+206u,1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Reject the largest encoded count too; no reserved area may be silently ignored. */
 tree_make(disk,sizeof disk);p16(disk+1024u+206u,0xffffu);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void sparse_super_metadata_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 multi_group_make(disk,true);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev)&&fs.group_count==3u);
 disk[66u*1024u]&=(uint8_t)~1u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 multi_group_make(disk,true);disk[66u*1024u]&=(uint8_t)~2u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 multi_group_make(disk,true);
 assert((disk[129u*1024u]&3u)==0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 multi_group_make(disk,false);
 assert((disk[129u*1024u]&3u)==3u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 disk[129u*1024u]&=(uint8_t)~1u;
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void backup_super_metadata_overlap_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 /* A valid sparse-super image keeps group-1 metadata after its backup area. */
 multi_group_make(disk,true);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 /* Even allocated metadata may not occupy the backup superblock at group start. */
 multi_group_make(disk,true);
 memcpy(disk+64u*1024u,disk+66u*1024u,1024u);
 p32(disk+2048u+32u,64u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Nor may the inode bitmap occupy the following backup descriptor block. */
 multi_group_make(disk,true);
 memcpy(disk+65u*1024u,disk+67u*1024u,1024u);
 disk[65u*1024u]|=2u;
 p32(disk+2048u+36u,65u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* The inode-table extent must also begin beyond all backup metadata blocks. */
 multi_group_make(disk,true);
 p32(disk+2048u+40u,65u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}
static void primary_superblock_group_number_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);p16(disk+1024u+90u,0u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 tree_make(disk,sizeof disk);p16(disk+1024u+90u,1u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p16(disk+1024u+90u,0xffffu);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}

static void fragment_geometry_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 tree_make(disk,sizeof disk);p32(disk+1024u+28u,1u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p32(disk+1024u+28u,0xffffffffu);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p32(disk+1024u+36u,62u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p32(disk+1024u+36u,0xffffffffu);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}

static void reserved_inode_boundary_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 tree_make(disk,sizeof disk);p32(disk+1024u+84u,10u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p32(disk+1024u+84u,0u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p32(disk+1024u+84u,17u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p32(disk+1024u+84u,16u);test_finalize_accounting(disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
}

static void superblock_state_policy_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 tree_make(disk,sizeof disk);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 tree_make(disk,sizeof disk);p16(disk+1024u+58u,2u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p16(disk+1024u+58u,0u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 for(uint16_t policy=1u;policy<=3u;policy++){tree_make(disk,sizeof disk);p16(disk+1024u+60u,policy);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));}
 tree_make(disk,sizeof disk);p16(disk+1024u+60u,0u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 tree_make(disk,sizeof disk);p16(disk+1024u+60u,4u);assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}

static void indexed_directory_feature_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 /* Sparse-super and large-file read-only-compatible flags remain supported. */
 tree_make(disk,sizeof disk);p32(disk+1024u+100u,0x00000003u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 /* DIR_INDEX is a COMPAT flag (0x20), not a RO_COMPAT flag. */
 tree_make(disk,sizeof disk);p32(disk+1024u+92u,0x00000020u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Reject DIR_INDEX combined with otherwise supported sparse-super metadata. */
 tree_make(disk,sizeof disk);p32(disk+1024u+92u,0x00000020u);
 p32(disk+1024u+100u,0x00000001u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 /* Unknown RO_COMPAT flags remain rejected independently. */
 tree_make(disk,sizeof disk);p32(disk+1024u+100u,0x00000004u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
}

static void feature_mask_matrix_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;
 /* ext_attr is a supported COMPAT feature; unknown COMPAT bits are ignorable. */
 const uint32_t compat_accept[]={0x00000008u,0x80000000u,0x80000008u};
 for(size_t i=0u;i<sizeof compat_accept/sizeof compat_accept[0];i++){
  tree_make(disk,sizeof disk);p32(disk+1024u+92u,compat_accept[i]);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(ddvm_ext2_mount(&fs,&dev));
  assert(fs.feature_compat==compat_accept[i]);
 }
 /* Known COMPAT features whose on-disk structures/semantics are unsupported fail closed. */
 const uint32_t compat_reject[]={0x00000004u,0x00000010u,0x00000020u,
                                  0x80000004u,0x80000010u,0x80000020u};
 for(size_t i=0u;i<sizeof compat_reject/sizeof compat_reject[0];i++){
  tree_make(disk,sizeof disk);p32(disk+1024u+92u,compat_reject[i]);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 }
 /* FILETYPE is the only supported INCOMPAT feature; unknown bits are fatal. */
 tree_make(disk,sizeof disk);p32(disk+1024u+96u,0x00000002u);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev)&&fs.feature_incompat==0x00000002u);
 const uint32_t incompat_reject[]={0x00000001u,0x00000004u,0x80000000u,
                                    0x00000006u,0x80000002u};
 for(size_t i=0u;i<sizeof incompat_reject/sizeof incompat_reject[0];i++){
  tree_make(disk,sizeof disk);p32(disk+1024u+96u,incompat_reject[i]);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 }
 /* SPARSE_SUPER and LARGE_FILE are supported RO_COMPAT features. */
 for(uint32_t flags=0u;flags<=0x00000003u;flags++){
  tree_make(disk,sizeof disk);p32(disk+1024u+100u,flags);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(ddvm_ext2_mount(&fs,&dev)&&fs.feature_ro_compat==flags);
 }
 const uint32_t ro_reject[]={0x00000004u,0x80000000u,0x80000003u};
 for(size_t i=0u;i<sizeof ro_reject/sizeof ro_reject[0];i++){
  tree_make(disk,sizeof disk);p32(disk+1024u+100u,ro_reject[i]);
  assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
  assert(!ddvm_ext2_mount(&fs,&dev)&&!fs.mounted);
 }
}
static void legacy_directory_entry_format_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 tree_make(disk,sizeof disk);
 /* Without FILETYPE, bytes 6-7 contain the 16-bit name length. */
 p32(disk+1024u+96u,0u);
 for(uint32_t block=6u;block<=7u;block++){
  uint8_t *dir=disk+(size_t)block*1024u;
  for(uint32_t pos=0u;pos<1024u;){
   uint16_t rec=(uint16_t)(dir[pos+4u]|((uint16_t)dir[pos+5u]<<8));
   dir[pos+7u]=0u;pos+=rec;
  }
 }
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub/data",&ino)&&ino==4u);
 assert(ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 assert(bytes_contain(listing,written,"sub\n",4u));
 /* A nonzero high byte makes the legacy name length exceed 255. */
 disk[6u*1024u+7u]=1u;
 assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 written=0u;assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 assert(written==0u);
}
static void directory_dot_order_tests(void){
 uint8_t disk[256u*1024u],listing[2048];ddvm_block_device dev;ddvm_ext2_fs fs;
 uint32_t ino=0u;size_t written=0u;
 tree_make(disk,sizeof disk);disk[6u*1024u+8u]='x';
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/",(char*)listing,sizeof listing,&written));
 tree_make(disk,sizeof disk);disk[7u*1024u+8u]='x';
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_lookup(&fs,"/sub/data",&ino));
 assert(!ddvm_ext2_list_path(&fs,"/sub",(char*)listing,sizeof listing,&written));
}

static void inode_block_map_eof_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;ddvm_ext2_inode inode;
 uint8_t *raw;
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,19u);p32(raw+28u,4u);p32(raw+44u,9u);mark_block(disk,9u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,12u*1024u);p32(raw+28u,2u);p32(raw+88u,11u);mark_block(disk,11u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,(12u+256u)*1024u);p32(raw+28u,2u);p32(raw+92u,13u);mark_block(disk,13u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,(12u+256u+256u*256u)*1024u);p32(raw+28u,2u);p32(raw+96u,14u);mark_block(disk,14u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(!ddvm_ext2_read_inode(&fs,4u,&inode));
 tree_make(disk,sizeof disk);raw=disk+5u*1024u+3u*128u;
 p32(raw+4u,13u*1024u);p32(raw+28u,6u);p32(raw+88u,11u);
 mark_block(disk,11u);mark_block(disk,12u);p32(disk+11u*1024u,12u);
 test_finalize_accounting(disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));assert(ddvm_ext2_read_inode(&fs,4u,&inode));
}

static void path_component_semantics_tests(void){
 uint8_t disk[256u*1024u];ddvm_block_device dev;ddvm_ext2_fs fs;uint32_t ino=0u;
 tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(!ddvm_ext2_lookup(&fs,"",&ino));
 assert(ddvm_ext2_lookup(&fs,"/",&ino)&&ino==2u);
 assert(ddvm_ext2_lookup(&fs,"////",&ino)&&ino==2u);
 assert(ddvm_ext2_lookup(&fs,".",&ino)&&ino==2u);
 assert(ddvm_ext2_lookup(&fs,"..",&ino)&&ino==2u);
 assert(ddvm_ext2_lookup(&fs,"/sub/",&ino)&&ino==3u);
 assert(ddvm_ext2_lookup(&fs,"/sub//data",&ino)&&ino==4u);
 assert(ddvm_ext2_lookup(&fs,"/sub/../sub/data",&ino)&&ino==4u);
 assert(ddvm_ext2_lookup(&fs,"/sub/../../sub/data",&ino)&&ino==4u);
 assert(!ddvm_ext2_lookup(&fs,"/sub/data/",&ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data/.",&ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/data/..",&ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/rel/",&ino));
 assert(!ddvm_ext2_lookup(&fs,"/sub/rel/.",&ino));
}

static void writable_existing_file_tests(void){
 uint8_t disk[256u*1024u],before[256u*1024u],verify[32];
 ddvm_block_device dev;ddvm_ext2_fs fs;size_t written=99u;uint32_t inode=0u;
 tree_make(disk,sizeof disk);memcpy(before,disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub/big",&inode)&&inode==5u);
 assert(ddvm_ext2_write_file(&fs,inode,1020u,"abcdefghijklmnop",16u,&written));
 assert(written==16u);
 memset(verify,0,sizeof verify);
 assert(ddvm_ext2_read_path(&fs,"/sub/big",1016u,verify,sizeof verify,&written));
 assert(written==32u);
 for(size_t i=0u;i<4u;i++)assert(verify[i]=='A');
 assert(memcmp(verify+4u,"abcdefghijklmnop",16u)==0);
 for(size_t i=20u;i<32u;i++)assert(verify[i]=='B');
 /* Only the two existing data blocks may change; metadata stays byte-identical. */
 assert(memcmp(disk,before,9u*1024u)==0);
 assert(memcmp(disk+11u*1024u,before+11u*1024u,sizeof disk-11u*1024u)==0);
 written=77u;assert(!ddvm_ext2_write_file(&fs,inode,1499u,"xx",2u,&written)&&written==0u);
 written=77u;assert(!ddvm_ext2_write_file(&fs,3u,0u,"x",1u,&written)&&written==0u);
 written=77u;assert(!ddvm_ext2_write_file(&fs,inode,0u,NULL,1u,&written)&&written==0u);
 assert(ddvm_ext2_write_file(&fs,inode,1500u,NULL,0u,&written)&&written==0u);
}



static void create_tree_make(uint8_t *disk,size_t size){
 static const char payload[]="nested ext2 payload";
 const uint32_t bs=1024u;uint8_t*s=disk+1024u,*g=disk+2048u;
 memset(disk,0,size);
 p32(s,16u);p32(s+4u,64u);p32(s+12u,50u);p32(s+16u,12u);p32(s+20u,1u);
 p32(s+24u,0u);p32(s+28u,0u);p32(s+32u,63u);p32(s+36u,63u);p32(s+40u,16u);
 p16(s+56u,DDVM_EXT2_SUPER_MAGIC);p16(s+58u,1u);p16(s+60u,1u);
 p32(s+76u,1u);p32(s+84u,11u);p16(s+88u,128u);p32(s+96u,2u);
 p32(g,3u);p32(g+4u,4u);p32(g+8u,5u);
 for(uint32_t ino=2u;ino<=4u;ino++)mark_inode(disk,ino);
 for(uint32_t block=1u;block<=9u;block++)mark_block(disk,block);
 uint8_t*bm=disk+3u*bs,*im=disk+4u*bs;
 for(uint32_t bit=63u;bit<bs*8u;bit++)bm[bit/8u]|=(uint8_t)(1u<<(bit%8u));
 for(uint32_t bit=16u;bit<bs*8u;bit++)im[bit/8u]|=(uint8_t)(1u<<(bit%8u));
 uint8_t*root=disk+5u*bs+128u;
 p16(root,DDVM_EXT2_MODE_DIR|0755u);p32(root+4u,bs);p16(root+26u,3u);p32(root+28u,2u);p32(root+40u,7u);
 uint8_t*sub=disk+5u*bs+256u;
 p16(sub,DDVM_EXT2_MODE_DIR|0755u);p32(sub+4u,bs);p16(sub+26u,2u);p32(sub+28u,2u);p32(sub+40u,8u);
 uint8_t*file=disk+5u*bs+384u;
 p16(file,DDVM_EXT2_MODE_REG|0644u);p32(file+4u,sizeof(payload)-1u);p16(file+26u,1u);p32(file+28u,2u);p32(file+40u,9u);
 uint8_t*d=disk+7u*bs;
 p32(d,2u);p16(d+4u,12u);d[6]=1u;d[7]=2u;d[8]='.';
 p32(d+12u,2u);p16(d+16u,12u);d[18]=2u;d[19]=2u;memcpy(d+20u,"..",2u);
 p32(d+24u,3u);p16(d+28u,(uint16_t)(bs-24u));d[30]=3u;d[31]=2u;memcpy(d+32u,"sub",3u);
 d=disk+8u*bs;
 p32(d,3u);p16(d+4u,12u);d[6]=1u;d[7]=2u;d[8]='.';
 p32(d+12u,2u);p16(d+16u,12u);d[18]=2u;d[19]=2u;memcpy(d+20u,"..",2u);
 p32(d+24u,4u);p16(d+28u,(uint16_t)(bs-24u));d[30]=4u;d[31]=1u;memcpy(d+32u,"data",4u);
 memcpy(disk+9u*bs,payload,sizeof(payload)-1u);
 test_finalize_accounting(disk);
}

static void writable_create_file_tests(void){
 uint8_t disk[256u*1024u],before[256u*1024u],verify[32];
 ddvm_block_device dev;ddvm_ext2_fs fs;size_t got=0u;uint32_t inode=0u;
 static const char payload[]="created ext2";
 create_tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&dev,disk,sizeof disk));memset(&fs,0,sizeof fs);
 assert(ddvm_ext2_mount(&fs,&dev));
 uint32_t free_blocks=fs.free_blocks_count,free_inodes=fs.free_inodes_count;
 assert(ddvm_ext2_create_file(&fs,"/sub","created.bin",0640u,payload,sizeof(payload)-1u,&inode));
 assert(inode>=11u&&fs.free_inodes_count==free_inodes-1u&&fs.free_blocks_count==free_blocks-1u);
 memset(verify,0,sizeof verify);
 assert(ddvm_ext2_read_path(&fs,"/sub/created.bin",0u,verify,sizeof verify,&got));
 assert(got==sizeof(payload)-1u&&memcmp(verify,payload,got)==0);
 memcpy(before,disk,sizeof disk);
 assert(!ddvm_ext2_create_file(&fs,"/sub","created.bin",0640u,payload,sizeof(payload)-1u,NULL));
 assert(memcmp(before,disk,sizeof disk)==0);
 assert(!ddvm_ext2_create_file(&fs,"/sub","too-large",0644u,payload,(12u+1024u/4u)*1024u+1u,NULL));
 assert(memcmp(before,disk,sizeof disk)==0);
 {
  uint8_t large[13u*1024u+37u],large_verify[13u*1024u+37u];
  for(size_t i=0u;i<sizeof large;i++)large[i]=(uint8_t)(i*37u+11u);
  free_blocks=fs.free_blocks_count;
  assert(ddvm_ext2_create_file(&fs,"/sub","large.bin",0644u,large,sizeof large,&inode));
  assert(fs.free_blocks_count==free_blocks-15u);
  memset(large_verify,0,sizeof large_verify);
  assert(ddvm_ext2_read_path(&fs,"/sub/large.bin",0u,large_verify,sizeof large_verify,&got));
  assert(got==sizeof large&&memcmp(large,large_verify,sizeof large)==0);
 }
 free_blocks=fs.free_blocks_count;free_inodes=fs.free_inodes_count;
 assert(ddvm_ext2_create_file(&fs,"/sub","empty",0600u,NULL,0u,&inode));
 assert(fs.free_inodes_count==free_inodes-1u&&fs.free_blocks_count==free_blocks);
 memset(&fs,0,sizeof fs);assert(ddvm_ext2_mount(&fs,&dev));
 assert(ddvm_ext2_lookup(&fs,"/sub/empty",&inode));
 assert(ddvm_ext2_read_path(&fs,"/sub/empty",0u,verify,sizeof verify,&got)&&got==0u);
}


typedef struct { uint8_t *bytes; uint32_t sectors; unsigned reads; unsigned writes; } rw_source;
static bool read_rw(void *context,uint32_t first,uint32_t count,void *out) {
    rw_source *source=(rw_source *)context;
    if(!source||!out||count==0u||(uint64_t)first+count>source->sectors)return false;
    memcpy(out,source->bytes+(size_t)first*512u,(size_t)count*512u);
    source->reads++;return true;
}
static bool write_rw(void *context,uint32_t first,uint32_t count,const void *in) {
    rw_source *source=(rw_source *)context;
    if(!source||!in||count==0u||count>DDVM_BLOCK_MAX_CALLBACK_SECTORS||
       (uint64_t)first+count>source->sectors)return false;
    memcpy(source->bytes+(size_t)first*512u,in,(size_t)count*512u);
    source->writes++;return true;
}
static void callback_backed_write_tests(void) {
    uint8_t disk[256u*1024u], verify[32];
    rw_source source={disk,sizeof(disk)/512u,0u,0u};
    ddvm_block_device dev,view;
    ddvm_ext2_fs fs;
    size_t got=0u;
    uint32_t inode=0u;
    static const char payload[]="USB callback ext2 payload";
    create_tree_make(disk+8u*512u,sizeof(disk)-8u*512u);
    assert(ddvm_block_device_init_rw(&dev,source.sectors,&source,read_rw,write_rw));
    assert(ddvm_block_device_init_view(&view,&dev,8u,source.sectors-8u));
    assert(!ddvm_block_write(&view,view.sector_count-1u,2u,payload));
    assert(ddvm_ext2_mount(&fs,&view));
    assert(ddvm_ext2_create_file(&fs,"/sub","usb.bin",0644u,payload,sizeof(payload)-1u,&inode));
    memset(verify,0,sizeof verify);
    assert(ddvm_ext2_read_path(&fs,"/sub/usb.bin",0u,verify,sizeof verify,&got));
    assert(got==sizeof(payload)-1u&&memcmp(verify,payload,got)==0);
    assert(source.reads>0u&&source.writes>0u);
    assert(!ddvm_block_write(&dev,0u,33u,disk));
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
 image_make(disk,sizeof disk,1024u);p32(disk+2048u+4u,3u);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk,1024u);p32(disk+2048u+8u,63u);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk,1024u);p32(disk+2048u+8u,4u);assert(!ddvm_ext2_mount(&f,&d));
 image_make(disk,sizeof disk,1024u);tree_make(disk,sizeof disk);
 assert(ddvm_block_device_init(&d,disk,sizeof disk));memset(&f,0,sizeof f);assert(ddvm_ext2_mount(&f,&d));
 char text[64]={0};size_t got=0;uint32_t ino=0;assert(ddvm_ext2_lookup(&f,"/sub/data",&ino)&&ino==4u);
 assert(ddvm_ext2_lookup(&f,"/sub/rel",&ino)&&ino==4u);
 assert(ddvm_ext2_lookup(&f,"/sub/abs",&ino)&&ino==4u);
 memset(text,0,sizeof text);assert(ddvm_ext2_read_path(&f,"/sub/rel",0u,text,sizeof text,&got));
 assert(got==19u&&memcmp(text,"nested ext2 payload",19u)==0);
 assert(ddvm_ext2_lookup(&f,"sub/./data",&ino)&&ino==4u);
 assert(!ddvm_ext2_lookup(&f,"/sub/missing",&ino));
 assert(!ddvm_ext2_lookup(&f,"/sub/data/child",&ino));
 assert(ddvm_ext2_read_path(&f,"/sub/data",0u,text,sizeof text,&got));
 assert(got==19u&&memcmp(text,"nested ext2 payload",19u)==0);
 memset(text,0,sizeof text);assert(ddvm_ext2_read_path(&f,"/sub/data",7u,text,5u,&got));
 assert(got==5u&&memcmp(text,"ext2 ",5u)==0);
 assert(ddvm_ext2_read_path(&f,"/sub/data",99u,text,sizeof text,&got)&&got==0u);
 memset(text,0,sizeof text);assert(ddvm_ext2_read_path(&f,"/sub/big",1020u,text,16u,&got)&&got==16u);
 for(size_t i=0;i<4u;i++){assert(text[i]==65);}
 for(size_t i=4u;i<16u;i++){assert(text[i]==66);}
 assert(ddvm_ext2_read_path(&f,"/sub/big",1500u,text,sizeof text,&got)&&got==0u);
 writable_existing_file_tests();writable_create_file_tests();callback_backed_write_tests();symlink_edge_tests();path_component_semantics_tests();duplicate_direct_block_pointer_tests();duplicate_direct_indirect_data_pointer_tests();reserved_bad_block_inode_entry_tests();duplicate_directory_inode_tests();directory_parent_reference_tests();directory_inode_size_tests();directory_data_block_completeness_tests();directory_validation_tests();directory_topology_tests();directory_special_entry_count_tests();duplicate_directory_name_tests();bitmap_accounting_tests();group_descriptor_accounting_tests();group_metadata_allocation_tests();group_bitmap_padding_tests();reserved_and_primary_metadata_tests();reserved_gdt_resize_inode_tests();sparse_super_metadata_tests();backup_super_metadata_overlap_tests();primary_superblock_group_number_tests();fragment_geometry_tests();reserved_inode_boundary_tests();directory_link_count_tests();superblock_state_policy_tests();indexed_directory_feature_tests();feature_mask_matrix_tests();legacy_directory_entry_format_tests();directory_dot_order_tests();inode_allocation_tests();inode_lifetime_metadata_tests();inode_flag_validation_tests();data_block_allocation_tests();indirect_block_allocation_tests();directory_inode_consistency_tests();inode_pointer_validation_tests();indirect_tree_integrity_tests();duplicate_indirect_sibling_pointer_tests();duplicate_indirect_cross_branch_data_pointer_tests();duplicate_triple_indirect_cross_branch_data_pointer_tests();duplicate_indirect_tree_metadata_pointer_tests();acl_block_header_validation_tests();acl_shared_block_ownership_tests();acl_block_indirect_alias_tests();acl_block_filesystem_metadata_alias_tests();acl_block_cross_inode_alias_tests();duplicate_indirect_tree_data_pointer_tests();inode_block_accounting_tests();inode_block_map_eof_tests();indirect_pointer_cycle_tests();
 puts("DDVM ext2 inode, directory, path, symlink, file-read, bounded file-write, callback-backed writes and file-create tests: PASS");return 0;
}
