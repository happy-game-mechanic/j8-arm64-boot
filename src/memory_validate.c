#include "memory_validate.h"

#define FDT_MAGIC 0xd00dfeedU
#define FDT_BEGIN_NODE 1U
#define FDT_END_NODE 2U
#define FDT_PROP 3U
#define FDT_NOP 4U
#define FDT_END 9U
#define FDT_LIMIT (2U * 1024U * 1024U)
#define MAX_DEPTH 16
#define MAX_RAM_RANGES 16
#define MAX_RESERVED_RANGES 48

struct range64 {
    uint64_t start;
    uint64_t size;
};

struct node_state {
    uint32_t child_ac;
    uint32_t child_sc;
    uint32_t reg_ac;
    uint32_t reg_sc;
    const uint8_t *reg;
    uint32_t reg_len;
    uint32_t has_size;
    uint32_t is_memory;
    uint32_t is_reserved_container;
    uint32_t is_reserved_child;
    uint32_t disabled;
};

struct parser {
    struct range64 ram[MAX_RAM_RANGES];
    struct range64 reserved[MAX_RESERVED_RANGES];
    uint32_t ram_count;
    uint32_t reserved_count;
};

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t be64(const uint8_t *p)
{
    return ((uint64_t)be32(p) << 32) | be32(p + 4);
}

static uint32_t align4(uint32_t value)
{
    return (value + 3U) & ~3U;
}

static int bytes_equal(const uint8_t *a, const char *b, uint32_t length)
{
    uint32_t i;
    for (i = 0; i < length; ++i)
        if (a[i] != (uint8_t)b[i])
            return 1;
    return 0;
}

