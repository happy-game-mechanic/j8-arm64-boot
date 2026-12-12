#ifndef DDVM_EXT2_H
#define DDVM_EXT2_H
#include "blockdev.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define DDVM_EXT2_SUPER_MAGIC 0xef53u
typedef struct { uint32_t block_bitmap,inode_bitmap,inode_table; uint16_t free_blocks_count,free_inodes_count,used_dirs_count; } ddvm_ext2_group;
typedef struct {
 const ddvm_block_device *device;
 uint32_t inode_count,block_count,reserved_blocks_count,free_blocks_count,free_inodes_count;
 uint32_t first_data_block,blocks_per_group,inodes_per_group,group_count,block_size;
 uint16_t inode_size;
 uint32_t feature_compat,feature_incompat,feature_ro_compat;
 bool mounted;
} ddvm_ext2_fs;
bool ddvm_ext2_mount(ddvm_ext2_fs *,const ddvm_block_device *);
bool ddvm_ext2_read_block(const ddvm_ext2_fs *,uint32_t,void *,size_t);
bool ddvm_ext2_read_group(const ddvm_ext2_fs *,uint32_t,ddvm_ext2_group *);
#endif
