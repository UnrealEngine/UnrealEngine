// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

namespace UE::MeshPaintingCore
{
	/** A triangle whose UVs reach over more whole tiles than this is tiled texturing, and is not painted. */
	inline constexpr int32 GMaxUVWrapTilesPerTriangle = 16;

	/**
	 * The whole UV tiles the bounds of a triangle's UVs touch. A paint texture is taken to repeat, so a triangle paints
	 * the texels it maps to in each of them: its UVs less the tile are what lands on the texture.
	 * A triangle that only touches a tile along its edge is not in it.
	 * False for UVs that are not finite, or that reach over more than GMaxUVWrapTilesPerTriangle tiles.
	 */
	inline bool GetUVWrapTiles(FVector2D const& InUVMin, FVector2D const& InUVMax, FIntPoint& OutFirstTile, FIntPoint& OutNumTiles)
	{
		// Past this a float UV has no texel precision left anyway.
		constexpr double MaxAbsUV = 65536.0;
		if (!(FMath::Abs(InUVMin.X) < MaxAbsUV && FMath::Abs(InUVMin.Y) < MaxAbsUV && FMath::Abs(InUVMax.X) < MaxAbsUV && FMath::Abs(InUVMax.Y) < MaxAbsUV))
		{
			return false;
		}

		OutFirstTile = FIntPoint(FMath::FloorToInt32(InUVMin.X), FMath::FloorToInt32(InUVMin.Y));
		const FIntPoint LastTile(FMath::Max(OutFirstTile.X, FMath::CeilToInt32(InUVMax.X) - 1), FMath::Max(OutFirstTile.Y, FMath::CeilToInt32(InUVMax.Y) - 1));
		OutNumTiles = LastTile - OutFirstTile + FIntPoint(1, 1);
		return (int64)OutNumTiles.X * (int64)OutNumTiles.Y <= (int64)GMaxUVWrapTilesPerTriangle;
	}
}
