// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestsCommon.h"
#include "AI/Navigation/NavigationTypes.h"
#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathDubins.h"
#include "NavDrivablePathFreeSpace.h"
#include "NavDrivablePathPlanarGeometry.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath::Test
{
	int32 SolveAllWords(const FDirectedLocation2D& From
		, const FDirectedLocation2D& To
		, const double Radius
		, TArray<FArcPath, TInlineAllocator<Dubins::MaxWords>>& OutWords)
	{
		const Dubins::FWordSet Words(From, To, Radius);
		OutWords.SetNum(Words.NumWords());
		for (int32 Index = 0; Index < Words.NumWords(); ++Index)
		{
			Words.BuildPath(Index, OutWords[Index]);
		}

		return Words.NumWords();
	}

	bool TrySolveShortestPath(const FDirectedLocation2D& From, const FDirectedLocation2D& To, const double Radius, FArcPath& OutPath)
	{
		const Dubins::FWordSet Words(From, To, Radius);
		if (Words.NumWords() == 0)
		{
			return false;
		}

		Words.BuildPath(0, OutPath);
		return true;
	}

	bool DoesArcIntersectSegment(const FArc& Arc, const FVector2D& A, const FVector2D& B)
	{
		const FVector2D Direction = B - A;
		const double LengthSquared = Direction.SizeSquared();
		if (LengthSquared < UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}

		// The circle meets the segment's line at the parameters t with |Offset + t Direction| = Radius.
		const FVector2D Offset = A - Arc.Center;
		const double HalfB = FVector2D::DotProduct(Offset, Direction);
		const double Discriminant = HalfB * HalfB - LengthSquared * (Offset.SizeSquared() - Arc.Radius * Arc.Radius);
		if (Discriminant < 0.)
		{
			return false;
		}

		// The parameters are the numerators over LengthSquared, which is positive, so the range test runs on the numerators and the
		// division only for a root on the segment.
		const double Root = FMath::Sqrt(Discriminant);
		const double Numerators[2] = { -HalfB - Root, -HalfB + Root };
		const double MinNumerator = -Planar::DuplicateCrossingEpsilon * LengthSquared;
		const double MaxNumerator = (1. + Planar::DuplicateCrossingEpsilon) * LengthSquared;
		for (const double Numerator : Numerators)
		{
			if (Numerator < MinNumerator || Numerator > MaxNumerator)
			{
				continue;
			}

			if (Planar::IsPointWithinSweep(Arc, A + Direction * FMath::Clamp(Numerator / LengthSquared, 0., 1.)))
			{
				return true;
			}
		}

		return false;
	}

	bool DoIntervalsCoverUnitInterval(Planar::FParameterIntervals& InOutIntervals)
	{
		Algo::SortBy(InOutIntervals, [](const Planar::FParameterInterval& Interval) { return Interval.Start; });
		double Covered = 0.;
		for (const Planar::FParameterInterval& Interval : InOutIntervals)
		{
			if (Interval.Start > Covered + Planar::CoverageEpsilon)
			{
				return false;
			}

			Covered = FMath::Max(Covered, Interval.End);
			if (Covered >= 1. - Planar::CoverageEpsilon)
			{
				return true;
			}
		}

		return false;
	}

	FNavigationPortalEdge MakePortalEdgeBetweenPolys(const TConstArrayView<FVector> FromPoly
		, const TConstArrayView<FVector> ToPoly
		, const NavNodeRef ToRef)
	{
		FBox2D FromBounds(ForceInit);
		for (const FVector& Vertex : FromPoly)
		{
			FromBounds += FVector2D(Vertex);
		}

		FBox2D ToBounds(ForceInit);
		for (const FVector& Vertex : ToPoly)
		{
			ToBounds += FVector2D(Vertex);
		}

		const FVector2D Min = FVector2D::Max(FromBounds.Min, ToBounds.Min);
		const FVector2D Max = FVector2D::Min(FromBounds.Max, ToBounds.Max);
		return FNavigationPortalEdge(FVector(Min, 0.), FVector(Max, 0.), ToRef);
	}

	bool FHandBuiltMesh::TryBuild(const TConstArrayView<int32> Seeds
		, const TConstArrayView<FVector2D> Route
		, const double RangeInCells
		, FPolygonFreeSpace& OutFreeSpace) const
	{
		TArray<NavNodeRef> SeedRefs;
		for (const int32 Seed : Seeds)
		{
			SeedRefs.Add(static_cast<NavNodeRef>(Seed));
		}

		const auto GetPolyVertices = [this](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
		{
			OutVertices = Polys[static_cast<int32>(NodeRef)];
			return true;
		};

		// Appends a portal edge for each link that touches NodeRef's polygon.
		const auto GetNeighborPortals = [this](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
		{
			const int32 PolyIndex = static_cast<int32>(NodeRef);
			for (const TPair<int32, int32>& Link : Links)
			{
				const bool bLinksPoly = Link.Key == PolyIndex || Link.Value == PolyIndex;
				if (bLinksPoly)
				{
					const int32 Other = Link.Key == PolyIndex ? Link.Value : Link.Key;
					OutPortals.Add(MakePortalEdgeBetweenPolys(Polys[PolyIndex], Polys[Other], static_cast<NavNodeRef>(Other)));
				}
			}

			return true;
		};

		return OutFreeSpace.BuildAlongRoute(SeedRefs, Route, RangeInCells, GetPolyVertices, GetNeighborPortals);
	}
}
