// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampFootprint.h"

#include "Containers/BitArray.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderTriangleTree.h"
#include "VectorTypes.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderStampFootprint"

namespace UE::CharacterEditTools::Tattoo::Footprint::Private
{
	using UE::Geometry::Orient;
	using UE::CharacterEditTools::Tattoo::Geometry::PolygonArea;

	/** uv_projection: pieces below this area are dropped (prototype 1e-16). */
	constexpr double MinArea = 1e-16;
	/** Two pieces of one target triangle whose source UVs differ by more than this are an ambiguous overlap. */
	constexpr double AmbiguousTolerance = 1e-5;
	/** Spatial bins used to limit transfer-piece overlap comparisons to nearby pieces. */
	constexpr int32 OverlapGridDivisions = 32;

	/** Barycentric weights of InPoint in the 2D triangle InTriangle (non-degenerate). */
	FVector3d Weights(const FVector2d& InPoint, const FVector2d (&InTriangle)[3])
	{
		const double Det = Orient(InTriangle[0], InTriangle[1], InTriangle[2]);
		const double W0 = Orient(InPoint, InTriangle[1], InTriangle[2]) / Det;
		const double W1 = Orient(InTriangle[0], InPoint, InTriangle[2]) / Det;
		return FVector3d(W0, W1, 1.0 - W0 - W1);
	}

	/** uv_projection.feather: smoothstep over [MinFacing, MinFacing + .2]. */
	float Feather(double InFacing, double InMinFacing)
	{
		const double T = FMath::Clamp((InFacing - InMinFacing) / double(FacingFeatherRange), 0.0, 1.0);
		return float(T * T * (3.0 - 2.0 * T));
	}

	/** One footprint vertex before feathering (prototype 6-tuple): projector u, v, facing, canvas u, v. */
	struct FVertex
	{
		double U = 0.0;
		double V = 0.0;
		double Facing = 0.0;
		FVector2d Canvas = FVector2d::ZeroVector;

		FVertex Lerp(const FVertex& InOther, double InT) const
		{
			FVertex Result;
			Result.U = U + InT * (InOther.U - U);
			Result.V = V + InT * (InOther.V - V);
			Result.Facing = Facing + InT * (InOther.Facing - Facing);
			Result.Canvas = Canvas + (InOther.Canvas - Canvas) * InT;
			return Result;
		}
	};

	using FPolygon = TArray<FVertex, TInlineAllocator<8>>;

