#include "ext2.h"
#include <string.h>
#define SB_SIZE 1024u
#define GD_SIZE 32u
#define COMPAT_JOURNAL 0x0004u
#define INCOMPAT_SUPPORTED 0x0002u
#define RO_SUPPORTED 0x0007u
static uint16_t rd16(const uint8_t*p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static uint32_t rd32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
bool ddvm_ext2_read_block(const ddvm_ext2_fs*f,uint32_t b,void*out,size_t n){
 if(!f||!f->mounted||!f->device||!out||n<f->block_size||b>=f->block_count)return false;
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
 return out->block_bitmap>=f->first_data_block&&out->block_bitmap<f->block_count&&
 out->inode_bitmap>=f->first_data_block&&out->inode_bitmap<f->block_count&&
 out->inode_table>=f->first_data_block&&out->inode_table<f->block_count;
}
bool ddvm_ext2_mount(ddvm_ext2_fs*f,const ddvm_block_device*d){
 uint8_t s[SB_SIZE];ddvm_ext2_fs c;uint32_t log,rev;uint64_t bg,ig,gtb,gtbl;
 if(!f||!d||!d->initialized||d->sector_count<4u||
 !ddvm_block_read(d,2u,2u,s)||rd16(s+56)!=DDVM_EXT2_SUPER_MAGIC)return false;
 memset(&c,0,sizeof(c));c.inode_count=rd32(s);c.block_count=rd32(s+4);
 c.reserved_blocks_count=rd32(s+8);c.free_blocks_count=rd32(s+12);
 c.free_inodes_count=rd32(s+16);c.first_data_block=rd32(s+20);log=rd32(s+24);
 c.blocks_per_group=rd32(s+32);c.inodes_per_group=rd32(s+40);rev=rd32(s+76);
 if(rev>1u)return false;
 c.inode_size=rev?rd16(s+88):128u;c.feature_compat=rev?rd32(s+92):0;
 c.feature_incompat=rev?rd32(s+96):0;c.feature_ro_compat=rev?rd32(s+100):0;
 if(log>2u||!c.inode_count||!c.block_count||!c.blocks_per_group||!c.inodes_per_group||
 c.inode_size<128u||c.inode_size>(1024u<<log)||(c.inode_size&(c.inode_size-1u))||
 c.reserved_blocks_count>c.block_count||c.free_blocks_count>c.block_count||
 c.free_inodes_count>c.inode_count||(c.feature_compat&COMPAT_JOURNAL)||
 (c.feature_incompat&~INCOMPAT_SUPPORTED)||(c.feature_ro_compat&~RO_SUPPORTED))return false;
 c.block_size=1024u<<log;
 if((c.block_size==1024u&&c.first_data_block!=1u)||(c.block_size!=1024u&&c.first_data_block!=0u)||
 (uint64_t)c.block_count*(c.block_size/512u)>d->sector_count)return false;
 bg=((uint64_t)c.block_count-c.first_data_block+c.blocks_per_group-1u)/c.blocks_per_group;
 ig=((uint64_t)c.inode_count+c.inodes_per_group-1u)/c.inodes_per_group;
 if(!bg||bg>UINT32_MAX||ig>bg||c.blocks_per_group>c.block_size*8u||
 c.inodes_per_group>c.block_size*8u)return false;
 c.group_count=(uint32_t)bg;gtb=bg*GD_SIZE;gtbl=(gtb+c.block_size-1u)/c.block_size;
 if((uint64_t)c.first_data_block+1u+gtbl>c.block_count)return false;
 c.device=d;c.mounted=true;
 {ddvm_ext2_group first;if(!ddvm_ext2_read_group(&c,0,&first))return false;}
 *f=c;return true;
}
