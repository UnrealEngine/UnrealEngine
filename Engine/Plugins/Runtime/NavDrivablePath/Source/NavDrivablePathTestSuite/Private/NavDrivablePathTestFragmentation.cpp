// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestFragmentation.h"
#include "Math/Axis.h"
#include "Math/Box2D.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTestsCommon.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Distance under which two vertices are one, and area under which a piece is empty. */
		constexpr double FragmentEpsilonInCells = 1e-9;

		/** Slack of the shared-segment tests: two cuts along one line agree to about this after rounding, well above FragmentEpsilonInCells. */
		constexpr double SharedSegmentEpsilonInCells = 1e-6;

		/** A chord shorter than this has no cut. */
		constexpr double MinChordLengthInCells = 1e-6;

		/** Probability that a chord end snaps to a vertex when the vertex cap does not force it. */
		constexpr double SnapProbability = 0.3;

		/** A free chord end lies this far along its edge plus a random share of the span, so cuts stay away from the vertices. */
		constexpr double ChordEndMinFraction = 0.15;
		constexpr double ChordEndSpanFraction = 0.7;

		/** Stops splitting a piece at TargetArea times this fraction plus a random share of the span, so the piece sizes vary. */
		constexpr double StopAreaMinFraction = 0.6;
		constexpr double StopAreaSpanFraction = 0.8;

		/** Caps the chords tried on a piece before it is kept whole. */
		constexpr int32 MaxChordAttempts = 12;

		using FPolygon = TArray<FVector2D>;

		double Area(const FPolygon& Vertices)
		{
			return 0.5 * FMath::Abs(Planar::SignedDoubleArea(Vertices));
		}

		/** Drops repeated vertices and vertices on a straight run, so vertex counts are honest. */
		void RemoveRedundantVertices(FPolygon& InOutVertices)
		{
			FPolygon Cleaned;
			for (const FVector2D& Vertex : InOutVertices)
			{
				if (Cleaned.IsEmpty() || FVector2D::Distance(Cleaned.Last(), Vertex) > FragmentEpsilonInCells)
				{
					Cleaned.Add(Vertex);
				}
			}

			while (Cleaned.Num() > 1 && FVector2D::Distance(Cleaned[0], Cleaned.Last()) <= FragmentEpsilonInCells)
			{
				Cleaned.Pop();
			}

			for (int32 Index = 0; Index < Cleaned.Num() && Cleaned.Num() >= Planar::MinPolygonVertexCount;)
			{
				const FVector2D& Previous = Cleaned[(Index + Cleaned.Num() - 1) % Cleaned.Num()];
				const FVector2D& Vertex = Cleaned[Index];
				const FVector2D& Next = Cleaned[(Index + 1) % Cleaned.Num()];
				const double CollinearSlack = FragmentEpsilonInCells * FMath::Max(1., FVector2D::Distance(Previous, Next));
				if (FMath::Abs(TriangleDoubleArea(Previous, Vertex, Next)) <= CollinearSlack)
				{
					// The vertex before the removed one has a new neighbor, so it is tested again.
					Cleaned.RemoveAt(Index);
					Index = FMath::Max(Index - 1, 0);
				}
				else
				{
					++Index;
				}
			}

			InOutVertices = MoveTemp(Cleaned);
		}

		/**
		 * Splits a convex polygon into the two convex pieces on either side of the line through P and Q; vertices on the line go to both.
		 * A piece under three vertices means the line missed.
		 */
		void CutConvex(const FPolygon& Vertices, const FVector2D& P, const FVector2D& Q, FPolygon& OutLeft, FPolygon& OutRight)
		{
			const FVector2D Normal(-(Q.Y - P.Y), Q.X - P.X);
			const double Offset = FVector2D::DotProduct(Normal, P);
			OutLeft.Reset();
			OutRight.Reset();
			const int32 Num = Vertices.Num();
			for (int32 Index = 0; Index < Num; ++Index)
			{
				const FVector2D& A = Vertices[Index];
				const FVector2D& B = Vertices[(Index + 1) % Num];
				const double SideA = FVector2D::DotProduct(Normal, A) - Offset;
				const double SideB = FVector2D::DotProduct(Normal, B) - Offset;
				if (SideA >= -FragmentEpsilonInCells)
				{
					OutLeft.Add(A);
				}

				if (SideA <= FragmentEpsilonInCells)
				{
					OutRight.Add(A);
				}

				const bool bCrossesDownward = SideA > FragmentEpsilonInCells && SideB < -FragmentEpsilonInCells;
				const bool bCrossesUpward = SideA < -FragmentEpsilonInCells && SideB > FragmentEpsilonInCells;
				if (bCrossesDownward || bCrossesUpward)
				{
					const FVector2D Crossing = FMath::Lerp(A, B, SideA / (SideA - SideB));
					OutLeft.Add(Crossing);
					OutRight.Add(Crossing);
				}
			}

			RemoveRedundantVertices(OutLeft);
			RemoveRedundantVertices(OutRight);
		}

		/**
		 * Draws a chord between two boundary points on different edges; false when its ends coincide. Near the vertex cap it
		 * snaps to vertices, which adds fewer vertices to the pieces.
		 */
		bool TryDrawRandomChord(const FPolygon& Vertices
			, FDeterministicRandom& InOutRandom
			, const int32 MaxVertices
			, FVector2D& OutP
			, FVector2D& OutQ)
		{
			const int32 Num = Vertices.Num();
			const int32 EdgeP = FMath::Min(Num - 1, FMath::FloorToInt32(InOutRandom.Next() * Num));
			int32 EdgeQ = FMath::Min(Num - 2, FMath::FloorToInt32(InOutRandom.Next() * (Num - 1)));
			if (EdgeQ >= EdgeP)
			{
				++EdgeQ;
			}

			const bool bSnapP = Num >= MaxVertices - 1 || InOutRandom.Next() < SnapProbability;
			const bool bSnapQ = Num >= MaxVertices || InOutRandom.Next() < SnapProbability;
			const auto FreeEnd = [&Vertices, Num, &InOutRandom](const int32 Edge)
			{
				const double Fraction = ChordEndMinFraction + ChordEndSpanFraction * InOutRandom.Next();
				return FMath::Lerp(Vertices[Edge], Vertices[(Edge + 1) % Num], Fraction);
			};

			OutP = bSnapP ? Vertices[EdgeP] : FreeEnd(EdgeP);
			OutQ = bSnapQ ? Vertices[EdgeQ] : FreeEnd(EdgeQ);
			return FVector2D::Distance(OutP, OutQ) > MinChordLengthInCells;
		}

		void SplitToTarget(const FPolygon& Vertices, FDeterministicRandom& InOutRandom, const FFragmentParams& Params, TArray<FPolygon>& OutPieces)
		{
			const double PieceArea = Area(Vertices);
			if (Vertices.Num() < Planar::MinPolygonVertexCount || PieceArea < FragmentEpsilonInCells)
			{
				return;
			}

			if (PieceArea <= Params.TargetArea * (StopAreaMinFraction + StopAreaSpanFraction * InOutRandom.Next()))
			{
				OutPieces.Add(Vertices);
				return;
			}

			for (int32 Attempt = 0; Attempt < MaxChordAttempts; ++Attempt)
			{
				FVector2D P;
				FVector2D Q;
				if (!TryDrawRandomChord(Vertices, InOutRandom, Params.MaxVertices, P, Q))
				{
					continue;
				}

				FPolygon PieceA;
				FPolygon PieceB;
				CutConvex(Vertices, P, Q, PieceA, PieceB);
				if (PieceA.Num() < Planar::MinPolygonVertexCount || PieceB.Num() < Planar::MinPolygonVertexCount
					|| PieceA.Num() > Params.MaxVertices || PieceB.Num() > Params.MaxVertices)
				{
					continue;
				}

				if (Area(PieceA) < Params.MinAreaInSquareUU || Area(PieceB) < Params.MinAreaInSquareUU)
				{
					continue;
				}

				SplitToTarget(PieceA, InOutRandom, Params, OutPieces);
				SplitToTarget(PieceB, InOutRandom, Params, OutPieces);
				return;
			}

			OutPieces.Add(Vertices);
		}

		/** Cuts every piece by the line where the Axis coordinate equals Value, keeping pieces the line does not cross. */
		void CutAll(TArray<FPolygon>& InOutPieces, const EAxis::Type Axis, const double Value)
		{
			TArray<FPolygon> Cut;
			for (const FPolygon& Vertices : InOutPieces)
			{
				double Min = TNumericLimits<double>::Max();
				double Max = -TNumericLimits<double>::Max();
				for (const FVector2D& Vertex : Vertices)
				{
					const double Coordinate = Axis == EAxis::X ? Vertex.X : Vertex.Y;
					Min = FMath::Min(Min, Coordinate);
					Max = FMath::Max(Max, Coordinate);
				}

				if (Min >= Value - FragmentEpsilonInCells || Max <= Value + FragmentEpsilonInCells)
				{
					Cut.Add(Vertices);
					continue;
				}

				const FVector2D P = Axis == EAxis::X ? FVector2D(Value, 0.) : FVector2D(0., Value);
				const FVector2D Q = Axis == EAxis::X ? FVector2D(Value, 1.) : FVector2D(1., Value);
				FPolygon PieceA;
				FPolygon PieceB;
				CutConvex(Vertices, P, Q, PieceA, PieceB);
				for (FPolygon* const Piece : { &PieceA, &PieceB })
				{
					if (Piece->Num() >= Planar::MinPolygonVertexCount && Area(*Piece) > FragmentEpsilonInCells)
					{
						Cut.Add(MoveTemp(*Piece));
					}
				}
			}

			InOutPieces = MoveTemp(Cut);
		}

		/** Writes the segment two polygons share, collinear edges overlapping over a positive length; false when there is none. */
		bool TryFindSharedSegment(const FPolygon& VerticesA, const FPolygon& VerticesB, FVector2D& OutP0, FVector2D& OutP1)
		{
			for (int32 IndexA = 0; IndexA < VerticesA.Num(); ++IndexA)
			{
				const FVector2D& A = VerticesA[IndexA];
				const FVector2D& B = VerticesA[(IndexA + 1) % VerticesA.Num()];
				const double Length = FVector2D::Distance(A, B);
				if (Length < FragmentEpsilonInCells)
				{
					continue;
				}

				const FVector2D Direction = (B - A) / Length;
				const double CollinearSlack = SharedSegmentEpsilonInCells * Length;
				for (int32 IndexB = 0; IndexB < VerticesB.Num(); ++IndexB)
				{
					const FVector2D& C = VerticesB[IndexB];
					const FVector2D& D = VerticesB[(IndexB + 1) % VerticesB.Num()];
					if (FMath::Abs(TriangleDoubleArea(A, B, C)) > CollinearSlack || FMath::Abs(TriangleDoubleArea(A, B, D)) > CollinearSlack)
					{
						continue;
					}

					const double AlongC = FVector2D::DotProduct(C - A, Direction);
					const double AlongD = FVector2D::DotProduct(D - A, Direction);
					const double Low = FMath::Max(0., FMath::Min(AlongC, AlongD));
					const double High = FMath::Min(Length, FMath::Max(AlongC, AlongD));
					if (High - Low < SharedSegmentEpsilonInCells)
					{
						continue;
					}

					OutP0 = A + Direction * Low;
					OutP1 = A + Direction * High;
					return true;
				}
			}

			return false;
		}
	}

	void BuildFragmentedNavMesh(const FTestGrid& Grid, const FFragmentParams& Params, FTestNavMesh& OutMesh)
	{
		OutMesh = FTestNavMesh();
		FDeterministicRandom Random(Params.Seed);
		const double Size = Grid.CellSize;
		TArray<FCellRect> Rects;
		DecomposeRectangles(Grid, Rects);
		TArray<FPolygon> Pieces;
		for (const FCellRect& Rect : Rects)
		{
			FPolygon& Piece = Pieces.AddDefaulted_GetRef();
			Piece.Add(FVector2D(Rect.X0 * Size, Rect.Y0 * Size));
			Piece.Add(FVector2D(Rect.X1 * Size, Rect.Y0 * Size));
			Piece.Add(FVector2D(Rect.X1 * Size, Rect.Y1 * Size));
			Piece.Add(FVector2D(Rect.X0 * Size, Rect.Y1 * Size));
		}

		if (Params.TileSizeUU > 0.)
		{
			for (double X = Params.TileSizeUU; X < Grid.NumColumns * Size; X += Params.TileSizeUU)
			{
				CutAll(Pieces, EAxis::X, X);
			}

			for (double Y = Params.TileSizeUU; Y < Grid.NumRows * Size; Y += Params.TileSizeUU)
			{
				CutAll(Pieces, EAxis::Y, Y);
			}
		}

		TArray<FPolygon> Fragments;
		for (const FPolygon& Piece : Pieces)
		{
			SplitToTarget(Piece, Random, Params, Fragments);
		}

		for (const FPolygon& Fragment : Fragments)
		{
			OutMesh.AddPoly(Fragment);
		}

		for (int32 First = 0; First < Fragments.Num(); ++First)
		{
			const FBox2D BoxA = OutMesh.Polys[First].Bounds.ExpandBy(SharedSegmentEpsilonInCells);
			for (int32 Second = First + 1; Second < Fragments.Num(); ++Second)
			{
				if (!BoxA.Intersect(OutMesh.Polys[Second].Bounds))
				{
					continue;
				}

				FVector2D P0;
				FVector2D P1;
				if (TryFindSharedSegment(Fragments[First], Fragments[Second], P0, P1))
				{
					OutMesh.AddPortal(First, Second, P0, P1);
				}
			}
		}
	}
}