	/** uv_projection._clip on the facing component: keep >= (bInAbove) or <= the threshold. */
	void ClipFacing(const FPolygon& InPolygon, double InThreshold, bool bInAbove, FPolygon& OutPolygon)
	{
		OutPolygon.Reset();
		const int32 Num = InPolygon.Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FVertex& P = InPolygon[Index];
			const FVertex& Q = InPolygon[(Index + 1) % Num];
			const double DP = P.Facing - InThreshold;
			const double DQ = Q.Facing - InThreshold;
			if (bInAbove ? DP >= 0.0 : DP <= 0.0)
			{
				OutPolygon.Add(P);
			}
			if ((DP < 0.0 && 0.0 < DQ) || (DQ < 0.0 && 0.0 < DP))
			{
				OutPolygon.Add(P.Lerp(Q, DP / (DP - DQ)));
			}
		}
	}

	double CanvasArea(const FVertex& InA, const FVertex& InB, const FVertex& InC)
	{
		return FMath::Abs(Orient(InA.Canvas, InB.Canvas, InC.Canvas)) * 0.5;
	}

	/**
	 * uv_projection._feathered: splits InTriangle only where it crosses the facing ramp knots (affine UVs preserved), fans the pieces
	 * and appends (canvas UV, artwork UV, feather) per corner. False when a corner leaves the supported UV atlas.
	 */
	bool AppendFeathered(const FVertex (&InTriangle)[3], double InMinFacing, FCharacterTattooBuilderStampFootprint& OutFootprint, FText& OutError)
	{
		TArray<FPolygon, TInlineAllocator<4>> Parts;
		Parts.Add(FPolygon(InTriangle, 3));
		TArray<FPolygon, TInlineAllocator<4>> Next;
		for (int32 Knot = 0; Knot < FacingKnots; ++Knot)
		{
			const double Threshold = InMinFacing + Knot * double(FacingFeatherRange) / double(FacingKnots - 1);
			Next.Reset();
			for (const FPolygon& Polygon : Parts)
			{
				double Low = TNumericLimits<double>::Max();
				double High = TNumericLimits<double>::Lowest();
				for (const FVertex& Vertex : Polygon)
				{
					Low = FMath::Min(Low, Vertex.Facing);
					High = FMath::Max(High, Vertex.Facing);
				}
				if (Low < Threshold && Threshold < High)
				{
					ClipFacing(Polygon, Threshold, true, Next.AddDefaulted_GetRef());
					ClipFacing(Polygon, Threshold, false, Next.AddDefaulted_GetRef());
				}
				else
				{
					Next.Add(Polygon);
				}
			}
			Swap(Parts, Next);
		}

		for (const FPolygon& Polygon : Parts)
		{
			for (int32 Index = 1; Index + 1 < Polygon.Num(); ++Index)
			{
				const FVertex* Corners[3] = { &Polygon[0], &Polygon[Index], &Polygon[Index + 1] };
				if (CanvasArea(*Corners[0], *Corners[1], *Corners[2]) <= MinArea)
				{
					continue;
				}
				for (const FVertex* Corner : Corners)
				{
					const double Values[4] = { Corner->Canvas.X, Corner->Canvas.Y, Corner->U, Corner->V };
					for (const double Value : Values)
					{
						if (!(Value >= -1e-6 && Value <= 1.000001))
						{
							OutError = LOCTEXT("OutsideAtlas", "Projected coverage is outside the supported UV atlas");
							return false;
						}
					}
				}
				for (const FVertex* Corner : Corners)
				{
					OutFootprint.CanvasUVs.Add(FVector2f(Corner->Canvas));
					OutFootprint.ArtworkUVs.Add(FVector2f(float(Corner->U), float(Corner->V)));
					OutFootprint.Feather.Add(Feather(Corner->Facing, InMinFacing));
				}
			}
		}
		return true;
	}

	void ClipHalfPlane(const TArray<FVector2d>& InPolygon, const FVector2d& InA, const FVector2d& InB, double InOrientation, bool bInInside,
		TArray<FVector2d>& OutPolygon)
	{
		OutPolygon.Reset();
		for (int32 Index = 0; Index < InPolygon.Num(); ++Index)
		{
			const FVector2d& P = InPolygon[Index];
			const FVector2d& Q = InPolygon[(Index + 1) % InPolygon.Num()];
			const double SideP = Orient(InA, InB, P) * InOrientation;
			const double SideQ = Orient(InA, InB, Q) * InOrientation;
			const bool bPInside = bInInside ? SideP >= 0.0 : SideP <= 0.0;
			const bool bQInside = bInInside ? SideQ >= 0.0 : SideQ <= 0.0;
			if (bPInside)
			{
				OutPolygon.Add(P);
			}
			if (bPInside != bQInside)
			{
				const double T = SideP / (SideP - SideQ);
				OutPolygon.Add(P + (Q - P) * T);
			}
		}
	}

	/** Subtract one convex polygon while splitting the remainder into disjoint convex pieces. */
	void SubtractConvexPolygon(const TArray<FVector2d>& InSubject, const TArray<FVector2d>& InClipper, TArray<TArray<FVector2d>>& OutRemainder)
	{
		if (InSubject.Num() < 3 || InClipper.Num() < 3)
		{
			OutRemainder.Add(InSubject);
			return;
		}

		double SignedAreaTwice = 0.0;
		for (int32 Index = 0; Index < InClipper.Num(); ++Index)
		{
			SignedAreaTwice += Orient(FVector2d::ZeroVector, InClipper[Index], InClipper[(Index + 1) % InClipper.Num()]);
		}
		if (SignedAreaTwice == 0.0)
		{
			OutRemainder.Add(InSubject);
			return;
		}

		const double Orientation = SignedAreaTwice > 0.0 ? 1.0 : -1.0;
		TArray<FVector2d> Inside = InSubject;
		TArray<FVector2d> Outside;
		TArray<FVector2d> NextInside;
		for (int32 Edge = 0; Edge < InClipper.Num() && Inside.Num() >= 3; ++Edge)
		{
			ClipHalfPlane(Inside, InClipper[Edge], InClipper[(Edge + 1) % InClipper.Num()], Orientation, false, Outside);
			if (PolygonArea(Outside) > 0.0)
			{
				OutRemainder.Add(Outside);
			}
			ClipHalfPlane(Inside, InClipper[Edge], InClipper[(Edge + 1) % InClipper.Num()], Orientation, true, NextInside);
			Swap(Inside, NextInside);
		}
	}
}

