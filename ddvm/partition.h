#ifndef DDVM_PARTITION_H
#define DDVM_PARTITION_H
#include "blockdev.h"
#include <stdbool.h>
#include <stdint.h>
#define DDVM_MBR_PARTITION_LINUX 0x83u
/* Finds the first bounded primary MBR Linux partition. Extended and GPT layouts
 * are deliberately not interpreted by this initial read-only parser. */
bool ddvm_mbr_find_linux_partition(const ddvm_block_device *, uint32_t *, uint32_t *);
/* Validates the primary GPT header and entry-array CRCs before selecting one Linux filesystem partition. */
bool ddvm_gpt_find_linux_partition(const ddvm_block_device *, uint32_t *, uint32_t *);
#endif
