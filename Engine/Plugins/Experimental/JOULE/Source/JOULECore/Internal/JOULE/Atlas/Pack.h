// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FMesh;

	struct FAtlasCell
	{
		/** Source chart of the cell: -1 = main, else an island index */
		int32 Src = -1;

		/** Uv scale applied before placement */
		double S = 1.0;

		/** Uv minimum subtracted before placement */
		double Mnx = 0.0;
		double Mny = 0.0;

		/** Placement offset in the atlas */
		double Offx = 0.0;
		double Offy = 0.0;
	};

	double SkylinePack(const std::vector<double>& CellW, const std::vector<double>& CellH,
	                   const std::vector<int32>& Order, double BinW, double Pad, bool bSkipEmpty,
	                   std::vector<Vec2>& OutPlace);

	/** Pack the main chart and the islands into one atlas; every face of every piece is a cell face */
	void PackAtlas(const FMesh& Main, const std::vector<FHoistIsland>& Islands,
	               MatX& OutV, MatX& OutRest, MatXi& OutF, VecXi& OutChart,
	               std::vector<FAtlasCell>* CellsOut = nullptr);

	void PackCharts(const std::vector<MatX>& Vs, const std::vector<MatX>& Rests,
	                const std::vector<MatXi>& Fs, const std::vector<VecXi>& Charts,
	                MatX& OutV, MatX& OutRest, MatXi& OutF, VecXi& OutChart);
}
