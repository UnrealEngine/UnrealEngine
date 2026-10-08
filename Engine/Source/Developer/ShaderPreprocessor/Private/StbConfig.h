// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif
void* StbMalloc(size_t Size);
void* StbRealloc(void* Pointer, size_t Size);
void StbFree(void* Pointer);
char* StbStrDup(const char* String);
size_t StbLcgNext();
void StbAssertFailed(const char* File, int Line, const char* Expression, const char* Format, ...);
#ifdef __cplusplus
}
#endif

#define STB_COMMON_MALLOC(Size) StbMalloc(Size)
#define STB_COMMON_REALLOC(Pointer, Size) StbRealloc(Pointer, Size)
#define STB_COMMON_FREE(Pointer) StbFree(Pointer)
#define STB_COMMON_STRDUP(String) StbStrDup(String)
#define STB_LCG_NEXT() StbLcgNext()

#define STB_COMMON_ASSERT(expr) \
	do { if (!(expr)) { StbAssertFailed(__FILE__, __LINE__, #expr, ""); } } while (0)
#define STB_COMMON_ASSERTF(expr, fmt, ...) \
	do { if (!(expr)) { StbAssertFailed(__FILE__, __LINE__, #expr, fmt, ##__VA_ARGS__); } } while (0)

// Unreal's x64 minimum spec includes SSE 4.2 - so force usage on x86-64
#if defined(__SSE4_2__) || (defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC))
#define PREPROCESSOR_USE_SSE4_2 1
#endif
