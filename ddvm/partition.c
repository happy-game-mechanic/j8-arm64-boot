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

static uint64_t le64(const uint8_t *p) {
    return (uint64_t)le32(p) | ((uint64_t)le32(p + 4u) << 32);
}
static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8u; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)-(int32_t)(crc & 1u));
    }
    return crc;
}
static bool gpt_name_valid(const uint8_t *name) {
    bool terminated = false;
    for (unsigned i = 0; i < 36u; ++i) {
        const uint16_t ch = (uint16_t)name[i * 2u] |
                            ((uint16_t)name[i * 2u + 1u] << 8);
        if (terminated) {
            if (ch != 0u) return false;
            continue;
        }
        if (ch == 0u) {
            terminated = true;
        } else if (ch >= 0xd800u && ch <= 0xdbffu) {
            if (++i >= 36u) return false;
            const uint16_t low = (uint16_t)name[i * 2u] |
                                 ((uint16_t)name[i * 2u + 1u] << 8);
            if (low < 0xdc00u || low > 0xdfffu) return false;
        } else if (ch >= 0xdc00u && ch <= 0xdfffu) {
            return false;
        }
    }
    return true;
}

static bool bytes_zero(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) if (p[i] != 0u) return false;
    return true;
}

static bool protective_mbr_valid(const ddvm_block_device *d) {
    uint8_t sector[DDVM_BLOCK_SECTOR_SIZE];
    const uint8_t *entry;
    const uint64_t remaining = (uint64_t)d->sector_count - 1u;
    const uint32_t expected_count = remaining > UINT32_MAX
                                  ? UINT32_MAX : (uint32_t)remaining;
    if (!ddvm_block_read(d, 0u, 1u, sector) ||
        sector[510] != 0x55u || sector[511] != 0xaau)
        return false;
    entry = sector + 446u;
    if (entry[0] != 0u || entry[4] != 0xeeu ||
        le32(entry + 8u) != 1u || le32(entry + 12u) != expected_count)
        return false;
    for (unsigned i = 1u; i < 4u; ++i) {
        const uint8_t *other = sector + 446u + i * 16u;
        for (unsigned j = 0u; j < 16u; ++j)
            if (other[j] != 0u) return false;
    }
    return true;
}


static bool backup_gpt_valid(const ddvm_block_device *d, uint64_t backup_lba,
                             uint64_t first_usable, uint64_t last_usable,
                             const uint8_t *disk_guid, uint32_t entry_count,
                             uint32_t entry_size, uint32_t expected_entries_crc,
                             uint32_t primary_header_size,
                             uint64_t primary_entries_lba, uint64_t array_bytes,
                             uint64_t array_sectors) {
    uint8_t header[DDVM_BLOCK_SECTOR_SIZE], copy[DDVM_BLOCK_SECTOR_SIZE];
    uint8_t sector[DDVM_BLOCK_SECTOR_SIZE], primary_sector[DDVM_BLOCK_SECTOR_SIZE];
    if (backup_lba >= d->sector_count ||
        !ddvm_block_read(d, (uint32_t)backup_lba, 1u, header) ||
        memcmp(header, "EFI PART", 8u) != 0)
        return false;
    const uint32_t size = le32(header + 12u);
    if (le32(header + 8u) != 0x00010000u || size != primary_header_size ||
        size < 92u || size > DDVM_BLOCK_SECTOR_SIZE ||
        !bytes_zero(header + size, DDVM_BLOCK_SECTOR_SIZE - size) ||
        le32(header + 20u) != 0u ||
        le64(header + 24u) != backup_lba || le64(header + 32u) != 1u ||
        le64(header + 40u) != first_usable ||
        le64(header + 48u) != last_usable ||
        memcmp(header + 56u, disk_guid, 16u) != 0 ||
        le32(header + 80u) != entry_count ||
        le32(header + 84u) != entry_size ||
        le32(header + 88u) != expected_entries_crc)
        return false;
    const uint64_t entries_lba = le64(header + 72u);
    if (entries_lba <= last_usable ||
        entries_lba > UINT64_MAX - array_sectors ||
        entries_lba + array_sectors != backup_lba)
        return false;
    memcpy(copy, header, sizeof(copy));
    memset(copy + 16u, 0, 4u);
    if ((crc32_update(0xffffffffu, copy, size) ^ 0xffffffffu) != le32(header + 16u))
        return false;
    uint32_t crc = 0xffffffffu;
    uint64_t remaining = array_bytes;
    for (uint64_t i = 0; i < array_sectors; ++i) {
        if (entries_lba + i >= d->sector_count ||
            primary_entries_lba + i >= d->sector_count ||
            !ddvm_block_read(d, (uint32_t)(entries_lba + i), 1u, sector) ||
            !ddvm_block_read(d, (uint32_t)(primary_entries_lba + i), 1u,
                             primary_sector))
            return false;
        const size_t take = remaining < DDVM_BLOCK_SECTOR_SIZE
                          ? (size_t)remaining : DDVM_BLOCK_SECTOR_SIZE;
        if (memcmp(sector, primary_sector, take) != 0)
            return false;
        crc = crc32_update(crc, sector, take);
        remaining -= take;
    }
    return remaining == 0u && (crc ^ 0xffffffffu) == expected_entries_crc;
}

