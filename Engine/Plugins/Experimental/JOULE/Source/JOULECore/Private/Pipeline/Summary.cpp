// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Pipeline/Pipeline.h"
#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/JouleField.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cstddef>
#include <vector>

void JOULE::FillSummary(const FBuildContext& Ctx, FSolvedChartSet& Set, FJOULEResult& Result)
{
	const std::vector<FChart*> Finals = Set.Finals();
	const std::vector<FChart*> Pieces = Set.AllPieces();
	const int32 NumFinals = static_cast<int32>(Finals.size());

	double TotalArea = 0.0;
	for (FChart* Piece : Pieces)
	{
		TotalArea += Piece->Mesh.SurfaceArea;
	}

	// Every piece: its energies, validity, area share and its own trace. The field energy is the one the solver
	// optimised (the trace's last value): a piece whose session is gone cannot recompute it
	size_t LongestTrace = 0;
	Result.Summary.Charts.Reset();
	for (int32 Index = 0; Index < static_cast<int32>(Pieces.size()); ++Index)
	{
		FChart& Piece = *Pieces[Index];
		FJOULEResult::FChartStat Stat;
		Stat.NumVerts = Piece.Mesh.NumVerts();
		Stat.SD = SD::Distortion(Piece.Mesh, Piece.Mesh.V);
		Stat.bInjective = Piece.Mesh.CheckInversion();
		Stat.AreaShare = TotalArea > 0.0 ? Piece.Mesh.SurfaceArea / TotalArea : 0.0;

		const FCutTrace* Trace = nullptr;
		if (Index < NumFinals)
		{
			Trace = Index < static_cast<int32>(Set.Traces.size()) ? &Set.Traces[Index] : nullptr;
		}
		else if (Index - NumFinals < static_cast<int32>(Set.IslandTraces.size()))
		{
			Trace = &Set.IslandTraces[Index - NumFinals];
		}

		if (Trace)
		{
			for (double Value : Trace->Joule)
			{
				Stat.Trace.Add(Value);
			}
		}

		if (Stat.Trace.IsEmpty())
		{
			Stat.Trace.Add(Distortion(Ctx, Piece, Piece.Mesh.V));
		}

		Stat.Joule = Stat.Trace.Last();

		LongestTrace = std::max(LongestTrace, static_cast<size_t>(Stat.Trace.Num()));
		Result.Summary.Charts.Add(Stat);
	}

	// The aggregate trace: area-weighted over the pieces, a shorter trace holding its last value
	Result.Summary.Joule.Reset();
	for (size_t k = 0; k < LongestTrace; ++k)
	{
		double Weighted = 0.0;
		for (const FJOULEResult::FChartStat& Stat : Result.Summary.Charts)
		{
			const int32 Last = Stat.Trace.Num() - 1;
			Weighted += Stat.AreaShare * Stat.Trace[std::min(static_cast<int32>(k), Last)];
		}

		Result.Summary.Joule.Add(Weighted);
	}

	// Every committed slit: the finals', the islands' and those of charts that severed
	Result.Summary.NumSlits = Set.SeverSlits;
	for (const FCutTrace& Trace : Set.Traces)
	{
		Result.Summary.NumSlits += static_cast<int32>(Trace.Slits.size());
	}

	for (const FCutTrace& Trace : Set.IslandTraces)
	{
		Result.Summary.NumSlits += static_cast<int32>(Trace.Slits.size());
	}

	Result.Summary.Comps.Reset();
	Result.Summary.bInjective = true;
	Result.Summary.bManifold = true;
	for (FChart* Piece : Pieces)
	{
		Result.Summary.Comps.Add(NumComponents(Piece->Mesh));
		Result.Summary.bInjective = Result.Summary.bInjective && Piece->Mesh.CheckInversion();
		Result.Summary.bManifold = Result.Summary.bManifold && IsManifoldBoundary(Piece->Mesh);
	}
}
