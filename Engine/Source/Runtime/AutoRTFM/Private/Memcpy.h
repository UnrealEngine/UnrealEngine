// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__epic_clang__) && __epic_clang__)

#include "Utils.h"

#include <stdlib.h>

namespace AutoRTFM
{

class FContext;

AUTORTFM_INTERNAL void* MemcpyToNew(void* Dst, const void* Src, size_t Size, FContext* Context);
AUTORTFM_INTERNAL void* Memcpy(void* Dst, const void* Src, size_t Size, FContext* Context);
AUTORTFM_INTERNAL void* Memmove(void* Dst, const void* Src, size_t Size, FContext* Context);
AUTORTFM_INTERNAL void* Memset(void* Dst, int Value, size_t Size, FContext* Context);

}  // namespace AutoRTFM

#endif  // (defined(__epic_clang__) && __epic_clang__)
