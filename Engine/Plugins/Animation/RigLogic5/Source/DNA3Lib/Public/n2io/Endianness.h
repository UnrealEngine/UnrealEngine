// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cstdint>

#if defined(N2IO_ENABLE_SSE_BSWAP)
    #include <immintrin.h>
#endif

#if !defined(N2IO_NO_ENDIAN_H)
    #if defined(N2IO_USE_ENDIAN_H) || defined(N2IO_USE_MACHINE_ENDIAN_H) || defined(N2IO_USE_SYS_ENDIAN_H) ||                    \
        defined(N2IO_USE_SYS_ISA_DEFS_H) || defined(N2IO_USE_SYS_PARAM_H)
        #define N2IO_OVERRIDDEN_ENDIAN_H
    #endif

    #if !defined(N2IO_OVERRIDDEN_ENDIAN_H)
        #if defined(__linux__) || defined(__GLIBC__) || defined(__CYGWIN__) || defined(__ANDROID__)
            #define N2IO_USE_ENDIAN_H
        #elif defined(__APPLE__)
            #define N2IO_USE_MACHINE_ENDIAN_H
        #elif defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
            // Some BSD-derived toolchains ship no <sys/endian.h>; __BYTE_ORDER__ covers them below.
            #if defined(__has_include)
                #if __has_include(<sys/endian.h>)
                    #define N2IO_USE_SYS_ENDIAN_H
                #endif
            #else
                #define N2IO_USE_SYS_ENDIAN_H
            #endif
        #elif defined(__sun)
            #define N2IO_USE_SYS_ISA_DEFS_H
        #elif defined(__MINGW32__) || defined(__MINGW64__) || !(defined(_WIN64) || defined(_WIN32))
            #define N2IO_USE_SYS_PARAM_H
        #endif
    #endif

    #if defined(N2IO_USE_ENDIAN_H)
        #include <endian.h>
    #elif defined(N2IO_USE_MACHINE_ENDIAN_H)
        #include <machine/endian.h>
    #elif defined(N2IO_USE_SYS_ENDIAN_H)
        #include <sys/endian.h>
    #elif defined(N2IO_USE_SYS_ISA_DEFS_H)
        #include <sys/isa_defs.h>
    #elif defined(N2IO_USE_SYS_PARAM_H)
        #include <sys/param.h>
    #endif
#endif

#if !defined(N2IO_TARGET_LITTLE_ENDIAN) && !defined(N2IO_TARGET_BIG_ENDIAN)
    #if (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) /*GCC*/ ||                                        \
        (defined(__BYTE_ORDER) && __BYTE_ORDER == __LITTLE_ENDIAN) /*Linux*/ ||                                                  \
        (defined(_BYTE_ORDER) && _BYTE_ORDER == _LITTLE_ENDIAN) /*xBSD,Sun*/ ||                                                  \
        (defined(BYTE_ORDER) && BYTE_ORDER == LITTLE_ENDIAN) /*Apple,MingW*/ || defined(__LITTLE_ENDIAN__) /*GCC Mac*/ ||        \
        defined(__ARMEL__) /*GCC,Clang*/ || defined(__THUMBEL__) /*GCC,Clang*/ || defined(__AARCH64EL__) /*GCC,Clang*/ ||        \
        defined(_MIPSEL) /*GCC,Clang*/ || defined(__MIPSEL) /*GCC,Clang*/ || defined(__MIPSEL__) /*GCC,Clang*/ ||                \
        defined(_M_IX86) /*MSVC*/ || defined(_M_X64) /*MSVC*/ || defined(_M_IA64) /*MSVC*/ || defined(_M_AMD64) /*MSVC*/ ||      \
        defined(_M_ARM) /*MSVC*/ || defined(_M_ARM64) /*MSVC*/
        #define N2IO_TARGET_LITTLE_ENDIAN
    #elif (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) /*GCC*/ ||                                         \
        (defined(__BYTE_ORDER) && __BYTE_ORDER == __BIG_ENDIAN) /*Linux*/ ||                                                     \
        (defined(_BYTE_ORDER) && _BYTE_ORDER == _BIG_ENDIAN) /*xBSD,Sun*/ ||                                                     \
        (defined(BYTE_ORDER) && BYTE_ORDER == BIG_ENDIAN) /*Apple,MingW*/ || defined(_M_PPC) /*MSVC for XBox-360*/ ||            \
        defined(__BIG_ENDIAN__) /*GCC Mac*/ || defined(__ARMEB__) /*GCC,Clang*/ || defined(__THUMBEB__) /*GCC,Clang*/ ||         \
        defined(__AARCH64EB__) /*GCC,Clang*/ || defined(_MIPSEB) /*GCC,Clang*/ || defined(__MIPSEB) /*GCC,Clang*/ ||             \
        defined(__MIPSEB__) /*GCC,Clang*/
        #define N2IO_TARGET_BIG_ENDIAN
    #elif defined(_WIN32)
        #define N2IO_TARGET_LITTLE_ENDIAN
    #endif
