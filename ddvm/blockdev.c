#include "blockdev.h"
#include <string.h>
bool ddvm_block_device_init(ddvm_block_device *device, void *storage, size_t storage_size) {
    if (!device || !storage || storage_size < DDVM_BLOCK_SECTOR_SIZE ||
        storage_size % DDVM_BLOCK_SECTOR_SIZE != 0u ||
        storage_size / DDVM_BLOCK_SECTOR_SIZE > UINT32_MAX) return false;
    memset(device, 0, sizeof(*device));
    device->storage = (uint8_t *)storage;
    device->storage_size = storage_size;
    device->capacity_bytes = storage_size;
    device->sector_count = (uint32_t)(storage_size / DDVM_BLOCK_SECTOR_SIZE);
    device->initialized = true;
    return true;
}
bool ddvm_block_device_init_reader(ddvm_block_device *device, uint32_t sector_count,
                                   void *context, ddvm_block_read_fn read_fn) {
    if (!device || sector_count == 0u || !context || !read_fn) return false;
    memset(device, 0, sizeof(*device));
    device->storage_size = 0u;
    device->capacity_bytes = (uint64_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    device->sector_count = sector_count;
    device->read_context = context;
    device->read_fn = read_fn;
    device->initialized = true;
    return true;
}
bool ddvm_block_device_init_rw(ddvm_block_device *device, uint32_t sector_count,
                               void *context, ddvm_block_read_fn read_fn,
                               ddvm_block_write_fn write_fn) {
    if (!device || sector_count == 0u || !context || !read_fn || !write_fn) return false;
    memset(device, 0, sizeof(*device));
    device->capacity_bytes = (uint64_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    device->sector_count = sector_count;
    device->read_context = context;
    device->read_fn = read_fn;
    device->write_context = context;
    device->write_fn = write_fn;
    device->initialized = true;
    return true;
}
bool ddvm_block_device_init_view(ddvm_block_device *view, ddvm_block_device *parent,
                                 uint32_t first_sector, uint32_t sector_count) {
    if (!view || !parent || !parent->initialized || sector_count == 0u ||
        (uint64_t)first_sector + sector_count > parent->sector_count) return false;
    memset(view, 0, sizeof(*view));
    view->storage_size = 0u;
    view->capacity_bytes = (uint64_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    view->sector_count = sector_count;
    view->parent = parent;
    view->parent_first_sector = first_sector;
    view->initialized = true;
    return true;
}
static bool valid_range(const ddvm_block_device *device, uint32_t first_sector,
                        uint32_t sector_count, const void *buffer) {
    return device && device->initialized && buffer && sector_count != 0u &&
           (uint64_t)first_sector + sector_count <= device->sector_count;
}
bool ddvm_block_read(const ddvm_block_device *device, uint32_t first_sector,
                     uint32_t sector_count, void *destination) {
    if (!valid_range(device, first_sector, sector_count, destination)) return false;
    if (device->parent)
        return ddvm_block_read(device->parent,
            device->parent_first_sector + first_sector, sector_count, destination);
    if (device->read_fn) {
        if (sector_count > DDVM_BLOCK_MAX_CALLBACK_SECTORS) return false;
        return device->read_fn(device->read_context, first_sector,
                               sector_count, destination);
    }
    if (!device->storage) return false;
    const size_t offset = (size_t)first_sector * DDVM_BLOCK_SECTOR_SIZE;
    const size_t length = (size_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    memmove(destination, device->storage + offset, length);
    return true;
}
bool ddvm_block_write(ddvm_block_device *device, uint32_t first_sector,
                      uint32_t sector_count, const void *source) {
    if (!valid_range(device, first_sector, sector_count, source)) return false;
    if (device->parent)
        return ddvm_block_write(device->parent,
            device->parent_first_sector + first_sector, sector_count, source);
    if (device->write_fn) {
        if (sector_count > DDVM_BLOCK_MAX_CALLBACK_SECTORS) return false;
        return device->write_fn(device->write_context, first_sector,
                                sector_count, source);
    }
    if (device->read_fn || !device->storage) return false;
    const size_t offset = (size_t)first_sector * DDVM_BLOCK_SECTOR_SIZE;
    const size_t length = (size_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    memmove(device->storage + offset, source, length);
    return true;
}
