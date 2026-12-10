// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// HEADER_UNIT_SKIP - Included only by the C files that compile zstd

// Included first by the C files that compile zstd, which include ZstdLibEnd.h last. They are C files so that they build outside Core's
// precompiled header and unity files.

// dictBuilder/cover.c defines this to get glibc's qsort_r, but other zstd files include <stdlib.h> before it here.
#if (defined(__linux__) || defined(__CYGWIN__)) && !defined(__ANDROID__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "ZstdUE.h"

#define DEBUGLEVEL 0
#define XXH_PRIVATE_API
#define XXH_INLINE_ALL

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
// Except those clang makes errors by default, which flag code that would misbehave at run time.
#pragma clang diagnostic error "-Wimplicit-function-declaration"
#pragma clang diagnostic error "-Wincompatible-pointer-types"
#pragma clang diagnostic error "-Wint-conversion"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif

#define ZSTD_DEPS_NEED_MALLOC
#define ZSTD_DEPS_NEED_MATH64
#include "common/zstd_deps.h"
