#include "ext2.h"
#include <string.h>
#define SB_SIZE 1024u
#define GD_SIZE 32u
#define COMPAT_JOURNAL 0x0004u
#define COMPAT_RESIZE_INODE 0x0010u
#define COMPAT_DIR_INDEX 0x0020u
#define INCOMPAT_SUPPORTED 0x0002u
#define RO_SUPPORTED 0x0003u
#define INODE_FLAGS_SUPPORTED 0x000304fbu
static bool block_allocated(const ddvm_ext2_fs*f,uint32_t block);
static bool data_block(const ddvm_ext2_fs*f,const ddvm_ext2_inode*ino,uint32_t logical,uint32_t*out);

static bool validate_indirect_tree(const ddvm_ext2_fs*f,uint32_t block,unsigned depth,uint32_t*budget,uint64_t*allocated,uint32_t ancestors[3],unsigned level,const uint32_t direct[12],uint64_t logical_base,uint64_t file_blocks);
static bool indirect_tree_data_overlap(const ddvm_ext2_fs*f,uint32_t left,unsigned left_depth,uint32_t right,unsigned right_depth);
static bool indirect_tree_contains_block(const ddvm_ext2_fs*f,uint32_t block,unsigned depth,uint32_t target);
static bool acl_block_ownership_valid(const ddvm_ext2_fs*f,uint32_t owner,uint32_t target,uint32_t expected_refs);
static bool block_is_filesystem_metadata(const ddvm_ext2_fs*f,uint32_t target);
static bool acl_xattr_header_valid(const ddvm_ext2_fs*f,uint32_t block,uint16_t inode_type,uint32_t*refcount);
static uint16_t rd16(const uint8_t*p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static uint32_t rd32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}