/** Transfer target triangles (UV0), their source triangles (authoring UV) and the tree over the target triangles. */
struct FCharacterTattooBuilderTransferInverse::FImpl
{
	TArray<FVector2d> Target;
	TArray<FVector2d> Source;
	/** Per transfer triangle: false for a degenerate target triangle (prepare_steps: it covers nothing). */
	TBitArray<> Covers;
	FCharacterTattooBuilderTriangleTree Index;
};

FCharacterTattooBuilderTransferInverse::FCharacterTattooBuilderTransferInverse(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
	: Impl(MakePimpl<FImpl>())
{
	using namespace UE::CharacterEditTools::Tattoo::Footprint::Private;

	const int32 NumTriangles = FMath::Min(InData->TransferSourceUVs.Num(), InData->TransferTargetUVs.Num()) / 3;
	Impl->Target.Reserve(NumTriangles * 3);
	Impl->Source.Reserve(NumTriangles * 3);
	for (int32 Index = 0; Index < NumTriangles * 3; ++Index)
	{
		Impl->Target.Add(FVector2d(InData->TransferTargetUVs[Index]));
		Impl->Source.Add(FVector2d(InData->TransferSourceUVs[Index]));
	}
	Impl->Covers.Init(false, NumTriangles);
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		// prepare_steps: degenerate target triangles cover nothing.
		Impl->Covers[Triangle] = FMath::Abs(Orient(Impl->Target[Triangle * 3], Impl->Target[Triangle * 3 + 1], Impl->Target[Triangle * 3 + 2])) * 0.5 > MinArea;
	}
	Impl->Index.Build(Impl->Target, /*InIndices*/ {});
}

FCharacterTattooBuilderTransferInverse::~FCharacterTattooBuilderTransferInverse() = default;

