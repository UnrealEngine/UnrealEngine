// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/SurfaceData/CharacterTattooBuilderUVCorrespondence.h"

#include "Async/ParallelFor.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderUVCorrespondence"

namespace UE::CharacterEditToolsEditor::Tattoo
{
	namespace UVCorrespondencePrivate
	{
		namespace Geometry = UE::CharacterEditTools::Tattoo::Geometry;
		namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;
		using FTriangle = FCharacterTattooBuilderSurfaceDataBuilder::FTriangle;

		/** Shared tolerances for degeneracy, coverage, render-position, and packed-UV checks. */
		constexpr double DegenerateArea = 1e-14;
		constexpr double GridCells = 128.0;
		constexpr double CoverageAbsoluteTolerance = 1e-11;
		constexpr double CoverageRelativeTolerance = 1e-6;
		constexpr double RenderPositionToleranceCm = 0.002;
		constexpr double RenderUVTolerance = 0.001;

		constexpr int32 Permutations[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };

		/** Grid quantization uses floor(centroid / .01) per axis. */
		FIntVector CentroidKey(const FTriangle& InTriangle)
		{
			FIntVector Key;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double Sum = InTriangle.Positions[0][Axis] + InTriangle.Positions[1][Axis] + InTriangle.Positions[2][Axis];
				Key[Axis] = static_cast<int32>(FMath::FloorToDouble(Sum / 3.0 / FCharacterTattooBuilderSurfaceDataBuilder::CentroidGridCm));
			}
			return Key;
		}

		/** math.dist of two corners (hypot of the differences). */
		double Distance(const FVector3d& InA, const FVector3d& InB)
		{
			return FMath::Sqrt(FMath::Square(InA.X - InB.X) + FMath::Square(InA.Y - InB.Y) + FMath::Square(InA.Z - InB.Z));
		}

		/** The triangle InIndex of a flat corner array (3 per triangle). */
		void GetTriangle(TConstArrayView<FVector2d> InCorners, int32 InIndex, FVector2d (&OutTriangle)[3])
		{
			OutTriangle[0] = InCorners[InIndex * 3 + 0];
			OutTriangle[1] = InCorners[InIndex * 3 + 1];
			OutTriangle[2] = InCorners[InIndex * 3 + 2];
		}

		/** _validate: unit-atlas, finite corners and a non-degenerate area for every triangle. */
		bool ValidateTriangles(TConstArrayView<FVector2d> InCorners, FText& OutError)
		{
			if (InCorners.Num() % 3 != 0)
			{
				OutError = LOCTEXT("ThreeCorners", "Expected three UV corners per triangle.");
				return false;
			}
			for (int32 Triangle = 0; Triangle < InCorners.Num() / 3; ++Triangle)
			{
				FVector2d Corners[3];
				GetTriangle(InCorners, Triangle, Corners);
				for (const FVector2d& Corner : Corners)
				{
					for (const double Value : { Corner.X, Corner.Y })
					{
						if (!FMath::IsFinite(Value) || Value < -1e-6 || Value > 1.000001)
						{
							OutError = FText::Format(LOCTEXT("OutsideAtlas", "UV coordinates outside the supported unit atlas (triangle {0})."), Triangle);
							return false;
						}
					}
				}
				if (Geometry::PolygonArea(Corners) < DegenerateArea)
				{
					OutError = FText::Format(LOCTEXT("Degenerate", "Degenerate UV triangle cannot establish correspondence (triangle {0})."), Triangle);
					return false;
				}
			}
			return true;
		}

		/** vertex_set: corners rounded to 6 decimals (round half to even). */
		TSet<TPair<int64, int64>> VertexSet(TConstArrayView<FVector2d> InCorners)
		{
			TSet<TPair<int64, int64>> Result;
			Result.Reserve(InCorners.Num());
			for (const FVector2d& Corner : InCorners)
			{
				Result.Add(TPair<int64, int64>(static_cast<int64>(FMath::RoundHalfToEven(Corner.X * 1000000.0)), static_cast<int64>(FMath::RoundHalfToEven(Corner.Y * 1000000.0))));
			}
			return Result;
		}

