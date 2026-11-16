// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavDrivablePathFreeSpace.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Algo/Sort.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "NavDrivablePathArcPath.h"
#include "NavDrivablePathModule.h"
#include "NavMesh/RecastNavMesh.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#if WITH_RECAST
#include "Detour/DetourNavMesh.h"
#include "NavMesh/RecastQueryFilter.h"
#endif // WITH_RECAST

namespace UE::NavDrivablePath
{
	namespace
	{
		/** Slopes steeper than this are clamped so the radius correction stays finite. */
		constexpr double MinSlopeCosine = 0.01;

		/**
		 * Least slack of the sweep's point tests, in world units: a frontier point of a short primitive at large coordinates
		 * rounds by more than Planar::CoverageEpsilon times the primitive's length.
		 */
		constexpr double MinPointSlack = 1e-6;

		/** Floor of the sine in a miter factor, so a degenerate vertex keeps it finite. */
		constexpr double MinMiterSine = 1e-6;

		/** The miter factor of a vertex whose edges fold back on each other, as every vertex of a zero-area polygon does. */
		constexpr double MaxMiterFactor = 1. / MinMiterSine;

		/** True when the polygon's half-planes bound an area; one that does not would claim every point in its box. */
		bool HasInterior(const FPolygonFreeSpace::FPoly& Poly)
		{
			return Poly.HalfPlanes.Num() >= Planar::MinPolygonVertexCount && Poly.MiterFactor < MaxMiterFactor;
		}

		/** True when some edge of Separator keeps every vertex of Other outside or touching, within Tolerance. */
		bool HasSeparatingEdge(const FPolygonFreeSpace::FPoly& Separator, const FPolygonFreeSpace::FPoly& Other, const double Tolerance)
		{
			for (const FHalfPlane& HalfPlane : Separator.HalfPlanes)
			{
				bool bAllOutside = true;
				for (const FVector2D& Vertex : Other.Vertices2D)
				{
					if (HalfPlane.SignedDistance(Vertex) < -Tolerance)
					{
						bAllOutside = false;
						break;
					}
				}

				if (bAllOutside)
				{
					return true;
				}
			}

			return false;
		}

		/**
		 * Exact separating-axis test for an XY overlap deeper than Tolerance, as stacked navmesh layers have; polygons that
		 * only share an edge do not overlap. The box test in front rejects overlaps of at most the tolerance on an axis.
		 */
		bool DoInteriorsOverlap(const FPolygonFreeSpace::FPoly& A, const FPolygonFreeSpace::FPoly& B, const double Tolerance)
		{
			const bool bSeparatedOnX = A.Bounds.Min.X + Tolerance >= B.Bounds.Max.X || B.Bounds.Min.X + Tolerance >= A.Bounds.Max.X;
			const bool bSeparatedOnY = A.Bounds.Min.Y + Tolerance >= B.Bounds.Max.Y || B.Bounds.Min.Y + Tolerance >= A.Bounds.Max.Y;
			if (bSeparatedOnX || bSeparatedOnY)
			{
				return false;
			}

			return !HasSeparatingEdge(A, B, Tolerance) && !HasSeparatingEdge(B, A, Tolerance);
		}

		/**
		 * Returns the least distance from the polygon to the polyline when it is within MaxDistance, else a value above MaxDistance; 0 when
		 * they touch. SegmentBounds holds each segment's box, which skips a segment that can beat neither the best so far nor MaxDistance.
		 */
		double DistancePolyToRoute(const FPolygonFreeSpace::FPoly& Poly
			, const TConstArrayView<FVector2D> Route
			, const TConstArrayView<FBox2D> SegmentBounds
			, const double MaxDistance)
		{
			double Best = TNumericLimits<double>::Max();
			if (Route.Num() == 1)
			{
				return Planar::DistancePolygonToSegment(Poly.Vertices2D, Poly.HalfPlanes, Route[0], Route[0]);
			}

			for (int32 Index = 0; Index + 1 < Route.Num() && Best > 0.; ++Index)
			{
				const FBox2D& Segment = SegmentBounds[Index];
				const FVector2D Gap = (Segment.Min - Poly.Bounds.Max).ComponentMax(Poly.Bounds.Min - Segment.Max).ComponentMax(FVector2D::ZeroVector);
				const double Bound = FMath::Min(Best, MaxDistance);
				if (Gap.SizeSquared() > Bound * Bound)
				{
					continue;
				}

				Best = FMath::Min(Best, Planar::DistancePolygonToSegment(Poly.Vertices2D, Poly.HalfPlanes, Route[Index], Route[Index + 1]));
			}

			return Best;
		}

		/** A portal span out of a kept polygon, recorded as the flood expands it; AppendWalls cuts the spans into kept polygons from its edges. */
		struct FPortalSpan
		{
			int32 PolyIndex = INDEX_NONE;
			NavNodeRef ToRef = INVALID_NAVNODEREF;
			FVector2D Left = FVector2D::ZeroVector;
			FVector2D Right = FVector2D::ZeroVector;
		};

		/** A wall piece shorter than this is rounding at the end of a portal span. */
		constexpr double MinWallLength = UE_DOUBLE_SMALL_NUMBER;

