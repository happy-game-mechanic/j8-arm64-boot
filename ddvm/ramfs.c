#include "ramfs.h"
#include <string.h>

bool ddvm_ramfs_path(const char *path) {
    return path && path[0] == '/' && path[1] == 't' && path[2] == 'm' &&
           path[3] == 'p' && (path[4] == '/' || path[4] == '\0');
}

static int lookup(ddvm_ramfs *fs, const char *path) {
    for (unsigned i = 0; i < DDVM_RAMFS_ENTRIES; ++i) {
        if (fs->entries[i].used && strcmp(fs->entries[i].path, path) == 0)
            return (int)i;
    }
    return -1;
}

static bool parent_exists(ddvm_ramfs *fs, const char *path) {
    char parent[DDVM_RAMFS_PATH];
    size_t slash = strlen(path);
    while (slash > 1 && path[slash - 1] != '/') --slash;
    if (slash <= 1) {
        strcpy(parent, "/tmp");
    } else {
        memcpy(parent, path, slash - 1);
        parent[slash - 1] = '\0';
    }
    const int index = lookup(fs, parent);
    return index >= 0 &&
           (fs->entries[index].mode & 0170000u) == 0040000u;
}

void ddvm_ramfs_init(ddvm_ramfs *fs) {
    if (!fs) return;
    memset(fs, 0, sizeof(*fs));
    strcpy(fs->entries[0].path, "/tmp");
    fs->entries[0].mode = 0040755u;
    fs->entries[0].links = 2u;
    fs->entries[0].used = true;
    fs->initialized = true;
}

bool ddvm_ramfs_stat(ddvm_ramfs *fs, const char *path, uint32_t fields[5]) {
    if (!fs || !fs->initialized || !ddvm_ramfs_path(path) || !fields)
        return false;
    const int index = lookup(fs, path);
    if (index < 0) return false;
    const ddvm_ramfs_entry *entry = &fs->entries[index];
    fields[0] = (uint32_t)index + 1u;
    fields[1] = entry->mode;
    fields[2] = entry->size;
    fields[3] = entry->links;
    fields[4] = (entry->size + 511u) / 512u;
    return true;
}

bool ddvm_ramfs_read(ddvm_ramfs *fs, const char *path, uint32_t offset,
                     void *out, size_t length, size_t *count) {
    if (count) *count = 0u;
    if (!fs || !fs->initialized || !ddvm_ramfs_path(path) ||
        (!out && length)) return false;
    const int index = lookup(fs, path);
    if (index < 0 ||
        (fs->entries[index].mode & 0170000u) != 0100000u) return false;
    if (offset >= fs->entries[index].size) return true;
    size_t amount = fs->entries[index].size - offset;
    if (amount > length) amount = length;
    if (amount) memcpy(out, fs->entries[index].data + offset, amount);
    if (count) *count = amount;
    return true;
}

bool ddvm_ramfs_list(ddvm_ramfs *fs, const char *path, char *out,
                     size_t capacity, size_t *count) {
    if (count) *count = 0u;
    if (!fs || !fs->initialized || !ddvm_ramfs_path(path) || !out)
        return false;
    const int directory = lookup(fs, path);
    if (directory < 0 ||
        (fs->entries[directory].mode & 0170000u) != 0040000u) return false;
    const size_t prefix = strlen(path);
    size_t used = 0u;
    for (unsigned i = 0; i < DDVM_RAMFS_ENTRIES; ++i) {
        if (!fs->entries[i].used || i == (unsigned)directory) continue;
        const char *child = fs->entries[i].path;
        if (strncmp(child, path, prefix) != 0 || child[prefix] != '/')
            continue;
        const char *name = child + prefix + 1u;
        if (!*name || strchr(name, '/')) continue;
        const size_t length = strlen(name);
        if (used + length + 1u > capacity) return false;
        memcpy(out + used, name, length);
        used += length;
        out[used++] = '\n';
    }
    if (count) *count = used;
    return true;
}

bool ddvm_ramfs_create(ddvm_ramfs *fs, const char *path, bool directory,
                       uint32_t *inode) {
    if (!fs || !fs->initialized || !ddvm_ramfs_path(path) ||
        strcmp(path, "/tmp") == 0 || lookup(fs, path) >= 0 ||
        !parent_exists(fs, path)) return false;
    int slot = -1;
    for (unsigned i = 0; i < DDVM_RAMFS_ENTRIES; ++i) {
        if (!fs->entries[i].used) { slot = (int)i; break; }
    }
    if (slot < 0) return false;
    ddvm_ramfs_entry *entry = &fs->entries[slot];
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->path, path);
    entry->mode = (uint16_t)((directory ? 0040000u : 0100000u) |
                             (directory ? 0755u : 0644u));
    entry->links = directory ? 2u : 1u;
    entry->used = true;
    if (inode) *inode = (uint32_t)slot + 1u;
    return true;
}

bool ddvm_ramfs_write(ddvm_ramfs *fs, const char *path, uint32_t offset,
                      const void *data, size_t length, size_t *count) {
    if (count) *count = 0u;
    if (!fs || !fs->initialized || !ddvm_ramfs_path(path) ||
        (!data && length)) return false;
    const int index = lookup(fs, path);
    if (index < 0 ||
        (fs->entries[index].mode & 0170000u) != 0100000u ||
        offset > DDVM_RAMFS_DATA || length > DDVM_RAMFS_DATA - offset)
        return false;
    if (length) memcpy(fs->entries[index].data + offset, data, length);
    if (offset + length > fs->entries[index].size)
        fs->entries[index].size = (uint32_t)(offset + length);
    if (count) *count = length;
    return true;
}

bool ddvm_ramfs_rename(ddvm_ramfs *fs, const char *old_path,
                       const char *new_path) {
    if (!fs || !ddvm_ramfs_path(old_path) || !ddvm_ramfs_path(new_path) ||
        strcmp(old_path, "/tmp") == 0 || lookup(fs, old_path) < 0 ||
        lookup(fs, new_path) >= 0 || !parent_exists(fs, new_path))
        return false;
    const int index = lookup(fs, old_path);
    if ((fs->entries[index].mode & 0170000u) == 0040000u) return false;
    strcpy(fs->entries[index].path, new_path);
    return true;
}

bool ddvm_ramfs_delete(ddvm_ramfs *fs, const char *path) {
    if (!fs || !ddvm_ramfs_path(path) || strcmp(path, "/tmp") == 0)
        return false;
    const int index = lookup(fs, path);
    if (index < 0) return false;
    if ((fs->entries[index].mode & 0170000u) == 0040000u) {
        const size_t length = strlen(path);
        for (unsigned i = 0; i < DDVM_RAMFS_ENTRIES; ++i) {
            if (fs->entries[i].used &&
                strncmp(fs->entries[i].path, path, length) == 0 &&
                fs->entries[i].path[length] == '/') return false;
        }
    }
    memset(&fs->entries[index], 0, sizeof(fs->entries[index]));
    return true;
}