bool FCharacterTattooBuilderTransferInverse::MapTriangle(const FVector2f (&InTarget)[3], int64 InOverlapWorkBudget, TArray<FVector2f>& OutCanvasUVs,
	TArray<FVector3f>& OutTargetWeights, double& OutCoveredArea, bool& bOutAmbiguous) const
{
	using namespace UE::CharacterEditTools::Tattoo::Footprint::Private;

	OutCoveredArea = 0.0;
	bOutAmbiguous = false;
	const FVector2d Target[3] = { FVector2d(InTarget[0]), FVector2d(InTarget[1]), FVector2d(InTarget[2]) };
	if (FMath::Abs(Orient(Target[0], Target[1], Target[2])) * 0.5 <= MinArea)
	{
		return true;
	}

	/** One clipped piece: its polygon in UV0 and the transfer triangle it maps through. */
	struct FPiece
	{
		TArray<FVector2d> Polygon;
		FVector2d Low = FVector2d(TNumericLimits<double>::Max());
		FVector2d High = FVector2d(TNumericLimits<double>::Lowest());
		int32 Triangle = INDEX_NONE;
	};
	TArray<FPiece, TInlineAllocator<8>> Pieces;
	TArray<int32> Candidates;
	Impl->Index.Query(FVector2d::Min(Target[0], FVector2d::Min(Target[1], Target[2])), FVector2d::Max(Target[0], FVector2d::Max(Target[1], Target[2])), Candidates);
	for (const int32 Triangle : Candidates)
	{
		if (!Impl->Covers[Triangle])
		{
			continue;
		}
		const FVector2d Native[3] = { Impl->Target[Triangle * 3], Impl->Target[Triangle * 3 + 1], Impl->Target[Triangle * 3 + 2] };
		FPiece Piece;
		Piece.Triangle = Triangle;
		UE::CharacterEditTools::Tattoo::Geometry::ClipConvex(Target, Native, Piece.Polygon);
		const double PieceArea = PolygonArea(Piece.Polygon);
		if (PieceArea <= MinArea)
		{
			continue;
		}
		for (const FVector2d& Point : Piece.Polygon)
		{
			Piece.Low = FVector2d::Min(Piece.Low, Point);
			Piece.High = FVector2d::Max(Piece.High, Point);
		}
		Pieces.Add(MoveTemp(Piece));
	}

	auto MapPoint = [this](const FVector2d& InPoint, int32 InTriangle)
	{
		const FVector2d Native[3] = { Impl->Target[InTriangle * 3], Impl->Target[InTriangle * 3 + 1], Impl->Target[InTriangle * 3 + 2] };
		const FVector2d Authoring[3] = { Impl->Source[InTriangle * 3], Impl->Source[InTriangle * 3 + 1], Impl->Source[InTriangle * 3 + 2] };
		return UE::CharacterEditTools::Tattoo::Geometry::MapBarycentric(InPoint, Native, Authoring);
	};

	// Overlapping transfer targets (a valid mapping has none): the overlap counts once; pieces that map it differently are ambiguous.
	TArray<TArray<int32>> OverlapGrid;
	OverlapGrid.SetNum(OverlapGridDivisions * OverlapGridDivisions);
	const FVector2d TargetLow = FVector2d::Min(Target[0], FVector2d::Min(Target[1], Target[2]));
	const FVector2d TargetHigh = FVector2d::Max(Target[0], FVector2d::Max(Target[1], Target[2]));
	const FVector2d TargetExtent = TargetHigh - TargetLow;
	auto GridCell = [](double InValue, double InLow, double InExtent)
	{
		return FMath::Clamp(FMath::FloorToInt32((InValue - InLow) / InExtent * OverlapGridDivisions), 0, OverlapGridDivisions - 1);
	};
	// Grid inserts count against the overlap budget too: thin pieces spanning many cells would otherwise allocate unbounded indices.
	int64 OverlapWork = 0;
	for (int32 PieceIndex = 0; PieceIndex < Pieces.Num(); ++PieceIndex)
	{
		const FPiece& Piece = Pieces[PieceIndex];
		const int32 X0 = GridCell(Piece.Low.X, TargetLow.X, TargetExtent.X);
		const int32 X1 = GridCell(Piece.High.X, TargetLow.X, TargetExtent.X);
		const int32 Y0 = GridCell(Piece.Low.Y, TargetLow.Y, TargetExtent.Y);
		const int32 Y1 = GridCell(Piece.High.Y, TargetLow.Y, TargetExtent.Y);
		OverlapWork += (int64(X1) - X0 + 1) * (int64(Y1) - Y0 + 1);
		if (OverlapWork > InOverlapWorkBudget)
		{
			return false;
		}
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X)
			{
				OverlapGrid[Y * OverlapGridDivisions + X].Add(PieceIndex);
			}
		}
	}
	TSet<uint64> ComparedPairs;
	TArray<TArray<TArray<FVector2d>>> UncoveredPieces;
	UncoveredPieces.SetNum(Pieces.Num());
	for (int32 PieceIndex = 0; PieceIndex < Pieces.Num(); ++PieceIndex)
	{
		UncoveredPieces[PieceIndex].Add(Pieces[PieceIndex].Polygon);
	}
	TArray<FVector2d> Overlap;
	for (const TArray<int32>& CellPieces : OverlapGrid)
	{
		for (int32 FirstIndex = 0; FirstIndex < CellPieces.Num(); ++FirstIndex)
		{
			for (int32 SecondIndex = FirstIndex + 1; SecondIndex < CellPieces.Num(); ++SecondIndex)
			{
				const int32 First = FMath::Min(CellPieces[FirstIndex], CellPieces[SecondIndex]);
				const int32 Second = FMath::Max(CellPieces[FirstIndex], CellPieces[SecondIndex]);
				const uint64 PairKey = (uint64(uint32(First)) << 32) | uint64(uint32(Second));
				if (ComparedPairs.Contains(PairKey))
				{
					continue;
				}
				if (++OverlapWork > InOverlapWorkBudget)
				{
					return false;
				}
				ComparedPairs.Add(PairKey);
				if (Pieces[First].High.X < Pieces[Second].Low.X || Pieces[Second].High.X < Pieces[First].Low.X
					|| Pieces[First].High.Y < Pieces[Second].Low.Y || Pieces[Second].High.Y < Pieces[First].Low.Y)
				{
					continue;
				}
				// Both pieces lie inside InTarget, so their overlap is piece A clipped by B's transfer triangle (a clean convex clip; clipped
				// pieces may start with collinear corners, which ClipConvex can't orient).
				const int32 Other = Pieces[Second].Triangle;
				const FVector2d OtherNative[3] = { Impl->Target[Other * 3], Impl->Target[Other * 3 + 1], Impl->Target[Other * 3 + 2] };
				UE::CharacterEditTools::Tattoo::Geometry::ClipConvex(Pieces[First].Polygon, OtherNative, Overlap);
				const double OverlapArea = PolygonArea(Overlap);
				if (OverlapArea <= 0.0)
				{
					continue;
				}
				for (const FVector2d& Point : Overlap)
				{
					if ((MapPoint(Point, Pieces[First].Triangle) - MapPoint(Point, Pieces[Second].Triangle)).GetAbsMax() > AmbiguousTolerance)
					{
						bOutAmbiguous = true;
						break;
					}
				}
				if (OverlapArea <= MinArea)
				{
					continue;
				}
				// Subtract First's transfer triangle, not its clipped polygon: clipped polygons can repeat corners, and a zero-length clip edge
				// would classify the whole fragment as outside. Second lies inside the patch triangle, so both remove the same area.
				const int32 FirstTriangle = Pieces[First].Triangle;
				const TArray<FVector2d> FirstNative = { Impl->Target[FirstTriangle * 3], Impl->Target[FirstTriangle * 3 + 1], Impl->Target[FirstTriangle * 3 + 2] };
				TArray<TArray<FVector2d>> NewRemainder;
				for (const TArray<FVector2d>& Fragment : UncoveredPieces[Second])
				{
					if (++OverlapWork > InOverlapWorkBudget)
					{
						return false;
					}
					SubtractConvexPolygon(Fragment, FirstNative, NewRemainder);
				}
				UncoveredPieces[Second] = MoveTemp(NewRemainder);
			}
		}
	}

	OutCoveredArea = 0.0;
	for (const TArray<TArray<FVector2d>>& Fragments : UncoveredPieces)
	{
		for (const TArray<FVector2d>& Fragment : Fragments)
		{
			OutCoveredArea += PolygonArea(Fragment);
		}
	}

	for (const FPiece& Piece : Pieces)
	{
		for (int32 Index = 1; Index + 1 < Piece.Polygon.Num(); ++Index)
		{
			for (const FVector2d& Point : { Piece.Polygon[0], Piece.Polygon[Index], Piece.Polygon[Index + 1] })
			{
				OutCanvasUVs.Add(FVector2f(MapPoint(Point, Piece.Triangle)));
				OutTargetWeights.Add(FVector3f(Weights(Point, Target)));
			}
		}
	}
	return true;
}

