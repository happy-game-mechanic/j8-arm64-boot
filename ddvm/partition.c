#include "partition.h"
#include <string.h>
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
bool ddvm_mbr_find_linux_partition(const ddvm_block_device *d,
                                   uint32_t *first_out, uint32_t *count_out) {
    uint8_t sector[DDVM_BLOCK_SECTOR_SIZE];
    uint32_t starts[4], counts[4];
    int selected = -1;
    if (!d || !d->initialized || !first_out || !count_out ||
        d->sector_count < 2u || !ddvm_block_read(d, 0u, 1u, sector) ||
        sector[510] != 0x55u || sector[511] != 0xaau)
        return false;
    for (unsigned i = 0; i < 4u; ++i) {
        const uint8_t *e = sector + 446u + i * 16u;
        const uint8_t boot = e[0], type = e[4];
        const uint32_t first = le32(e + 8u), count = le32(e + 12u);
        if (boot != 0u && boot != 0x80u) return false;
        if (type == 0u) {
            if (first != 0u || count != 0u) return false;
            starts[i] = counts[i] = 0u;
            continue;
        }
        if (count == 0u || first == 0u ||
            (uint64_t)first + count > d->sector_count)
            return false;
        if (type == 0xeeu || type == 0x05u || type == 0x0fu || type == 0x85u)
            return false;
        starts[i] = first;
        counts[i] = count;
        if (type == DDVM_MBR_PARTITION_LINUX) {
            if (selected >= 0) return false;
            selected = (int)i;
        }
    }
    for (unsigned i = 0; i < 4u; ++i) {
        if (!counts[i]) continue;
        for (unsigned j = i + 1u; j < 4u; ++j) {
            if (counts[j] &&
                (uint64_t)starts[i] < (uint64_t)starts[j] + counts[j] &&
                (uint64_t)starts[j] < (uint64_t)starts[i] + counts[i])
                return false;
        }
    }
    if (selected < 0) return false;
    *first_out = starts[(unsigned)selected];
    *count_out = counts[(unsigned)selected];
    return true;
}
