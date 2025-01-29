// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/AutoRTFMUE.h"
#include "AutoRTFM/AutoRTFM.h"
#include "HAL/UnrealMemory.h"

void AutoRTFM::InitializeForUE()
{
	AutoRTFM::ForTheRuntime::FExternAPI ExternAPI;
	ExternAPI.Allocate = [](size_t Size, size_t Alignment)
	{
		return FMemory::Malloc(Size, Alignment);
	};
	ExternAPI.Reallocate = [](void* Pointer, size_t Size, size_t Alignment)
	{
		return FMemory::Realloc(Pointer, Size, Alignment);
	};
	ExternAPI.AllocateZeroed = [](size_t Size, size_t Alignment)
	{
		return FMemory::MallocZeroed(Size, Alignment);
	};
	ExternAPI.Free = FMemory::Free;
	AutoRTFM::ForTheRuntime::Initialize(ExternAPI);
}

#endif  // (defined(__AUTORTFM) && __AUTORTFM)