namespace UE::CharacterEditTools::Tattoo::Footprint
{
	bool Build(const FCharacterTattooBuilderStampPatch& InPatch, const FCharacterTattooBuilderTransferInverse* InInverse, float InMinFacing, int32 InMaxTriangles,
		FCharacterTattooBuilderStampFootprint& OutFootprint, FText& OutError)
	{
		using namespace Private;

		OutFootprint.CanvasUVs.Reset();
		OutFootprint.ArtworkUVs.Reset();
		OutFootprint.Feather.Reset();
		OutFootprint.bAmbiguousOverlap = false;
		OutError = FText::GetEmpty();

		const int32 NumTriangles = FMath::Min(InPatch.ProjectorCorners.Num(), InPatch.TargetUVs.Num()) / 3;
		TArray<FVector2f> CanvasUVs;
		TArray<FVector3f> TargetWeights;
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			FVertex Corners[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector4f& Projector = InPatch.ProjectorCorners[Triangle * 3 + Corner];
				const FVector2f& UV0 = InPatch.TargetUVs[Triangle * 3 + Corner];
				if (!FMath::IsFinite(Projector.X) || !FMath::IsFinite(Projector.Y) || !FMath::IsFinite(Projector.W) || !FMath::IsFinite(UV0.X) || !FMath::IsFinite(UV0.Y))
				{
					OutError = LOCTEXT("InvalidTriangle", "Invalid projected coverage triangle");
					return false;
				}
				Corners[Corner].U = Projector.X;
				Corners[Corner].V = Projector.Y;
				Corners[Corner].Facing = Projector.W;
				Corners[Corner].Canvas = FVector2d(UV0);
			}

			if (!InInverse)
			{
				// Native surface: the canvas is UV0.
				if (!AppendFeathered(Corners, InMinFacing, OutFootprint, OutError))
				{
					return false;
				}
			}
			else
			{
				// Transfer surface: UV0 -> authoring UV through the inverse; attributes follow the target barycentrics.
				const FVector2f Target[3] = { InPatch.TargetUVs[Triangle * 3], InPatch.TargetUVs[Triangle * 3 + 1], InPatch.TargetUVs[Triangle * 3 + 2] };
				const double Area = FMath::Abs(Orient(FVector2d(Target[0]), FVector2d(Target[1]), FVector2d(Target[2]))) * 0.5;
				if (Area <= MinArea)
				{
					continue;
				}
				CanvasUVs.Reset();
				TargetWeights.Reset();
				double Covered = 0.0;
				bool bAmbiguous = false;
				// Allow a bounded amount of overlap work per output triangle; pathological mappings use the same failure as a geometry-budget overflow.
				const int64 OverlapWorkBudget = FMath::Max<int64>(1, int64(InMaxTriangles)) * 16;
				if (!InInverse->MapTriangle(Target, OverlapWorkBudget, CanvasUVs, TargetWeights, Covered, bAmbiguous))
				{
					OutError = LOCTEXT("Budget", "Projected UV coverage exceeds its geometry budget");
					return false;
				}
				// Prototype rule (max(1e-12, area * 1e-6)) plus the float32 quantization of the patch's UV0 corners: clipped corners are
				// stored as FVector2f, so they sit up to ~1 ulp (6e-8 at UV 0.5..1) off the transfer triangles' edges, which moves the covered
				// area by up to ulp x perimeter. Without this term small patch triangles were refused on clean transfers (reference chest).
				const double Perimeter = FVector2d::Distance(FVector2d(Target[0]), FVector2d(Target[1])) + FVector2d::Distance(FVector2d(Target[1]), FVector2d(Target[2]))
					+ FVector2d::Distance(FVector2d(Target[2]), FVector2d(Target[0]));
				constexpr double UVQuantization = 1.2e-7;
				const double CoverageTolerance = FMath::Min(Area * 0.5, FMath::Max3(1e-12, Area * 1e-6, Perimeter * UVQuantization));
				if (FMath::Abs(Area - Covered) > CoverageTolerance)
				{
					OutError = LOCTEXT("Coverage", "Body coverage correspondence is incomplete or ambiguous");
					return false;
				}
				OutFootprint.bAmbiguousOverlap |= bAmbiguous;
				for (int32 Piece = 0; Piece + 2 < CanvasUVs.Num(); Piece += 3)
				{
					FVertex Mapped[3];
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const FVector3f& W = TargetWeights[Piece + Corner];
						FVertex& Vertex = Mapped[Corner];
						Vertex.U = W.X * Corners[0].U + W.Y * Corners[1].U + W.Z * Corners[2].U;
						Vertex.V = W.X * Corners[0].V + W.Y * Corners[1].V + W.Z * Corners[2].V;
						Vertex.Facing = W.X * Corners[0].Facing + W.Y * Corners[1].Facing + W.Z * Corners[2].Facing;
						Vertex.Canvas = FVector2d(CanvasUVs[Piece + Corner]);
					}
					if (!AppendFeathered(Mapped, InMinFacing, OutFootprint, OutError))
					{
						return false;
					}
				}
			}
			if (OutFootprint.Feather.Num() / 3 > InMaxTriangles)
			{
				OutError = LOCTEXT("Budget", "Projected UV coverage exceeds its geometry budget");
				return false;
			}
		}
		return true;
	}
}

