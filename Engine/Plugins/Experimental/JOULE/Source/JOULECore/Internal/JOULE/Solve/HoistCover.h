// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

#include "HAL/Platform.h"

#include <set>
#include <vector>

namespace JOULE
{
	struct FMesh;

	static constexpr int64 GCellKeyRadix = 1024;

	struct FCoverCluster
	{
		std::vector<int> Faces;
	};

	struct FCoverVolume
	{
		std::set<int64> Cells;
	};

	inline int64 PackCellKey(int32 i, int32 j, int32 k)
	{
		return (static_cast<int64>(i) * GCellKeyRadix + j) * GCellKeyRadix + k;
	}

	inline void UnpackCellKey(int64 Key, int32& OutI, int32& OutJ, int32& OutK)
	{
		OutK = static_cast<int32>(Key % GCellKeyRadix);
		OutJ = static_cast<int32>((Key / GCellKeyRadix) % GCellKeyRadix);
		OutI = static_cast<int32>(Key / (GCellKeyRadix * GCellKeyRadix));
	}

	/** Radial cover of the hot faces as sets of voxel cells; Vc holds the sampled voxel of every face */
	std::vector<FCoverVolume> RadialCoverCells(const FMesh& Mesh, const MatXi& Vc, const VecX& Sd, double GapK, double ThrMult);

	std::set<int64> LargestCellCC(const std::set<int64>& Cells);
}
