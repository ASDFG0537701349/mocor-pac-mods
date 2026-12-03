#ifndef KIWIX_TYPES_H
#define KIWIX_TYPES_H

#include <stddef.h>

/* Portable integer types without requiring C99 <stdint.h> on legacy RVCT */
#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901L)
#include <stdint.h>
typedef uint8_t  kx_u8;
typedef int8_t   kx_i8;
typedef uint16_t kx_u16;
typedef int16_t  kx_i16;
typedef uint32_t kx_u32;
typedef int32_t  kx_i32;
typedef uint64_t kx_u64;
typedef int64_t  kx_i64;
#elif defined(_MSC_VER)
typedef unsigned __int8  kx_u8;
typedef signed __int8    kx_i8;
typedef unsigned __int16 kx_u16;
typedef signed __int16   kx_i16;
typedef unsigned __int32 kx_u32;
typedef signed __int32   kx_i32;
typedef unsigned __int64 kx_u64;
typedef signed __int64   kx_i64;
#else
typedef unsigned char      kx_u8;
typedef signed char        kx_i8;
typedef unsigned short     kx_u16;
typedef signed short       kx_i16;
typedef unsigned int       kx_u32;
typedef signed int         kx_i32;
typedef unsigned long long kx_u64;
typedef signed long long   kx_i64;
#endif

typedef int kx_bool;
#define KX_FALSE 0
#define KX_TRUE  1

/* Unaligned little-endian integer readers (safe on ARMv7/ARM9/Cortex-A) */
kx_u16 kx_read_le16(const kx_u8 *p);
kx_u32 kx_read_le32(const kx_u8 *p);
kx_u64 kx_read_le64(const kx_u8 *p);

#endif /* KIWIX_TYPES_H */