		/** _cells: the 128-grid cells of a triangle's bounds. */
		void GetCells(const FVector2d (&InTriangle)[3], FIntPoint& OutLow, FIntPoint& OutHigh)
		{
			OutLow = FIntPoint(FMath::FloorToInt32(FMath::Min3(InTriangle[0].X, InTriangle[1].X, InTriangle[2].X) * GridCells),
				FMath::FloorToInt32(FMath::Min3(InTriangle[0].Y, InTriangle[1].Y, InTriangle[2].Y) * GridCells));
			OutHigh = FIntPoint(FMath::FloorToInt32(FMath::Max3(InTriangle[0].X, InTriangle[1].X, InTriangle[2].X) * GridCells),
				FMath::FloorToInt32(FMath::Max3(InTriangle[0].Y, InTriangle[1].Y, InTriangle[2].Y) * GridCells));
		}

		/** _coverage: each triangle's area plus the atlas's existing positive-area overlaps it takes part in. */
		int32 ExpectedCoverage(TConstArrayView<FVector2d> InCorners, TArray<double>& OutExpected)
		{
			const int32 NumTriangles = InCorners.Num() / 3;
			OutExpected.SetNumUninitialized(NumTriangles);
			for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
			{
				FVector2d Corners[3];
				GetTriangle(InCorners, Triangle, Corners);
				OutExpected[Triangle] = Geometry::PolygonArea(Corners);
			}
			TArray<UVUtils::FUVOverlap> Conflicts;
			UVUtils::FindUVOverlaps(InCorners, InCorners, Conflicts);
			for (const UVUtils::FUVOverlap& Conflict : Conflicts)
			{
				OutExpected[Conflict.TriangleA] += Conflict.Area;
				OutExpected[Conflict.TriangleB] += Conflict.Area;
			}
			return Conflicts.Num();
		}