bool ddvm_gpt_find_linux_partition(const ddvm_block_device *d,
                                   uint32_t *first_out, uint32_t *count_out) {
    static const uint8_t linux_fs_guid[16] = {
        0xafu,0x3du,0xc6u,0x0fu,0x83u,0x84u,0x72u,0x47u,
        0x8eu,0x79u,0x3du,0x69u,0xd8u,0x47u,0x7du,0xe4u
    };
    uint8_t header[DDVM_BLOCK_SECTOR_SIZE], sector[DDVM_BLOCK_SECTOR_SIZE];
    uint8_t header_copy[DDVM_BLOCK_SECTOR_SIZE], entry[128];
    uint32_t first = 0u, count = 0u;
    uint32_t entries_crc = 0xffffffffu;
    uint32_t selected_first = 0u, selected_count = 0u;
    uint64_t entries_lba, first_usable, last_usable, backup_lba;
    uint32_t entry_count, entry_size, expected_entries_crc, expected_header_crc;
    uint32_t selected = 0u;
    uint64_t starts[128], ends[128];
    bool occupied[128] = { false };
    uint8_t unique_guids[128][16];
    if (!d || !d->initialized || !first_out || !count_out ||
        d->sector_count < 3u || !protective_mbr_valid(d) ||
        !ddvm_block_read(d, 1u, 1u, header) ||
        memcmp(header, "EFI PART", 8u) != 0)
        return false;
    const uint32_t header_size = le32(header + 12u);
    expected_header_crc = le32(header + 16u);
    if (le32(header + 8u) != 0x00010000u ||
        header_size < 92u || header_size > DDVM_BLOCK_SECTOR_SIZE ||
        !bytes_zero(header + header_size, DDVM_BLOCK_SECTOR_SIZE - header_size) ||
        le32(header + 20u) != 0u || le64(header + 24u) != 1u ||
        le64(header + 32u) >= d->sector_count)
        return false;
    backup_lba = le64(header + 32u);
    first_usable = le64(header + 40u);
    last_usable = le64(header + 48u);
    entries_lba = le64(header + 72u);
    entry_count = le32(header + 80u);
    entry_size = le32(header + 84u);
    expected_entries_crc = le32(header + 88u);
    if (first_usable < 2u || first_usable > last_usable ||
        last_usable >= d->sector_count || backup_lba != (uint64_t)d->sector_count - 1u ||
        backup_lba <= last_usable || bytes_zero(header + 56u, 16u) || entry_count == 0u ||
        entry_count > 128u || entry_size != sizeof(entry) ||
        entries_lba < 2u)
        return false;
    const uint64_t array_bytes = (uint64_t)entry_count * entry_size;
    const uint64_t array_sectors = (array_bytes + DDVM_BLOCK_SECTOR_SIZE - 1u) /
                                   DDVM_BLOCK_SECTOR_SIZE;
    if (entries_lba > UINT64_MAX - array_sectors ||
        entries_lba + array_sectors > backup_lba ||
        entries_lba + array_sectors > first_usable)
        return false;
    memcpy(header_copy, header, sizeof(header_copy));
    memset(header_copy + 16u, 0, 4u);
    if ((crc32_update(0xffffffffu, header_copy, header_size) ^ 0xffffffffu)
        != expected_header_crc)
        return false;
    /* CRC the exact entry-array byte count, not sector padding. */
    uint64_t remaining = array_bytes;
    for (uint64_t s = 0; s < array_sectors; ++s) {
        if (!ddvm_block_read(d, (uint32_t)(entries_lba + s), 1u, sector))
            return false;
        const size_t take = remaining < DDVM_BLOCK_SECTOR_SIZE
                          ? (size_t)remaining : DDVM_BLOCK_SECTOR_SIZE;
        entries_crc = crc32_update(entries_crc, sector, take);
        remaining -= take;
    }
    if ((entries_crc ^ 0xffffffffu) != expected_entries_crc ||
        !backup_gpt_valid(d, backup_lba, first_usable, last_usable,
                          header + 56u, entry_count, entry_size,
                          expected_entries_crc, header_size, entries_lba,
                          array_bytes, array_sectors))
        return false;
    for (uint32_t i = 0; i < entry_count; ++i) {
        const uint64_t byte_offset = (uint64_t)i * entry_size;
        const uint64_t lba = entries_lba + byte_offset / DDVM_BLOCK_SECTOR_SIZE;
        const size_t offset = (size_t)(byte_offset % DDVM_BLOCK_SECTOR_SIZE);
        if (offset + sizeof(entry) > DDVM_BLOCK_SECTOR_SIZE ||
            !ddvm_block_read(d, (uint32_t)lba, 1u, sector))
            return false;
        memcpy(entry, sector + offset, sizeof(entry));
        if (bytes_zero(entry, 16u)) {
            if (!bytes_zero(entry + 16u, 112u)) return false;
            continue;
        }
        const uint64_t start = le64(entry + 32u);
        const uint64_t end = le64(entry + 40u);
        if (bytes_zero(entry + 16u, 16u) || !gpt_name_valid(entry + 56u) ||
            (le64(entry + 48u) & 0x0000fffffffffff8ULL) != 0u ||
            start < first_usable ||
            end < start || end > last_usable || end >= d->sector_count)
            return false;
        for (uint32_t j = 0; j < i; ++j) {
            if (occupied[j] &&
                (memcmp(unique_guids[j], entry + 16u, 16u) == 0 ||
                 (start <= ends[j] && starts[j] <= end)))
                return false;
        }
        memcpy(unique_guids[i], entry + 16u, 16u);
        starts[i] = start;
        ends[i] = end;
        occupied[i] = true;
        if (memcmp(entry, linux_fs_guid, sizeof(linux_fs_guid)) == 0) {
            if (selected != 0u) return false;
            const uint64_t sectors = end - start + 1u;
            if (start > UINT32_MAX || sectors > UINT32_MAX) return false;
            selected_first = (uint32_t)start;
            selected_count = (uint32_t)sectors;
            selected = i + 1u;
        }
    }
    if (selected == 0u) return false;
    first = selected_first;
    count = selected_count;
    *first_out = first;
    *count_out = count;
    return true;
}


