// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "ExternAPI.h"
#include "Utils.h"
#include <cstdlib>

namespace AutoRTFM
{

void* ExternAPIDefaults::Allocate(size_t Size, size_t Alignment)
{
	ASSERT(Alignment <= 16); // If this fires, we need to over-allocate and manually align.
	return malloc(Size);
}

void* ExternAPIDefaults::Reallocate(void* Ptr, size_t Size, size_t Alignment)
{
	ASSERT(Alignment <= 16); // If this fires, we need to over-allocate and manually align.
	return realloc(Ptr, Size);
}

void* ExternAPIDefaults::AllocateZeroed(size_t Size, size_t Alignment)
{
	ASSERT(Alignment <= 16); // If this fires, we need to over-allocate and manually align.
	return calloc(Size, 1);
}

void ExternAPIDefaults::Free(void* Ptr)
{
	free(Ptr);
}

FAllocateFn Allocate = ExternAPIDefaults::Allocate;
FAllocateFn AllocateZeroed = ExternAPIDefaults::AllocateZeroed;
FReallocateFn Reallocate = ExternAPIDefaults::Reallocate;
FFreeFn Free = ExternAPIDefaults::Free;

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
