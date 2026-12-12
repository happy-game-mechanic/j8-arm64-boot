#include "blockdev.h"
#include <string.h>
bool ddvm_block_device_init(ddvm_block_device *device, void *storage, size_t storage_size) {
    if (!device || !storage || storage_size < DDVM_BLOCK_SECTOR_SIZE ||
        storage_size % DDVM_BLOCK_SECTOR_SIZE != 0u ||
        storage_size / DDVM_BLOCK_SECTOR_SIZE > UINT32_MAX) return false;
    device->storage = (uint8_t *)storage;
    device->storage_size = storage_size;
    device->sector_count = (uint32_t)(storage_size / DDVM_BLOCK_SECTOR_SIZE);
    device->initialized = true;
    return true;
}
static bool valid_range(const ddvm_block_device *device, uint32_t first_sector,
                        uint32_t sector_count, const void *buffer) {
    return device && device->initialized && device->storage && buffer &&
           sector_count != 0u &&
           (uint64_t)first_sector + sector_count <= device->sector_count;
}
bool ddvm_block_read(const ddvm_block_device *device, uint32_t first_sector,
                     uint32_t sector_count, void *destination) {
    if (!valid_range(device, first_sector, sector_count, destination)) return false;
    const size_t offset = (size_t)first_sector * DDVM_BLOCK_SECTOR_SIZE;
    const size_t length = (size_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    memmove(destination, device->storage + offset, length);
    return true;
}
bool ddvm_block_write(ddvm_block_device *device, uint32_t first_sector,
                      uint32_t sector_count, const void *source) {
    if (!valid_range(device, first_sector, sector_count, source)) return false;
    const size_t offset = (size_t)first_sector * DDVM_BLOCK_SECTOR_SIZE;
    const size_t length = (size_t)sector_count * DDVM_BLOCK_SECTOR_SIZE;
    memmove(device->storage + offset, source, length);
    return true;
}
