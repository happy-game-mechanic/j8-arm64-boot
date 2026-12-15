#include "fs_policy.h"

#include <stddef.h>
#include <string.h>

#define DDVM_FS_PATH_MAX 255u

static bool canonical_path(const char *path) {
    size_t length;
    if (!path || path[0] != '/') return false;
    length = strlen(path);
    if (length == 0u || length > DDVM_FS_PATH_MAX) return false;
    if (length > 1u && path[length - 1u] == '/') return false;
    for (size_t i = 0u; i < length; ++i) {
        if (path[i] == '\\') return false;
        if (path[i] == '/' && i + 1u < length && path[i + 1u] == '/') return false;
        if (path[i] == '.' && (i == 0u || path[i - 1u] == '/') &&
            (path[i + 1u] == '/' || path[i + 1u] == '\0')) return false;
        if (path[i] == '.' && path[i + 1u] == '.' &&
            (i == 0u || path[i - 1u] == '/') &&
            (path[i + 2u] == '/' || path[i + 2u] == '\0')) return false;
    }
    return true;
}

static bool within(const char *path, const char *root) {
    const size_t n = strlen(root);
    return strncmp(path, root, n) == 0 &&
           (path[n] == '\0' || path[n] == '/');
}

static bool in_tmp(const char *path) {
    return within(path, "/tmp");
}

static bool writable_tree(const char *path) {
    static const char *const roots[] = {
        "/doc", "/resources", "/sourcecode", "/debug", "/script", "/www"
    };
    for (size_t i = 0u; i < sizeof(roots) / sizeof(roots[0]); ++i)
        if (within(path, roots[i])) return true;
    return false;
}

bool ddvm_fs_policy_is_protected(const char *path) {
    static const char *const protected_paths[] = {
        "/", "/doc", "/log", "/conf", "/resources", "/sourcecode",
        "/sourcecode/API", "/script", "/device", "/dynamic", "/host",
        "/network", "/debug", "/www", "/www/web", "/www/cgi", "/www/mail"
    };
    if (!canonical_path(path)) return true;
    for (size_t i = 0u; i < sizeof(protected_paths) / sizeof(protected_paths[0]); ++i)
        if (strcmp(path, protected_paths[i]) == 0) return true;
    return false;
}

bool ddvm_fs_policy_execution_allowed(const char *path) {
    if (!canonical_path(path) || strcmp(path, "/") == 0 || in_tmp(path))
        return false;
    /* Explicit executable subtrees override the broader /www read/write tree. */
    if (within(path, "/debug") || within(path, "/script") ||
        within(path, "/www/cgi")) return true;
    /* All other preset trees, including /www/web and /www/mail, deny execution. */
    return false;
}

static bool parent_path(const char *path, char *parent, size_t capacity) {
    size_t length;
    if (!canonical_path(path) || strcmp(path, "/") == 0) return false;
    length = strlen(path);
    while (length > 0u && path[length - 1u] != '/') --length;
    if (length == 0u) return false;
    if (length == 1u) {
        if (capacity < 2u) return false;
        parent[0] = '/'; parent[1] = '\0';
        return true;
    }
    if (length >= capacity) return false;
    memcpy(parent, path, length - 1u);
    parent[length - 1u] = '\0';
    return true;
}

static bool parent_is_writable(const char *path) {
    char parent[DDVM_FS_PATH_MAX + 1u];
    if (!parent_path(path, parent, sizeof(parent))) return false;
    return in_tmp(parent) || writable_tree(parent);
}

bool ddvm_fs_policy_allows(const char *path, ddvm_fs_access access) {
    if (!canonical_path(path)) return false;
    if (access == DDVM_FS_ACCESS_READ) return true;
    if (access == DDVM_FS_ACCESS_EXECUTE)
        return ddvm_fs_policy_execution_allowed(path);
    if (access == DDVM_FS_ACCESS_CREATE_FILE ||
        access == DDVM_FS_ACCESS_CREATE_DIRECTORY)
        return parent_is_writable(path);
    if (access == DDVM_FS_ACCESS_MODIFY_FILE)
        return in_tmp(path) || writable_tree(path);
    if (access == DDVM_FS_ACCESS_DELETE)
        return !ddvm_fs_policy_is_protected(path) && parent_is_writable(path);
    if (access == DDVM_FS_ACCESS_RENAME)
        return !ddvm_fs_policy_is_protected(path) && parent_is_writable(path);
    return false;
}

bool ddvm_fs_policy_can_rename(const char *source, const char *destination) {
    return ddvm_fs_policy_allows(source, DDVM_FS_ACCESS_RENAME) &&
           ddvm_fs_policy_allows(destination, DDVM_FS_ACCESS_CREATE_FILE);
}
