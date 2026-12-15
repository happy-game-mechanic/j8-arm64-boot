#ifndef DDVM_MMU_H
#define DDVM_MMU_H
#include "arm32.h"
typedef enum { DDVM_MMU_FETCH=0, DDVM_MMU_READ, DDVM_MMU_WRITE } ddvm_mmu_access;
typedef enum { DDVM_MMU_FAULT_NONE=0, DDVM_MMU_FAULT_TRANSLATION, DDVM_MMU_FAULT_DOMAIN, DDVM_MMU_FAULT_PERMISSION, DDVM_MMU_FAULT_EXTERNAL, DDVM_MMU_FAULT_CONFIGURATION, DDVM_MMU_FAULT_ALIGNMENT } ddvm_mmu_fault_kind;
typedef struct { ddvm_mmu_fault_kind kind; ddvm_mmu_access access; uint32_t virtual_address; uint32_t fsr; } ddvm_mmu_fault;
typedef struct { bool enabled; uint32_t ttbr0; uint32_t ttbr1; uint32_t ttbcr; uint32_t dacr; } ddvm_mmu;
bool ddvm_mmu_translate(const ddvm_mmu *,ddvm_memory_bus *,uint32_t,ddvm_mmu_access,bool,uint32_t *,ddvm_mmu_fault *);
bool ddvm_mmu_access_cpu(ddvm_arm32 *,ddvm_mmu *,ddvm_memory_bus *,uint32_t,ddvm_mmu_access,bool,uint32_t,uint32_t *);
#endif
