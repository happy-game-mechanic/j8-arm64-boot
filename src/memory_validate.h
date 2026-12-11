#ifndef DROIDDIAG_MEMORY_VALIDATE_H
#define DROIDDIAG_MEMORY_VALIDATE_H

#include <stdint.h>

struct runtime_layout {
    uint32_t image_start;
    uint32_t image_end;
    uint32_t bss_start;
    uint32_t bss_end;
    uint32_t stack_start;
    uint32_t stack_end;
};

enum memory_check {
    MEMORY_CHECK_OK = 0,
    MEMORY_CHECK_BAD_DTB,
    MEMORY_CHECK_NO_RAM,
    MEMORY_CHECK_RANGE_OUTSIDE_RAM,
    MEMORY_CHECK_RESERVED_OVERLAP,
    MEMORY_CHECK_UNSUPPORTED_RESERVED,
};

enum memory_check validate_dtb_memory(uint32_t dtb_address,
                                      const struct runtime_layout *layout);

#endif