/** Built footprints by key, most recently used last. */
struct FCharacterTattooBuilderFootprintCache::FImpl
{
	mutable FCriticalSection Mutex;
	int32 MaxEntries = 16;
	TArray<FString> Order;
	TMap<FString, TSharedPtr<const FCharacterTattooBuilderStampFootprint>> Entries;
};

FCharacterTattooBuilderFootprintCache::FCharacterTattooBuilderFootprintCache(int32 InMaxEntries)
	: Impl(MakePimpl<FImpl>())
{
	Impl->MaxEntries = FMath::Max(0, InMaxEntries);
}

FCharacterTattooBuilderFootprintCache::~FCharacterTattooBuilderFootprintCache() = default;

FString FCharacterTattooBuilderFootprintCache::MakeKey(const FString& InSnapshotRevision, const FString& InMappingRevision, const FString& InProjectionKey, FName InSurface)
{
	return FString::Printf(TEXT("%s|%s|%s|%s"), *InSnapshotRevision, *InMappingRevision, *InProjectionKey, *InSurface.ToString());
}

TSharedPtr<const FCharacterTattooBuilderStampFootprint> FCharacterTattooBuilderFootprintCache::Find(const FString& InKey)
{
	FScopeLock Lock(&Impl->Mutex);
	if (const TSharedPtr<const FCharacterTattooBuilderStampFootprint>* Found = Impl->Entries.Find(InKey))
	{
		Impl->Order.Remove(InKey);
		Impl->Order.Add(InKey);
		return *Found;
	}
	return nullptr;
}

void FCharacterTattooBuilderFootprintCache::Add(const FString& InKey, TSharedPtr<const FCharacterTattooBuilderStampFootprint> InFootprint)
{
	if (!InFootprint)
	{
		return;
	}
	FScopeLock Lock(&Impl->Mutex);
	Impl->Order.Remove(InKey);
	if (Impl->MaxEntries == 0)
	{
		Impl->Entries.Remove(InKey);
		return;
	}
	Impl->Entries.Add(InKey, MoveTemp(InFootprint));
	Impl->Order.Add(InKey);
	while (Impl->Order.Num() > Impl->MaxEntries)
	{
		Impl->Entries.Remove(Impl->Order[0]);
		Impl->Order.RemoveAt(0);
	}
}

void FCharacterTattooBuilderFootprintCache::Reset()
{
	FScopeLock Lock(&Impl->Mutex);
	Impl->Order.Reset();
	Impl->Entries.Reset();
}

int32 FCharacterTattooBuilderFootprintCache::Num() const
{
	FScopeLock Lock(&Impl->Mutex);
	return Impl->Entries.Num();
}

#undef LOCTEXT_NAMESPACE
