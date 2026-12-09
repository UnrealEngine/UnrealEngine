// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Pipeline/VizTransfer.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

#include <cstddef>
#include <utility>
#include <vector>

static constexpr int64 GBinElemBytes = 4;
static constexpr int64 GTransferBinArrays = 4;
static constexpr int64 GBytesPerMiB = 1024 * 1024;

static void EmitTransferPart(const JOULE::FBuildContext& Ctx, JOULE::FVizSink* Rec, const char* Part,
                             const TArray<FVector3d>& Pos, const TArray<int32>& Idx, const TArray<FVector2f>& Uv,
                             const TArray<int32>& FaceChart, int32 NumSplit, int32 Injective,
                             const TArray<FVector3f>& PackXf = TArray<FVector3f>())
{
	const int32 NumVerts = Pos.Num();
	const int32 NumTris  = Idx.Num() / 3;

	if (NumVerts == 0 || NumTris == 0 || Uv.Num() != NumVerts)
	{
		JOULE_LOG(Display, Viz, "Transfer '%hs': nothing to stream (verts=%d tris=%d uvs=%d)", Part, NumVerts, NumTris, Uv.Num());
		return;
	}

	int32 MaxChart = 0;
	const bool bHaveChart = (FaceChart.Num() == NumTris);
	if (bHaveChart)
	{
		for (const int32 Chart : FaceChart)
		{
			MaxChart = FMath::Max(MaxChart, Chart);
		}
	}
	const bool bSendChart = bHaveChart && MaxChart > 0;

	const int64 Bytes = GBinElemBytes * GTransferBinArrays
		+ GBinElemBytes * 3 * NumTris
		+ (bSendChart ? GBinElemBytes * NumTris : 0)
		+ GBinElemBytes * 3 * NumVerts
		+ GBinElemBytes * 2 * NumVerts;

	const int64 CapMB = Ctx.Config.Run.VizTransferMaxMB;
	if (CapMB > 0 && Bytes > CapMB * GBytesPerMiB)
	{
		JOULE_LOG(Display, Viz, "Transfer '%hs': SKIPPED -- %.1f MiB exceeds VizTransferMaxMB=%lld (%d verts, %d tris)",
			Part, Bytes / static_cast<double>(GBytesPerMiB), static_cast<int64>(CapMB), NumVerts, NumTris);
		return;
	}

	std::vector<int> IdxOut(static_cast<size_t>(NumTris) * 3);
	for (int32 i = 0; i < 3 * NumTris; ++i)
	{
		IdxOut[i] = Idx[i];
	}

	std::vector<int> ChartOut;
	if (bSendChart)
	{
		ChartOut.resize(static_cast<size_t>(NumTris));
		for (int32 Tri = 0; Tri < NumTris; ++Tri)
		{
			ChartOut[Tri] = FaceChart[Tri];
		}
	}

	std::vector<float> PosOut(static_cast<size_t>(NumVerts) * 3);
	std::vector<float> UvOut(static_cast<size_t>(NumVerts) * 2);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		PosOut[3 * Vert] = static_cast<float>(Pos[Vert].X);
		PosOut[3 * Vert + 1] = static_cast<float>(Pos[Vert].Y);
		PosOut[3 * Vert + 2] = static_cast<float>(Pos[Vert].Z);
		UvOut[2 * Vert] = Uv[Vert].X;
		UvOut[2 * Vert + 1] = Uv[Vert].Y;
	}

	JOULE::Events::FTransferStats Stats;
	Stats.NumVerts = NumVerts;
	Stats.NumTris = NumTris;
	Stats.NumCharts = MaxChart + 1;
	Stats.NumSplit = NumSplit;
	Stats.Inj = Injective;
	Stats.Bin = Rec->NextBinId();
	if (Stats.Bin >= 0)
	{
		Rec->PutBin(Stats.Bin, JOULE::PackMeshBin({&IdxOut, &ChartOut}, {&PosOut, &UvOut}));
	}

	std::vector<float> XfOut;
	XfOut.reserve(3 * PackXf.Num());
	for (const FVector3f& Xf : PackXf)
	{
		XfOut.push_back(Xf.X);
		XfOut.push_back(Xf.Y);
		XfOut.push_back(Xf.Z);
	}

	Rec->Emit(JOULE::Events::Transfer(Part, Rec->NextTopoId(), Stats, XfOut));
	JOULE_LOG(Display, Viz, "Transfer '%hs': %d verts, %d tris, %d charts, %.1f MiB",
		Part, NumVerts, NumTris, Stats.NumCharts, Bytes / static_cast<double>(GBytesPerMiB));
}

void JOULE::EmitVizTransfer(const FBuildContext& Ctx, FVizSink* Rec, FDeferDoneSink& DeferDone, const FJOULEMesh& InputMesh,
                            const FJOULEResult& Result)
{
	const int32 PreInjective  = Result.Validation.bValidated ? (Result.Validation.bPreInjective ? 1 : 0) : -1;
	const int32 PostInjective = Result.Validation.bValidated ? (Result.Validation.bPostInjective ? 1 : 0) : -1;

	EmitTransferPart(Ctx, Rec, "coarse", Result.Source.Positions, Result.Source.Indices, Result.Source.UVs,
		Result.Source.FaceChartIndices, /*NumSplit*/ -1, PreInjective);
	EmitTransferPart(Ctx, Rec, "fine", Result.Transfer.Positions, Result.Transfer.Indices, Result.Transfer.VertexUVs,
		Result.Transfer.FaceChartIndices, Result.Transfer.Positions.Num() - InputMesh.Vertices.Num(), PostInjective,
		Result.Transfer.ChartPackTransforms);

	static constexpr double GMsPerSecond = 1000.0;
	
	Rec->Emit(DeferDone.HeldDone.empty()
		? JOULE::Events::Done(Result.Summary.NumSlits, Result.Summary.Joule.IsEmpty() ? 0.0 : Result.Summary.Joule.Last(),
			Result.Summary.TotalMs / GMsPerSecond)
		: std::move(DeferDone.HeldDone));
}