		/** What one reference triangle contributes to the overlay (merged in reference order). */
		struct FReferencePiece
		{
			TArray<FVector2d> Source;
			TArray<FVector2d> Target;
			/** (body triangle, intersection area), accumulated in ascending body-index order. */
			TArray<TPair<int32, double>> Covered;
		};
	}

	bool RenderedCorners(TConstArrayView<FCharacterTattooBuilderSurfaceDataBuilder::FTriangle> InSource, TConstArrayView<FCharacterTattooBuilderSurfaceDataBuilder::FTriangle> InRendered,
		TArray<FVector2d>& OutPacked, FTransferLayoutReport& InOutReport, FText& OutError)
	{
		using namespace UVCorrespondencePrivate;

		OutPacked.Reset();
		if (InSource.Num() != InRendered.Num())
		{
			OutError = FText::Format(LOCTEXT("RenderCountDiffers", "Source/render triangle counts differ ({0} vs {1})."), InSource.Num(), InRendered.Num());
			return false;
		}

		TMap<FIntVector, TArray<int32>> Grid;
		for (int32 Index = 0; Index < InRendered.Num(); ++Index)
		{
			if (InRendered[Index].UVs[0].IsEmpty() || InRendered[Index].UVs[1].IsEmpty() || InRendered[Index].UVs[2].IsEmpty())
			{
				OutError = FText::Format(LOCTEXT("RenderNoUV0", "Render triangle {0} has no UV0."), Index);
				return false;
			}
			Grid.FindOrAdd(CentroidKey(InRendered[Index])).Add(Index);
		}

		struct FMatch
		{
			int32 Triangle = INDEX_NONE;
			int32 Order = 0;
			double PositionError = 0.0;
			double UVError = 0.0;
		};

		TBitArray<> Used(false, InRendered.Num());
		double MaxPositionError = 0.0;
		double MaxUVError = 0.0;
		OutPacked.Reserve(InSource.Num() * 3);
		for (int32 SourceIndex = 0; SourceIndex < InSource.Num(); ++SourceIndex)
		{
			const FTriangle& Source = InSource[SourceIndex];
			if (Source.UVs[0].IsEmpty() || Source.UVs[1].IsEmpty() || Source.UVs[2].IsEmpty())
			{
				OutError = FText::Format(LOCTEXT("SourceNoUV0", "Body source triangle {0} has no UV0."), SourceIndex);
				return false;
			}
			const FIntVector Center = CentroidKey(Source);
			TArray<FMatch, TInlineAllocator<2>> Matches;
			for (int32 X = -1; X <= 1; ++X)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 Z = -1; Z <= 1; ++Z)
					{
						const TArray<int32>* Cell = Grid.Find(Center + FIntVector(X, Y, Z));
						if (!Cell)
						{
							continue;
						}
						for (const int32 CandidateIndex : *Cell)
						{
							const FTriangle& Candidate = InRendered[CandidateIndex];
							for (int32 Order = 0; Order < UE_ARRAY_COUNT(Permutations); ++Order)
							{
								double PositionError = 0.0;
								double UVError = 0.0;
								for (int32 Corner = 0; Corner < 3; ++Corner)
								{
									const int32 Other = Permutations[Order][Corner];
									PositionError = FMath::Max(PositionError, Distance(Source.Positions[Corner], Candidate.Positions[Other]));
									const FVector2f& A = Source.UVs[Corner][0];
									const FVector2f& B = Candidate.UVs[Other][0];
									UVError = FMath::Max(UVError, FMath::Max(FMath::Abs(double(A.X) - double(B.X)), FMath::Abs(double(A.Y) - double(B.Y))));
								}
								if (PositionError <= RenderPositionToleranceCm && UVError <= RenderUVTolerance)
								{
									Matches.Add(FMatch{ CandidateIndex, Order, PositionError, UVError });
								}
							}
						}
					}
				}
			}
			if (Matches.Num() != 1 || Used[Matches[0].Triangle])
			{
				OutError = FText::Format(LOCTEXT("RenderNotOneToOne", "Body source/render correspondence is missing, ambiguous or not one-to-one (source triangle {0}, {1} matches)."),
					SourceIndex, Matches.Num());
				return false;
			}
			const FMatch& Match = Matches[0];
			Used[Match.Triangle] = true;
			const FTriangle& Rendered = InRendered[Match.Triangle];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				OutPacked.Add(FVector2d(Rendered.UVs[Permutations[Match.Order][Corner]][0]));
			}
			MaxPositionError = FMath::Max(MaxPositionError, Match.PositionError);
			MaxUVError = FMath::Max(MaxUVError, Match.UVError);
		}

		InOutReport.MaxRenderPositionError = MaxPositionError;
		InOutReport.MaxRenderUVError = MaxUVError;
		return true;
	}

	bool TransferLayout(TConstArrayView<FVector2d> InDiffuse, TConstArrayView<FVector2d> InTattoo, TConstArrayView<FVector2d> InBodyDiffuse,
		TConstArrayView<FVector2d> InBodyRendered, TArray<FVector2d>& OutSource, TArray<FVector2d>& OutTarget, FTransferLayoutReport& InOutReport, FText& OutError)
	{
		using namespace UVCorrespondencePrivate;

		OutSource.Reset();
		OutTarget.Reset();
		if (InDiffuse.Num() != InTattoo.Num() || InBodyDiffuse.Num() != InBodyRendered.Num())
		{
			OutError = LOCTEXT("PairedCounts", "Paired UV triangle counts differ.");
			return false;
		}
		for (const TConstArrayView<FVector2d>& Corners : { InDiffuse, InTattoo, InBodyDiffuse, InBodyRendered })
		{
			if (!ValidateTriangles(Corners, OutError))
			{
				return false;
			}
		}

		// Shared vertices are necessary but insufficient: coverage is checked both ways below.
		{
			const TSet<TPair<int64, int64>> Reference = VertexSet(InDiffuse);
			const TSet<TPair<int64, int64>> Body = VertexSet(InBodyDiffuse);
			if (Reference.Num() != Body.Num() || Reference.Difference(Body).Num() != 0)
			{
				OutError = LOCTEXT("VerticesDiffer", "Body DiffuseUV vertices do not match the reference layout.");
				return false;
			}
		}

		const int32 NumReference = InDiffuse.Num() / 3;
		const int32 NumBody = InBodyDiffuse.Num() / 3;
		TMap<FIntPoint, TArray<int32>> Grid;
		for (int32 BodyIndex = 0; BodyIndex < NumBody; ++BodyIndex)
		{
			FVector2d Triangle[3];
			GetTriangle(InBodyDiffuse, BodyIndex, Triangle);
			FIntPoint Low;
			FIntPoint High;
			GetCells(Triangle, Low, High);
			for (int32 X = Low.X; X <= High.X; ++X)
			{
				for (int32 Y = Low.Y; Y <= High.Y; ++Y)
				{
					Grid.FindOrAdd(FIntPoint(X, Y)).Add(BodyIndex);
				}
			}
		}

		// Overlay per reference triangle in parallel; merged in reference order below, so the result is deterministic.
		TArray<FReferencePiece> Pieces;
		Pieces.SetNum(NumReference);
		ParallelFor(TEXT("TattooTransferLayout"), NumReference, 64, [&](int32 InReferenceIndex)
		{
			FReferencePiece& Piece = Pieces[InReferenceIndex];
			FVector2d Diffuse[3];
			FVector2d Tattoo[3];
			GetTriangle(InDiffuse, InReferenceIndex, Diffuse);
			GetTriangle(InTattoo, InReferenceIndex, Tattoo);

			FIntPoint Low;
			FIntPoint High;
			GetCells(Diffuse, Low, High);
			TArray<int32, TInlineAllocator<64>> Candidates;
			for (int32 X = Low.X; X <= High.X; ++X)
			{
				for (int32 Y = Low.Y; Y <= High.Y; ++Y)
				{
					if (const TArray<int32>* Cell = Grid.Find(FIntPoint(X, Y)))
					{
						for (const int32 BodyIndex : *Cell)
						{
							Candidates.AddUnique(BodyIndex);
						}
					}
				}
			}
			Candidates.Sort();

			TArray<FVector2d> Clipped;
			for (const int32 BodyIndex : Candidates)
			{
				FVector2d BodyDiffuse[3];
				FVector2d BodyRendered[3];
				GetTriangle(InBodyDiffuse, BodyIndex, BodyDiffuse);
				GetTriangle(InBodyRendered, BodyIndex, BodyRendered);
				Geometry::ClipConvex(Diffuse, BodyDiffuse, Clipped);
				const double Area = Geometry::PolygonArea(Clipped);
				if (Area < DegenerateArea)
				{
					continue;
				}
				Piece.Covered.Emplace(BodyIndex, Area);
				for (int32 Index = 1; Index + 1 < Clipped.Num(); ++Index)
				{
					const FVector2d Fan[3] = { Clipped[0], Clipped[Index], Clipped[Index + 1] };
					if (Geometry::PolygonArea(Fan) < DegenerateArea)
					{
						continue;
					}
					for (const FVector2d& Point : Fan)
					{
						Piece.Source.Add(Geometry::MapBarycentric(Point, Diffuse, Tattoo));
					}
					for (const FVector2d& Point : Fan)
					{
						Piece.Target.Add(Geometry::MapBarycentric(Point, BodyDiffuse, BodyRendered));
					}
				}
			}
		});

		TArray<double> CoveredReference;
		TArray<double> CoveredBody;
		CoveredReference.SetNumZeroed(NumReference);
		CoveredBody.SetNumZeroed(NumBody);
		int32 NumCorners = 0;
		for (const FReferencePiece& Piece : Pieces)
		{
			NumCorners += Piece.Source.Num();
		}
		OutSource.Reserve(NumCorners);
		OutTarget.Reserve(NumCorners);
		for (int32 ReferenceIndex = 0; ReferenceIndex < NumReference; ++ReferenceIndex)
		{
			const FReferencePiece& Piece = Pieces[ReferenceIndex];
			for (const TPair<int32, double>& Covered : Piece.Covered)
			{
				CoveredReference[ReferenceIndex] += Covered.Value;
				CoveredBody[Covered.Key] += Covered.Value;
			}
			OutSource.Append(Piece.Source);
			OutTarget.Append(Piece.Target);
		}
		Pieces.Empty();

		TArray<double> ExpectedReference;
		TArray<double> ExpectedBody;
		InOutReport.ReferenceSourceOverlapCount = ExpectedCoverage(InDiffuse, ExpectedReference);
		InOutReport.BodySourceOverlapCount = ExpectedCoverage(InBodyDiffuse, ExpectedBody);

		double MaxError = 0.0;
		const TPair<const TArray<double>*, const TArray<double>*> Sides[2] = { { &ExpectedReference, &CoveredReference }, { &ExpectedBody, &CoveredBody } };
		for (const TPair<const TArray<double>*, const TArray<double>*>& Side : Sides)
		{
			for (int32 Index = 0; Index < Side.Key->Num(); ++Index)
			{
				const double Expected = (*Side.Key)[Index];
				const double Error = FMath::Abs(Expected - (*Side.Value)[Index]);
				MaxError = FMath::Max(MaxError, Error);
				if (Error > FMath::Max(CoverageAbsoluteTolerance, Expected * CoverageRelativeTolerance))
				{
					OutSource.Reset();
					OutTarget.Reset();
					InOutReport.MaxCoverageAreaError = MaxError;
					OutError = FText::Format(LOCTEXT("Coverage", "Body/reference UV coverage differs; refusing incomplete or duplicated transfer ({0} triangle {1}: expected area {2}, covered {3})."),
						Side.Key == &ExpectedReference ? LOCTEXT("ReferenceSide", "reference") : LOCTEXT("BodySide", "body"), Index,
						FText::AsNumber(Expected), FText::AsNumber((*Side.Value)[Index]));
					return false;
				}
			}
		}

		InOutReport.TransferTriangles = OutSource.Num() / 3;
		InOutReport.MaxCoverageAreaError = MaxError;
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
