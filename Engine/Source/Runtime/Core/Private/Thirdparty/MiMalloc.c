// Copyright Epic Games, Inc. All Rights Reserved.

#include "IncludeMiMalloc.h"

#if PLATFORM_BUILDS_MIMALLOC

#define MI_OSX_ZONE 0
#define TARGET_IOS_IPHONE 0
#define TARGET_IOS_SIMULATOR 0

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4668) // Avoid undefined __cplusplus warnings in older versions
#endif

// Avoid pulling in headers
#if defined(__clang__)
_Pragma("clang diagnostic push") \
_Pragma("clang diagnostic ignored \"-Wimplicit-int-float-conversion\"")
_Pragma("clang diagnostic ignored \"-Wimplicit-int-conversion\"")
_Pragma("clang diagnostic ignored \"-Wdeprecated-pragma\"")
#endif

// The race detector must not record the allocator's internal accesses: they touch freed memory
// and are not synchronized with the next owner of that memory, which shows up as false races.
#if defined(USING_INSTRUMENTATION) && USING_INSTRUMENTATION && defined(__clang__)
#pragma clang attribute push(__attribute__((disable_sanitizer_instrumentation)), apply_to = function)
#endif

#include <static.c>

#if defined(USING_INSTRUMENTATION) && USING_INSTRUMENTATION && defined(__clang__)
#pragma clang attribute pop
#endif

// FMallocMimalloc relies on plain allocations of 16 bytes or more being 16-byte aligned, and smaller ones 8-byte aligned.
#if MI_MAX_ALIGN_SIZE < 16 || MI_INTPTR_SIZE < 8
#	error "mimalloc's block alignment is below what FMallocMimalloc assumes. It must use the aligned allocation calls for every request."
#endif

#if defined(__clang__)
_Pragma("clang diagnostic pop")
#endif

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#endif // PLATFORM_BUILDS_MIMALLOC