		/**
		 * Appends the walls of one polygon: each edge minus the Spans that lie along it within the tolerance. Detour stores a tile-border
		 * span in 1/255ths of the edge (dtLink::bmin, bmax), so a wall may lose up to that much at a span's end; nothing measures the loss.
		 */
		void AppendWalls(const FPolygonFreeSpace::FPoly& Poly
			, const TConstArrayView<FPortalSpan> Spans
			, const double Tolerance
			, TArray<FWall>& InOutWalls)
		{
			const int32 NumVertices = Poly.Vertices2D.Num();
			Planar::FParameterPieces Pieces;
			for (int32 Index = 0; Index < NumVertices; ++Index)
			{
				const FVector2D& A = Poly.Vertices2D[Index];
				const FVector2D& B = Poly.Vertices2D[(Index + 1) % NumVertices];
				const FVector2D Edge = B - A;
				const double LengthSquared = Edge.SizeSquared();
				if (LengthSquared < UE_DOUBLE_SMALL_NUMBER)
				{
					continue;
				}

				const double Length = FMath::Sqrt(LengthSquared);
				const double OnEdgeTolerance = FMath::Max(Tolerance, UE_DOUBLE_KINDA_SMALL_NUMBER * Length);
				// The edge's box, widened past the tolerance, rejects most spans before the two projections.
				FBox2D EdgeBox(A, A);
				EdgeBox += B;
				EdgeBox = EdgeBox.ExpandBy(2. * OnEdgeTolerance);
				Pieces.Reset();
				Pieces.Add(Planar::FParameterInterval{ 0., 1. });
				for (const FPortalSpan& Span : Spans)
				{
					if (!EdgeBox.IsInside(Span.Left) || !EdgeBox.IsInside(Span.Right)
						|| Planar::DistancePointToSegment(Span.Left, A, B) > OnEdgeTolerance
						|| Planar::DistancePointToSegment(Span.Right, A, B) > OnEdgeTolerance)
					{
						continue;
					}

					const double LeftParameter = FMath::Clamp(FVector2D::DotProduct(Span.Left - A, Edge) / LengthSquared, 0., 1.);
					const double RightParameter = FMath::Clamp(FVector2D::DotProduct(Span.Right - A, Edge) / LengthSquared, 0., 1.);
					Planar::RemoveOpenInterval(Pieces, FMath::Min(LeftParameter, RightParameter), FMath::Max(LeftParameter, RightParameter));
				}

				for (const Planar::FParameterInterval& Piece : Pieces)
				{
					if ((Piece.End - Piece.Start) * Length > MinWallLength)
					{
						InOutWalls.Add(FWall{ A + Edge * Piece.Start, A + Edge * Piece.End });
					}
				}
			}
		}

		/**
		 * Appends the intervals of the primitive inside Poly within Tolerance; an arc's box settles a polygon holding or missing it
		 * without trigonometry.
		 */
		void AppendInsideIntervals(const FArcPath::FPrimitiveGeometry& Geometry
			, const FPolygonFreeSpace::FPoly& Poly
			, const double Tolerance
			, Planar::FParameterIntervals& InOutIntervals)
		{
			if (Geometry.bIsStraight)
			{
				Planar::AppendSegmentInsideIntervals(Geometry.Start, Geometry.End.Location, Poly.HalfPlanes, Tolerance, InOutIntervals);
				return;
			}

			switch (Planar::ClassifyBox(Poly.HalfPlanes, Geometry.Bounds, Tolerance))
			{
			case Planar::EBoxPlacement::Inside:
				InOutIntervals.Add(Planar::FParameterInterval{ 0., 1. });
				break;
			case Planar::EBoxPlacement::Crossing:
				Planar::AppendArcInsideIntervals(Geometry.Arc, Poly.HalfPlanes, Tolerance, InOutIntervals);
				break;
			default:
				break;
			}
		}

