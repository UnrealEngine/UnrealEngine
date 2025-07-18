// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/MemoryTrackingAllocationPolicy.h"


namespace mu::MemoryCounters
{
	struct FInternalMemoryCounter
	{
		static MUTABLERUNTIME_API std::atomic<SSIZE_T>& Get();
	};
}


namespace mu
{
	using AllocType = FDefaultMemoryTrackingAllocator<MemoryCounters::FInternalMemoryCounter>;

	template<class Type, class Alloc = AllocType >
	using TMemoryTrackedArray = TArray<Type, Alloc>;
}