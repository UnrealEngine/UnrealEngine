// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <ctype.h>
#include <wctype.h>
#include <limits.h>

#if __SSE2__
#include <emmintrin.h>
#endif

// Set up compiler pragmas, etc
#include "WasmPlatformCompilerSetup.h"

#define _alloca alloca

struct tagRECT
{
	int32 left;
	int32 top;
	int32 right;
	int32 bottom;
};
typedef struct tagRECT RECT;

#define OUT
#define IN