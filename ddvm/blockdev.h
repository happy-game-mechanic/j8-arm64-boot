#ifndef DDVM_BLOCKDEV_H
#define DDVM_BLOCKDEV_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define DDVM_BLOCK_SECTOR_SIZE 512u
typedef bool (*ddvm_block_read_fn)(void *context, uint32_t first_sector,
                                   uint32_t sector_count, void *destination);
typedef bool (*ddvm_block_write_fn)(void *context, uint32_t first_sector,
                                    uint32_t sector_count, const void *source);
#define DDVM_BLOCK_MAX_CALLBACK_SECTORS 32u
typedef struct ddvm_block_device {
    uint8_t *storage;
    size_t storage_size;
    uint64_t capacity_bytes;
    uint32_t sector_count;
    bool initialized;
    ddvm_block_read_fn read_fn;
    void *read_context;
    ddvm_block_write_fn write_fn;
    void *write_context;
    struct ddvm_block_device *parent;
    uint32_t parent_first_sector;
} ddvm_block_device;
/* Backing bytes are caller-owned and must outlive the device. */
bool ddvm_block_device_init(ddvm_block_device *, void *, size_t);
/* Callback-backed readers retain the existing read-only contract. */
bool ddvm_block_device_init_reader(ddvm_block_device *, uint32_t,
                                   void *, ddvm_block_read_fn);
/* Read/write callbacks share a caller-owned context and are limited to 32 sectors per call. */
bool ddvm_block_device_init_rw(ddvm_block_device *, uint32_t, void *,
                               ddvm_block_read_fn, ddvm_block_write_fn);
/* A partition view translates reads to its parent without copying disk data. */
bool ddvm_block_device_init_view(ddvm_block_device *, ddvm_block_device *,
                                 uint32_t, uint32_t);
bool ddvm_block_read(const ddvm_block_device *, uint32_t, uint32_t, void *);
bool ddvm_block_write(ddvm_block_device *, uint32_t, uint32_t, const void *);
#endif
