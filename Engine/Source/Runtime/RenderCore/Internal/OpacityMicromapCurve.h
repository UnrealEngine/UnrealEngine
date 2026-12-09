// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/IntPoint.h"

namespace UE::OpacityMicromap
{
	/**
	 * Corners of one micro-triangle on the integer lattice of a subdivision level: barycentric (u, v), the weights of V1 and V2, scaled by 2^SubdivisionLevel. 
	 * Corners are in the order the curve labels them (entry, middle, exit).
	 */
	struct FMicroTriangleCorners
	{
		FIntPoint Corners[3];
	};

	/**
	 * Maps a micro-triangle index to its corners, following the DXR / Vulkan opacity micromap layout.
	 * Must match GetOpacityMicromapMicroTriangle() in Engine/Shaders/Private/RayTracing/OpacityMicromapCurve.ush.
	 */
	RENDERCORE_API FMicroTriangleCorners GetMicroTriangleCorners(uint32 MicroTriangleIndex, uint32 SubdivisionLevel);

	/**
	 * Finds the micro-triangle strictly containing a point by geometric descent through the four children at each level,
	 * independently of the index decoding in GetMicroTriangleCorners. The point is on the lattice scaled by 3, so micro-triangle
	 * centroids (sum of the corners) are exact. Returns MAX_uint32 for points on an edge or outside the base triangle.
	 */
	RENDERCORE_API uint32 FindMicroTriangle(const FIntPoint& TripledLatticePoint, uint32 SubdivisionLevel);

	inline uint32 GetNumMicroTriangles(uint32 SubdivisionLevel)
	{
		return 1u << (2 * SubdivisionLevel);
	}
}
