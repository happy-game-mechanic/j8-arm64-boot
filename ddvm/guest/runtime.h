#ifndef DDVM_GUEST_RUNTIME_H
#define DDVM_GUEST_RUNTIME_H
#include <stdint.h>
static inline int32_t ddvm_write(uint32_t fd, const void *buffer, uint32_t length) {
    register uint32_t r0 __asm__("r0") = fd;
    register const void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = length;
    __asm__ volatile("svc #1" : "+r"(r0) : "r"(r1), "r"(r2) : "memory", "cc");
    return (int32_t)r0;
}
/* Monotonic elapsed milliseconds from the VM's 1 MHz Generic Timer. */
static inline uint32_t ddvm_clock_ms(void) {
    register uint32_t r0 __asm__("r0") = 0u;
    __asm__ volatile("svc #18" : "+r"(r0) : : "memory", "cc");
    return r0;
}
static inline int32_t ddvm_read(void *buffer, uint32_t length) {
    register uint32_t r0 __asm__("r0") = 0u;
    register void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = length;
    __asm__ volatile("svc #2" : "+r"(r0) : "r"(r1), "r"(r2) : "memory", "cc");
    return (int32_t)r0;
}
static inline int32_t ddvm_file_read(const char *path, void *buffer,
                                     uint32_t offset, uint32_t length) {
    register const char *r0 __asm__("r0") = path;
    register void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = offset;
    register uint32_t r3 __asm__("r3") = length;
    __asm__ volatile("svc #5" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3) : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_dir_list(const char *path, void *buffer, uint32_t capacity) {
    register const char *r0 __asm__("r0") = path;
    register void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = capacity;
    __asm__ volatile("svc #6" : "+r"(r0) : "r"(r1), "r"(r2) : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_file_stat(const char *path, uint32_t metadata[5]) {
    register const char *r0 __asm__("r0") = path;
    register uint32_t *r1 __asm__("r1") = metadata;
    __asm__ volatile("svc #7" : "+r"(r0) : "r"(r1) : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_disk_read(uint32_t first_sector, void *buffer,
                                     uint32_t sector_count) {
    register uint32_t r0 __asm__("r0") = first_sector;
    register void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = sector_count;
    __asm__ volatile("svc #3" : "+r"(r0) : "r"(r1), "r"(r2) : "memory", "cc");
    return (int32_t)r0;
}
static inline int32_t ddvm_disk_write(uint32_t first_sector, const void *buffer,
                                      uint32_t sector_count) {
    register uint32_t r0 __asm__("r0") = first_sector;
    register const void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = sector_count;
    __asm__ volatile("svc #4" : "+r"(r0) : "r"(r1), "r"(r2) : "memory", "cc");
    return (int32_t)r0;
}
static inline int32_t ddvm_file_write(const char *path, uint32_t offset,
                                      const void *buffer, uint32_t length) {
    register const char *r0 __asm__("r0") = path;
    register uint32_t r1 __asm__("r1") = offset;
    register const void *r2 __asm__("r2") = buffer;
    register uint32_t r3 __asm__("r3") = length;
    __asm__ volatile("svc #8" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3) : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_file_create(const char *path) {
    register const char *r0 __asm__("r0") = path;
    __asm__ volatile("svc #9" : "+r"(r0) : : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_file_rename(const char *old_path, const char *new_path) {
    register const char *r0 __asm__("r0") = old_path;
    register const char *r1 __asm__("r1") = new_path;
    __asm__ volatile("svc #10" : "+r"(r0) : "r"(r1) : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_dir_create(const char *path) {
    register const char *r0 __asm__("r0") = path;
    __asm__ volatile("svc #15" : "+r"(r0) : : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_exec_path(const char *path) {
    register const char *r0 __asm__("r0") = path;
    __asm__ volatile("svc #16" : "+r"(r0) : : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}
static inline int32_t ddvm_file_delete(const char *path) {
    register const char *r0 __asm__("r0") = path;
    __asm__ volatile("svc #11" : "+r"(r0) : : "memory", "cc");
    return (int32_t)(uintptr_t)r0;
}

/* Transfer to the preloaded BIN; returns when that guest invokes ddvm_return. */
static inline void ddvm_exec_bin(void) {
    __asm__ volatile("svc #13" : : : "memory", "cc");
}

/* Return to the saved executable context without resetting the machine. */
static inline __attribute__((noreturn)) void ddvm_return(void) {
    __asm__ volatile("svc #14" : : : "memory", "cc");
    for (;;) __asm__ volatile("b ." : : : "memory");
}

static inline __attribute__((noreturn)) void ddvm_exit(uint32_t status) {
    register uint32_t r0 __asm__("r0") = status;
    __asm__ volatile("svc #0" : "+r"(r0) : : "memory", "cc");
    for (;;) __asm__ volatile("b ." : : : "memory");
}
#endif
