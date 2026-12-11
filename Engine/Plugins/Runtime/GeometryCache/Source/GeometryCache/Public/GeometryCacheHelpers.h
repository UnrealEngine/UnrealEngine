// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"

struct GeometyCacheHelpers 
{
	/**
		Use this instead of fmod when working with looping animations as fmod gives incorrect results when using negative times.
	*/
	static inline float WrapAnimationTime(float Time, float Duration)
	{
		// A track with a zero (or invalid) Duration has no interval to wrap into, and dividing by it
		// would return a NaN that then propagates into sample lookups. Note that this comparison is
		// deliberately inverted so that a NaN Duration takes this branch as well.
		if (!(Duration > 0.0f))
		{
			return 0.0f;
		}

		return Time - Duration * FMath::FloorToFloat(Time / Duration);
	}
};

namespace MeshAttribute::VertexInstance
{
	extern GEOMETRYCACHE_API const FName Velocity;
}

struct FGeometryCacheMeshData;
struct FMeshDescription;

namespace UE::GeometryCache::Utils
{
	struct FMeshDataConversionArguments
	{	
		int32 MaterialOffset = 0;
		float FramesPerSecond = 24.0f;
		bool bUseVelocitiesAsMotionVectors = true;
		bool bStoreImportedVertexNumbers = false;
	};

	GEOMETRYCACHE_API void GetGeometryCacheMeshDataFromMeshDescription(FGeometryCacheMeshData& OutMeshData, FMeshDescription& MeshDescription, const FMeshDataConversionArguments& Args);
}