		/** Holds the stretch of a probe's ray inside one polygon expanded by the tolerance, as ray parameters: 0 at the start, 1 at the range. */
		struct FCoveredRun
		{
			double Start = 0.;
			double End = 1.;
			/** Where the ray crosses the line of the edge it leaves through, before that edge's expansion; End when the run reaches the range. */
			double EdgeEnd = 1.;
			/** Outward normal of the edge the ray leaves through; unset when the run reaches the range. */
			TOptional<FVector2D> ExitNormal;
			/** Set when two edges end the run at once, so the ray leaves through their vertex. */
			bool bExitIsVertex = false;
		};

#if WITH_RECAST
		/** Returns the polygon's vertices; false for a null navmesh and for an off-mesh link, point or segment, which has no area to plan in. */
		bool GetPlanarPolyVertices(const ARecastNavMesh* NavMesh, const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
		{
			if (NavMesh == nullptr)
			{
				UE_LOGF(LogNavDrivablePath, Warning, "GetPlanarPolyVertices has no navmesh; the polygon is skipped.");
				return false;
			}

			FVector LinkStart;
			FVector LinkEnd;
			return !NavMesh->GetLinkEndPoints(NodeRef, LinkStart, LinkEnd) && NavMesh->GetPolyVerts(NodeRef, OutVertices);
		}

		/** Appends the portal edges of NodeRef whose neighbor passes Filter; false for a null navmesh or when GetPolyNeighbors fails. */
		bool AppendPassablePortals(const ARecastNavMesh* NavMesh
			, const dtNavMesh& DetourMesh
			, const FRecastQueryFilter& Filter
			, const NavNodeRef NodeRef
			, TArray<FNavigationPortalEdge>& OutPortals)
		{
			if (NavMesh == nullptr)
			{
				UE_LOGF(LogNavDrivablePath, Warning, "AppendPassablePortals has no navmesh; the free space build fails.");
				return false;
			}

			// GetPolyNeighbors appends, so the edges it added are filtered in place.
			const int32 FirstAppended = OutPortals.Num();
			if (!NavMesh->GetPolyNeighbors(NodeRef, OutPortals))
			{
				return false;
			}

			int32 NumKept = FirstAppended;
			for (int32 Index = FirstAppended; Index < OutPortals.Num(); ++Index)
			{
				const dtMeshTile* Tile = nullptr;
				const dtPoly* Poly = nullptr;
				const FNavigationPortalEdge& Edge = OutPortals[Index];
				if (dtStatusSucceed(DetourMesh.getTileAndPolyByRef(Edge.ToRef, &Tile, &Poly)) && Filter.passFilter(Edge.ToRef, Tile, Poly))
				{
					if (NumKept != Index)
					{
						OutPortals[NumKept] = Edge;
					}

					++NumKept;
				}
			}

			OutPortals.SetNum(NumKept, EAllowShrinking::No);
			return true;
		}
#endif // WITH_RECAST
	}

	FPolygonFreeSpace::FPolygonFreeSpace(const double InBucketSize, const double InTolerance, const bool bInKeepWalls)
		: BucketSize(FMath::Max(InBucketSize, MinBucketSize))
		, Tolerance(FMath::Max(InTolerance, 0.))
		, bKeepWalls(bInKeepWalls)
	{
		if (InBucketSize < MinBucketSize)
		{
			UE_LOGF(LogNavDrivablePath, Warning, "Free space bucket size %f is under MinBucketSize %f, which the box grid uses instead."
				, InBucketSize, MinBucketSize);
		}
	}

	FPolygonFreeSpace::FPolygonFreeSpace(const FNavDrivablePathPlanParams& Params)
		: FPolygonFreeSpace(Params.GetFreeSpaceBucketSize(), Params.ContainmentTolerance, Params.bBandFirstAttempt)
	{
	}

	void FPolygonFreeSpace::BuildPoly(const TConstArrayView<FVector> Vertices, FPoly& OutPoly)
	{
		OutPoly = FPoly();
		// Newell's method gives the plane normal of a polygon that is not exactly planar.
		FVector Normal = FVector::ZeroVector;
		for (int32 Index = 0; Index < Vertices.Num(); ++Index)
		{
			const FVector& A = Vertices[Index];
			const FVector& B = Vertices[(Index + 1) % Vertices.Num()];
			Normal.X += (A.Y - B.Y) * (A.Z + B.Z);
			Normal.Y += (A.Z - B.Z) * (A.X + B.X);
			Normal.Z += (A.X - B.X) * (A.Y + B.Y);

			const FVector2D Vertex2D(A);
			OutPoly.Vertices2D.Add(Vertex2D);
			OutPoly.Bounds += Vertex2D;
		}

		const double NormalSize = Normal.Size();
		OutPoly.SlopeInRadians = NormalSize > UE_DOUBLE_SMALL_NUMBER ? FMath::Acos(FMath::Clamp(FMath::Abs(Normal.Z) / NormalSize, 0., 1.)) : 0.;
		Planar::BuildHalfPlanes(OutPoly.Vertices2D, OutPoly.HalfPlanes);

		// Adjacent outward normals at dot product D enclose an interior angle whose half has sine sqrt((1 + D) / 2); the
		// expanded edges meet 1 / that past the vertex.
		OutPoly.MiterFactor = 1.;
		const int32 NumHalfPlanes = OutPoly.HalfPlanes.Num();
		for (int32 Index = 0; Index < NumHalfPlanes; ++Index)
		{
			const FVector2D& EdgeNormal = OutPoly.HalfPlanes[Index].Normal;
			const FVector2D& NextEdgeNormal = OutPoly.HalfPlanes[(Index + 1) % NumHalfPlanes].Normal;
			const double SineOfHalfAngle = FMath::Sqrt(FMath::Max(0., 0.5 * (1. + FVector2D::DotProduct(EdgeNormal, NextEdgeNormal))));
			OutPoly.MiterFactor = FMath::Max(OutPoly.MiterFactor, 1. / FMath::Max(SineOfHalfAngle, MinMiterSine));
		}
	}

