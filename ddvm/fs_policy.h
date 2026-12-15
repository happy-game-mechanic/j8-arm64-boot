#ifndef DDVM_FS_POLICY_H
#define DDVM_FS_POLICY_H

#include <stdbool.h>

typedef enum {
    DDVM_FS_ACCESS_READ = 0,
    DDVM_FS_ACCESS_EXECUTE,
    DDVM_FS_ACCESS_CREATE_FILE,
    DDVM_FS_ACCESS_CREATE_DIRECTORY,
    DDVM_FS_ACCESS_MODIFY_FILE,
    DDVM_FS_ACCESS_RENAME,
    DDVM_FS_ACCESS_DELETE
} ddvm_fs_access;

/* Paths must be canonical absolute paths. /tmp remains the RAMFS exception. */
bool ddvm_fs_policy_allows(const char *path, ddvm_fs_access access);
bool ddvm_fs_policy_can_rename(const char *source, const char *destination);
bool ddvm_fs_policy_is_protected(const char *path);
bool ddvm_fs_policy_execution_allowed(const char *path);

#endif
