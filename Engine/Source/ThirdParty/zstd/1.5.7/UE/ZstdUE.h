// Copyright Epic Games, Inc. All Rights Reserved.

// Build options and symbol prefix for the zstd library compiled into Core. Include before any zstd header.

#pragma once

#include <stddef.h>

#define ZSTD_STATIC_LINKING_ONLY
#define ZSTD_LEGACY_SUPPORT 0
// UBT does not assemble zstd's .S file, so the Huffman decoder uses its C paths.
#define ZSTD_DISABLE_ASM 1
#define ZSTD_TRACE 0

// zstd assumes BMI2 and LZCNT whenever an MSVC-style compiler targets AVX2, which clang-cl rejects unless both features are enabled.
// zstd's runtime BMI2 dispatch stays on, though on clang-cl its BMI2 variants compile without the target attribute, so they gain nothing.
#if !defined(__BMI2__) || !defined(__LZCNT__)
#define STATIC_BMI2 0
#endif

// Disable zstd's intrinsics on Arm64EC. Arm64EC code is ARM64 but defines the x64 macros, so zstd would take its x64 path and include
// SSE2 intrinsics, which clang does not compile for Arm64EC. Without intrinsics zstd uses plain C.
#if defined(_M_ARM64EC)
#define ZSTD_NO_INTRINSICS
#endif

// Prevent export of zstd symbols.
#if defined(__GNUC__) || defined(__clang__)
#define ZSTDLIB_VISIBLE __attribute__((visibility("hidden")))
#else
#define ZSTDLIB_VISIBLE
#endif
#define ZSTDERRORLIB_VISIBLE ZSTDLIB_VISIBLE
#define ZDICTLIB_VISIBLE ZSTDLIB_VISIBLE

#ifdef __cplusplus
extern "C" {
#endif

// Implemented in Core, so zstd allocates through FMemory.
void* UE_ZstdMalloc(size_t Size);
void* UE_ZstdCalloc(size_t Count, size_t Size);
void UE_ZstdFree(void* Ptr);

// Implemented in Core's ZstdLib.c. Reads the CPU's features for zstd to use.
void UE_ZstdReadCpuFeatures(void);

#ifdef __cplusplus
}
#endif

// Defining ZSTD_DEPS_MALLOC first makes zstd_deps.h keep these.
#define ZSTD_DEPS_MALLOC
#define ZSTD_malloc(s) UE_ZstdMalloc(s)
#define ZSTD_calloc(n, s) UE_ZstdCalloc((n), (s))
#define ZSTD_free(p) UE_ZstdFree(p)

// Renames zstd's external symbols, so other copies of zstd can link into the same binary.
#include "ZstdUEPrefix.h"
