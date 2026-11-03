// Copyright Epic Games, Inc. All Rights Reserved.
// w161: the Unix string implementation with format specifiers for wasm32 (size_t and uintptr_t are 32-bit "unsigned long").

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericWidePlatformString.h"

struct FWasmPlatformString : public FGenericWidePlatformString
{
	template<typename CHAR>
	static inline int32 Strlen(const CHAR* String)
	{
		if (!String)
		{
			return 0;
		}
		int Len = 0;
		while (*String++)
		{
			++Len;
		}
		return Len;
	}
};

typedef FWasmPlatformString FPlatformString;

#define SIZE_T_FMT "zu"
#define SIZE_T_x_FMT "zx"
#define SIZE_T_X_FMT "zX"

#define SSIZE_T_FMT "zd"
#define SSIZE_T_x_FMT "zx"
#define SSIZE_T_X_FMT "zX"

#if PLATFORM_WASM64
#define UPTRINT_FMT "llu"
#define UPTRINT_x_FMT "llx"
#define UPTRINT_X_FMT "llX"
#define PTRINT_FMT "lld"
#define PTRINT_x_FMT "llx"
#define PTRINT_X_FMT "llX"
#else
#define UPTRINT_FMT "lu"
#define UPTRINT_x_FMT "lx"
#define UPTRINT_X_FMT "lX"
#define PTRINT_FMT "ld"
#define PTRINT_x_FMT "lx"
#define PTRINT_X_FMT "lX"
#endif

#define INT64_FMT "lld"
#define INT64_x_FMT "llx"
#define INT64_X_FMT "llX"

#define UINT64_FMT "llu"
#define UINT64_x_FMT "llx"
#define UINT64_X_FMT "llX"
