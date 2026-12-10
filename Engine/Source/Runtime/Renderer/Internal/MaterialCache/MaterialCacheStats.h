// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/PlatformMemory.h"
#include "Stats/Stats.h"
#include "UObject/NameTypes.h"

DECLARE_STATS_GROUP(TEXT("Material Cache CPU"), STATGROUP_MaterialCacheCPU, STATCAT_Advanced);
DECLARE_STATS_GROUP(TEXT("Material Cache GPU"), STATGROUP_MaterialCacheGPU, STATCAT_Advanced);
DECLARE_STATS_GROUP(TEXT("Material Cache GPU Grid"), STATGROUP_MaterialCacheGPUGrid, STATCAT_Advanced);
DECLARE_STATS_GROUP(TEXT("Material Cache Pages"), STATGROUP_MaterialCachePages, STATCAT_Advanced);

DECLARE_MEMORY_STAT_EXTERN(TEXT("Total"), STAT_MaterialCacheCpu, STATGROUP_MaterialCacheCPU, );
DECLARE_MEMORY_STAT_POOL_EXTERN(TEXT("Total"), STAT_MaterialCacheGpu, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU, );
DECLARE_MEMORY_STAT_POOL_EXTERN(TEXT("Total"), STAT_MaterialCacheGpuGrid, STATGROUP_MaterialCacheGPUGrid, FPlatformMemory::MCR_GPU, );

enum class EMaterialCacheMemoryKind : uint8
{
	Cpu,
	Gpu,
	GpuGrid,
};

inline FName GetMaterialCacheMemoryTotalName(EMaterialCacheMemoryKind Kind)
{
	switch (Kind)
	{
	case EMaterialCacheMemoryKind::Cpu:
		return GET_STATFNAME(STAT_MaterialCacheCpu);
	case EMaterialCacheMemoryKind::GpuGrid:
		return GET_STATFNAME(STAT_MaterialCacheGpuGrid);
	default:
		return GET_STATFNAME(STAT_MaterialCacheGpu);
	}
}

class FMaterialCacheMemoryStat
{
public:
	FMaterialCacheMemoryStat() = default;

	FMaterialCacheMemoryStat(FName InStatName, EMaterialCacheMemoryKind Kind)
#if STATS
		: StatName(InStatName)
		, TotalName(GetMaterialCacheMemoryTotalName(Kind))
#endif // STATS
	{
	}

	FMaterialCacheMemoryStat(FMaterialCacheMemoryStat&& Other)
	{
		*this = MoveTemp(Other);
	}

	FMaterialCacheMemoryStat& operator=(FMaterialCacheMemoryStat&& Other)
	{
#if STATS
		Set(0);
		StatName = Other.StatName;
		TotalName = Other.TotalName;
		Reported = Other.Reported;
		Other.Reported = 0;
#endif // STATS
		return *this;
	}

	FMaterialCacheMemoryStat(const FMaterialCacheMemoryStat&) = delete;
	FMaterialCacheMemoryStat& operator=(const FMaterialCacheMemoryStat&) = delete;

	~FMaterialCacheMemoryStat()
	{
		Set(0);
	}

	void Set(int64 Bytes)
	{
#if STATS
		const int64 Delta = Bytes - Reported;
		if (Delta == 0 || StatName.IsNone())
		{
			return;
		}

		if (Delta > 0)
		{
			INC_MEMORY_STAT_BY_FName(StatName, Delta);
			INC_MEMORY_STAT_BY_FName(TotalName, Delta);
		}
		else
		{
			DEC_MEMORY_STAT_BY_FName(StatName, -Delta);
			DEC_MEMORY_STAT_BY_FName(TotalName, -Delta);
		}

		Reported = Bytes;
#endif // STATS
	}

private:
#if STATS
	FName StatName;
	FName TotalName;
	int64 Reported = 0;
#endif // STATS
};
