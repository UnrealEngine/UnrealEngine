// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/RayCoef.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/Common.h"
#include "JOULECore/Internal/JOULE/Solve/VSymBlock/VSymBlockSimd.h"
#include "HAL/Platform.h"
#include <algorithm>
#include <cstddef>
#include <vector>

namespace JOULE
{
	static constexpr int32 GLadderRungs = 20;
	
	static void LadderEnergyBlock(const std::vector<double>& Coef, int32 NumTris, const double* StepLadder, int32 Block, double* BlockEnergy)
	{
		const int32 Base = 4 * Block;
		const int32 Tri0 = Base;
		const int32 Tri1 = std::min(Base + 1, NumTris - 1);
		const int32 Tri2 = std::min(Base + 2, NumTris - 1);
		const int32 Tri3 = std::min(Base + 3, NumTris - 1);
		
		FSimd4 CoefLanes[8];
		for (int32 i = 0; i < 8; ++i)
		{
			CoefLanes[i] = Gather4(Coef[8 * Tri0 + i], Coef[8 * Tri1 + i], Coef[8 * Tri2 + i], Coef[8 * Tri3 + i]);
		}
		
		const int32 Count = std::min(4, NumTris - Base);
		for (int32 j = 0; j < GLadderRungs; ++j)
		{
			const AlignedDouble4 LaneEnergy(TriEnergyAtT(CoefLanes, FSimd4(StepLadder[j])).R);
			
			double Sum = 0.0;
			for (int32 LaneIdx = 0; LaneIdx < Count; ++LaneIdx)
			{
				Sum += LaneEnergy[LaneIdx];
			}
			
			BlockEnergy[j] = Sum;
		}
	}

	static void ReduceLadderEnergies(const std::vector<double>& MeshCoef, int32 NumMeshTris,
	                                 const std::vector<double>& AirCoef, int32 NumAirTris,
	                                 const double* StepLadder, std::vector<double>& Partial, double* OutLadder)
	{
		const int32 MeshBlocks = (NumMeshTris + 3) / 4;
		const int32 AirBlocks = NumAirTris ? (NumAirTris + 3) / 4 : 0;

		SolverParallelFor(MeshBlocks + AirBlocks, [&](int32 Block)
		{
			double* BlockEnergy = &Partial[static_cast<size_t>(Block) * GLadderRungs];
			if (Block < MeshBlocks)
			{
				LadderEnergyBlock(MeshCoef, NumMeshTris, StepLadder, Block, BlockEnergy);
			}
			else
			{
				LadderEnergyBlock(AirCoef, NumAirTris, StepLadder, Block - MeshBlocks, BlockEnergy);
			}
		});

		for (int32 Block = 0; Block < MeshBlocks + AirBlocks; ++Block)
		{
			const double* BlockEnergy = &Partial[static_cast<size_t>(Block) * GLadderRungs];
			for (int32 j = 0; j < GLadderRungs; ++j)
			{
				OutLadder[j] += BlockEnergy[j];
			}
		}
	}
}
