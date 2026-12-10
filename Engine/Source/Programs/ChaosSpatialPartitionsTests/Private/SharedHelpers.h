// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosSpatialPartitions/Common.h"

#include <limits>

namespace Chaos::SpatialPartition
{
	inline FAABB3 BuildAabbMinExtents(const FVec3& Min, const FVec3& Extents)
	{
		return FAABB3(Min, Min + Extents);
	}

	inline FAABB3 BuildAabbCenterExtents(const FVec3& Center, const FVec3& Extents)
	{
		const FVec3 Min = Center - Extents * 0.5f;
		const FVec3 Max = Center + Extents * 0.5f;
		return FAABB3(Min, Max);
	}

	inline FAABB3 Union(const FAABB3& Aabb0, const FAABB3& Aabb1)
	{
		FAABB3 Result = Aabb0;
		Result.GrowToInclude(Aabb1);
		return Result;
	}

	inline FAABB3 MakeInfiniteAabb()
	{
		const FReal Inf = std::numeric_limits<FReal>::infinity();
		return FAABB3(FVec3(-Inf), FVec3(Inf));
	}

	// Build the index for a 1D array using 3D coordinates.
	inline int32 GetIndex(const int32 X, const int32 Y, const int32 Z, const int32 CountX, const int32 CountY, const int32 /*CountZ*/)
	{
		const int32 Index = X + Y * CountX + Z * (CountX * CountY);
		return Index;
	}
} // namespace Chaos::SpatialPartition
