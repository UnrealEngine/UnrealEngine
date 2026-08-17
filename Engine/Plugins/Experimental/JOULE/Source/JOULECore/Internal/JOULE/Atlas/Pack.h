// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Solve/Hoist.h"

namespace JOULE
{
	struct FAtlasCell
	{
		int32  Src  = -1;
		double S    = 1.0;
		double Mnx  = 0.0;
		double Mny  = 0.0;
		double Offx = 0.0;
		double Offy = 0.0;
	};

	std::vector<int32> ChartKeptFaces(const std::vector<FHoistIsland>& Islands, int32 Chart, int32 NumF);

	double SkylinePack(const std::vector<double>& CellW, const std::vector<double>& CellH,
	                   const std::vector<int32>& Order, double BinW, double Pad, bool bSkipEmpty,
	                   std::vector<Vec2>& OutPlace);

	void PackAtlas(const FMesh& Main, const std::vector<FHoistIsland>& Islands,
	               MatX& OutV, MatX& OutRest, MatXi& OutF, VecXi& OutChart,
	               std::vector<FAtlasCell>* CellsOut = nullptr);

	void PackCharts(const std::vector<MatX>& Vs, const std::vector<MatX>& Rests,
	                const std::vector<MatXi>& Fs, const std::vector<VecXi>& Charts,
	                MatX& OutV, MatX& OutRest, MatXi& OutF, VecXi& OutChart);
}