	int32 FPolygonFreeSpace::AddPoly(FPoly&& InPoly, const NavNodeRef NodeRef)
	{
		const int32 PolyIndex = Polys.Add(MoveTemp(InPoly));
		PolyNodeRefs.Add(NodeRef);
		PolyIndexByNodeRef.Add(NodeRef, PolyIndex);
		Stamps.Add(0);
		Walls.Reset();
		FPoly& Poly = Polys[PolyIndex];
		MaxSlopeInRadians = FMath::Max(MaxSlopeInRadians, Poly.SlopeInRadians);
		if (Poly.Bounds.bIsValid)
		{
			// A point the expanded half-planes hold lies at most MiterFactor tolerances past a vertex; farther than a bucket is not indexed.
			Poly.ExpandedBounds = Poly.Bounds.ExpandBy(FMath::Min(Tolerance * Poly.MiterFactor, BucketSize));
			const FBox2D& Expanded = Poly.ExpandedBounds;
			const FIntPoint Min(FMath::FloorToInt32(Expanded.Min.X / BucketSize), FMath::FloorToInt32(Expanded.Min.Y / BucketSize));
			const FIntPoint Max(FMath::FloorToInt32(Expanded.Max.X / BucketSize), FMath::FloorToInt32(Expanded.Max.Y / BucketSize));
			for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
			{
				for (int32 X = Min.X; X <= Max.X; ++X)
				{
					Buckets.FindOrAdd(FIntPoint(X, Y)).Add(PolyIndex);
				}
			}
		}

		return PolyIndex;
	}

	int32 FPolygonFreeSpace::AddPoly(const TConstArrayView<FVector> Vertices, const NavNodeRef NodeRef)
	{
		FPoly Poly;
		BuildPoly(Vertices, Poly);
		return AddPoly(MoveTemp(Poly), NodeRef);
	}

	void FPolygonFreeSpace::Reset()
	{
		Polys.Reset();
		PolyNodeRefs.Reset();
		PolyIndexByNodeRef.Reset();
		Buckets.Reset();
		Stamps.Reset();
		StampValue = 0;
		Walls.Reset();
		MaxSlopeInRadians = 0.;
	}

	void FPolygonFreeSpace::GatherPolysOverlapping(const FBox2D& Box, FPolyIndices& OutIndices) const
	{
		OutIndices.Reset();
		StartGather();
		AppendUnstampedPolysInBuckets(Box, Box, OutIndices);
	}

	void FPolygonFreeSpace::GatherPolysAlongSegment(const FVector2D& A, const FVector2D& B, FPolyIndices& OutIndices) const
	{
		OutIndices.Reset();
		StartGather();
		// A polygon is filed in every bucket its ExpandedBounds reach, so a piece of the segment meets every polygon it crosses in the buckets
		// its own box covers, whatever its length; the pieces' boxes together are the buckets along the segment. A piece spans a bucket, or
		// several tolerances when the tolerance is the larger, so the tolerance expansion stays a small share of each piece's box.
		const FBox2D SegmentBox = FBox2D(A, A).ExpandBy(Tolerance) + FBox2D(B, B).ExpandBy(Tolerance);
		constexpr double PieceLengthInTolerances = 8.;
		constexpr int32 MaxPieces = 1 << 20;
		const double PieceLength = FMath::Max(BucketSize, PieceLengthInTolerances * Tolerance);
		const double NumPiecesUnclamped = FMath::CeilToDouble(FVector2D::Distance(A, B) / PieceLength);
		const int32 NumPieces = static_cast<int32>(FMath::Clamp(NumPiecesUnclamped, 1., static_cast<double>(MaxPieces)));
		for (int32 Piece = 0; Piece < NumPieces; ++Piece)
		{
			// The last piece ends at B itself, which the interpolation can miss by a rounding error.
			const FVector2D From = FMath::Lerp(A, B, static_cast<double>(Piece) / NumPieces);
			const FVector2D To = Piece + 1 == NumPieces ? B : FMath::Lerp(A, B, static_cast<double>(Piece + 1) / NumPieces);
			AppendUnstampedPolysInBuckets(FBox2D(From, From).ExpandBy(Tolerance) + FBox2D(To, To).ExpandBy(Tolerance), SegmentBox, OutIndices);
		}
	}

	void FPolygonFreeSpace::StartGather() const
	{
		if (++StampValue == 0)
		{
			// Clears every stamp after a wrap, so none can equal the new value by chance.
			for (uint32& Stamp : Stamps)
			{
				Stamp = 0;
			}

			StampValue = 1;
		}
	}