#endif

#if defined(__clang__) || (defined(__GNUC__) && ((__GNUC__ == 4 && __GNUC_MINOR__ >= 8) || __GNUC__ >= 5))
    #define N2IO_BSWAP16(x) __builtin_bswap16((x))
    #define N2IO_BSWAP32(x) __builtin_bswap32((x))
    #define N2IO_BSWAP64(x) __builtin_bswap64((x))
#elif defined(__linux__) || defined(__GLIBC__)
    #include <byteswap.h>
    #define N2IO_BSWAP16(x) bswap_16((x))
    #define N2IO_BSWAP32(x) bswap_32((x))
    #define N2IO_BSWAP64(x) bswap_64((x))
#elif defined(_MSC_VER)
    #include <stdlib.h>
    #define N2IO_BSWAP16(x) _byteswap_ushort((x))
    #define N2IO_BSWAP32(x) _byteswap_ulong((x))
    #define N2IO_BSWAP64(x) _byteswap_uint64((x))
#elif defined(__APPLE__)
    #include <libkern/OSByteOrder.h>
    #define N2IO_BSWAP16(x) OSSwapInt16((x))
    #define N2IO_BSWAP32(x) OSSwapInt32((x))
    #define N2IO_BSWAP64(x) OSSwapInt64((x))
#elif defined(__FreeBSD__) || defined(__NetBSD__)
    #include <sys/endian.h>
    #define N2IO_BSWAP16(x) bswap16((x))
    #define N2IO_BSWAP32(x) bswap32((x))
    #define N2IO_BSWAP64(x) bswap64((x))
#elif defined(__OpenBSD__)
    #include <sys/endian.h>
    #define N2IO_BSWAP16(x) swap16((x))
    #define N2IO_BSWAP32(x) swap32((x))
    #define N2IO_BSWAP64(x) swap64((x))
#elif defined(__sun) || defined(sun)
    #include <sys/byteorder.h>
    #define N2IO_BSWAP16(x) BSWAP_16((x))
    #define N2IO_BSWAP32(x) BSWAP_32((x))
    #define N2IO_BSWAP64(x) BSWAP_64((x))
#else
static inline std::uint16_t bswap16(std::uint16_t x) {
    return (((x & std::uint16_t{0x00FF}) << 8) | ((x & std::uint16_t{0xFF00}) >> 8));
}

static inline std::uint32_t bswap32(std::uint32_t x) {
    return (((x & std::uint32_t{0x000000FF}) << 24) | ((x & std::uint32_t{0x0000FF00}) << 8) |
            ((x & std::uint32_t{0x00FF0000}) >> 8) | ((x & std::uint32_t{0xFF000000}) >> 24));
}

