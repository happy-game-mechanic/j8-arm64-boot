#ifndef DDVM_BLOCKDEV_H
#define DDVM_BLOCKDEV_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define DDVM_BLOCK_SECTOR_SIZE 512u
/* Backing bytes are caller-owned and must outlive the device. */
typedef struct {
    uint8_t *storage;
    size_t storage_size;
    uint32_t sector_count;
    bool initialized;
} ddvm_block_device;
bool ddvm_block_device_init(ddvm_block_device *, void *, size_t);
bool ddvm_block_read(const ddvm_block_device *, uint32_t, uint32_t, void *);
bool ddvm_block_write(ddvm_block_device *, uint32_t, uint32_t, const void *);
#endif