	void FPolygonFreeSpace::AppendUnstampedPolysInBuckets(const FBox2D& BucketBox, const FBox2D& OverlapBox, FPolyIndices& OutIndices) const
	{
		const FIntPoint Min(FMath::FloorToInt32(BucketBox.Min.X / BucketSize), FMath::FloorToInt32(BucketBox.Min.Y / BucketSize));
		const FIntPoint Max(FMath::FloorToInt32(BucketBox.Max.X / BucketSize), FMath::FloorToInt32(BucketBox.Max.Y / BucketSize));
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				const TArray<int32, TInlineAllocator<8>>* const Bucket = Buckets.Find(FIntPoint(X, Y));
				if (Bucket == nullptr)
				{
					continue;
				}

				for (const int32 PolyIndex : *Bucket)
				{
					if (Stamps[PolyIndex] != StampValue && Polys[PolyIndex].ExpandedBounds.Intersect(OverlapBox))
					{
						Stamps[PolyIndex] = StampValue;
						OutIndices.Add(PolyIndex);
					}
				}
			}
		}
	}

	bool FPolygonFreeSpace::IsPointInsideAny(const TConstArrayView<int32> PolyIndices, const FVector2D& Point) const
	{
		for (const int32 PolyIndex : PolyIndices)
		{
			if (Planar::IsPointInside(Polys[PolyIndex].HalfPlanes, Point, Tolerance))
			{
				return true;
			}
		}

		return false;
	}

	int32 FPolygonFreeSpace::FindPolyContaining(const FVector2D& Point) const
	{
		FPolyIndices Candidates;
		GatherPolysOverlapping(FBox2D(Point, Point).ExpandBy(Tolerance), Candidates);
		for (const int32 PolyIndex : Candidates)
		{
			if (Planar::IsPointInside(Polys[PolyIndex].HalfPlanes, Point, Tolerance))
			{
				return PolyIndex;
			}
		}

		return INDEX_NONE;
	}

	bool FPolygonFreeSpace::IsPointInsidePoly(const int32 PolyIndex, const FVector2D& Point) const
	{
		return Planar::IsPointInside(Polys[PolyIndex].HalfPlanes, Point, Tolerance);
	}

	void FPolygonFreeSpace::AppendSegmentCrossings(const FVector2D& A, const FVector2D& B, Planar::FBoundaryCrossings& InOutParameters) const
	{
		FPolyIndices Candidates;
		GatherPolysAlongSegment(A, B, Candidates);
		for (const int32 PolyIndex : Candidates)
		{
			Planar::AppendSegmentBoundaryCrossings(A, B, Polys[PolyIndex].Vertices2D, InOutParameters);
		}
	}

	bool FPolygonFreeSpace::DoesSegmentCrossPoly(const int32 PolyIndex, const FVector2D& A, const FVector2D& B) const
	{
		Planar::FBoundaryCrossings Crossings;
		Planar::AppendSegmentBoundaryCrossings(A, B, Polys[PolyIndex].Vertices2D, Crossings);
		return !Crossings.IsEmpty();
	}

	int32 FPolygonFreeSpace::FindPolyIndex(const NavNodeRef NodeRef) const
	{
		const int32* const PolyIndex = PolyIndexByNodeRef.Find(NodeRef);
		return PolyIndex != nullptr ? *PolyIndex : INDEX_NONE;
	}

	int32 FPolygonFreeSpace::FindPolyContainingWithoutTolerance(const FVector2D& Point) const
	{
		FPolyIndices Indices;
		FindPolysContaining(Point, -Tolerance, Indices);
		return Indices.IsEmpty() ? INDEX_NONE : Indices[0];
	}

	void FPolygonFreeSpace::FindPolysContaining(const FVector2D& Point, const double Slack, FPolyIndices& OutIndices) const
	{
		// The expanded boxes reach as far as the expanded half-planes do.
		GatherPolysOverlapping(FBox2D(Point, Point).ExpandBy(Tolerance + Slack), OutIndices);
		int32 NumInside = 0;
		for (const int32 PolyIndex : OutIndices)
		{
			if (Planar::IsPointInside(Polys[PolyIndex].HalfPlanes, Point, Tolerance + Slack))
			{
				OutIndices[NumInside++] = PolyIndex;
			}
		}

		OutIndices.SetNum(NumInside, EAllowShrinking::No);
	}

	bool FPolygonFreeSpace::IsPrimitiveCovered(const FArcPath::FPrimitiveGeometry& Geometry, const double Slack, int32& InOutPreferredPoly) const
	{
		// Each polygon is clipped once per primitive; the sweep returns to a polygon whose boundary the frontier landed on.
		struct FClippedPoly
		{
			int32 PolyIndex = INDEX_NONE;
			TArray<Planar::FParameterInterval, TInlineAllocator<4>> Pieces;
		};

		struct FClipCache
		{
			const TArray<FPoly>& Polys;
			const FArcPath::FPrimitiveGeometry& Geometry;
			double Tolerance;
			TArray<FClippedPoly, TInlineAllocator<8>> Clipped;
			Planar::FParameterIntervals Scratch;

			/** Returns the pieces of the primitive inside the polygon, clipped on first use; the view holds until the next call. */
			TConstArrayView<Planar::FParameterInterval> GetPieces(const int32 PolyIndex)
			{
				const auto IsSamePoly = [PolyIndex](const FClippedPoly& Candidate) { return Candidate.PolyIndex == PolyIndex; };
				const FClippedPoly* Entry = Clipped.FindByPredicate(IsSamePoly);
				if (Entry == nullptr)
				{
					Scratch.Reset();
					AppendInsideIntervals(Geometry, Polys[PolyIndex], Tolerance, Scratch);
					FClippedPoly& Added = Clipped.AddDefaulted_GetRef();
					Added.PolyIndex = PolyIndex;
					Added.Pieces.Append(Scratch);
					Entry = &Added;
				}

				return Entry->Pieces;
			}
		};

		FClipCache Cache{ Polys, Geometry, Tolerance };

		// Returns the farthest end among the pieces that start at or before the frontier; the frontier itself when none does.
		const auto GetFarthestEnd = [](const TConstArrayView<Planar::FParameterInterval> Pieces, const double Frontier)
		{
			double End = Frontier;
			for (const Planar::FParameterInterval& Piece : Pieces)
			{
				if (Piece.Start <= Frontier + Planar::CoverageEpsilon)
				{
					End = FMath::Max(End, Piece.End);
				}
			}

			return End;
		};

		FPolyIndices Candidates;
		double Frontier = 0.;
		while (Frontier < 1. - Planar::CoverageEpsilon)
		{
			const FVector2D FrontierPoint = Geometry.GetPointAtParameter(Frontier);
			// The polygon that last extended the frontier usually continues past it, which settles the step without a lookup.
			const bool bPreferredHoldsFrontier = InOutPreferredPoly != INDEX_NONE
				&& Planar::IsPointInside(Polys[InOutPreferredPoly].HalfPlanes, FrontierPoint, Tolerance + Slack);
			if (bPreferredHoldsFrontier)
			{
				const double End = GetFarthestEnd(Cache.GetPieces(InOutPreferredPoly), Frontier);
				if (End > Frontier)
				{
					Frontier = End;
					continue;
				}
			}

			FindPolysContaining(FrontierPoint, Slack, Candidates);
			double BestEnd = Frontier;
			int32 BestPoly = INDEX_NONE;
			for (const int32 PolyIndex : Candidates)
			{
				const double End = GetFarthestEnd(Cache.GetPieces(PolyIndex), Frontier);
				if (End > BestEnd)
				{
					BestEnd = End;
					BestPoly = PolyIndex;
				}
			}

			// No polygon reaches past the frontier: the cover has a gap there.
			if (BestPoly == INDEX_NONE)
			{
				return false;
			}

			Frontier = BestEnd;
			InOutPreferredPoly = BestPoly;
		}

		return true;
	}

	bool FPolygonFreeSpace::ContainsSegment(const FVector2D& A, const FVector2D& B) const
	{
		const FVector2D Delta = B - A;
		const double Length = Delta.Size();
		if (Length <= MinPointSlack)
		{
			return Contains(A);
		}

		FArcPath::FPrimitive Straight;
		Straight.Length = Length;
		const FArcPath::FPrimitiveGeometry Geometry(FDirectedLocation2D(A, FMath::Atan2(Delta.Y, Delta.X)), Straight);
		int32 PreferredPoly = INDEX_NONE;
		return IsPrimitiveCovered(Geometry, FMath::Max(Planar::CoverageEpsilon * Length, MinPointSlack), PreferredPoly);
	}

	bool FPolygonFreeSpace::IsArcPathInside(const FArcPath& Path) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::IsArcPathInside);
		if (Path.Primitives.IsEmpty())
		{
			return true;
		}

		int32 PreferredPoly = INDEX_NONE;
		FDirectedLocation2D State = Path.Start;
		for (const FArcPath::FPrimitive& Primitive : Path.Primitives)
		{
			const FArcPath::FPrimitiveGeometry Geometry(State, Primitive);
			const double Slack = FMath::Max(Planar::CoverageEpsilon * Primitive.Length, MinPointSlack);
			if (!IsPrimitiveCovered(Geometry, Slack, PreferredPoly))
			{
				return false;
			}

			State = Geometry.End;
		}

		return true;
	}

	FProbeResult FPolygonFreeSpace::Probe(const FVector2D& Point, const FVector2D& Direction, const double MaxDistance) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::PolygonProbe);
		FProbeResult Result;
		const FVector2D End = Point + Direction * MaxDistance;
		FPolyIndices Candidates;
		GatherPolysOverlapping(FBox2D(FVector2D::Min(Point, End), FVector2D::Max(Point, End)).ExpandBy(Tolerance), Candidates);
		if (!IsPointInsideAny(Candidates, Point))
		{
			return Result;
		}

		// Clips the ray against each polygon's half-planes pushed out by the tolerance: a run is exactly where that polygon holds the ray, so
		// the union of the runs needs no point tests, and a polygon the ray passes within the tolerance without crossing covers only its own run.
		TArray<FCoveredRun, TInlineAllocator<32>> Runs;
		for (const int32 PolyIndex : Candidates)
		{
			FCoveredRun Run;
			bool bMissesThePoly = false;
			for (const FHalfPlane& HalfPlane : Polys[PolyIndex].HalfPlanes)
			{
				const double Approach = FVector2D::DotProduct(HalfPlane.Normal, Direction);
				const double Depth = HalfPlane.Offset + Tolerance - FVector2D::DotProduct(HalfPlane.Normal, Point);
				if (FMath::Abs(Approach) <= UE_DOUBLE_SMALL_NUMBER)
				{
					// The ray runs along the edge, on one side of it throughout.
					bMissesThePoly |= Depth < 0.;
					continue;
				}

				const double Parameter = Depth / (Approach * MaxDistance);
				if (Approach < 0.)
				{
					Run.Start = FMath::Max(Run.Start, Parameter);
				}
				else if (Parameter < Run.End - Planar::DuplicateCrossingEpsilon)
				{
					Run.End = Parameter;
					Run.EdgeEnd = (HalfPlane.Offset - FVector2D::DotProduct(HalfPlane.Normal, Point)) / (Approach * MaxDistance);
					Run.ExitNormal = HalfPlane.Normal;
					Run.bExitIsVertex = false;
				}
				else if (Parameter <= Run.End + Planar::DuplicateCrossingEpsilon)
				{
					Run.bExitIsVertex = true;
				}
			}

			if (!bMissesThePoly && Run.Start <= Run.End + Planar::DuplicateCrossingEpsilon)
			{
				Runs.Add(Run);
			}
		}

		// Walks the runs in start order, extending the reach while the next run starts within it; the run that set the reach holds the wall.
		Algo::SortBy(Runs, [](const FCoveredRun& Run) { return Run.Start; });
		double Reach = 0.;
		double ReachBeforeWall = 0.;
		const FCoveredRun* Wall = nullptr;
		bool bReachIsVertex = false;
		for (const FCoveredRun& Run : Runs)
		{
			if (Run.Start > Reach + Planar::DuplicateCrossingEpsilon)
			{
				break;
			}

			if (Run.End > Reach + Planar::DuplicateCrossingEpsilon)
			{
				ReachBeforeWall = Reach;
				Reach = Run.End;
				Wall = &Run;
				bReachIsVertex = Run.bExitIsVertex;
			}
			else if (Run.End >= Reach - Planar::DuplicateCrossingEpsilon)
			{
				// Two polygons end the run at the same point, which only a shared vertex can be.
				bReachIsVertex = true;
			}
		}

		if (Wall == nullptr || !Wall->ExitNormal.IsSet())
		{
			Result.Distance = Reach * MaxDistance;
			return Result;
		}

		// Measures the distance to the exit edge itself, where the run ends short of that edge's expansion, and at least to the previous run's reach.
		Result.Distance = FMath::Clamp(Wall->EdgeEnd, ReachBeforeWall, Reach) * MaxDistance;
		if (!bReachIsVertex)
		{
			Result.WallNormal = -Wall->ExitNormal.GetValue();
		}

		return Result;
	}

	double FPolygonFreeSpace::GetSlopeCorrectedRadius(const FArcPath& Path, const double MinTurnRadius) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::SlopeRadius);
		if (FMath::Cos(MaxSlopeInRadians) * (1. + NegligibleRadiusGrowth) >= 1.)
		{
			return MinTurnRadius;
		}

		FPolyIndices Candidates;
		GatherPolysOverlapping(Path.GetBounds().ExpandBy(Tolerance), Candidates);
		double MaxSlope = 0.;
		for (const int32 PolyIndex : Candidates)
		{
			MaxSlope = FMath::Max(MaxSlope, Polys[PolyIndex].SlopeInRadians);
		}

		return MinTurnRadius / FMath::Max(MinSlopeCosine, FMath::Cos(MaxSlope));
	}

	bool FPolygonFreeSpace::BuildAlongRoute(const TConstArrayView<NavNodeRef> Seeds
		, const TConstArrayView<FVector2D> Route
		, const double RangeFromRoute
		, const TFunctionRef<bool(NavNodeRef, TArray<FVector>&)> GetPolyVertices
		, const TFunctionRef<bool(NavNodeRef, TArray<FNavigationPortalEdge>&)> GetNeighborPortals)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavDrivablePath::BuildAlongRoute);
		Reset();
		if (Seeds.IsEmpty() || Route.IsEmpty())
		{
			return false;
		}

		struct FCandidate
		{
			double Distance = 0.;
			NavNodeRef NodeRef = INVALID_NAVNODEREF;
			int32 PolyIndex = INDEX_NONE;
		};

		const auto Nearer = [](const FCandidate& A, const FCandidate& B) { return A.Distance < B.Distance; };
		TSet<NavNodeRef> Visited;
		TArray<FCandidate> Open;
		TArray<FVector> Vertices;
		TArray<FNavigationPortalEdge> Portals;
		/** Holds every popped polygon's spans, contiguous per polygon in pop order, when the walls are kept. */
		TArray<FPortalSpan> Spans;
		FPolyIndices Overlapping;
		FPoly Candidate;
		TArray<FBox2D, TInlineAllocator<32>> RouteSegmentBounds;
		for (int32 Index = 0; Index + 1 < Route.Num(); ++Index)
		{
			RouteSegmentBounds.Add(Planar::GetSegmentBounds(Route[Index], Route[Index + 1]));
		}

		/**
		 * True when Poly's interior overlaps a kept polygon's in XY: the two are different navmesh layers. Two layers that only touch in XY
		 * are both kept and read as connected, since no query consults a portal; Recast's erosion by the agent radius keeps them two radii apart.
		 */
		const auto OverlapsAKeptPoly = [this, &Overlapping](const FPoly& Poly)
		{
			GatherPolysOverlapping(Poly.Bounds, Overlapping);
			for (const int32 Other : Overlapping)
			{
				if (DoInteriorsOverlap(Polys[Other], Poly, Tolerance))
				{
					return true;
				}
			}

			return false;
		};

		for (const NavNodeRef Seed : Seeds)
		{
			Visited.Add(Seed);
			Vertices.Reset();
			if (!GetPolyVertices(Seed, Vertices) || Vertices.Num() < Planar::MinPolygonVertexCount)
			{
				Reset();
				return false;
			}

			BuildPoly(Vertices, Candidate);
			// Repeated or collinear vertices leave a polygon with no interior, which would claim every point in its box. Two seeds that
			// overlap are two layers of one corridor, such as a road and the bridge it climbs onto, which no planar free space holds.
			if (!HasInterior(Candidate) || OverlapsAKeptPoly(Candidate))
			{
				Reset();
				return false;
			}

			const int32 PolyIndex = AddPoly(MoveTemp(Candidate), Seed);
			Open.Add(FCandidate{ 0., Seed, PolyIndex });
			Algo::HeapPush(Open, Nearer);
		}

		// A neighbor is kept when its parent pops, so the kept set grows in the parents' distance order; a polygon that
		// overlaps one already kept is the other layer and is dropped.
		while (Open.Num() > 0)
		{
			FCandidate Current;
			Algo::HeapPop(Open, Nearer);
			Current = Open.Pop(EAllowShrinking::No);
			Portals.Reset();
			if (!GetNeighborPortals(Current.NodeRef, Portals))
			{
				Reset();
				return false;
			}

			for (const FNavigationPortalEdge& Portal : Portals)
			{
				if (bKeepWalls)
				{
					Spans.Add(FPortalSpan{ Current.PolyIndex, Portal.ToRef, FVector2D(Portal.Left), FVector2D(Portal.Right) });
				}

				bool bAlreadyVisited = false;
				Visited.Add(Portal.ToRef, &bAlreadyVisited);
				if (bAlreadyVisited)
				{
					continue;
				}

				Vertices.Reset();
				if (!GetPolyVertices(Portal.ToRef, Vertices) || Vertices.Num() < Planar::MinPolygonVertexCount)
				{
					continue;
				}

				BuildPoly(Vertices, Candidate);
				const double Distance = DistancePolyToRoute(Candidate, Route, RouteSegmentBounds, RangeFromRoute);
				// A polygon with no interior would claim every point in its box.
				if (Distance > RangeFromRoute || !HasInterior(Candidate))
				{
					continue;
				}

				if (OverlapsAKeptPoly(Candidate))
				{
					continue;
				}

				const int32 PolyIndex = AddPoly(MoveTemp(Candidate), Portal.ToRef);
				Open.Add(FCandidate{ Distance, Portal.ToRef, PolyIndex });
				Algo::HeapPush(Open, Nearer);
			}
		}

		if (!bKeepWalls)
		{
			return true;
		}

		// Collect the walls: each kept polygon's edges minus its spans into other kept polygons, which are the free space's interior
		// edges. Spans into dropped polygons are removed first, which keeps each polygon's remaining spans contiguous for the lookup
		// every span makes. A kept polygon without a span keeps every edge.
		Spans.RemoveAll([this](const FPortalSpan& Span) { return FindPolyIndex(Span.ToRef) == INDEX_NONE; });
		TArray<TConstArrayView<FPortalSpan>> SpansPerPoly;
		SpansPerPoly.SetNum(Polys.Num());
		for (int32 First = 0; First < Spans.Num();)
		{
			int32 Last = First;
			while (Last + 1 < Spans.Num() && Spans[Last + 1].PolyIndex == Spans[First].PolyIndex)
			{
				++Last;
			}

			SpansPerPoly[Spans[First].PolyIndex] = TConstArrayView<FPortalSpan>(Spans.GetData() + First, Last - First + 1);
			First = Last + 1;
		}

		for (int32 PolyIndex = 0; PolyIndex < Polys.Num(); ++PolyIndex)
		{
			AppendWalls(Polys[PolyIndex], SpansPerPoly[PolyIndex], Tolerance, Walls);
		}

		return true;
	}

	bool FPolygonFreeSpace::BuildFromNavMesh(const ARecastNavMesh& NavMesh
		, const TConstArrayView<NavNodeRef> Corridor
		, const TConstArrayView<FVector2D> Route
		, const double RangeFromRoute
		, const FSharedConstNavQueryFilter& Filter)
	{
		check(IsInGameThread());
		// A build that fails before BuildAlongRoute leaves no polygons of an earlier build behind.
		Reset();
#if WITH_RECAST
		// FRecastGraphAStarFilter gates neighbors the same way, so the free space and the retry search agree on what is walkable.
		const dtNavMesh* const DetourMesh = NavMesh.GetRecastMesh();
		const FRecastQueryFilter* const RecastFilter = Filter.IsValid()
			? static_cast<const FRecastQueryFilter*>(Filter->GetImplementation())
			: nullptr;
		if (DetourMesh == nullptr || RecastFilter == nullptr)
		{
			return false;
		}

		const auto GetPolyVertices = [&NavMesh](const NavNodeRef NodeRef, TArray<FVector>& OutVertices)
		{
			return GetPlanarPolyVertices(&NavMesh, NodeRef, OutVertices);
		};

		const auto GetNeighborPortals = [&NavMesh, DetourMesh, RecastFilter](const NavNodeRef NodeRef, TArray<FNavigationPortalEdge>& OutPortals)
		{
			return AppendPassablePortals(&NavMesh, *DetourMesh, *RecastFilter, NodeRef, OutPortals);
		};

		return BuildAlongRoute(Corridor, Route, RangeFromRoute, GetPolyVertices, GetNeighborPortals);
#else
		return false;
#endif // WITH_RECAST
	}
}