static int string_equal(const char *a, const char *b)
{
    while (*a && *b && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b ? 0 : 1;
}

static int add_range(struct range64 *ranges, uint32_t *count,
                     uint32_t capacity, uint64_t start, uint64_t size)
{
    if (size == 0 || start + size < start || *count >= capacity)
        return 0;
    ranges[*count].start = start;
    ranges[*count].size = size;
    ++*count;
    return 1;
}

static int cells_value(const uint8_t *p, uint32_t cells, uint64_t *value)
{
    if (cells == 1) {
        *value = be32(p);
        return 1;
    }
    if (cells == 2) {
        *value = be64(p);
        return 1;
    }
    return 0;
}

static int parse_reg(struct parser *state, const struct node_state *node,
                     int is_ram)
{
    uint32_t tuple_cells = node->reg_ac + node->reg_sc;
    uint32_t tuple_bytes;
    uint32_t offset = 0;

    if (!node->reg || node->reg_ac == 0 || node->reg_sc == 0 ||
        node->reg_ac > 2 || node->reg_sc > 2)
        return 0;

    tuple_bytes = tuple_cells * 4U;
    if (tuple_bytes == 0 || node->reg_len == 0 ||
        node->reg_len % tuple_bytes != 0)
        return 0;

    while (offset < node->reg_len) {
        uint64_t start, size;
        if (!cells_value(node->reg + offset, node->reg_ac, &start) ||
            !cells_value(node->reg + offset + node->reg_ac * 4U,
                         node->reg_sc, &size))
            return 0;

        if (is_ram) {
            if (!add_range(state->ram, &state->ram_count,
                           MAX_RAM_RANGES, start, size))
                return 0;
        } else {
            if (!add_range(state->reserved, &state->reserved_count,
                           MAX_RESERVED_RANGES, start, size))
                return 0;
        }
        offset += tuple_bytes;
    }
    return 1;
}

static int parse_fdt(struct parser *state, const uint8_t *dtb,
                     uint32_t total, uint32_t off_struct,
                     uint32_t size_struct, uint32_t off_strings,
                     uint32_t size_strings, uint32_t off_reserve)
{
    struct node_state nodes[MAX_DEPTH];
    uint32_t depth = 0;
    uint32_t pos = off_struct;
    uint32_t struct_end = off_struct + size_struct;
    uint32_t reserve_pos = off_reserve;
    uint32_t reserve_end = 0;
    uint32_t terminated = 0;

    if (off_struct > total || size_struct > total - off_struct ||
        off_strings > total || size_strings > total - off_strings ||
        off_reserve >= total)
        return 0;

    while (reserve_pos <= total - 16U) {
        uint64_t address = be64(dtb + reserve_pos);
        uint64_t size = be64(dtb + reserve_pos + 8U);
        reserve_pos += 16U;
        if (address == 0 && size == 0) {
            terminated = 1;
            reserve_end = reserve_pos;
            break;
        }
        if (!add_range(state->reserved, &state->reserved_count,
                       MAX_RESERVED_RANGES, address, size))
            return 0;
    }
    if (!terminated || reserve_end > total)
        return 0;

    while (pos + 4U <= struct_end) {
        uint32_t token = be32(dtb + pos);
        pos += 4U;

        if (token == FDT_BEGIN_NODE) {
            uint32_t name_start = pos;
            uint32_t name_len = 0;
            struct node_state *node;
            while (pos < struct_end && dtb[pos] != 0) {
                ++pos;
                ++name_len;
            }
            if (pos >= struct_end || depth >= MAX_DEPTH)
                return 0;
            ++pos;
            pos = align4(pos);
            if (pos > struct_end)
                return 0;

            node = &nodes[depth];
            node->child_ac = depth ? nodes[depth - 1].child_ac : 2U;
            node->child_sc = depth ? nodes[depth - 1].child_sc : 1U;
            node->reg_ac = node->child_ac;
            node->reg_sc = node->child_sc;
            node->reg = 0;
            node->reg_len = 0;
            node->has_size = 0;
            node->is_memory = (name_len == 6U &&
                               bytes_equal(dtb + name_start, "memory", 6) == 0) ||
                              (name_len > 7U &&
                               bytes_equal(dtb + name_start, "memory@", 7) == 0);
            node->is_reserved_container =
                (name_len == 15U &&
                 bytes_equal(dtb + name_start, "reserved-memory", 15) == 0);
            node->is_reserved_child =
                depth > 0 && nodes[depth - 1].is_reserved_container;
            node->disabled = 0;
            ++depth;
        } else if (token == FDT_END_NODE) {
            struct node_state *node;
            if (depth == 0)
                return 0;
            node = &nodes[depth - 1];
            if (!node->disabled) {
                if (node->is_memory && node->reg &&
                    !parse_reg(state, node, 1))
                    return 0;
                if (node->is_reserved_child) {
                    if (node->reg) {
                        if (!parse_reg(state, node, 0))
                            return 0;
                    } else if (node->has_size) {
                        /* Dynamic reserved-memory needs allocation policy. */
                        return -1;
                    }
                }
            }
            --depth;
        } else if (token == FDT_PROP) {
            uint32_t length, nameoff;
            const uint8_t *value;
            const char *name;
            uint32_t i;
            struct node_state *node;

            if (depth == 0 || pos + 8U > struct_end)
                return 0;
            length = be32(dtb + pos);
            nameoff = be32(dtb + pos + 4U);
            pos += 8U;
            if (length > struct_end - pos || nameoff >= size_strings)
                return 0;
            value = dtb + pos;
            name = (const char *)(dtb + off_strings + nameoff);
            for (i = nameoff; i < size_strings && dtb[off_strings + i]; ++i) {}
            if (i == size_strings)
                return 0;
            node = &nodes[depth - 1];

            if (name[0] == '#' && string_equal(name, "#address-cells") == 0) {
                if (length != 4U) return 0;
                node->child_ac = be32(value);
            } else if (name[0] == '#' && string_equal(name, "#size-cells") == 0) {
                if (length != 4U) return 0;
                node->child_sc = be32(value);
            } else if (string_equal(name, "reg") == 0) {
                node->reg = value;
                node->reg_len = length;
            } else if (string_equal(name, "size") == 0) {
                node->has_size = 1;
            } else if (string_equal(name, "device_type") == 0) {
                if (length >= 7U && bytes_equal(value, "memory", 7) == 0)
                    node->is_memory = 1;
            } else if (string_equal(name, "status") == 0) {
                if (length >= 9U && bytes_equal(value, "disabled", 8) == 0)
                    node->disabled = 1;
            }
            pos += align4(length);
            if (pos > struct_end)
                return 0;
        } else if (token == FDT_NOP) {
            continue;
        } else if (token == FDT_END) {
            return depth == 0 ? 1 : 0;
        } else {
            return 0;
        }
    }
    return 0;
}

static int overlaps(uint64_t a, uint64_t as, uint64_t b, uint64_t bs)
{
    return a < b + bs && b < a + as;
}

static int inside_one_ram(const struct parser *state,
                          uint64_t start, uint64_t size)
{
    uint32_t i;
    for (i = 0; i < state->ram_count; ++i) {
        uint64_t end = state->ram[i].start + state->ram[i].size;
        if (start >= state->ram[i].start &&
            start + size >= start && start + size <= end)
            return 1;
    }
    return 0;
}

enum memory_check validate_dtb_memory(uint32_t dtb_address,
                                      const struct runtime_layout *layout)
{
    const uint8_t *dtb = (const uint8_t *)(uintptr_t)dtb_address;
    struct parser state;
    uint32_t total, off_struct, off_strings, off_reserve;
    uint32_t size_struct, size_strings;
    uint64_t payload_start, payload_end;
    uint32_t i;
    int parsed;

    state.ram_count = 0;
    state.reserved_count = 0;

    if (!dtb || (dtb_address & 3U) || be32(dtb) != FDT_MAGIC)
        return MEMORY_CHECK_BAD_DTB;

    total = be32(dtb + 4U);
    off_struct = be32(dtb + 8U);
    off_strings = be32(dtb + 12U);
    off_reserve = be32(dtb + 16U);
    size_strings = be32(dtb + 32U);
    size_struct = be32(dtb + 36U);

    if (total < 40U || total > FDT_LIMIT ||
        dtb_address + total < dtb_address)
        return MEMORY_CHECK_BAD_DTB;

    parsed = parse_fdt(&state, dtb, total, off_struct, size_struct,
                       off_strings, size_strings, off_reserve);
    if (parsed < 0)
        return MEMORY_CHECK_UNSUPPORTED_RESERVED;
    if (!parsed)
        return MEMORY_CHECK_BAD_DTB;
    if (state.ram_count == 0)
        return MEMORY_CHECK_NO_RAM;

    if (!layout || layout->image_start >= layout->image_end ||
        layout->image_end > layout->bss_start ||
        layout->bss_start > layout->bss_end ||
        layout->bss_end > layout->stack_start ||
        layout->stack_start >= layout->stack_end)
        return MEMORY_CHECK_BAD_DTB;

    payload_start = layout->image_start;
    payload_end = layout->stack_end;
    if (!inside_one_ram(&state, payload_start, payload_end - payload_start) ||
        !inside_one_ram(&state, dtb_address, total))
        return MEMORY_CHECK_RANGE_OUTSIDE_RAM;

    if (overlaps(payload_start, payload_end - payload_start,
                 dtb_address, total))
        return MEMORY_CHECK_RESERVED_OVERLAP;

    if (!add_range(state.reserved, &state.reserved_count,
                   MAX_RESERVED_RANGES, dtb_address, total))
        return MEMORY_CHECK_BAD_DTB;

    for (i = 0; i < state.reserved_count; ++i) {
        if (overlaps(payload_start, payload_end - payload_start,
                     state.reserved[i].start, state.reserved[i].size))
            return MEMORY_CHECK_RESERVED_OVERLAP;
    }

    return MEMORY_CHECK_OK;
}
