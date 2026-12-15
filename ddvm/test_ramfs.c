#include "ramfs.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>
int main(void) {
    ddvm_ramfs fs;
    uint32_t fields[5], inode=0u;
    char listing[128], data[32];
    size_t count=0u;
    ddvm_ramfs_init(&fs);
    assert(ddvm_ramfs_path("/tmp"));
    assert(!ddvm_ramfs_path("/tmpx"));
    assert(ddvm_ramfs_stat(&fs,"/tmp",fields));
    assert(fields[1]==0040755u);
    assert(!ddvm_ramfs_stat(&fs,"/tmp/empty",fields));
    assert(ddvm_ramfs_create(&fs,"/tmp/logs",true,&inode));
    assert(ddvm_ramfs_create(&fs,"/tmp/logs/session.txt",false,&inode));
    assert(ddvm_ramfs_write(&fs,"/tmp/logs/session.txt",0u,"volatile",8u,&count));
    assert(count==8u);
    memset(data,0,sizeof(data));
    assert(ddvm_ramfs_read(&fs,"/tmp/logs/session.txt",0u,data,sizeof(data),&count));
    assert(count==8u && memcmp(data,"volatile",8u)==0);
    assert(ddvm_ramfs_list(&fs,"/tmp/logs",listing,sizeof(listing),&count));
    assert(count==12u && memcmp(listing,"session.txt\n",12u)==0);
    assert(ddvm_ramfs_rename(&fs,"/tmp/logs/session.txt","/tmp/logs/renamed.txt"));
    assert(ddvm_ramfs_stat(&fs,"/tmp/logs/renamed.txt",fields));
    assert(ddvm_ramfs_delete(&fs,"/tmp/logs/renamed.txt"));
    assert(ddvm_ramfs_delete(&fs,"/tmp/logs"));
    assert(!ddvm_ramfs_create(&fs,"/doc/not-allowed",false,&inode));
    ddvm_ramfs_init(&fs);
    assert(!ddvm_ramfs_stat(&fs,"/tmp/logs",fields));
    assert(ddvm_ramfs_stat(&fs,"/tmp",fields));
    return 0;
}
