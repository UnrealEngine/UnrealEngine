// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/MathTypes.h"
#include "JOULECore/Public/Core/JouleConfig.h"

#include <array>
#include <vector>

namespace JOULE
{
	struct FMesh;

	enum class EProjMethod : int32
	{
		Identity = 0,
		Planar = 1,
		Sdf = 2,
		Skeleton = 3,
		Curvfit = 4
	};

	struct FProjectionAssets
	{
		/** Flat index of a cell in the projection grid */
		int64 CellIndex(int32 ix, int32 iy, int32 iz) const { return (static_cast<int64>(ix) * CellNy + iy) * CellNz + iz; }
		
		/**  */
		MatX UPrime;

		/** Solved UV state */
		MatX VTilde;

		/** Grid */
		int32  Res   = 0;
		double Scale = 0.0;
		Vec3   PMin  = Vec3::Zero();
		Vec3   CellPMin  = Vec3::Zero();
		double CellScale = 0.0;
		int32  CellNx    = 0;
		int32  CellNy    = 0;
		int32  CellNz    = 0;

		/** Flat cell index (cell grid) */
		std::vector<int64> CellVf;

		/** Chosen (argmin score) */
		std::vector<int32> CellMethod;

		/** Params per method id (0..4) */
		std::vector<std::array<std::vector<double>, 5>> CellMenuParams;

		/** Read-error per method (INF = n/a) */
		std::vector<std::array<double, 5>> CellMenuScore;

		/** False when the bake stage is skipped -> canon path */
		bool bBaked = false;
	};

	FProjectionAssets BakeProjection(const FBuildContext& Ctx, FMesh& Mesh);

	std::string PackProjectionBin(const FProjectionAssets& Assets);
}
