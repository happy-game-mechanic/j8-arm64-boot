#ifndef DDVM_RAMFS_H
#define DDVM_RAMFS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define DDVM_RAMFS_ENTRIES 32u
#define DDVM_RAMFS_PATH 256u
#define DDVM_RAMFS_DATA 1024u
typedef struct { char path[DDVM_RAMFS_PATH]; uint8_t data[DDVM_RAMFS_DATA]; uint32_t size; uint16_t mode,links; bool used; } ddvm_ramfs_entry;
typedef struct { ddvm_ramfs_entry entries[DDVM_RAMFS_ENTRIES]; bool initialized; } ddvm_ramfs;
void ddvm_ramfs_init(ddvm_ramfs *fs);
bool ddvm_ramfs_path(const char *path);
bool ddvm_ramfs_stat(ddvm_ramfs *fs,const char *path,uint32_t fields[5]);
bool ddvm_ramfs_read(ddvm_ramfs *fs,const char *path,uint32_t offset,void *out,size_t length,size_t *count);
bool ddvm_ramfs_list(ddvm_ramfs *fs,const char *path,char *out,size_t cap,size_t *count);
bool ddvm_ramfs_create(ddvm_ramfs *fs,const char *path,bool directory,uint32_t *inode);
bool ddvm_ramfs_write(ddvm_ramfs *fs,const char *path,uint32_t offset,const void *data,size_t length,size_t *count);
bool ddvm_ramfs_rename(ddvm_ramfs *fs,const char *old_path,const char *new_path);
bool ddvm_ramfs_delete(ddvm_ramfs *fs,const char *path);
#endif
