// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Transfer/VolumetricTransfer.h"
#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/RunFrame.h"
#include "JOULECore/Internal/JOULE/Field/FieldEvaluate.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CoarseAssembly.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SeamUvAssign.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <limits>
#include <vector>

static constexpr int32 GVolumetricVertBatch = 4096;
static constexpr int32 GVolumetricFillPasses = 64;
static constexpr float GVolumetricMinAtlasExtent = 1e-12f;
static constexpr float GVolumetricSpanFrac = 0.1f;

enum class EVolumetricRead : uint8
{
	Resolved,
	NoLeaf,
	Undetermined,
	Filled,
	Unresolved
};

struct FVolumetricReadStats
{
	/** Vertices read from exactly one determined piece */
	int32 Resolved = 0;

	/** Vertices determined by more than one piece, the first taken */
	int32 Ambiguous = 0;

	/** Vertices outside every piece's lattice */
	int32 NoLeaf = 0;

	/** Vertices inside a lattice but on undetermined corners only */
	int32 Undetermined = 0;

	/** Unread vertices given their neighbours' mean uv */
	int32 Filled = 0;

	/** Vertices left at the atlas origin */
	int32 Unresolved = 0;

	/** Faces whose corners read different pieces */
	int32 StraddlingFaces = 0;

	/** Faces with an unresolved corner */
	int32 UnresolvedFaces = 0;

	/** Faces with a corner read on overlapping sheets */
	int32 AmbiguousFaces = 0;

	/** Faces whose uv extent spans a large part of the atlas */
	int32 SpanningFaces = 0;
};

struct FVolumetricUvBounds
{
	/** Lower uv corner */
	FVector2f Lo = FVector2f(std::numeric_limits<float>::max(), std::numeric_limits<float>::max());

	/** Upper uv corner */
	FVector2f Hi = FVector2f(-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max());
};

struct FVolumetricFaceCounts
{
	/** Faces whose corners read different pieces */
	int32 Straddling = 0;

	/** Faces with an unresolved corner */
	int32 Unresolved = 0;

	/** Faces with a corner read on overlapping sheets */
	int32 Ambiguous = 0;

	/** Faces whose uv extent spans a large part of the atlas */
	int32 Spanning = 0;
};

static void ReadVertex(const JOULE::FFieldTransferSource& Source, const JOULE::Vec3& P, JOULE::Vec2& OutUv, int32& OutPiece, EVolumetricRead& OutRead, bool& bOutAmbiguous)
{
	OutPiece = INDEX_NONE;
	OutRead = EVolumetricRead::NoLeaf;
	bOutAmbiguous = false;
	for (int32 Piece = 0; Piece < static_cast<int32>(Source.Pieces.size()); ++Piece)
	{
		const JOULE::FCarriedPiece& Carried = Source.Pieces[Piece];
		const int32 Leaf = JOULE::LocatePieceLeaf(Carried, P);
		if (Leaf == INDEX_NONE)
		{
			continue;
		}

		JOULE::Vec2 Uv = JOULE::Vec2::Zero();
		bool bDetermined = false;
		if (!JOULE::EvaluatePieceField(Carried, Leaf, P, Uv, bDetermined) || !bDetermined)
		{
			OutRead = OutRead == EVolumetricRead::Resolved ? OutRead : EVolumetricRead::Undetermined;
			continue;
		}

		// The first determined piece answers; a second one means the sheets overlap here
		if (OutPiece != INDEX_NONE)
		{
			bOutAmbiguous = true;
			break;
		}

		OutUv = Uv;
		OutPiece = Piece;
		OutRead = EVolumetricRead::Resolved;
	}
}