static inline std::uint64_t bswap64(std::uint64_t x) {
    return (((x & std::uint64_t{0x00000000000000FF}) << 56) | ((x & std::uint64_t{0x000000000000FF00}) << 40) |
            ((x & std::uint64_t{0x0000000000FF0000}) << 24) | ((x & std::uint64_t{0x00000000FF000000}) << 8) |
            ((x & std::uint64_t{0x000000FF00000000}) >> 8) | ((x & std::uint64_t{0x0000FF0000000000}) >> 24) |
            ((x & std::uint64_t{0x00FF000000000000}) >> 40) | ((x & std::uint64_t{0xFF00000000000000}) >> 56));
}

    #define N2IO_BSWAP16(x) bswap16((x))
    #define N2IO_BSWAP32(x) bswap32((x))
    #define N2IO_BSWAP64(x) bswap64((x))
#endif

#if defined(N2IO_ENABLE_SSE_BSWAP)

// Unaligned loads/stores: sub-unit field spans are only element-aligned (the
// 64-byte N2IO_DEFAULT_ALIGNMENT is unit-granularity), so 16-byte SIMD
// alignment cannot be assumed; on Nehalem and later `loadu`/`storeu` cost the
// same as the aligned forms when the data happens to be aligned. Requires
// SSSE3 (_mm_shuffle_epi8).
static inline void bswap16x8(std::uint16_t* source) {
    const __m128i v = _mm_loadu_si128(reinterpret_cast<__m128i*>(source));
    const __m128i swapped = _mm_or_si128(_mm_slli_epi16(v, 8), _mm_srli_epi16(v, 8));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(source), swapped);
}

static inline void bswap32x4(std::uint32_t* source) {
    const __m128i v = _mm_loadu_si128(reinterpret_cast<__m128i*>(source));
    const __m128i swapped = _mm_shuffle_epi8(v, _mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(source), swapped);
}

static inline void bswap64x2(std::uint64_t* source) {
    const __m128i v = _mm_loadu_si128(reinterpret_cast<__m128i*>(source));
    const __m128i swapped = _mm_shuffle_epi8(v, _mm_set_epi8(8, 9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 3, 4, 5, 6, 7));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(source), swapped);
}

#else

static inline void bswap16x8(std::uint16_t* source) {
    source[0] = N2IO_BSWAP16(source[0]);
    source[1] = N2IO_BSWAP16(source[1]);
    source[2] = N2IO_BSWAP16(source[2]);
    source[3] = N2IO_BSWAP16(source[3]);
    source[4] = N2IO_BSWAP16(source[4]);
    source[5] = N2IO_BSWAP16(source[5]);
    source[6] = N2IO_BSWAP16(source[6]);
    source[7] = N2IO_BSWAP16(source[7]);
}

static inline void bswap32x4(std::uint32_t* source) {
    source[0] = N2IO_BSWAP32(source[0]);
    source[1] = N2IO_BSWAP32(source[1]);
    source[2] = N2IO_BSWAP32(source[2]);
    source[3] = N2IO_BSWAP32(source[3]);
}

static inline void bswap64x2(std::uint64_t* source) {
    source[0] = N2IO_BSWAP64(source[0]);
    source[1] = N2IO_BSWAP64(source[1]);
}

#endif  // N2IO_ENABLE_SSE_BSWAP

#define N2IO_BSWAP16X8(x) bswap16x8((x))
#define N2IO_BSWAP32X4(x) bswap32x4((x))
#define N2IO_BSWAP64X2(x) bswap64x2((x))

inline std::uint8_t bswap(std::uint8_t x) {
    return x;
}

inline std::uint16_t bswap(std::uint16_t x) {
    return N2IO_BSWAP16(x);
}

inline std::uint32_t bswap(std::uint32_t x) {
    return N2IO_BSWAP32(x);
}

inline std::uint64_t bswap(std::uint64_t x) {
    return N2IO_BSWAP64(x);
}
