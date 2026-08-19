// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>

namespace JOULE
{
	/** A voxel grid. World -> voxel: Q = (P - PMin) * Scale; cell = floor(Q) clamped to [0, Res). */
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

		/** Clamped cell index of P along one axis */
		int32 CellAlongAxis(const Vec3& P, int32 Axis) const
		{
			return ClampCell(static_cast<int32>(std::floor((P[Axis] - PMin[Axis]) * Scale)));
		}

		/** Flat voxel id (i*Res+j)*Res+k of the cell containing P (clamped to the grid) */
		int64 Flat(const Vec3& P) const
		{
			const int32 CellX = CellAlongAxis(P, 0);
			const int32 CellY = CellAlongAxis(P, 1);
			const int32 CellZ = CellAlongAxis(P, 2);

			return (static_cast<int64>(CellX) * Res + CellY) * Res + CellZ;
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