static void FillFromNeighbours(const JOULE::FJOULEMesh& Orig, std::vector<JOULE::Vec2>& Uv, std::vector<EVolumetricRead>& Read, FVolumetricReadStats& Stats)
{
	const int32 NumVerts = Orig.Vertices.Num();
	const int32 NumTris = Orig.Indices.Num() / 3;

	// Only the unread vertices take part, slot = index into the unread list
	std::vector<int32> Unread;
	std::vector<int32> SlotOf(NumVerts, INDEX_NONE);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		if (Read[Vert] != EVolumetricRead::Resolved)
		{
			SlotOf[Vert] = static_cast<int32>(Unread.size());
			Unread.push_back(Vert);
		}
	}

	const int32 NumUnread = static_cast<int32>(Unread.size());

	// Unread vertex adjacency through the input faces
	std::vector<int32> Start(NumUnread + 1, 0);
	for (int32 Corner = 0; Corner < Orig.Indices.Num(); ++Corner)
	{
		const int32 Slot = SlotOf[Orig.Indices[Corner]];
		if (Slot != INDEX_NONE)
		{
			Start[Slot + 1] += 2;
		}
	}

	for (int32 Slot = 0; Slot < NumUnread; ++Slot)
	{
		Start[Slot + 1] += Start[Slot];
	}

	std::vector<int32> Cursor(Start.begin(), Start.end() - 1);
	std::vector<int32> Neighbour(Start[NumUnread]);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 Slot = SlotOf[Orig.Indices[3 * Tri + k]];
			if (Slot != INDEX_NONE)
			{
				Neighbour[Cursor[Slot]++] = Orig.Indices[3 * Tri + (k + 1) % 3];
				Neighbour[Cursor[Slot]++] = Orig.Indices[3 * Tri + (k + 2) % 3];
			}
		}
	}

	// Jacobi passes: an unread vertex takes the mean of its read neighbours
	std::vector<JOULE::Vec2> NextUv(NumUnread);
	std::vector<EVolumetricRead> NextRead(NumUnread);
	for (int32 Pass = 0; Pass < GVolumetricFillPasses; ++Pass)
	{
		for (int32 Slot = 0; Slot < NumUnread; ++Slot)
		{
			const int32 Vert = Unread[Slot];
			NextUv[Slot] = Uv[Vert];
			NextRead[Slot] = Read[Vert];
			if (Read[Vert] == EVolumetricRead::Filled)
			{
				continue;
			}

			JOULE::Vec2 Sum = JOULE::Vec2::Zero();
			int32 Count = 0;
			for (int32 i = Start[Slot]; i < Start[Slot + 1]; ++i)
			{
				const int32 Other = Neighbour[i];
				if (Read[Other] == EVolumetricRead::Resolved || Read[Other] == EVolumetricRead::Filled)
				{
					Sum += Uv[Other];
					++Count;
				}
			}

			if (Count > 0)
			{
				NextUv[Slot] = Sum / static_cast<double>(Count);
				NextRead[Slot] = EVolumetricRead::Filled;
			}
		}

		int32 NumFilled = 0;
		for (int32 Slot = 0; Slot < NumUnread; ++Slot)
		{
			const int32 Vert = Unread[Slot];
			NumFilled += NextRead[Slot] == EVolumetricRead::Filled && Read[Vert] != EVolumetricRead::Filled;
			Uv[Vert] = NextUv[Slot];
			Read[Vert] = NextRead[Slot];
		}

		Stats.Filled += NumFilled;
		if (NumFilled == 0)
		{
			break;
		}
	}

	for (const int32 Vert : Unread)
	{
		if (Read[Vert] != EVolumetricRead::Filled)
		{
			Read[Vert] = EVolumetricRead::Unresolved;
			Uv[Vert] = JOULE::Vec2::Zero();
			++Stats.Unresolved;
		}
	}
}

