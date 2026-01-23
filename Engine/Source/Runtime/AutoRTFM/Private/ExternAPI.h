// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/CAPI.h"
#include "MemoryStats.h"

namespace AutoRTFM
{

UE_AUTORTFM_API extern autortfm_extern_api GExternAPI;

inline void* Allocate(size_t Size, size_t Alignment)
{
	FMemoryStats::UpdateBytesAllocated(Size);
	return GExternAPI.Allocate(Size, Alignment);
}

inline void* Reallocate(void* Pointer, size_t Size, size_t Alignment, size_t PreviousSize)
{
	FMemoryStats::UpdateBytesAllocated(static_cast<ptrdiff_t>(Size) - static_cast<ptrdiff_t>(PreviousSize));
	return GExternAPI.Reallocate(Pointer, Size, Alignment, PreviousSize);
}

inline void* AllocateZeroed(size_t Size, size_t Alignment)
{
	FMemoryStats::UpdateBytesAllocated(Size);
	return GExternAPI.AllocateZeroed(Size, Alignment);
}

inline void Free(void* Pointer, size_t AllocationSize)
{
	FMemoryStats::UpdateBytesAllocated(-static_cast<ptrdiff_t>(AllocationSize));
	return GExternAPI.Free(Pointer, AllocationSize);
}

}  // namespace AutoRTFM

#endif  // (defined(__AUTORTFM) && __AUTORTFM)