static void wr16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void wr32(uint8_t*p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static bool dirent_validate(const ddvm_ext2_fs*,const uint8_t*,uint32_t,uint32_t,uint32_t*,uint8_t*);
static bool dir_name_unique(const ddvm_ext2_fs*,const ddvm_ext2_inode*,uint32_t,uint32_t,uint32_t,const uint8_t*,uint8_t);
static bool dir_find(const ddvm_ext2_fs*,const ddvm_ext2_inode*,uint32_t,const char*,size_t,uint32_t*);

bool ddvm_ext2_read_block(const ddvm_ext2_fs*f,uint32_t b,void*out,size_t n){
 if(!f||!f->mounted||!f->device||!out||n<f->block_size||b<f->first_data_block||b>=f->block_count)return false;
 uint32_t spb=f->block_size/512u;uint64_t first=(uint64_t)b*spb;
 return first+spb<=f->device->sector_count&&first<=UINT32_MAX&&ddvm_block_read(f->device,(uint32_t)first,spb,out);
}
bool ddvm_ext2_read_group(const ddvm_ext2_fs*f,uint32_t g,ddvm_ext2_group*out){
 uint8_t buf[4096];if(!f||!f->mounted||!out||g>=f->group_count)return false;
 uint64_t off=(uint64_t)g*GD_SIZE;uint32_t base=f->first_data_block+1u;
 uint32_t b=base+(uint32_t)(off/f->block_size),in=(uint32_t)(off%f->block_size);
 if(in+GD_SIZE>f->block_size||!ddvm_ext2_read_block(f,b,buf,sizeof(buf)))return false;
 const uint8_t*p=buf+in;out->block_bitmap=rd32(p);out->inode_bitmap=rd32(p+4);
 out->inode_table=rd32(p+8);out->free_blocks_count=rd16(p+12);
 out->free_inodes_count=rd16(p+14);out->used_dirs_count=rd16(p+16);
 uint64_t group_start=(uint64_t)f->first_data_block+(uint64_t)g*f->blocks_per_group;
 uint64_t group_end=group_start+f->blocks_per_group;
 uint64_t inode_first=(uint64_t)g*f->inodes_per_group;
 if(inode_first>=f->inode_count)return false;
 uint64_t group_inodes=f->inode_count-inode_first;
 uint64_t table_bytes,table_blocks,table_end;
 if(group_end>f->block_count)group_end=f->block_count;
 if(group_inodes>f->inodes_per_group)group_inodes=f->inodes_per_group;
 table_bytes=group_inodes*f->inode_size;
 table_blocks=(table_bytes+f->block_size-1u)/f->block_size;
 table_end=(uint64_t)out->inode_table+table_blocks;
 if(group_start>=group_end||out->block_bitmap<group_start||out->block_bitmap>=group_end||
    out->inode_bitmap<group_start||out->inode_bitmap>=group_end||
    out->inode_table<group_start||table_blocks==0u||table_end>group_end||
    out->block_bitmap==out->inode_bitmap||
    ((uint64_t)out->block_bitmap>=out->inode_table&&(uint64_t)out->block_bitmap<table_end)||
    ((uint64_t)out->inode_bitmap>=out->inode_table&&(uint64_t)out->inode_bitmap<table_end))
  return false;
 return true;
}
static bool bitmap_tail_allocated(const ddvm_ext2_fs*f,uint32_t block,uint32_t valid_bits){
 uint8_t bitmap[4096];uint32_t total=f->block_size*8u;
 if(valid_bits>total||!ddvm_ext2_read_block(f,block,bitmap,sizeof(bitmap)))return false;
 for(uint32_t bit=valid_bits;bit<total;bit++)
  if(!(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))return false;
 return true;
}
static bool group_bitmap_padding_valid(const ddvm_ext2_fs*f,uint32_t group,const ddvm_ext2_group*gd){
 uint64_t block_start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
 uint64_t inode_start=(uint64_t)group*f->inodes_per_group;
 uint64_t blocks=f->block_count-block_start,inodes=f->inode_count-inode_start;
 if(blocks>f->blocks_per_group)blocks=f->blocks_per_group;
 if(inodes>f->inodes_per_group)inodes=f->inodes_per_group;
 return bitmap_tail_allocated(f,gd->block_bitmap,(uint32_t)blocks)&&
        bitmap_tail_allocated(f,gd->inode_bitmap,(uint32_t)inodes);
}
static bool group_has_super(const ddvm_ext2_fs*f,uint32_t group){
 if(!(f->feature_ro_compat&0x0001u))return true;
 if(group<=1u)return true;
 const uint32_t factors[3]={3u,5u,7u};
 for(unsigned i=0u;i<3u;i++){
  uint32_t n=group;
  while(n>1u&&n%factors[i]==0u)n/=factors[i];
  if(n==1u)return true;
 }
 return false;
}
static bool backup_metadata_allocated(const ddvm_ext2_fs*f,uint32_t group,uint64_t descriptor_blocks,const ddvm_ext2_group*gd){
 uint8_t bitmap[4096];uint64_t start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
 uint64_t end=start+f->blocks_per_group,metadata_blocks=1u+descriptor_blocks;
 if(end>f->block_count)end=f->block_count;
 if(start>=end||metadata_blocks>end-start||
    !ddvm_ext2_read_block(f,gd->block_bitmap,bitmap,sizeof(bitmap)))return false;
 for(uint64_t bit=0u;bit<metadata_blocks;bit++)
  if(bit>=f->block_size*8u||!(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))return false;
 return true;
}
static bool group_metadata_disjoint_from_super(const ddvm_ext2_fs*f,uint32_t group,
                                                   uint64_t descriptor_blocks,
                                                   const ddvm_ext2_group*gd){
 uint64_t start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
 uint64_t inode_start=(uint64_t)group*f->inodes_per_group;
 uint64_t group_inodes=f->inode_count-inode_start;
 uint64_t table_blocks,table_end,reserved_end;
 if(group_inodes>f->inodes_per_group)group_inodes=f->inodes_per_group;
 table_blocks=(group_inodes*f->inode_size+f->block_size-1u)/f->block_size;
 reserved_end=start+1u+descriptor_blocks;
 table_end=(uint64_t)gd->inode_table+table_blocks;
 if(gd->block_bitmap<reserved_end||gd->inode_bitmap<reserved_end||
    (uint64_t)gd->inode_table<reserved_end||
    table_end<= (uint64_t)gd->inode_table||table_end>f->block_count)
  return false;
 return true;
}
static bool group_accounting_valid(const ddvm_ext2_fs*f,uint32_t group,
                                     const ddvm_ext2_group*gd,uint32_t first_inode,
                                     uint64_t*free_blocks,uint64_t*free_inodes){
 uint8_t block_bitmap[4096],inode_bitmap[4096],inode_block[4096];
 uint64_t block_start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
 uint64_t inode_start=(uint64_t)group*f->inodes_per_group;
 uint64_t valid_blocks=f->block_count-block_start,valid_inodes=f->inode_count-inode_start;
 uint64_t free_b=0u,free_i=0u,dirs=0u;
 uint32_t cached_inode_block=UINT32_MAX;
 if(valid_blocks>f->blocks_per_group)valid_blocks=f->blocks_per_group;
 if(valid_inodes>f->inodes_per_group)valid_inodes=f->inodes_per_group;
 if(!ddvm_ext2_read_block(f,gd->block_bitmap,block_bitmap,sizeof(block_bitmap))||
    !ddvm_ext2_read_block(f,gd->inode_bitmap,inode_bitmap,sizeof(inode_bitmap)))return false;
 for(uint32_t bit=0u;bit<(uint32_t)valid_blocks;bit++)
  if(!(block_bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))++free_b;
 for(uint32_t bit=0u;bit<(uint32_t)valid_inodes;bit++){
  if(!(inode_bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u)))){++free_i;continue;}
  uint64_t byte_offset=(uint64_t)bit*f->inode_size;
  uint32_t table_block=gd->inode_table+(uint32_t)(byte_offset/f->block_size);
  uint32_t in_block=(uint32_t)(byte_offset%f->block_size);
  if(table_block>=f->block_count||in_block+2u>f->block_size)return false;
  if(cached_inode_block!=table_block){
   if(!ddvm_ext2_read_block(f,table_block,inode_block,sizeof(inode_block)))return false;
   cached_inode_block=table_block;
  }
  if((rd16(inode_block+in_block)&DDVM_EXT2_MODE_TYPE)==DDVM_EXT2_MODE_DIR)++dirs;
 }
 if(group==0u){
  for(uint32_t ino=1u;ino<first_inode;ino++){
   uint32_t bit=ino-1u;
   if(bit>=valid_inodes||
      !(inode_bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))return false;
  }
 }
 if(free_b!=gd->free_blocks_count||free_i!=gd->free_inodes_count||
    dirs!=gd->used_dirs_count)return false;
 *free_blocks=free_b;*free_inodes=free_i;
 return true;
}
static bool group_metadata_allocated(const ddvm_ext2_fs*f,uint32_t group,const ddvm_ext2_group*gd){
 uint8_t bitmap[4096];uint64_t start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
 uint64_t inode_start=(uint64_t)group*f->inodes_per_group,group_inodes=f->inode_count-inode_start;
 uint64_t table_bytes,table_blocks;
 if(group_inodes>f->inodes_per_group)group_inodes=f->inodes_per_group;
 table_bytes=group_inodes*f->inode_size;table_blocks=(table_bytes+f->block_size-1u)/f->block_size;
 if(!ddvm_ext2_read_block(f,gd->block_bitmap,bitmap,sizeof(bitmap)))return false;
 uint32_t metadata[2]={gd->block_bitmap,gd->inode_bitmap};
 for(unsigned i=0u;i<2u;i++){
  uint64_t bit=(uint64_t)metadata[i]-start;
  if(bit>=f->block_size*8u||!(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))return false;
 }
 for(uint64_t i=0u;i<table_blocks;i++){
  uint64_t block=(uint64_t)gd->inode_table+i,bit=block-start;
  if(bit>=f->block_size*8u||!(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))return false;
 }
 return true;
}
bool ddvm_ext2_mount(ddvm_ext2_fs*f,ddvm_block_device*d){
 uint8_t s[SB_SIZE];ddvm_ext2_fs c;uint32_t log,frag_log,rev,fragments_per_group;uint16_t reserved_gdt_blocks;uint64_t bg,ig,gtb,gtbl;
 if(!f||!d||!d->initialized||d->sector_count<4u||
 !ddvm_block_read(d,2u,2u,s)||rd16(s+56)!=DDVM_EXT2_SUPER_MAGIC)return false;
 memset(&c,0,sizeof(c));c.inode_count=rd32(s);c.block_count=rd32(s+4);
 c.reserved_blocks_count=rd32(s+8);c.free_blocks_count=rd32(s+12);
 c.free_inodes_count=rd32(s+16);c.first_data_block=rd32(s+20);log=rd32(s+24);
 frag_log=rd32(s+28);c.blocks_per_group=rd32(s+32);fragments_per_group=rd32(s+36);
 c.inodes_per_group=rd32(s+40);rev=rd32(s+76);
 if(rev>1u)return false;
 c.inode_size=rev?rd16(s+88):128u;c.feature_compat=rev?rd32(s+92):0;
 c.feature_incompat=rev?rd32(s+96):0;c.feature_ro_compat=rev?rd32(s+100):0;
 reserved_gdt_blocks=rev?rd16(s+206):0u;uint32_t first_inode=rev?rd32(s+84):11u;uint16_t state=rd16(s+58),errors=rd16(s+60);uint16_t super_group=rd16(s+90);
 if(log>2u||frag_log!=log||fragments_per_group!=c.blocks_per_group||
 !c.inode_count||!c.block_count||!c.blocks_per_group||!c.inodes_per_group||
 c.inode_size<128u||c.inode_size>(1024u<<log)||(c.inode_size&(c.inode_size-1u))||
 c.first_data_block>c.block_count||super_group!=0u||
 c.reserved_blocks_count>c.block_count-c.first_data_block||first_inode<11u||first_inode>c.inode_count||state!=1u||errors<1u||errors>3u||c.free_blocks_count>c.block_count||
 c.free_inodes_count>c.inode_count||(c.feature_compat&(COMPAT_JOURNAL|COMPAT_RESIZE_INODE|COMPAT_DIR_INDEX))||reserved_gdt_blocks!=0u||
 (c.feature_incompat&~INCOMPAT_SUPPORTED)||(c.feature_ro_compat&~RO_SUPPORTED))return false;
 c.block_size=1024u<<log;
 if((c.block_size==1024u&&c.first_data_block!=1u)||(c.block_size!=1024u&&c.first_data_block!=0u)||
 (uint64_t)c.block_count*(c.block_size/512u)>d->sector_count)return false;
 bg=((uint64_t)c.block_count-c.first_data_block+c.blocks_per_group-1u)/c.blocks_per_group;
 ig=((uint64_t)c.inode_count+c.inodes_per_group-1u)/c.inodes_per_group;
 if(!bg||bg>UINT32_MAX||ig!=bg||c.blocks_per_group>c.block_size*8u||
 c.inodes_per_group>c.block_size*8u)return false;
 c.group_count=(uint32_t)bg;gtb=bg*GD_SIZE;gtbl=(gtb+c.block_size-1u)/c.block_size;
 if((uint64_t)c.first_data_block+1u+gtbl>c.block_count)return false;
 c.device=d;c.mounted=true;
 {
  uint64_t free_blocks=0u,free_inodes=0u;
  for(uint32_t group=0u;group<c.group_count;group++){
   ddvm_ext2_group gd;
   uint64_t block_start=(uint64_t)c.first_data_block+(uint64_t)group*c.blocks_per_group;
   uint64_t inode_start=(uint64_t)group*c.inodes_per_group;
   uint64_t group_blocks=c.block_count-block_start;
   uint64_t group_inodes=c.inode_count-inode_start;
   if(group_blocks>c.blocks_per_group)group_blocks=c.blocks_per_group;
   if(group_inodes>c.inodes_per_group)group_inodes=c.inodes_per_group;
   uint64_t actual_free_blocks=0u,actual_free_inodes=0u;
   if(!ddvm_ext2_read_group(&c,group,&gd)||
      gd.free_blocks_count>group_blocks||
      gd.free_inodes_count>group_inodes||
      gd.used_dirs_count>group_inodes-gd.free_inodes_count||
      !group_accounting_valid(&c,group,&gd,first_inode,
                              &actual_free_blocks,&actual_free_inodes))return false;
   free_blocks+=actual_free_blocks;
   free_inodes+=actual_free_inodes;
  }
  if(free_blocks!=c.free_blocks_count||free_inodes!=c.free_inodes_count)return false;
  for(uint32_t group=0u;group<c.group_count;group++){
   ddvm_ext2_group gd;
   if(!ddvm_ext2_read_group(&c,group,&gd)||!group_metadata_allocated(&c,group,&gd)||
      !group_bitmap_padding_valid(&c,group,&gd)||
      (group_has_super(&c,group)&&
       (!group_metadata_disjoint_from_super(&c,group,gtbl,&gd)||
        !backup_metadata_allocated(&c,group,gtbl,&gd))))return false;
  }
 }
 *f=c;return true;
}
bool ddvm_ext2_read_inode(const ddvm_ext2_fs*f,uint32_t number,ddvm_ext2_inode*out){
 ddvm_ext2_group g;uint8_t block[4096],bitmap[4096];uint64_t index,byteoff;uint32_t b,off,bit;
 if(!f||!f->mounted||!out||number==0u||number>f->inode_count)return false;
 index=(uint64_t)(number-1u)/f->inodes_per_group;
 if(index>=f->group_count||!ddvm_ext2_read_group(f,(uint32_t)index,&g))return false;
 bit=(number-1u)%f->inodes_per_group;
 if(!ddvm_ext2_read_block(f,g.inode_bitmap,bitmap,sizeof(bitmap))||
    !(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))return false;
 byteoff=(uint64_t)((number-1u)%f->inodes_per_group)*f->inode_size;
 b=g.inode_table+(uint32_t)(byteoff/f->block_size);off=(uint32_t)(byteoff%f->block_size);
 if(off+f->inode_size>f->block_size||b>=f->block_count||
 !ddvm_ext2_read_block(f,b,block,sizeof(block)))return false;
 const uint8_t*p=block+off;memset(out,0,sizeof(*out));
 out->mode=rd16(p);out->size=rd32(p+4);out->links_count=rd16(p+26);out->blocks_512=rd32(p+28);
 for(unsigned i=0;i<15u;i++)out->block[i]=rd32(p+40u+i*4u);
 if(out->links_count==0u||rd32(p+20u)!=0u||
    (rd32(p+32u)&~INODE_FLAGS_SUPPORTED)!=0u)return false;
 uint16_t type=(uint16_t)(out->mode&DDVM_EXT2_MODE_TYPE);
 if(type==DDVM_EXT2_MODE_DIR&&out->links_count<2u)return false;
 if(type==DDVM_EXT2_MODE_DIR&&(!out->size||out->size%f->block_size))return false;
 if(type==DDVM_EXT2_MODE_DIR&&out->size/f->block_size>f->block_count)return false;
 if(type==DDVM_EXT2_MODE_REG&&rd32(p+108u)!=0u)return false;
 if(type!=DDVM_EXT2_MODE_REG&&type!=DDVM_EXT2_MODE_DIR&&
    !(type==DDVM_EXT2_MODE_SYMLINK&&out->size<=4096u))return false;
 if(type==DDVM_EXT2_MODE_SYMLINK&&(!out->size||(out->blocks_512==0u&&out->size>60u)))return false;
 /* Fast symlinks store target bytes in i_block, not block addresses. */
 if(!(type==DDVM_EXT2_MODE_SYMLINK&&out->blocks_512==0u&&out->size<=60u)){
  uint32_t budget=f->block_count;uint64_t allocated=0u;
  uint64_t file_blocks=((uint64_t)out->size+f->block_size-1u)/f->block_size;
  for(unsigned i=0u;i<12u;i++)if(out->block[i]){
   if((uint64_t)i>=file_blocks||out->block[i]>=f->block_count||
      !block_allocated(f,out->block[i]))return false;
   for(unsigned j=0u;j<i;j++)if(out->block[j]==out->block[i])return false;
   ++allocated;
  }
  const uint64_t per=f->block_size/4u;
  const uint64_t single_base=12u,double_base=12u+per;
  const uint64_t triple_base=double_base+per*per;
  for(unsigned i=12u;i<15u;i++){
   uint64_t base=i==12u?single_base:(i==13u?double_base:triple_base);
   if(out->block[i]&&(base>=file_blocks||out->block[i]>=f->block_count||
      !block_allocated(f,out->block[i])))return false;
   for(unsigned j=0u;j<i;j++)if(out->block[i]&&out->block[i]==out->block[j])return false;
  }
  uint32_t ancestors[3]={0u,0u,0u};
  if((out->block[12]&&!validate_indirect_tree(f,out->block[12],1u,&budget,&allocated,ancestors,0u,out->block,single_base,file_blocks))||
     (out->block[13]&&!validate_indirect_tree(f,out->block[13],2u,&budget,&allocated,ancestors,0u,out->block,double_base,file_blocks))||
     (out->block[14]&&!validate_indirect_tree(f,out->block[14],3u,&budget,&allocated,ancestors,0u,out->block,triple_base,file_blocks)))return false;
  if((out->block[12]&&out->block[13]&&indirect_tree_data_overlap(f,out->block[12],1u,out->block[13],2u))||
     (out->block[12]&&out->block[14]&&indirect_tree_data_overlap(f,out->block[12],1u,out->block[14],3u))||
     (out->block[13]&&out->block[14]&&indirect_tree_data_overlap(f,out->block[13],2u,out->block[14],3u)))return false;
  uint32_t acl_block=rd32(p+104u);
  if(acl_block){
   uint32_t xattr_refs=0u;
   if(!block_allocated(f,acl_block)||block_is_filesystem_metadata(f,acl_block)||
      !acl_xattr_header_valid(f,acl_block,type,&xattr_refs))return false;
   for(unsigned i=0u;i<12u;i++)if(out->block[i]==acl_block)return false;
   if((out->block[12]&&indirect_tree_contains_block(f,out->block[12],1u,acl_block))||
      (out->block[13]&&indirect_tree_contains_block(f,out->block[13],2u,acl_block))||
      (out->block[14]&&indirect_tree_contains_block(f,out->block[14],3u,acl_block))||
      !acl_block_ownership_valid(f,number,acl_block,xattr_refs))return false;
   ++allocated;
  }
  uint64_t sectors=allocated*(f->block_size/512u);
  if((out->blocks_512%(f->block_size/512u))!=0u||sectors>out->blocks_512)return false;
  if(type==DDVM_EXT2_MODE_DIR){
   for(uint32_t logical=0u;logical<out->size/f->block_size;logical++){
    uint32_t phys;
    if(!data_block(f,out,logical,&phys)||!phys)return false;
   }
  }
 }
 return true;
}
static bool block_allocated(const ddvm_ext2_fs*f,uint32_t block){
 ddvm_ext2_group g;uint8_t bitmap[4096];uint32_t group,bit;uint64_t start,end;
 if(!f||!f->mounted||block<f->first_data_block||block>=f->block_count)return false;
 group=(block-f->first_data_block)/f->blocks_per_group;
 if(group>=f->group_count||!ddvm_ext2_read_group(f,group,&g))return false;
 start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
 end=start+f->blocks_per_group;if(end>f->block_count)end=f->block_count;
 if(block<start||block>=end)return false;
 bit=(uint32_t)((uint64_t)block-start);
 if(bit>=f->block_size*8u||!ddvm_ext2_read_block(f,g.block_bitmap,bitmap,sizeof(bitmap)))return false;
 return (bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u)))!=0u;
}
static bool read_pointer_block(const ddvm_ext2_fs*f,uint32_t block,uint32_t*ptrs){
 return block_allocated(f,block)&&ddvm_ext2_read_block(f,block,ptrs,f->block_size);
}
static bool indirect_leaf_data_overlap(const ddvm_ext2_fs*f,uint32_t left,uint32_t right){
 uint8_t a[4096],b[4096];uint32_t seen[2048]={0};
 if(!block_allocated(f,left)||!block_allocated(f,right)||
    !ddvm_ext2_read_block(f,left,a,sizeof(a))||!ddvm_ext2_read_block(f,right,b,sizeof(b)))return false;
 for(uint32_t i=0u;i<f->block_size/4u;i++){
  uint32_t x=rd32(a+i*4u);if(!x)continue;
  uint32_t slot=(x*2654435761u)&2047u;
  while(seen[slot]&&seen[slot]!=x)slot=(slot+1u)&2047u;
  seen[slot]=x;
 }
 for(uint32_t i=0u;i<f->block_size/4u;i++){
  uint32_t x=rd32(b+i*4u);if(!x)continue;
  uint32_t slot=(x*2654435761u)&2047u;
  while(seen[slot]&&seen[slot]!=x)slot=(slot+1u)&2047u;
  if(seen[slot]==x)return true;
 }
 return false;
}
static bool indirect_middle_data_overlap(const ddvm_ext2_fs*f,uint32_t left,uint32_t right){
 uint8_t a[4096],b[4096];
 if(!block_allocated(f,left)||!block_allocated(f,right)||
    !ddvm_ext2_read_block(f,left,a,sizeof(a))||!ddvm_ext2_read_block(f,right,b,sizeof(b)))return false;
 for(uint32_t i=0u;i<f->block_size/4u;i++){
  uint32_t x=rd32(a+i*4u);if(!x)continue;
  for(uint32_t j=0u;j<f->block_size/4u;j++){
   uint32_t y=rd32(b+j*4u);if(y&&indirect_leaf_data_overlap(f,x,y))return true;
  }
 }
 return false;
}
static bool indirect_tree_data_overlap(const ddvm_ext2_fs*f,uint32_t left,unsigned left_depth,uint32_t right,unsigned right_depth){
 uint8_t a[4096],b[4096];
 if(left==right)return true;
 if(left_depth==1u&&right_depth==1u)return indirect_leaf_data_overlap(f,left,right);
 if(!block_allocated(f,left)||!block_allocated(f,right)||
    !ddvm_ext2_read_block(f,left,a,sizeof(a))||!ddvm_ext2_read_block(f,right,b,sizeof(b)))return false;
 if(left_depth==1u){
  for(uint32_t j=0u;j<f->block_size/4u;j++){
   uint32_t child=rd32(b+j*4u);
   if(child&&indirect_tree_data_overlap(f,left,left_depth,child,right_depth-1u))return true;
  }
  return false;
 }
 if(right_depth==1u){
  for(uint32_t i=0u;i<f->block_size/4u;i++){
   uint32_t child=rd32(a+i*4u);
   if(child&&indirect_tree_data_overlap(f,child,left_depth-1u,right,right_depth))return true;
  }
  return false;
 }
 for(uint32_t i=0u;i<f->block_size/4u;i++){
  uint32_t x=rd32(a+i*4u);if(!x)continue;
  for(uint32_t j=0u;j<f->block_size/4u;j++){
   uint32_t y=rd32(b+j*4u);
   if(y&&indirect_tree_data_overlap(f,x,left_depth-1u,y,right_depth-1u))return true;
  }
 }
 return false;
}
static bool indirect_tree_contains_block(const ddvm_ext2_fs*f,uint32_t block,unsigned depth,uint32_t target){
 uint8_t raw[4096];
 if(block==target)return true;
 if(!depth||depth>3u||!block_allocated(f,block)||
    !ddvm_ext2_read_block(f,block,raw,sizeof(raw)))return false;
 for(uint32_t i=0u;i<f->block_size/4u;i++){
  uint32_t child=rd32(raw+i*4u);if(!child)continue;
  if(depth==1u){if(child==target)return true;}
  else if(indirect_tree_contains_block(f,child,depth-1u,target))return true;
 }
 return false;
}
static bool acl_xattr_value_valid(const uint8_t*value,uint32_t size){
 uint32_t pos=4u,seen=0u,previous_user=0u,previous_group=0u;
 unsigned stage=0u;bool have_user=false,have_group=false,have_previous_user=false,have_previous_group=false;
 if(!value||size<4u||rd32(value)!=1u)return false;
 while(pos<size){
  uint16_t tag,perm;uint32_t id;
  if(size-pos<4u)return false;
  tag=rd16(value+pos);perm=rd16(value+pos+2u);
  if((perm&~7u)!=0u)return false;
  switch(tag){
   case 1u:
    if(stage!=0u||(seen&1u))return false;
    seen|=1u;have_user=true;stage=1u;pos+=4u;break;
   case 2u:
    if(!have_user||stage>1u||size-pos<8u)return false;
    id=rd32(value+pos+4u);
    if(have_previous_user&&id<=previous_user)return false;
    previous_user=id;have_previous_user=true;stage=1u;pos+=8u;break;
   case 4u:
    if(!have_user||stage>2u||(seen&2u))return false;
    seen|=2u;have_group=true;stage=2u;pos+=4u;break;
   case 8u:
    if(!have_group||stage>3u||size-pos<8u)return false;
    id=rd32(value+pos+4u);
    if(have_previous_group&&id<=previous_group)return false;
    previous_group=id;have_previous_group=true;stage=3u;pos+=8u;break;
   case 16u:
    if(!have_group||stage>4u||(seen&4u))return false;
    seen|=4u;stage=4u;pos+=4u;break;
   case 32u:
    if(!have_group||stage>5u||(seen&8u))return false;
    seen|=8u;stage=5u;pos+=4u;break;
   default:return false;
  }
 }
 return pos==size&&(seen&11u)==11u&&((seen&4u)!=0u||(!have_previous_user&&!have_previous_group));
}
static bool acl_xattr_header_valid(const ddvm_ext2_fs*f,uint32_t block,uint16_t inode_type,uint32_t*refcount){
 uint8_t raw[4096];uint16_t value_start[256],value_end[256],name_pos[256];
 uint8_t name_len_seen[256],name_index_seen[256];
 uint32_t pos=32u,count=0u,terminator_end=0u,refs;
 if(!f||!f->mounted||!refcount||!ddvm_ext2_read_block(f,block,raw,sizeof(raw)))return false;
 /* Shared blocks are valid when the on-disk reference count matches inode ownership. */
 refs=rd32(raw+4u);
 if(rd32(raw)!=0xea020000u||refs==0u||refs>1024u||rd32(raw+8u)!=1u||
    rd32(raw+16u)!=0u||rd32(raw+20u)!=0u||rd32(raw+24u)!=0u||
    rd32(raw+28u)!=0u)return false;
 *refcount=refs;
 for(;;){
  uint8_t name_len,name_index;uint16_t value_offs;uint32_t value_block,value_size;
  uint64_t name_end,entry_end;
  if(pos>f->block_size-4u)return false;
  if(rd32(raw+pos)==0u){terminator_end=pos+4u;break;}
  if(count>=256u||pos>f->block_size-16u)return false;
  name_len=raw[pos];name_index=raw[pos+1u];value_offs=rd16(raw+pos+2u);
  value_block=rd32(raw+pos+4u);value_size=rd32(raw+pos+8u);
  if((name_len==0u&&name_index!=2u&&name_index!=3u)||name_index==0u||name_index>7u||value_block!=0u)return false;
  if((name_index==2u&&inode_type!=DDVM_EXT2_MODE_REG&&inode_type!=DDVM_EXT2_MODE_DIR)||
     (name_index==3u&&inode_type!=DDVM_EXT2_MODE_DIR))return false;
  name_end=(uint64_t)pos+16u+name_len;
  entry_end=(name_end+3u)&~(uint64_t)3u;
  if(entry_end>f->block_size||entry_end<=pos)return false;
  for(uint32_t i=0u;i<name_len;i++)if(raw[pos+16u+i]==0u)return false;
  for(uint32_t i=0u;i<count;i++){
   if(name_index_seen[i]==name_index&&name_len_seen[i]==name_len&&
      memcmp(raw+name_pos[i]+16u,raw+pos+16u,name_len)==0)return false;
  }
  name_pos[count]=(uint16_t)pos;name_len_seen[count]=name_len;name_index_seen[count]=name_index;
  for(uint64_t i=name_end;i<entry_end;i++)if(raw[i]!=0u)return false;
  if(value_size){
   uint64_t end=(uint64_t)value_offs+value_size;
   if((value_offs&3u)!=0u||value_offs<32u||end>f->block_size)return false;
   if((name_index==2u||name_index==3u)&&
      !acl_xattr_value_valid(raw+value_offs,value_size))return false;
   value_start[count]=value_offs;value_end[count]=(uint16_t)end;
  }else{
   if(value_offs!=0u||(name_index==2u||name_index==3u))return false;
   value_start[count]=value_end[count]=0u;
  }
  ++count;pos=(uint32_t)entry_end;
 }
 for(uint32_t i=0u;i<count;i++)if(value_end[i]){
  if(value_start[i]<terminator_end)return false;
  for(uint32_t j=0u;j<i;j++)if(value_end[j]&&
     value_start[i]<value_end[j]&&value_start[j]<value_end[i])return false;
 }
 return true;
}
static bool block_is_filesystem_metadata(const ddvm_ext2_fs*f,uint32_t target){
 uint64_t descriptor_bytes=(uint64_t)f->group_count*GD_SIZE;
 uint64_t descriptor_blocks=(descriptor_bytes+f->block_size-1u)/f->block_size;
 for(uint32_t group=0u;group<f->group_count;group++){
  ddvm_ext2_group gd;uint64_t start=(uint64_t)f->first_data_block+(uint64_t)group*f->blocks_per_group;
  uint64_t inode_start=(uint64_t)group*f->inodes_per_group;
  uint64_t count=f->inode_count-inode_start,table_blocks,table_end;
  if(count>f->inodes_per_group)count=f->inodes_per_group;
  table_blocks=(count*f->inode_size+f->block_size-1u)/f->block_size;
  if(!ddvm_ext2_read_group(f,group,&gd))return true;
  if(target==gd.block_bitmap||target==gd.inode_bitmap||
     ((uint64_t)target>=gd.inode_table&&(uint64_t)target<(uint64_t)gd.inode_table+table_blocks))return true;
  if(group_has_super(f,group)){
   table_end=start+1u+descriptor_blocks;
   if((uint64_t)target>=start&&(uint64_t)target<table_end)return true;
  }
 }
 return false;
}
static bool acl_block_ownership_valid(const ddvm_ext2_fs*f,uint32_t owner,uint32_t target,uint32_t expected_refs){
 uint8_t bitmap[4096],inode_block[4096];uint32_t refs=0u;
 for(uint32_t number=1u;number<=f->inode_count;number++){
  ddvm_ext2_group group;uint64_t byteoff;uint32_t group_index,bit,block,offset;
  const uint8_t*p;uint16_t mode;
  group_index=(number-1u)/f->inodes_per_group;
  if(group_index>=f->group_count||!ddvm_ext2_read_group(f,group_index,&group)||
     !ddvm_ext2_read_block(f,group.inode_bitmap,bitmap,sizeof(bitmap)))return false;
  bit=(number-1u)%f->inodes_per_group;
  if(!(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))continue;
  byteoff=(uint64_t)bit*f->inode_size;
  block=group.inode_table+(uint32_t)(byteoff/f->block_size);
  offset=(uint32_t)(byteoff%f->block_size);
  if(offset+f->inode_size>f->block_size||block>=f->block_count||
     !ddvm_ext2_read_block(f,block,inode_block,sizeof(inode_block)))return false;
  p=inode_block+offset;mode=rd16(p);
  if(rd32(p+104u)==target&&++refs>expected_refs)return false;
  if(number==owner)continue;
  if((mode&DDVM_EXT2_MODE_TYPE)==DDVM_EXT2_MODE_SYMLINK&&
     rd32(p+28u)==0u&&rd32(p+4u)<=60u)continue;
  for(unsigned i=0u;i<12u;i++)
   if(rd32(p+40u+i*4u)==target&&target!=0u)return false;
  for(unsigned i=12u;i<15u;i++){
   uint32_t root=rd32(p+40u+i*4u);
   if(root&&indirect_tree_contains_block(f,root,i-11u,target))return false;
  }
 }
 return refs==expected_refs;
}
static bool validate_indirect_tree(const ddvm_ext2_fs*f,uint32_t block,unsigned depth,uint32_t*budget,uint64_t*allocated,uint32_t ancestors[3],unsigned level,const uint32_t direct[12],uint64_t logical_base,uint64_t file_blocks){
 uint8_t raw[4096];
 if(!f||!budget||!allocated||!ancestors||depth==0u||depth>3u||level>=3u||!block_allocated(f,block))return false;
 for(unsigned i=0u;i<level;i++)if(ancestors[i]==block)return false;
 ancestors[level]=block;
 if(!ddvm_ext2_read_block(f,block,raw,sizeof(raw)))return false;
 ++*allocated;
 for(uint32_t i=0u;i<f->block_size/4u;i++){
  uint32_t child=rd32(raw+i*4u);
  if(!child)continue;
  for(uint32_t j=0u;j<i;j++)if(rd32(raw+j*4u)==child)return false;
  uint64_t span=1u;
  for(unsigned d=1u;d<depth;d++)span*=f->block_size/4u;
  uint64_t child_logical=logical_base+(uint64_t)i*span;
  if(child_logical>=file_blocks||*budget==0u||child>=f->block_count||
     !block_allocated(f,child))return false;
  for(unsigned j=0u;j<=level;j++)if(ancestors[j]==child)return false;
  if(depth==2u){
   for(uint32_t j=0u;j<i;j++){
    uint32_t prior=rd32(raw+j*4u);
    if(prior&&indirect_leaf_data_overlap(f,prior,child))return false;
   }
  }
  if(depth==3u){
   for(uint32_t j=0u;j<i;j++){
    uint32_t prior=rd32(raw+j*4u);
    if(prior&&indirect_middle_data_overlap(f,prior,child))return false;
   }
  }
  if(depth==1u){
   /* At single-indirect depth, child is a data block, not another
      pointer block. Compare its block number with direct data pointers;
      never interpret the file's payload as an array of block numbers. */
   for(unsigned d=0u;d<12u;d++)
    if(direct[d]&&direct[d]==child)return false;
  }
  --*budget;
  if(depth>1u){if(!validate_indirect_tree(f,child,depth-1u,budget,allocated,ancestors,level+1u,direct,child_logical,file_blocks))return false;}
  else ++*allocated;
 }
 return true;
}
static bool data_block_raw(const ddvm_ext2_fs*f,const ddvm_ext2_inode*ino,uint32_t logical,uint32_t*out){
 uint32_t per=f->block_size/4u,ptrs[1024],n=logical;
 if(n<12u){*out=ino->block[n];return *out==0u||*out<f->block_count;}
 n-=12u;
 if(n<per){if(!ino->block[12]){*out=0;return true;}if(!read_pointer_block(f,ino->block[12],ptrs))return false;*out=ptrs[n];return *out==0u||*out<f->block_count;}
 n-=per;
 if(n<per*per){uint32_t first;if(!ino->block[13]){*out=0;return true;}
 if(!read_pointer_block(f,ino->block[13],ptrs))return false;
 first=ptrs[n/per];if(first==0u){*out=0;return true;}if(first>=f->block_count||!read_pointer_block(f,first,ptrs))return false;
 *out=ptrs[n%per];return *out==0u||*out<f->block_count;}
 n-=per*per;
 if(n>=per*per*per||!ino->block[14]){*out=0;return !ino->block[14];}
 if(!read_pointer_block(f,ino->block[14],ptrs))return false;
 uint32_t a=ptrs[n/(per*per)];if(!a){*out=0;return true;}if(a>=f->block_count||!read_pointer_block(f,a,ptrs))return false;
 uint32_t z=ptrs[(n/per)%per];if(!z){*out=0;return true;}if(z>=f->block_count||!read_pointer_block(f,z,ptrs))return false;
 *out=ptrs[n%per];return *out==0u||*out<f->block_count;
}
static bool data_block(const ddvm_ext2_fs*f,const ddvm_ext2_inode*ino,uint32_t logical,uint32_t*out){
 uint32_t block;if(!out||!data_block_raw(f,ino,logical,&block))return false;
 if(block&&!block_allocated(f,block))return false;
 *out=block;return true;
}
bool ddvm_ext2_read_file(const ddvm_ext2_fs*f,const ddvm_ext2_inode*ino,uint32_t offset,void*out,size_t cap,size_t*read_out){
 uint8_t block[4096];uint8_t*dst=(uint8_t*)out;size_t total=0;
 if(read_out)*read_out=0;
 if(!f||!f->mounted||!ino||(!out&&cap)||
 ((ino->mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG &&
  (ino->mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_SYMLINK))return false;
 if(offset>=ino->size)return true;
 size_t want=ino->size-offset;if(want>cap)want=cap;
 while(total<want){uint32_t logical=(offset+(uint32_t)total)/f->block_size;
 uint32_t within=(offset+(uint32_t)total)%f->block_size,phys;
 size_t take=f->block_size-within;if(take>want-total)take=want-total;
 if(!data_block(f,ino,logical,&phys))return false;
 if(phys==0u)memset(dst+total,0,take);
 else if(!ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
 else memcpy(dst+total,block+within,take);
 total+=take;}
 if(read_out)*read_out=total;
 return true;
}
bool ddvm_ext2_write_file(ddvm_ext2_fs*f,uint32_t inode_number,uint32_t offset,
                            const void*input,size_t length,size_t*written_out){
 ddvm_ext2_inode inode;const uint8_t*src=(const uint8_t*)input;
 uint8_t block[4096];size_t done=0u;
 if(written_out)*written_out=0u;
 if(!f||!f->mounted||!f->device||(!input&&length)||length>UINT32_MAX||
    !ddvm_ext2_read_inode(f,inode_number,&inode)||
    (inode.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG||
    offset>inode.size||length>(size_t)(inode.size-offset))return false;
 if(length==0u)return true;
 /* Preflight every target block before the first write: holes and invalid
    mappings are rejected without partially modifying file contents. */
 for(size_t pos=0u;pos<length;){
  uint64_t at=(uint64_t)offset+pos;uint32_t logical=(uint32_t)(at/f->block_size),phys;
  size_t take=f->block_size-(size_t)(at%f->block_size);
  if(take>length-pos)take=length-pos;
  if(!data_block(f,&inode,logical,&phys)||phys==0u||
     (uint64_t)phys*(f->block_size/512u)+(f->block_size/512u)>f->device->sector_count)
   return false;
  pos+=take;
 }
 while(done<length){
  uint64_t at=(uint64_t)offset+done;uint32_t logical=(uint32_t)(at/f->block_size),phys;
  uint32_t within=(uint32_t)(at%f->block_size);
  size_t take=f->block_size-within;if(take>length-done)take=length-done;
  if(!data_block(f,&inode,logical,&phys)||
     !ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
  memcpy(block+within,src+done,take);
  uint32_t sectors=f->block_size/512u;
  uint64_t first=(uint64_t)phys*sectors;
  if(first>UINT32_MAX||!ddvm_block_write(f->device,(uint32_t)first,sectors,block))return false;
  done+=take;
 }
 if(written_out)*written_out=done;
 return true;
}


static bool ext2_write_bytes(ddvm_ext2_fs*f,uint64_t offset,const void*input,size_t length){
 const uint8_t*src=(const uint8_t*)input;uint8_t block[4096];
 if(!f||!f->mounted||!f->device||(!input&&length)||
    offset+(uint64_t)length>(uint64_t)f->block_count*f->block_size)return false;
 while(length){
  uint32_t number=(uint32_t)(offset/f->block_size);
  uint32_t within=(uint32_t)(offset%f->block_size);
  size_t take=f->block_size-within;if(take>length)take=length;
  if(!ddvm_ext2_read_block(f,number,block,sizeof(block)))return false;
  memcpy(block+within,src,take);
  uint64_t first=(uint64_t)number*(f->block_size/512u);
  if(first>UINT32_MAX||!ddvm_block_write(f->device,(uint32_t)first,
      f->block_size/512u,block))return false;
  offset+=take;src+=take;length-=take;
 }
 return true;
}
bool ddvm_ext2_create_file(ddvm_ext2_fs*f,const char*parent_path,const char*name,
                            uint16_t permissions,const void*contents,size_t length,
                            uint32_t*inode_out){
 ddvm_ext2_group parent_gd={0},inode_gd={0};
 ddvm_ext2_inode parent;
 uint8_t super[1024],bitmap[4096],inode_bitmap[4096];
 uint8_t dir_block[4096],new_dir_block[4096],new_inode[4096],data[4096],raw[4096],parent_raw[4096];
 uint32_t parent_number=0u,new_number=0u,new_dir_block_number=0u,first_inode;
 uint32_t name_length=0u,dir_physical=0u,dir_position=0u,dir_rec=0u;
 uint32_t inode_group=0u,inode_bit=0u;
 /* One ext2 single-indirect block supports 12 + block_size/4 data blocks. */
 uint32_t block_groups[1038]={0u},block_bits[1038]={0u};
 uint32_t block_numbers[1038]={0u},allocated_blocks=0u,required_blocks,data_blocks;
 uint64_t inode_offset,parent_offset,descriptor_offset;
 uint16_t new_rec=0u;bool use_free=false,found_slot=false,grow_directory=false;
 if(inode_out)*inode_out=0u;
 if(!f||!f->mounted||!f->device||!parent_path||!name||
    f->free_inodes_count==0u||(permissions&~0777u)!=0u||
    (!contents&&length)||length>(12u+f->block_size/4u)*f->block_size)return false;
 while(name_length<256u&&name[name_length])++name_length;
 if(name_length==0u||name_length>255u||
    (name_length==1u&&name[0]=='.')||
    (name_length==2u&&name[0]=='.'&&name[1]=='.'))return false;
 for(uint32_t i=0u;i<name_length;i++)if(name[i]=='/')return false;
 if(!ddvm_ext2_lookup(f,parent_path,&parent_number)||
    !ddvm_ext2_read_inode(f,parent_number,&parent)||
    (parent.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR||
    parent.size!=f->block_size||parent.block[0]==0u||parent.block[1]!=0u)return false;
 for(uint32_t i=2u;i<15u;i++)if(parent.block[i])return false;
 uint32_t parent_group=(parent_number-1u)/f->inodes_per_group;
 if(parent_group>=f->group_count||
    !ddvm_ext2_read_group(f,parent_group,&parent_gd))return false;
 {uint32_t ignored=0u;
  if(!dir_find(f,&parent,parent_number,".",1u,&ignored)||
     !dir_find(f,&parent,parent_number,"..",2u,&ignored)||
     !dir_name_unique(f,&parent,parent_number,0u,f->block_size,
                      (const uint8_t*)name,(uint8_t)name_length))return false;
 }
 if(parent.blocks_512>UINT32_MAX-f->block_size/512u||
    !data_block(f,&parent,0u,&dir_physical)||!dir_physical||
    !ddvm_ext2_read_block(f,dir_physical,dir_block,sizeof(dir_block)))return false;
 for(uint32_t pos=0u;pos<f->block_size;){
  const uint8_t*p=dir_block+pos;uint32_t child;uint8_t nl;
  uint16_t rec=rd16(p+4u);uint32_t minimum;
  if(!dirent_validate(f,p,f->block_size-pos,parent_number,&child,&nl))return false;
  minimum=(8u+((f->feature_incompat&INCOMPAT_SUPPORTED)?(uint32_t)p[6]:(uint32_t)rd16(p+6u))+3u)&~3u;
  if(!found_slot){
   uint32_t need=(8u+name_length+3u)&~3u;
   if(!child&&rec>=need){dir_position=pos;dir_rec=rec;new_rec=rec;use_free=true;found_slot=true;}
   else if(child&&rec>=minimum+need){
    dir_position=pos;dir_rec=rec;new_rec=(uint16_t)need;use_free=false;found_slot=true;
   }
  }
  pos+=rec;
 }
 grow_directory=!found_slot;
 if(!ddvm_block_read(f->device,2u,2u,super)||
    rd16(super+56u)!=DDVM_EXT2_SUPER_MAGIC)return false;
 first_inode=rd32(super+84u);if(first_inode==0u)first_inode=11u;
 if(first_inode<11u||first_inode>f->inode_count)return false;
 /* Find an available inode in its owning group's inode bitmap. */
 for(uint32_t g=0u;g<f->group_count&&!new_number;g++){
  ddvm_ext2_group candidate_gd;
  uint64_t first=(uint64_t)g*f->inodes_per_group;
  uint64_t count=f->inode_count-first;
  if(count>f->inodes_per_group)count=f->inodes_per_group;
  if(!ddvm_ext2_read_group(f,g,&candidate_gd))return false;
  if(candidate_gd.free_inodes_count==0u)continue;
  if(!ddvm_ext2_read_block(f,candidate_gd.inode_bitmap,inode_bitmap,sizeof(inode_bitmap)))return false;
  for(uint32_t bit=0u;bit<(uint32_t)count;bit++){
   uint64_t ino=first+bit+1u;
   if(ino<first_inode)continue;
   if(!(inode_bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u)))){
    new_number=(uint32_t)ino;inode_group=g;inode_bit=bit;inode_gd=candidate_gd;break;
   }
  }
 }
 if(!new_number||inode_gd.free_inodes_count==0u)return false;
 data_blocks=(uint32_t)((length+f->block_size-1u)/f->block_size);
 required_blocks=(grow_directory?1u:0u)+data_blocks+(data_blocks>12u?1u:0u);
 if(required_blocks>1038u)return false;
 /* Find each data block using that group's own bitmap and group-relative bit. */
 for(uint32_t step=0u;step<f->group_count&&allocated_blocks<required_blocks;step++){
  uint32_t g=(uint32_t)(((uint64_t)inode_group+step)%f->group_count);
  ddvm_ext2_group block_gd;
  uint64_t start=(uint64_t)f->first_data_block+(uint64_t)g*f->blocks_per_group;
  uint64_t count=f->block_count-start;
  if(count>f->blocks_per_group)count=f->blocks_per_group;
  if(!count)continue;
  if(!ddvm_ext2_read_group(f,g,&block_gd))return false;
  if(block_gd.free_blocks_count==0u)continue;
  if(!ddvm_ext2_read_block(f,block_gd.block_bitmap,bitmap,sizeof(bitmap)))return false;
  for(uint32_t bit=0u;bit<(uint32_t)count&&allocated_blocks<required_blocks;bit++){
   uint64_t candidate=start+bit;
   if(candidate>=f->block_count||candidate==dir_physical||
      (bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))continue;
   block_groups[allocated_blocks]=g;block_bits[allocated_blocks]=bit;
   block_numbers[allocated_blocks]=(uint32_t)candidate;
   bitmap[bit/8u]|=(uint8_t)(1u<<(bit%8u));
   ++allocated_blocks;
  }
 }
 if(allocated_blocks!=required_blocks||f->free_blocks_count<required_blocks||
    rd32(super+12u)<required_blocks||rd32(super+16u)==0u)return false;
 if(grow_directory)new_dir_block_number=block_numbers[0];
 inode_offset=(uint64_t)inode_gd.inode_table*f->block_size+
              (uint64_t)inode_bit*f->inode_size;
 parent_offset=(uint64_t)parent_gd.inode_table*f->block_size+
               (uint64_t)((parent_number-1u)%f->inodes_per_group)*f->inode_size;
 if(inode_offset+f->inode_size>(uint64_t)f->block_count*f->block_size||
    parent_offset+f->inode_size>(uint64_t)f->block_count*f->block_size||
    (uint64_t)dir_physical*f->block_size+f->block_size>(uint64_t)f->block_count*f->block_size||
    (grow_directory&&(uint64_t)new_dir_block_number*f->block_size+f->block_size>
      (uint64_t)f->block_count*f->block_size)||
    (length&&((uint64_t)block_numbers[(grow_directory?1u:0u)+data_blocks-1u]+1u)*f->block_size>
      (uint64_t)f->block_count*f->block_size))return false;
 if(!ddvm_ext2_read_block(f,(uint32_t)(inode_offset/f->block_size),raw,sizeof(raw))||
    !ddvm_ext2_read_block(f,(uint32_t)(parent_offset/f->block_size),parent_raw,sizeof(parent_raw)))return false;
 if(grow_directory&&!ddvm_ext2_read_block(f,new_dir_block_number,new_dir_block,sizeof(new_dir_block)))return false;
 memset(new_inode,0,sizeof(new_inode));
 wr16(new_inode,(uint16_t)(DDVM_EXT2_MODE_REG|permissions));
 wr32(new_inode+4u,(uint32_t)length);wr16(new_inode+26u,1u);
 if(length){
  uint32_t data_start=grow_directory?1u:0u;
  uint32_t indirect_block=0u;
  uint32_t indirect[1024]={0u};
  uint32_t allocated_data_blocks=data_blocks+(data_blocks>12u?1u:0u);
  wr32(new_inode+28u,allocated_data_blocks*(f->block_size/512u));
  for(uint32_t i=0u;i<data_blocks&&i<12u;i++)
   wr32(new_inode+40u+i*4u,block_numbers[data_start+i]);
  if(data_blocks>12u){
   indirect_block=block_numbers[data_start+data_blocks];
   for(uint32_t i=12u;i<data_blocks;i++)
    indirect[i-12u]=block_numbers[data_start+i];
   wr32(new_inode+40u+12u*4u,indirect_block);
   for(uint32_t i=0u;i<f->block_size/4u;i++)
    wr32((uint8_t*)indirect+i*4u,indirect[i]);
   if(!ext2_write_bytes(f,(uint64_t)indirect_block*f->block_size,indirect,f->block_size))return false;
  }
 }
 if(grow_directory){
  memset(new_dir_block,0,f->block_size);
  wr32(new_dir_block,new_number);wr16(new_dir_block+4u,(uint16_t)f->block_size);
  if(f->feature_incompat&INCOMPAT_SUPPORTED){
   new_dir_block[6]=(uint8_t)name_length;new_dir_block[7]=1u;
  }else wr16(new_dir_block+6u,(uint16_t)name_length);
  memcpy(new_dir_block+8u,name,name_length);
 }else if(use_free){
  memset(dir_block+dir_position,0,dir_rec);
  wr32(dir_block+dir_position,new_number);wr16(dir_block+dir_position+4u,new_rec);
  if(f->feature_incompat&INCOMPAT_SUPPORTED){
   dir_block[dir_position+6u]=(uint8_t)name_length;dir_block[dir_position+7u]=1u;
  }else wr16(dir_block+dir_position+6u,(uint16_t)name_length);
  memcpy(dir_block+dir_position+8u,name,name_length);
 }else{
  uint32_t old_name_length=(f->feature_incompat&INCOMPAT_SUPPORTED)?(uint32_t)dir_block[dir_position+6u]:(uint32_t)rd16(dir_block+dir_position+6u);
  uint32_t old_minimum=(8u+old_name_length+3u)&~3u;
  wr16(dir_block+dir_position+4u,(uint16_t)old_minimum);
  uint32_t newpos=dir_position+old_minimum;
  memset(dir_block+newpos,0,dir_rec-old_minimum);
  wr32(dir_block+newpos,new_number);wr16(dir_block+newpos+4u,(uint16_t)(dir_rec-old_minimum));
  if(f->feature_incompat&INCOMPAT_SUPPORTED){
   dir_block[newpos+6u]=(uint8_t)name_length;dir_block[newpos+7u]=1u;
  }else wr16(dir_block+newpos+6u,(uint16_t)name_length);
  memcpy(dir_block+newpos+8u,name,name_length);
 }
 if(grow_directory){
  uint8_t*entry=parent_raw+(uint32_t)(parent_offset%f->block_size);
  wr32(entry+4u,parent.size+f->block_size);
  wr32(entry+28u,parent.blocks_512+f->block_size/512u);
  wr32(entry+44u,new_dir_block_number);
 }
 for(uint32_t i=0u;i<data_blocks;i++){
  size_t offset=(size_t)i*f->block_size;
  size_t take=length-offset;if(take>f->block_size)take=f->block_size;
  memset(data,0,f->block_size);memcpy(data,(const uint8_t*)contents+offset,take);
  if(!ext2_write_bytes(f,(uint64_t)block_numbers[(grow_directory?1u:0u)+i]*f->block_size,data,f->block_size))return false;
 }
 if(grow_directory&&!ext2_write_bytes(f,(uint64_t)new_dir_block_number*f->block_size,new_dir_block,f->block_size))return false;
 if(!ext2_write_bytes(f,inode_offset,new_inode,f->inode_size))return false;
 /* Commit inode bitmap and its owning group descriptor. */
 if(!ddvm_ext2_read_block(f,inode_gd.inode_bitmap,inode_bitmap,sizeof(inode_bitmap)))return false;
 inode_bitmap[inode_bit/8u]|=(uint8_t)(1u<<(inode_bit%8u));
 if(!ext2_write_bytes(f,(uint64_t)inode_gd.inode_bitmap*f->block_size,inode_bitmap,f->block_size))return false;
 descriptor_offset=(uint64_t)(f->first_data_block+1u)*f->block_size+
                   (uint64_t)inode_group*GD_SIZE;
 if(inode_gd.free_inodes_count==0u)return false;
 uint8_t count_bytes[2];wr16(count_bytes,(uint16_t)(inode_gd.free_inodes_count-1u));
 if(!ext2_write_bytes(f,descriptor_offset+14u,count_bytes,sizeof(count_bytes)))return false;
 /* Commit block bits and decrement each affected group's free-block counter. */
 for(uint32_t i=0u;i<allocated_blocks;i++){
  ddvm_ext2_group block_gd;
  if(!ddvm_ext2_read_group(f,block_groups[i],&block_gd)||block_gd.free_blocks_count==0u||
     !ddvm_ext2_read_block(f,block_gd.block_bitmap,bitmap,sizeof(bitmap)))return false;
  bitmap[block_bits[i]/8u]|=(uint8_t)(1u<<(block_bits[i]%8u));
  if(!ext2_write_bytes(f,(uint64_t)block_gd.block_bitmap*f->block_size,bitmap,f->block_size))return false;
  descriptor_offset=(uint64_t)(f->first_data_block+1u)*f->block_size+
                    (uint64_t)block_groups[i]*GD_SIZE;
  wr16(count_bytes,(uint16_t)(block_gd.free_blocks_count-1u));
  if(!ext2_write_bytes(f,descriptor_offset+12u,count_bytes,sizeof(count_bytes)))return false;
 }
 wr32(super+12u,rd32(super+12u)-required_blocks);
 wr32(super+16u,rd32(super+16u)-1u);
 if(!ext2_write_bytes(f,1024u,super,sizeof(super)))return false;
 f->free_inodes_count--;f->free_blocks_count-=required_blocks;
 if(grow_directory){
  if(!ext2_write_bytes(f,parent_offset,parent_raw+(uint32_t)(parent_offset%f->block_size),f->inode_size))return false;
 }else if(!ext2_write_bytes(f,(uint64_t)dir_physical*f->block_size,dir_block,f->block_size))return false;
 if(inode_out)*inode_out=new_number;
 return true;
}

static bool dirent_validate(const ddvm_ext2_fs*f,const uint8_t*p,uint32_t remaining,uint32_t self,
                             uint32_t*child_out,uint8_t*name_len_out){
 uint32_t child=rd32(p);uint16_t rec=rd16(p+4);
 uint16_t name_len;uint8_t nl,type;
 if(f->feature_incompat&INCOMPAT_SUPPORTED){nl=p[6];type=p[7];name_len=nl;}
 else{name_len=rd16(p+6);nl=(uint8_t)name_len;type=0u;}
 uint32_t minimum=(8u+(uint32_t)name_len+3u)&~3u;
 if(rec<8u||(rec&3u)||rec>remaining||name_len>255u||minimum>rec||
    (child&&(!nl||child>f->inode_count||type>7u)))return false;
 if(child){
  ddvm_ext2_inode inode;uint8_t actual_type;
  if(child==1u)return false; /* ext2 bad-blocks inode is reserved, never a live dirent target. */
  for(uint32_t i=0;i<nl;i++)if(p[8u+i]==0u||p[8u+i]=='/')return false;
  if(!ddvm_ext2_read_inode(f,child,&inode))return false;
  if(nl==1u&&p[8]=='.'&&child!=self)return false;
  if(nl==2u&&p[8]=='.'&&p[9]=='.'&&self==DDVM_EXT2_ROOT_INODE&&child!=DDVM_EXT2_ROOT_INODE)return false;
  if((nl==1u&&p[8]=='.')||(nl==2u&&p[8]=='.'&&p[9]=='.')){
   if((inode.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR)return false;
  }
  switch(inode.mode&DDVM_EXT2_MODE_TYPE){
   case DDVM_EXT2_MODE_REG:actual_type=1u;break;
   case DDVM_EXT2_MODE_DIR:actual_type=2u;break;
   case DDVM_EXT2_MODE_SYMLINK:actual_type=7u;break;
   default:return false;
  }
  if(type!=0u&&type!=actual_type)return false;
 }
 if(child_out)*child_out=child;
 if(name_len_out)*name_len_out=nl;
 return true;
}
static bool dir_name_unique(const ddvm_ext2_fs*f,const ddvm_ext2_inode*dir,uint32_t self,
                             uint32_t index,uint32_t position,const uint8_t*name,uint8_t length){
 uint8_t block[4096];
 for(uint32_t i=0u;i<=index;i++){
  uint32_t phys,limit=i==index?position:f->block_size;
  if(!data_block(f,dir,i,&phys)||!phys||!ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
  for(uint32_t pos=0u;pos<limit;){
   const uint8_t*p=block+pos;uint32_t child;uint8_t nl;
   if(!dirent_validate(f,p,f->block_size-pos,self,&child,&nl))return false;
   if(child&&nl==length&&memcmp(p+8u,name,length)==0)return false;
   pos+=rd16(p+4u);
  }
 }
 return true;
}
static bool dir_child_parent_matches(const ddvm_ext2_fs*f,uint32_t child,uint32_t parent,
                                       const ddvm_ext2_inode*inode){
 uint8_t block[4096];uint32_t phys,dot,dotdot;uint8_t dot_len,dotdot_len;
 if(!f||!inode||(inode->mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR||
    !data_block(f,inode,0u,&phys)||!phys||!ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
 const uint8_t*first=block;
 if(!dirent_validate(f,first,f->block_size,child,&dot,&dot_len)||
    !dot||dot!=child||dot_len!=1u||first[8]!='.')return false;
 uint16_t next=rd16(first+4u);
 if(next<12u||next>=f->block_size)return false;
 const uint8_t*second=block+next;
 if(!dirent_validate(f,second,f->block_size-next,child,&dotdot,&dotdot_len)||
    !dotdot||dotdot!=parent||dotdot_len!=2u||second[8]!='.'||second[9]!='.')return false;
 return true;
}
static bool dir_child_unique(const ddvm_ext2_fs*f,const ddvm_ext2_inode*dir,uint32_t self,
                               uint32_t index,uint32_t position,uint32_t child){
 uint8_t block[4096];
 for(uint32_t i=0u;i<=index;i++){
  uint32_t phys,limit=i==index?position:f->block_size;
  if(!data_block(f,dir,i,&phys)||!phys||!ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
  for(uint32_t pos=0u;pos<limit;){
   const uint8_t*p=block+pos;uint32_t previous;uint8_t nl;
   if(!dirent_validate(f,p,f->block_size-pos,self,&previous,&nl))return false;
   if(previous==child)return false;
   pos+=rd16(p+4u);
  }
 }
 return true;
}
static bool dir_count_subdirectory(const ddvm_ext2_fs*f,const ddvm_ext2_inode*dir,
                                    const uint8_t*p,uint32_t child,uint8_t nl,uint32_t parent,
                                    uint32_t index,uint32_t position,uint32_t*count){
 ddvm_ext2_inode inode;
 if(!child||(nl==1u&&p[8]=='.')||(nl==2u&&p[8]=='.'&&p[9]=='.'))return true;
 if(!ddvm_ext2_read_inode(f,child,&inode))return false;
 if((inode.mode&DDVM_EXT2_MODE_TYPE)==DDVM_EXT2_MODE_DIR){
  if(!dir_child_parent_matches(f,child,parent,&inode)||
     !dir_child_unique(f,dir,parent,index,position,child)||*count>=UINT16_MAX-2u)return false;
  ++*count;
 }
 return true;
}
static bool dir_find(const ddvm_ext2_fs*f,const ddvm_ext2_inode*dir,uint32_t number,const char*name,size_t len,uint32_t*ino_out){
 uint8_t block[4096];bool found=false;uint32_t match=0u,dot_count=0u,dotdot_count=0u,subdirs=0u;
 if(!f||!dir||!name||!ino_out||(dir->mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR||
    !dir->size||dir->size%f->block_size)return false;
 for(uint32_t index=0u;index<dir->size/f->block_size;index++){
  uint32_t phys;
  if(!data_block(f,dir,index,&phys)||!phys||
     !ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
  for(uint32_t pos=0u;pos<f->block_size;){
   const uint8_t*p=block+pos;uint32_t child;uint8_t nl;
   if(!dirent_validate(f,p,f->block_size-pos,number,&child,&nl))return false;
   if(index==0u&&pos==0u&&(!child||nl!=1u||p[8]!='.'))return false;
   if(index==0u&&pos==rd16(block+4u)&&(!child||nl!=2u||p[8]!='.'||p[9]!='.'))return false;
   if(child&&!dir_name_unique(f,dir,number,index,pos,p+8u,nl))return false;
   if(!dir_count_subdirectory(f,dir,p,child,nl,number,index,pos,&subdirs))return false;
   if(child&&nl==1u&&p[8]=='.'&&++dot_count>1u)return false;
   if(child&&nl==2u&&p[8]=='.'&&p[9]=='.'&&++dotdot_count>1u)return false;
   if(child&&!found&&nl==len&&memcmp(p+8u,name,len)==0){match=child;found=true;}
   pos+=rd16(p+4u);
  }
 }
 if(!found||dot_count!=1u||dotdot_count!=1u||dir->links_count!=subdirs+2u)return false;
 *ino_out=match;
 return true;
}
static bool read_symlink(const ddvm_ext2_fs*f,const ddvm_ext2_inode*ino,char*out,size_t cap){
 if(!f||!ino||!out||cap==0u||(ino->mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_SYMLINK||
    ino->size==0u||ino->size>=cap||ino->size>4096u)return false;
 if(ino->blocks_512==0u&&ino->size<=60u){
  for(uint32_t i=0;i<ino->size;i++)
   out[i]=(char)(uint8_t)(ino->block[i/4u]>>((i%4u)*8u));
 }else{
  size_t got=0u;
  if(!ddvm_ext2_read_file(f,ino,0u,out,ino->size,&got)||got!=ino->size)return false;
 }
 out[ino->size]='\0';
 for(uint32_t i=0;i<ino->size;i++)if(out[i]=='\0')return false;
 return true;
}
bool ddvm_ext2_lookup(const ddvm_ext2_fs*f,const char*path,uint32_t*out){
 char work[4097];size_t path_len=0u;bool require_directory;
 if(!f||!f->mounted||!path||!out)return false;
 while(path[path_len]){if(++path_len>4096u)return false;}
 if(path_len==0u)return false;
 require_directory=path[path_len-1u]=='/';
 memcpy(work,path,path_len+1u);
 for(unsigned links=0u;links<=16u;links++){
  ddvm_ext2_inode cur;uint32_t number=DDVM_EXT2_ROOT_INODE;
  char prefix[4097]="/";size_t prefix_len=1u;const char*p=work;
  if(!ddvm_ext2_read_inode(f,number,&cur))return false;
  while(*p=='/')p++;
  while(*p){
   const char*start=p;size_t len=0u;
   while(*p&&*p!='/'){if(++len>255u)return false;p++;}
   while(*p=='/')p++;
   if(len==1u&&start[0]=='.'){
    if((cur.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR)return false;
    continue;
   }
   if(len==2u&&start[0]=='.'&&start[1]=='.'){
    uint32_t parent;
    if(!dir_find(f,&cur,number,"..",2u,&parent)||!ddvm_ext2_read_inode(f,parent,&cur))return false;
    number=parent;
    if(prefix_len>1u){--prefix_len;while(prefix_len>1u&&prefix[prefix_len-1u]!='/')--prefix_len;prefix[prefix_len]='\0';}
    continue;
   }
   if((cur.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR)return false;
   uint32_t child;ddvm_ext2_inode node;
   if(!dir_find(f,&cur,number,start,len,&child)||!ddvm_ext2_read_inode(f,child,&node))return false;
   if((node.mode&DDVM_EXT2_MODE_TYPE)==DDVM_EXT2_MODE_SYMLINK){
    char target[4097],expanded[4097];size_t used=0u;
    if(links==16u||!read_symlink(f,&node,target,sizeof(target)))return false;
    if(target[strlen(target)-1u]=='/')require_directory=true;
    if(target[0]=='/'){
     size_t n=strlen(target);if(n>=sizeof(expanded))return false;
     memcpy(expanded,target,n);used=n;
    }else{
     if(prefix_len+1u+strlen(target)>=sizeof(expanded))return false;
     memcpy(expanded,prefix,prefix_len);used=prefix_len;
     if(used>1u)expanded[used++]='/';
     memcpy(expanded+used,target,strlen(target));used+=strlen(target);
    }
    if(*p){
     size_t remain=strlen(p);
     if(used+1u+remain>=sizeof(expanded))return false;
     if(used==0u||expanded[used-1u]!='/')expanded[used++]='/';
     memcpy(expanded+used,p,remain);used+=remain;
    }
    expanded[used]='\0';memcpy(work,expanded,used+1u);
    goto restart_lookup;
   }
   cur=node;number=child;
   if(prefix_len>1u)prefix[prefix_len++]='/';
   if(prefix_len+len>=sizeof(prefix))return false;
   memcpy(prefix+prefix_len,start,len);prefix_len+=len;prefix[prefix_len]='\0';
  }
  if(require_directory&&(cur.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR)return false;
  *out=number;return true;
  restart_lookup: ;
 }
 return false;
}
bool ddvm_ext2_read_path(const ddvm_ext2_fs*f,const char*path,uint32_t offset,void*out,size_t cap,size_t*read_out){
 uint32_t ino;ddvm_ext2_inode node;if(!ddvm_ext2_lookup(f,path,&ino)||!ddvm_ext2_read_inode(f,ino,&node))return false;
 return ddvm_ext2_read_file(f,&node,offset,out,cap,read_out);
}

bool ddvm_ext2_list_path(const ddvm_ext2_fs*f,const char*path,char*out,size_t cap,size_t*written){
 uint32_t number;ddvm_ext2_inode dir;size_t used=0u;uint32_t dot_count=0u,dotdot_count=0u,subdirs=0u;uint8_t block[4096];
 if(written)*written=0u;
 if(!f||!f->mounted||!path||(!out&&cap)||!ddvm_ext2_lookup(f,path,&number)||
    !ddvm_ext2_read_inode(f,number,&dir)||
    (dir.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR||
    !dir.size||dir.size%f->block_size)return false;
 for(uint32_t index=0u;index<dir.size/f->block_size;index++){
  uint32_t phys;
  if(!data_block(f,&dir,index,&phys)||!phys||
     !ddvm_ext2_read_block(f,phys,block,sizeof(block)))return false;
  for(uint32_t pos=0u;pos<f->block_size;){
   const uint8_t*p=block+pos;uint32_t child;uint8_t nl;
   if(!dirent_validate(f,p,f->block_size-pos,number,&child,&nl))return false;
   if(index==0u&&pos==0u&&(!child||nl!=1u||p[8]!='.'))return false;
   if(index==0u&&pos==rd16(block+4u)&&(!child||nl!=2u||p[8]!='.'||p[9]!='.'))return false;
   if(child&&!dir_name_unique(f,&dir,number,index,pos,p+8u,nl))return false;
   if(!dir_count_subdirectory(f,&dir,p,child,nl,number,index,pos,&subdirs))return false;
   if(child&&nl==1u&&p[8]=='.'&&++dot_count>1u)return false;
   if(child&&nl==2u&&p[8]=='.'&&p[9]=='.'&&++dotdot_count>1u)return false;
   if(child){
    if(used>cap||(size_t)nl+1u>cap-used)return false;
    memcpy(out+used,p+8u,nl);used+=nl;out[used++]='\n';
   }
   pos+=rd16(p+4u);
  }
 }
 if(dot_count!=1u||dotdot_count!=1u||dir.links_count!=subdirs+2u)return false;
 if(written)*written=used;
 return true;
}

static bool rename_split_path(const char *path,char *parent,size_t parent_cap,char *name,size_t name_cap){
 size_t n=0u,slash=SIZE_MAX,start;
 if(!path||!parent||!name)return false;
 while(path[n]){if(++n>4096u)return false;}
 if(!n||path[n-1u]=='/')return false;
 for(size_t i=0u;i<n;i++)if(path[i]=='/')slash=i;
 start=slash==SIZE_MAX?0u:slash+1u;
 size_t nl=n-start;
 if(!nl||nl>=name_cap||nl>255u)return false;
 memcpy(name,path+start,nl);name[nl]='\0';
 if((nl==1u&&name[0]=='.')||(nl==2u&&name[0]=='.'&&name[1]=='.'))return false;
 if(slash==SIZE_MAX){if(parent_cap<2u)return false;parent[0]='.';parent[1]='\0';}
 else if(slash==0u){if(parent_cap<2u)return false;parent[0]='/';parent[1]='\0';}
 else {if(slash>=parent_cap)return false;memcpy(parent,path,slash);parent[slash]='\0';}
 return true;
}
static bool rename_dir_layout(const ddvm_ext2_fs*f,const ddvm_ext2_inode*d){
 if(!f||!d||(d->mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR||!d->size||
    d->size%f->block_size||d->size/f->block_size>2u||!d->block[0]||
    d->block[2]||d->block[3]||d->block[4]||d->block[5]||d->block[6]||
    d->block[7]||d->block[8]||d->block[9]||d->block[10]||d->block[11]||
    d->block[12]||d->block[13]||d->block[14])return false;
 return d->size/f->block_size==1u?d->block[1]==0u:d->block[1]!=0u;
}
static bool rename_inode_offset(const ddvm_ext2_fs*f,uint32_t number,uint64_t*out){
 ddvm_ext2_group g;uint32_t group,bit;
 if(!f||!out||!number||number>f->inode_count)return false;
 group=(number-1u)/f->inodes_per_group;bit=(number-1u)%f->inodes_per_group;
 if(group>=f->group_count||!ddvm_ext2_read_group(f,group,&g))return false;
 *out=(uint64_t)g.inode_table*f->block_size+(uint64_t)bit*f->inode_size;
 return *out+f->inode_size<=(uint64_t)f->block_count*f->block_size;
}
static bool rename_find_entry(const ddvm_ext2_fs*f,const ddvm_ext2_inode*d,uint32_t self,
                              const char*name,uint8_t nl,uint32_t*logical_out,uint32_t*pos_out){
 uint8_t raw[4096];uint32_t matches=0u,found_logical=0u,found_pos=0u;
 if(!rename_dir_layout(f,d))return false;
 for(uint32_t i=0u;i<d->size/f->block_size;i++){
  uint32_t phys;if(!data_block(f,d,i,&phys)||!phys||!ddvm_ext2_read_block(f,phys,raw,sizeof(raw)))return false;
  for(uint32_t pos=0u;pos<f->block_size;){
   uint32_t child;uint8_t len;
   if(!dirent_validate(f,raw+pos,f->block_size-pos,self,&child,&len))return false;
   if(child&&len==nl&&memcmp(raw+pos+8u,name,nl)==0){++matches;found_logical=i;found_pos=pos;}
   pos+=rd16(raw+pos+4u);
  }
 }
 if(matches!=1u)return false;
 *logical_out=found_logical;*pos_out=found_pos;return true;
}
static bool rename_insert_entry(const ddvm_ext2_fs*f,const ddvm_ext2_inode*d,uint32_t self,
                                uint32_t child,const char*name,uint8_t nl,uint8_t type,
                                uint8_t blocks[2][4096],uint32_t*changed){
 uint32_t need=(8u+(uint32_t)nl+3u)&~3u;
 for(uint32_t i=0u;i<d->size/f->block_size;i++){
  uint8_t*raw=blocks[i];
  for(uint32_t pos=0u;pos<f->block_size;){
   uint8_t*p=raw+pos;uint32_t old;uint8_t old_len;uint16_t rec=rd16(p+4u);
   if(!dirent_validate(f,p,f->block_size-pos,self,&old,&old_len))return false;
   if(!old&&rec>=need){
    memset(p,0,rec);wr32(p,child);wr16(p+4u,rec);
    if(f->feature_incompat&INCOMPAT_SUPPORTED){p[6]=nl;p[7]=type;}else wr16(p+6u,nl);
    memcpy(p+8u,name,nl);*changed|=1u<<i;return true;
   }
   if(old){
    uint32_t minimum=(8u+(uint32_t)old_len+3u)&~3u;
    if(rec>=minimum+need){
     wr16(p+4u,(uint16_t)minimum);uint8_t*q=p+minimum;uint32_t remain=rec-minimum;
     memset(q,0,remain);wr32(q,child);wr16(q+4u,(uint16_t)remain);
     if(f->feature_incompat&INCOMPAT_SUPPORTED){q[6]=nl;q[7]=type;}else wr16(q+6u,nl);
     memcpy(q+8u,name,nl);*changed|=1u<<i;return true;
    }
   }
   pos+=rec;
  }
 }
 return false;
}
bool ddvm_ext2_rename(ddvm_ext2_fs*f,const char*source_path,const char*destination_path){
 char sp[4097],dp[4097],sn[256],dn[256];uint32_t spi,dpi,child_no,sl,so;
 ddvm_ext2_inode sd,dd,child;uint8_t sb[2][4096],db[2][4096],child_dir[4096];
 uint32_t sm=0u,dm=0u,sphys[2]={0u,0u},dphys[2]={0u,0u};uint8_t nl;
 uint64_t spo,dpo,co;bool same;
 if(!f||!f->mounted||!f->device||
    !rename_split_path(source_path,sp,sizeof(sp),sn,sizeof(sn))||
    !rename_split_path(destination_path,dp,sizeof(dp),dn,sizeof(dn)))return false;
 nl=(uint8_t)strlen(dn);
 if(!ddvm_ext2_lookup(f,sp,&spi)||!ddvm_ext2_lookup(f,dp,&dpi)||
    !ddvm_ext2_read_inode(f,spi,&sd)||!ddvm_ext2_read_inode(f,dpi,&dd)||
    !rename_dir_layout(f,&sd)||!rename_dir_layout(f,&dd)||
    !dir_find(f,&sd,spi,sn,strlen(sn),&child_no)||!ddvm_ext2_read_inode(f,child_no,&child)||
    !rename_find_entry(f,&sd,spi,sn,(uint8_t)strlen(sn),&sl,&so))return false;
 same=spi==dpi;
 if(same&&strcmp(sn,dn)==0)return true;
 {uint32_t ignored;if(dir_find(f,&dd,dpi,dn,nl,&ignored))return false;}
 uint16_t kind=child.mode&DDVM_EXT2_MODE_TYPE;
 if(kind!=DDVM_EXT2_MODE_REG&&kind!=DDVM_EXT2_MODE_DIR)return false;
 if(!same&&kind==DDVM_EXT2_MODE_DIR){
  uint32_t walk=dpi;
  for(uint32_t depth=0u;depth<=f->inode_count;depth++){
   ddvm_ext2_inode a;uint32_t up;
   if(walk==child_no)return false;
   if(walk==DDVM_EXT2_ROOT_INODE)break;
   if(!ddvm_ext2_read_inode(f,walk,&a)||!dir_find(f,&a,walk,"..",2u,&up)||up==walk)return false;
   walk=up;if(depth==f->inode_count)return false;
  }
  if(!dir_child_parent_matches(f,child_no,spi,&child)||sd.links_count<=2u||
     dd.links_count==UINT16_MAX)return false;
 }
 for(uint32_t i=0u;i<sd.size/f->block_size;i++)
  if(!data_block(f,&sd,i,&sphys[i])||!sphys[i]||!ddvm_ext2_read_block(f,sphys[i],sb[i],sizeof(sb[i])))return false;
 if(same){memcpy(db,sb,sizeof(sb));memcpy(dphys,sphys,sizeof(sphys));}
 else for(uint32_t i=0u;i<dd.size/f->block_size;i++)
  if(!data_block(f,&dd,i,&dphys[i])||!dphys[i]||!ddvm_ext2_read_block(f,dphys[i],db[i],sizeof(db[i])))return false;
 uint8_t*entry=sb[sl]+so;wr32(entry,0u);
 if(f->feature_incompat&INCOMPAT_SUPPORTED){entry[6]=0u;entry[7]=0u;}else wr16(entry+6u,0u);
 sm|=1u<<sl;
 uint8_t type=kind==DDVM_EXT2_MODE_DIR?2u:1u;
 if(same){if(!rename_insert_entry(f,&sd,spi,child_no,dn,nl,type,sb,&sm))return false;}
 else if(!rename_insert_entry(f,&dd,dpi,child_no,dn,nl,type,db,&dm))return false;
 if(!rename_inode_offset(f,spi,&spo)||!rename_inode_offset(f,dpi,&dpo)||!rename_inode_offset(f,child_no,&co))return false;
 if(!same&&kind==DDVM_EXT2_MODE_DIR){
  uint32_t child_phys;if(!data_block(f,&child,0u,&child_phys)||!child_phys||
     !ddvm_ext2_read_block(f,child_phys,child_dir,sizeof(child_dir)))return false;
  uint16_t second=rd16(child_dir+4u);
  if(second<12u||second>=f->block_size||rd32(child_dir+second)!=spi||
     child_dir[second+8u]!='.'||child_dir[second+9u]!='.')return false;
  wr32(child_dir+second,dpi);
 }
 /* Every mapping and directory record is validated before the first write. */
 for(uint32_t i=0u;i<sd.size/f->block_size;i++)if(sm&(1u<<i))
  if(!ext2_write_bytes(f,(uint64_t)sphys[i]*f->block_size,sb[i],f->block_size))return false;
 if(!same)for(uint32_t i=0u;i<dd.size/f->block_size;i++)if(dm&(1u<<i))
  if(!ext2_write_bytes(f,(uint64_t)dphys[i]*f->block_size,db[i],f->block_size))return false;
 if(!same&&kind==DDVM_EXT2_MODE_DIR){
  uint8_t links[2];wr16(links,(uint16_t)(sd.links_count-1u));
  if(!ext2_write_bytes(f,spo+26u,links,2u))return false;
  wr16(links,(uint16_t)(dd.links_count+1u));
  if(!ext2_write_bytes(f,dpo+26u,links,2u))return false;
  uint32_t cp;if(!data_block(f,&child,0u,&cp)||!ext2_write_bytes(f,(uint64_t)cp*f->block_size,child_dir,f->block_size))return false;
 }
 (void)co;
 return true;
}



static bool delete_block_unshared(const ddvm_ext2_fs*f,uint32_t owner,uint32_t target){
 uint8_t bitmap[4096],raw[4096];
 for(uint32_t group=0u;group<f->group_count;group++){
  ddvm_ext2_group gd;uint64_t first=(uint64_t)group*f->inodes_per_group;
  uint32_t valid=f->inode_count-(uint32_t)first;
  if(valid>f->inodes_per_group)valid=f->inodes_per_group;
  if(!ddvm_ext2_read_group(f,group,&gd)||
     !ddvm_ext2_read_block(f,gd.inode_bitmap,bitmap,sizeof(bitmap)))return false;
  for(uint32_t bit=0u;bit<valid;bit++){
   uint32_t number=(uint32_t)first+bit+1u;
   if(number<=10u||number==owner||
      !(bitmap[bit/8u]&(uint8_t)(1u<<(bit%8u))))continue;
   ddvm_ext2_inode other;
   uint64_t off;
   if(!ddvm_ext2_read_inode(f,number,&other)||!rename_inode_offset(f,number,&off)||
      !ddvm_ext2_read_block(f,(uint32_t)(off/f->block_size),raw,sizeof(raw)))return false;
   uint16_t type=other.mode&DDVM_EXT2_MODE_TYPE;
   if(rd32(raw+(uint32_t)(off%f->block_size)+104u)==target)return false;
   if(type==DDVM_EXT2_MODE_SYMLINK&&other.blocks_512==0u)continue;
   for(uint32_t i=0u;i<12u;i++)if(other.block[i]==target)return false;
   for(uint32_t i=12u;i<15u;i++)
    if(other.block[i]&&indirect_tree_contains_block(f,other.block[i],i-11u,target))return false;
  }
 }
 return true;
}
bool ddvm_ext2_delete(ddvm_ext2_fs*f,const char*path){
 char parent_path[4097],name[256];uint32_t parent_no,child_no,logical,pos,child_group,child_bit;
 ddvm_ext2_inode parent,child;uint64_t parent_off,child_off;
 uint8_t parent_raw[4096],child_raw[4096],super[1024],inode_bitmap[4096],parent_dir[4096];
 uint32_t data_blocks[12],data_groups[12],data_bits[12],group_ids[12],group_counts[12],group_used=0u,data_count=0u;
 uint8_t group_bitmaps[12][4096];ddvm_ext2_group groups[12],inode_gd;
 uint32_t file_blocks,parent_phys;uint8_t name_len;
 if(!f||!f->mounted||!f->device||!rename_split_path(path,parent_path,sizeof(parent_path),name,sizeof(name)))return false;
 name_len=(uint8_t)strlen(name);
 if(!ddvm_ext2_lookup(f,parent_path,&parent_no)||!ddvm_ext2_read_inode(f,parent_no,&parent)||
    !rename_dir_layout(f,&parent)||!dir_find(f,&parent,parent_no,name,name_len,&child_no)||
    !ddvm_ext2_read_inode(f,child_no,&child)||child_no==DDVM_EXT2_ROOT_INODE||
    !rename_inode_offset(f,parent_no,&parent_off)||!rename_inode_offset(f,child_no,&child_off))return false;
 uint16_t kind=child.mode&DDVM_EXT2_MODE_TYPE;
 if((kind!=DDVM_EXT2_MODE_REG&&kind!=DDVM_EXT2_MODE_DIR)||
    (kind==DDVM_EXT2_MODE_REG&&child.links_count!=1u)||
    (kind==DDVM_EXT2_MODE_DIR&&child.links_count!=2u))return false;
 if(!ddvm_ext2_read_block(f,(uint32_t)(child_off/f->block_size),child_raw,sizeof(child_raw))||
    rd32(child_raw+(uint32_t)(child_off%f->block_size)+104u)!=0u)return false;
 for(uint32_t i=12u;i<15u;i++)if(child.block[i])return false;
 if(kind==DDVM_EXT2_MODE_DIR){
  if(!rename_dir_layout(f,&child)||!dir_child_parent_matches(f,child_no,parent_no,&child)||
     parent.links_count<=2u)return false;
  file_blocks=child.size/f->block_size;
 }else{
  file_blocks=(child.size+f->block_size-1u)/f->block_size;
  if(file_blocks>12u)return false;
 }
 if(file_blocks>12u||child.blocks_512!=(uint64_t)file_blocks*(f->block_size/512u))return false;
 for(uint32_t i=0u;i<file_blocks;i++){
  uint32_t block=child.block[i];
  if(!block||block<f->first_data_block||block>=f->block_count||
     !block_allocated(f,block)||block_is_filesystem_metadata(f,block)||
     !delete_block_unshared(f,child_no,block))return false;
  for(uint32_t j=0u;j<i;j++)if(data_blocks[j]==block)return false;
  data_blocks[i]=block;data_groups[i]=(block-f->first_data_block)/f->blocks_per_group;
  if(data_groups[i]>=f->group_count)return false;
  data_bits[i]=(uint32_t)((uint64_t)block-((uint64_t)f->first_data_block+(uint64_t)data_groups[i]*f->blocks_per_group));
  if(data_bits[i]>=f->block_size*8u)return false;
  data_count++;
 }
 if(kind==DDVM_EXT2_MODE_DIR){
  uint32_t dots=0u,dotdots=0u;uint8_t raw[4096];
  for(uint32_t i=0u;i<file_blocks;i++){
   uint32_t phys;if(!data_block(f,&child,i,&phys)||phys!=data_blocks[i]||
      !ddvm_ext2_read_block(f,phys,raw,sizeof(raw)))return false;
   for(uint32_t p=0u;p<f->block_size;){
    uint32_t ino;uint8_t nl;const uint8_t*e=raw+p;
    if(!dirent_validate(f,e,f->block_size-p,child_no,&ino,&nl))return false;
    if(ino){
     if(nl==1u&&e[8]=='.'&&ino==child_no)++dots;
     else if(nl==2u&&e[8]=='.'&&e[9]=='.'&&ino==parent_no)++dotdots;
     else return false;
    }
    p+=rd16(e+4u);
   }
  }
  if(dots!=1u||dotdots!=1u)return false;
 }
 if(!rename_find_entry(f,&parent,parent_no,name,name_len,&logical,&pos)||
    logical>=2u||!data_block(f,&parent,logical,&parent_phys)||!parent_phys||
    !ddvm_ext2_read_block(f,parent_phys,parent_dir,sizeof(parent_dir)))return false;
 uint8_t*entry=parent_dir+pos;
 if(rd32(entry)!=child_no||rd16(entry+4u)<8u)return false;
 wr32(entry,0u);
 if(f->feature_incompat&INCOMPAT_SUPPORTED){entry[6]=0u;entry[7]=0u;}else wr16(entry+6u,0u);
 child_group=(child_no-1u)/f->inodes_per_group;child_bit=(child_no-1u)%f->inodes_per_group;
 if(child_group>=f->group_count||!ddvm_ext2_read_group(f,child_group,&inode_gd)||
    inode_gd.free_inodes_count==UINT16_MAX||
    !ddvm_ext2_read_block(f,inode_gd.inode_bitmap,inode_bitmap,sizeof(inode_bitmap))||
    !(inode_bitmap[child_bit/8u]&(uint8_t)(1u<<(child_bit%8u))))return false;
 for(uint32_t i=0u;i<data_count;i++){
  uint32_t g=data_groups[i],slot=0u;
  while(slot<group_used&&group_ids[slot]!=g)slot++;
  if(slot==group_used){
   if(group_used>=12u||!ddvm_ext2_read_group(f,g,&groups[slot])||
      !ddvm_ext2_read_block(f,groups[slot].block_bitmap,group_bitmaps[slot],sizeof(group_bitmaps[slot])))return false;
   group_ids[slot]=g;group_counts[slot]=0u;group_used++;
  }
  if(!(group_bitmaps[slot][data_bits[i]/8u]&(uint8_t)(1u<<(data_bits[i]%8u)))||
     groups[slot].free_blocks_count>UINT16_MAX-data_count)return false;
  group_bitmaps[slot][data_bits[i]/8u]&=(uint8_t)~(1u<<(data_bits[i]%8u));
  group_counts[slot]++;
 }
 if(f->free_inodes_count==UINT32_MAX||f->free_blocks_count>f->block_count-data_count||
    !ddvm_ext2_read_block(f,1024u/f->block_size,parent_raw,sizeof(parent_raw)))return false;
 memcpy(super,parent_raw+(1024u%f->block_size),sizeof(super));
 uint32_t parent_links=parent.links_count;
 if(kind==DDVM_EXT2_MODE_DIR){
  if(inode_gd.used_dirs_count==0u||parent_links<=2u)return false;
  parent_links--;
 }
 /* Commit only after every affected inode, bitmap, directory record and counter is checked. */
 if(!ext2_write_bytes(f,(uint64_t)parent_phys*f->block_size,parent_dir,f->block_size))return false;
 uint8_t zero_inode[4096]={0};
 if(!ext2_write_bytes(f,child_off,zero_inode,f->inode_size))return false;
 inode_bitmap[child_bit/8u]&=(uint8_t)~(1u<<(child_bit%8u));
 if(!ext2_write_bytes(f,(uint64_t)inode_gd.inode_bitmap*f->block_size,inode_bitmap,f->block_size))return false;
 for(uint32_t i=0u;i<group_used;i++){
  uint8_t count[2];uint64_t gd_off=(uint64_t)(f->first_data_block+1u)*f->block_size+(uint64_t)group_ids[i]*GD_SIZE;
  if(!ext2_write_bytes(f,(uint64_t)groups[i].block_bitmap*f->block_size,group_bitmaps[i],f->block_size))return false;
  wr16(count,(uint16_t)(groups[i].free_blocks_count+group_counts[i]));
  if(!ext2_write_bytes(f,gd_off+12u,count,sizeof(count)))return false;
 }
 {
  uint8_t count[2];uint64_t gd_off=(uint64_t)(f->first_data_block+1u)*f->block_size+(uint64_t)child_group*GD_SIZE;
  wr16(count,(uint16_t)(inode_gd.free_inodes_count+1u));
  if(!ext2_write_bytes(f,gd_off+14u,count,sizeof(count)))return false;
  if(kind==DDVM_EXT2_MODE_DIR){
   wr16(count,(uint16_t)(inode_gd.used_dirs_count-1u));
   if(!ext2_write_bytes(f,gd_off+16u,count,sizeof(count)))return false;
   wr16(count,(uint16_t)parent_links);
   if(!ext2_write_bytes(f,parent_off+26u,count,sizeof(count)))return false;
  }
 }
 wr32(super+12u,rd32(super+12u)+data_count);
 wr32(super+16u,rd32(super+16u)+1u);
 if(!ext2_write_bytes(f,1024u,super,sizeof(super)))return false;
 f->free_blocks_count+=data_count;f->free_inodes_count++;
 return true;
}

 
bool ddvm_ext2_create_directory(ddvm_ext2_fs*f,const char*path,uint16_t permissions,uint32_t*inode_out){
 char parent_path[4097],name[256];uint8_t contents[4096]={0};
 uint32_t child_no=0u,parent_no=0u,logical=0u,position=0u;
 uint32_t parent_phys=0u,child_phys=0u,child_group=0u;
 ddvm_ext2_inode parent,child;ddvm_ext2_group child_gd;
 uint64_t parent_off,child_off,gd_off;
 uint8_t parent_inode_raw[4096],child_inode_raw[4096],parent_dir[4096],child_dir[4096];
 uint8_t count[2];
 if(inode_out)*inode_out=0u;
 if(!f||!f->mounted||!f->device||(permissions&~0777u)!=0u||
    !rename_split_path(path,parent_path,sizeof(parent_path),name,sizeof(name))||
    !ddvm_ext2_lookup(f,parent_path,&parent_no)||
    !ddvm_ext2_read_inode(f,parent_no,&parent)||
    (parent.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_DIR||
    parent.links_count==UINT16_MAX)return false;
 /* Allocate one block through the existing bounded ext2 file-creation path. */
 if(!ddvm_ext2_create_file(f,parent_path,name,permissions,contents,f->block_size,&child_no)||
    !child_no||!ddvm_ext2_read_inode(f,child_no,&child)||
    !ddvm_ext2_read_inode(f,parent_no,&parent)||
    !rename_inode_offset(f,child_no,&child_off)||
    !rename_inode_offset(f,parent_no,&parent_off)||
    !rename_find_entry(f,&parent,parent_no,name,(uint8_t)strlen(name),&logical,&position)||
    logical>=2u||!data_block(f,&parent,logical,&parent_phys)||!parent_phys||
    !data_block(f,&child,0u,&child_phys)||!child_phys||
    !ddvm_ext2_read_block(f,parent_phys,parent_dir,sizeof(parent_dir))||
    !ddvm_ext2_read_block(f,child_phys,child_dir,sizeof(child_dir))||
    !ddvm_ext2_read_block(f,(uint32_t)(child_off/f->block_size),child_inode_raw,sizeof(child_inode_raw))||
    !ddvm_ext2_read_block(f,(uint32_t)(parent_off/f->block_size),parent_inode_raw,sizeof(parent_inode_raw)))
  return false;
 child_group=(child_no-1u)/f->inodes_per_group;
 if(child_group>=f->group_count||!ddvm_ext2_read_group(f,child_group,&child_gd)||
    child_gd.used_dirs_count==UINT16_MAX||
    rd16(parent_inode_raw+(uint32_t)(parent_off%f->block_size)+26u)==UINT16_MAX)
  return false;
 uint8_t*entry=parent_dir+position;
 if(rd32(entry)!=child_no||rd16(entry+4u)<12u||
    (f->feature_incompat&INCOMPAT_SUPPORTED&&entry[7]!=1u)||
    (child.mode&DDVM_EXT2_MODE_TYPE)!=DDVM_EXT2_MODE_REG||
    child.size!=f->block_size||child.links_count!=1u||
    child.blocks_512!=f->block_size/512u)return false;
 memset(child_dir,0,f->block_size);
 wr32(child_dir,child_no);wr16(child_dir+4u,12u);
 if(f->feature_incompat&INCOMPAT_SUPPORTED){child_dir[6]=1u;child_dir[7]=2u;}
 else wr16(child_dir+6u,1u);
 child_dir[8]='.';
 wr32(child_dir+12u,parent_no);wr16(child_dir+16u,(uint16_t)(f->block_size-12u));
 if(f->feature_incompat&INCOMPAT_SUPPORTED){child_dir[18]=2u;child_dir[19]=2u;}
 else wr16(child_dir+18u,2u);
 child_dir[20]='.';child_dir[21]='.';
 if(f->feature_incompat&INCOMPAT_SUPPORTED)entry[7]=2u;
 uint8_t*inode=child_inode_raw+(uint32_t)(child_off%f->block_size);
 uint8_t*parent_inode=parent_inode_raw+(uint32_t)(parent_off%f->block_size);
 wr16(inode,(uint16_t)(DDVM_EXT2_MODE_DIR|permissions));wr16(inode+26u,2u);
 wr16(parent_inode+26u,(uint16_t)(rd16(parent_inode+26u)+1u));
 gd_off=(uint64_t)(f->first_data_block+1u)*f->block_size+(uint64_t)child_group*GD_SIZE;
 wr16(count,(uint16_t)(child_gd.used_dirs_count+1u));
 /* All target blocks and metadata have been validated before committing updates. */
 if(!ext2_write_bytes(f,(uint64_t)child_phys*f->block_size,child_dir,f->block_size)||
    !ext2_write_bytes(f,(uint64_t)parent_phys*f->block_size,parent_dir,f->block_size)||
    !ext2_write_bytes(f,child_off,inode,f->inode_size)||
    !ext2_write_bytes(f,parent_off+26u,parent_inode+26u,2u)||
    !ext2_write_bytes(f,gd_off+16u,count,sizeof(count)))return false;
 if(inode_out)*inode_out=child_no;
 return true;
}