void JOULE::VolumetricTransfer(const FBuildContext& Ctx, const FJOULEMesh& Orig, FSolvedChartSet& Set, FJOULEResult& Out, const FRunFrame& Frame)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::VolumetricTransfer);
	const double TimeStart = FPlatformTime::Seconds();

	const FNppCoarseAssembly Coarse = AssembleCoarse(Set);
	FillSource(Coarse, Out);

	int32 SkippedPieces = 0;
	const FFieldTransferSource Source = BuildFieldTransferSource(Ctx, Set, Coarse, SkippedPieces);
	const double TimeSource = FPlatformTime::Seconds();

	// Every input vertex reads the field where it sits
	const int32 NumVerts = Orig.Vertices.Num();
	const int32 NumTris = Orig.Indices.Num() / 3;
	std::vector<Vec2> Uv(NumVerts, Vec2::Zero());
	std::vector<int32> PieceOfVert(NumVerts, INDEX_NONE);
	std::vector<EVolumetricRead> Read(NumVerts, EVolumetricRead::NoLeaf);
	std::vector<uint8> Ambiguous(NumVerts, 0);
	ParallelFor(TEXT("VolumetricRead"), NumVerts, GVolumetricVertBatch, [&](int32 Vert)
	{
		const FVector3d& V = Orig.Vertices[Vert];
		bool bAmbiguous = false;
		ReadVertex(Source, Vec3(V.X, V.Y, V.Z), Uv[Vert], PieceOfVert[Vert], Read[Vert], bAmbiguous);
		Ambiguous[Vert] = bAmbiguous ? 1 : 0;
	});

	FVolumetricReadStats Stats;
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Stats.Resolved += Read[Vert] == EVolumetricRead::Resolved;
		Stats.NoLeaf += Read[Vert] == EVolumetricRead::NoLeaf;
		Stats.Undetermined += Read[Vert] == EVolumetricRead::Undetermined;
		Stats.Ambiguous += Ambiguous[Vert];
	}

	if (Stats.Resolved < NumVerts)
	{
		FillFromNeighbours(Orig, Uv, Read, Stats);
	}

	const double TimeRead = FPlatformTime::Seconds();

	// Atlas bounds over the read uvs, reduced per batch
	const int32 NumVertBatches = (NumVerts + GVolumetricVertBatch - 1) / GVolumetricVertBatch;
	std::vector<FVolumetricUvBounds> BatchBounds(NumVertBatches);
	ParallelFor(TEXT("VolumetricBounds"), NumVertBatches, 1, [&](int32 Batch)
	{
		FVolumetricUvBounds& Bounds = BatchBounds[Batch];
		const int32 End = std::min(NumVerts, (Batch + 1) * GVolumetricVertBatch);
		for (int32 Vert = Batch * GVolumetricVertBatch; Vert < End; ++Vert)
		{
			const FVector2f VertexUv(static_cast<float>(Uv[Vert](0)), static_cast<float>(Uv[Vert](1)));
			Bounds.Lo = FVector2f(FMath::Min(Bounds.Lo.X, VertexUv.X), FMath::Min(Bounds.Lo.Y, VertexUv.Y));
			Bounds.Hi = FVector2f(FMath::Max(Bounds.Hi.X, VertexUv.X), FMath::Max(Bounds.Hi.Y, VertexUv.Y));
		}
	});

	FVolumetricUvBounds Bounds;
	for (const FVolumetricUvBounds& Batch : BatchBounds)
	{
		Bounds.Lo = FVector2f(FMath::Min(Bounds.Lo.X, Batch.Lo.X), FMath::Min(Bounds.Lo.Y, Batch.Lo.Y));
		Bounds.Hi = FVector2f(FMath::Max(Bounds.Hi.X, Batch.Hi.X), FMath::Max(Bounds.Hi.Y, Batch.Hi.Y));
	}

	// The same atlas normalisation as the projection transfer, so the export reads the source where the fine uv is
	const FVector2f Lo = Bounds.Lo;
	const float Extent = FMath::Max(FMath::Max(Bounds.Hi.X - Lo.X, Bounds.Hi.Y - Lo.Y), GVolumetricMinAtlasExtent);

	Out.Transfer.Positions.SetNumUninitialized(NumVerts);
	Out.Transfer.VertexUVs.SetNumUninitialized(NumVerts);
	Out.Transfer.VertexSources.SetNumUninitialized(NumVerts);
	ParallelFor(TEXT("VolumetricWrite"), NumVerts, GVolumetricVertBatch, [&](int32 Vert)
	{
		const FVector2f VertexUv(static_cast<float>(Uv[Vert](0)), static_cast<float>(Uv[Vert](1)));
		Out.Transfer.Positions[Vert] = Orig.Vertices[Vert];
		Out.Transfer.VertexUVs[Vert] = (VertexUv - Lo) / Extent;
		Out.Transfer.VertexSources[Vert] = FVertexSource{};
		Out.Transfer.VertexSources[Vert].Vertices[0] = Vert;
	});

	for (FVector2f& SourceUv : Out.Source.UVs)
	{
		SourceUv = (SourceUv - Lo) / Extent;
	}

	int32 NumCharts = 1;
	for (int32 Vert = 0; Vert < static_cast<int32>(Coarse.Chart.size()); ++Vert)
	{
		NumCharts = std::max(NumCharts, Coarse.Chart(Vert) + 1);
	}

	Out.Transfer.ChartPackTransforms.SetNumUninitialized(NumCharts);
	for (int32 Chart = 0; Chart < NumCharts; ++Chart)
	{
		Out.Transfer.ChartPackTransforms[Chart] = FVector3f(1.0f / Extent, -Lo.X / Extent, -Lo.Y / Extent);
	}

	// Faces keep the input connectivity; the chart is the piece the first read corner saw
	Out.Transfer.Indices = Orig.Indices;
	Out.Transfer.FaceChartIndices.SetNumUninitialized(NumTris);
	const int32 NumFaceBatches = (NumTris + GVolumetricVertBatch - 1) / GVolumetricVertBatch;
	std::vector<FVolumetricFaceCounts> BatchCounts(NumFaceBatches);
	ParallelFor(TEXT("VolumetricFaces"), NumFaceBatches, 1, [&](int32 Batch)
	{
		FVolumetricFaceCounts& Counts = BatchCounts[Batch];
		const int32 End = std::min(NumTris, (Batch + 1) * GVolumetricVertBatch);
		for (int32 Tri = Batch * GVolumetricVertBatch; Tri < End; ++Tri)
		{
			int32 Chart = 0;
			int32 FirstPiece = INDEX_NONE;
			bool bStraddles = false;
			bool bUnresolved = false;
			bool bAmbiguous = false;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vert = Orig.Indices[3 * Tri + Corner];
				bUnresolved = bUnresolved || Read[Vert] == EVolumetricRead::Unresolved;
				bAmbiguous = bAmbiguous || Ambiguous[Vert] != 0;
				const int32 Piece = PieceOfVert[Vert];
				if (Piece == INDEX_NONE)
				{
					continue;
				}

				bStraddles = bStraddles || (FirstPiece != INDEX_NONE && Piece != FirstPiece);
				if (FirstPiece == INDEX_NONE)
				{
					FirstPiece = Piece;
					Chart = Piece;
				}
			}

			// Faces that interpolate across a seam show as uv extents a good part of the atlas wide
			const FVector2f& A = Out.Transfer.VertexUVs[Orig.Indices[3 * Tri]];
			const FVector2f& B = Out.Transfer.VertexUVs[Orig.Indices[3 * Tri + 1]];
			const FVector2f& C = Out.Transfer.VertexUVs[Orig.Indices[3 * Tri + 2]];
			const float Span = FMath::Max(FMath::Max3(A.X, B.X, C.X) - FMath::Min3(A.X, B.X, C.X), FMath::Max3(A.Y, B.Y, C.Y) - FMath::Min3(A.Y, B.Y, C.Y));

			Out.Transfer.FaceChartIndices[Tri] = Chart;
			Counts.Straddling += bStraddles ? 1 : 0;
			Counts.Unresolved += bUnresolved ? 1 : 0;
			Counts.Ambiguous += bAmbiguous ? 1 : 0;
			Counts.Spanning += Span > GVolumetricSpanFrac ? 1 : 0;
		}
	});

	for (const FVolumetricFaceCounts& Counts : BatchCounts)
	{
		Stats.StraddlingFaces += Counts.Straddling;
		Stats.UnresolvedFaces += Counts.Unresolved;
		Stats.AmbiguousFaces += Counts.Ambiguous;
		Stats.SpanningFaces += Counts.Spanning;
	}

	JOULE_LOG(Display, Transfer, "Volumetric transfer from %hs coarse (%d verts, %d tris) through %zu piece(s) (%d skipped): %d verts resolved (%d on overlapping sheets, first taken), %d no leaf, %d undetermined, %d filled from neighbours, %d unresolved; of %d faces %d straddle pieces, %d touch an unresolved vertex, %d touch an overlapping-sheet read, %d span over %.0f%% of the atlas (source %.2fs, read %.2fs, %.2fs total)",
		Coarse.Label, static_cast<int32>(Coarse.Rest.rows()), static_cast<int32>(Coarse.F.rows()), Source.Pieces.size(), SkippedPieces,
		Stats.Resolved, Stats.Ambiguous, Stats.NoLeaf, Stats.Undetermined, Stats.Filled, Stats.Unresolved, NumTris, Stats.StraddlingFaces,
		Stats.UnresolvedFaces, Stats.AmbiguousFaces, Stats.SpanningFaces, 100.0f * GVolumetricSpanFrac,
		TimeSource - TimeStart, TimeRead - TimeSource, FPlatformTime::Seconds() - TimeStart);
}
