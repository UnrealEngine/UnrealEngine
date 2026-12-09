// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>

namespace JOULE
{
	struct FVoxelGrid
	{
		/** Grid origin: the lo corner of cell (0,0,0) */
		Vec3 PMin = Vec3::Zero();

		/** Voxels per world unit */
		double Scale = 0.0;

		/** Cells per axis */
		int32 Res = 0;

		/** A cell index brought inside [0, Res) */
		int32 ClampCell(int32 Cell) const
		{
			return std::min(Res - 1, std::max(0, Cell));
		}
	};

	/**
	 * Fit a grid to the mesh rest bbox: pad = extent*1e-3 + 1e-9, Scale = Res / (max-axis padded extent).
	 * Bit-identical to the historical Reduce::MakeGrid / FieldCache::BuildCache derivation.
	 */
	inline FVoxelGrid FitVoxelGrid(const MatX& RestPositions, int32 Res)
	{
		Vec3 Lo = RestPositions.colwise().minCoeff().transpose();
		Vec3 Hi = RestPositions.colwise().maxCoeff().transpose();

		const Vec3 Extent = Hi - Lo;
		const Vec3 Pad = Extent * 1e-3 + Vec3::Constant(1e-9);
		Lo -= Pad;
		Hi += Pad;

		const double Scale = Res / (Hi - Lo).maxCoeff();
		return FVoxelGrid{Lo, Scale, Res};
	}
}