bool ddvm_mbr_find_linux_partition_index(const ddvm_block_device *d,
                                        uint32_t linux_index,
                                        uint32_t *first_out,
                                        uint32_t *count_out) {
    uint8_t sector[DDVM_BLOCK_SECTOR_SIZE];
    uint32_t starts[4] = {0u}, counts[4] = {0u};
    uint32_t found = 0u, selected_first = 0u, selected_count = 0u;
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
            continue;
        }
        if (count == 0u || first == 0u ||
            (uint64_t)first + count > d->sector_count ||
            type == 0xeeu || type == 0x05u || type == 0x0fu || type == 0x85u)
            return false;
        starts[i] = first;
        counts[i] = count;
        for (unsigned j = 0; j < i; ++j) {
            if (counts[j] &&
                (uint64_t)starts[i] < (uint64_t)starts[j] + counts[j] &&
                (uint64_t)starts[j] < (uint64_t)starts[i] + counts[i])
                return false;
        }
        if (type == DDVM_MBR_PARTITION_LINUX) {
            if (found == linux_index) {
                selected_first = first;
                selected_count = count;
            }
            ++found;
        }
    }
    if (linux_index >= found || selected_count == 0u) return false;
    *first_out = selected_first;
    *count_out = selected_count;
    return true;
}
