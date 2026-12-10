// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"

namespace UE::Geometry { class FDynamicMesh3; }

/** Rasterized XY footprint of an input mesh, stored as a byte mask and progressively coarser mip levels.
 *  A coarse cell is occupied if any cell beneath it is occupied. Occupied cells contain 255; empty cells contain zero. */
struct FWaterOccupancyMaskData
{
	/** Lower corner of the base grid in mesh-local XY. */
	FVector2D Origin = FVector2D::ZeroVector;

	/** Actual base cell width; increased from the request when needed to fit the resolution limit. */
	double CellSize = 1.0;

	/** Independent power-of-two dimensions of the base mip. */
	FIntPoint Resolution = FIntPoint::ZeroValue;

	/** Byte offset of each mip into Pixels, from the base level through 1x1. */
	TArray<int32> MipOffsets;

	/** Row-major bytes for all mips, with 0 for empty and 255 for occupied. */
	TArray<uint8> Pixels;
};

namespace WaterOccupancyMask
{
	/** Conservatively rasterize local XY triangles expanded by GeometryMargin in mesh units, then build max mips. */
	bool Build(const UE::Geometry::FDynamicMesh3& Mesh, double CellSize, double GeometryMargin, FWaterOccupancyMaskData& OutData);
}
