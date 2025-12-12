// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/Defines.h"

#include <stdlib.h>

namespace AutoRTFM
{

class FContext;

AUTORTFM_DISABLE_NO_SANITIZE void* MemcpyToNew(void* Dst, const void* Src, size_t Size, FContext* Context);
AUTORTFM_DISABLE_NO_SANITIZE void* Memcpy(void* Dst, const void* Src, size_t Size, FContext* Context);
AUTORTFM_DISABLE_NO_SANITIZE void* Memmove(void* Dst, const void* Src, size_t Size, FContext* Context);
AUTORTFM_DISABLE_NO_SANITIZE void* Memset(void* Dst, int Value, size_t Size, FContext* Context);

}  // namespace AutoRTFM

#endif  // (defined(__AUTORTFM) && __AUTORTFM)
