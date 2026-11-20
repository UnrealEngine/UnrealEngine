// Copyright Epic Games, Inc. All Rights Reserved.

#include "MemoryToolset.h"

#include "HAL/PlatformMemory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MemoryToolset)

FProcessMemoryStats::FProcessMemoryStats(const FPlatformMemoryStats& Stats)
	: UsedPhysicalBytes(static_cast<int64>(Stats.UsedPhysical))
	, PeakUsedPhysicalBytes(static_cast<int64>(Stats.PeakUsedPhysical))
#if PLATFORM_WINDOWS
	, UsedPrivatePhysicalBytes(static_cast<int64>(Stats.UsedPrivatePhysical))
	, PeakUsedPrivatePhysicalBytes(static_cast<int64>(Stats.PeakUsedPrivatePhysical))
#endif
	, UsedVirtualBytes(static_cast<int64>(Stats.UsedVirtual))
	, PeakUsedVirtualBytes(static_cast<int64>(Stats.PeakUsedVirtual))
	, AvailablePhysicalBytes(static_cast<int64>(Stats.AvailablePhysical))
	, TotalPhysicalBytes(static_cast<int64>(Stats.TotalPhysical))
{
}

FProcessMemoryStats UMemoryToolset::GetProcessMemory()
{
	return FProcessMemoryStats(FPlatformMemory::GetStats());
}
