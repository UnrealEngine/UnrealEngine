// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GNumProjMethods = 5;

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
		int64 CellIndex(int32 Ix, int32 Iy, int32 Iz) const
		{
			return (static_cast<int64>(Ix) * CellNy + Iy) * CellNz + Iz;
		}

		/** The solved field state read-fit to the chart */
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
		std::vector<std::array<std::vector<double>, GNumProjMethods>> CellMenuParams;

		/** Read-error per method (INF = n/a) */
		std::vector<std::array<double, GNumProjMethods>> CellMenuScore;

		/** False when the bake stage is skipped -> canon path */
		bool bBaked = false;
	};
}
