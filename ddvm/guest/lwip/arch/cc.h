#ifndef DDVM_LWIP_ARCH_CC_H
#define DDVM_LWIP_ARCH_CC_H

#include <stddef.h>
#include <stdint.h>

#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN 1234
#endif
#ifndef BIG_ENDIAN
#define BIG_ENDIAN 4321
#endif
#define BYTE_ORDER LITTLE_ENDIAN

/* Avoid hosted glibc headers: this guest is freestanding ARM soft-float. */
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_CTYPE_H 1
#define INT_MAX 2147483647
#define X8_F "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"

#define PACK_STRUCT_FIELD(x) x
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define PACK_STRUCT_BEGIN
#define PACK_STRUCT_END

#define LWIP_PLATFORM_DIAG(message) do { (void)0; } while (0)
#define LWIP_PLATFORM_ASSERT(message) do { (void)(message); for (;;) { __asm__ volatile("nop"); } } while (0)

uint32_t ddvm_lwip_rand(void);

#endif
