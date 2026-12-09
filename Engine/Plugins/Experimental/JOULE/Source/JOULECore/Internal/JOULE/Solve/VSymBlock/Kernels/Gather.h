// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/VSymBlock/Kernels/TileLayout.h"
#include "HAL/Platform.h"

#include <cstddef>

namespace JOULE
{
	static constexpr int32 GTileGMat   = offsetof(FElementTile, GMat) / sizeof(double);
	static constexpr int32 GTileQ      = offsetof(FElementTile, Q) / sizeof(double);
	static constexpr int32 GTileCorner = offsetof(FElementTile, Corner) / sizeof(double);

	static void GatherColumnGradAndDiagImpl(const int32* GatherRowPtr, const int32* GatherRef, const double* TileData,
	                                        int32 Col, double& OutSumU, double& OutSumV, double& OutDiagCu, double& OutDiagCv)
	{
		double SumU = 0;
		double SumV = 0;
		double DiagCu = 0;
		double DiagCv = 0;
		for (int32 Ref = GatherRowPtr[Col]; Ref < GatherRowPtr[Col + 1]; ++Ref)
		{
			int32 Slot = GatherRef[Ref];
			const int32 Corner = Slot & 7;
			const int32 Lane = (Slot >> 3) & 3;
			const double* Tile = TileData + static_cast<size_t>(Slot >> 5) * GTileStride;
			SumU += Tile[GTileCorner + 8 * Corner + Lane];
			SumV += Tile[GTileCorner + 8 * Corner + 4 + Lane];
			for (int32 a = 0; a < 3; ++a)
			{
				for (int32 b = 0; b < 3; ++b)
				{
					double GProd = Tile[GTileGMat + 4 * (a * 8 + Corner) + Lane] * Tile[GTileGMat + 4 * (b * 8 + Corner) + Lane];
					DiagCu += GProd * Tile[GTileQ + 4 * (a * 6 + b) + Lane];
					DiagCv += GProd * Tile[GTileQ + 4 * ((3 + a) * 6 + (3 + b)) + Lane];
				}
			}
		}
		OutSumU = SumU;
		OutSumV = SumV;
		OutDiagCu = DiagCu;
		OutDiagCv = DiagCv;
	}

	static void GatherColumnGradOnlyImpl(const int32* GatherRowPtr, const int32* GatherRef, const double* TileData,
	                                     int32 Col, double& OutSumU, double& OutSumV)
	{
		double SumU = 0;
		double SumV = 0;
		for (int32 Ref = GatherRowPtr[Col]; Ref < GatherRowPtr[Col + 1]; ++Ref)
		{
			int32 Slot = GatherRef[Ref];
			const int32 Corner = Slot & 7;
			const int32 Lane = (Slot >> 3) & 3;
			const double* Tile = TileData + static_cast<size_t>(Slot >> 5) * GTileStride;
			SumU += Tile[GTileCorner + 8 * Corner + Lane];
			SumV += Tile[GTileCorner + 8 * Corner + 4 + Lane];
		}
		OutSumU = SumU;
		OutSumV = SumV;
	}
}
