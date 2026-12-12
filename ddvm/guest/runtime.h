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
static inline int32_t ddvm_read(void *buffer, uint32_t length) {
    register uint32_t r0 __asm__("r0") = 0u;
    register void *r1 __asm__("r1") = buffer;
    register uint32_t r2 __asm__("r2") = length;
    __asm__ volatile("svc #2" : "+r"(r0) : "r"(r1), "r"(r2) : "memory", "cc");
    return (int32_t)r0;
}
static inline __attribute__((noreturn)) void ddvm_exit(uint32_t status) {
    register uint32_t r0 __asm__("r0") = status;
    __asm__ volatile("svc #0" : "+r"(r0) : : "memory", "cc");
    for (;;) __asm__ volatile("b ." : : : "memory");
}
#endif
