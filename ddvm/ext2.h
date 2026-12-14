#ifndef DDVM_EXT2_H
#define DDVM_EXT2_H
#include "blockdev.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define DDVM_EXT2_SUPER_MAGIC 0xef53u
#define DDVM_EXT2_ROOT_INODE 2u
#define DDVM_EXT2_MODE_TYPE 0170000u
#define DDVM_EXT2_MODE_REG 0100000u
#define DDVM_EXT2_MODE_DIR 0040000u
#define DDVM_EXT2_MODE_SYMLINK 0120000u
typedef struct { uint32_t block_bitmap,inode_bitmap,inode_table; uint16_t free_blocks_count,free_inodes_count,used_dirs_count; } ddvm_ext2_group;
typedef struct {
 ddvm_block_device *device;
 uint32_t inode_count,block_count,reserved_blocks_count,free_blocks_count,free_inodes_count;
 uint32_t first_data_block,blocks_per_group,inodes_per_group,group_count,block_size;
 uint16_t inode_size;
 uint32_t feature_compat,feature_incompat,feature_ro_compat;
 bool mounted;
} ddvm_ext2_fs;
typedef struct {
 uint16_t mode,links_count;
 uint32_t size,blocks_512;
 uint32_t block[15];
} ddvm_ext2_inode;
bool ddvm_ext2_mount(ddvm_ext2_fs *,ddvm_block_device *);
bool ddvm_ext2_read_block(const ddvm_ext2_fs *,uint32_t,void *,size_t);
bool ddvm_ext2_read_group(const ddvm_ext2_fs *,uint32_t,ddvm_ext2_group *);
bool ddvm_ext2_read_inode(const ddvm_ext2_fs *,uint32_t,ddvm_ext2_inode *);
bool ddvm_ext2_read_file(const ddvm_ext2_fs *,const ddvm_ext2_inode *,uint32_t,void *,size_t,size_t *);
bool ddvm_ext2_write_file(ddvm_ext2_fs *,uint32_t,uint32_t,const void *,size_t,size_t *);
bool ddvm_ext2_rename(ddvm_ext2_fs *,const char *,const char *);
bool ddvm_ext2_delete(ddvm_ext2_fs *,const char *);
bool ddvm_ext2_create_file(ddvm_ext2_fs *,const char *,const char *,uint16_t,const void *,size_t,uint32_t *);
bool ddvm_ext2_create_directory(ddvm_ext2_fs *,const char *,uint16_t,uint32_t *);
bool ddvm_ext2_lookup(const ddvm_ext2_fs *,const char *,uint32_t *);
bool ddvm_ext2_read_path(const ddvm_ext2_fs *,const char *,uint32_t,void *,size_t,size_t *);
bool ddvm_ext2_list_path(const ddvm_ext2_fs *,const char *,char *,size_t,size_t *);
#endif
