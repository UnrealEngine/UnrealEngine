// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Operations/CutCurveSideClassify.h"

#include "Algo/Unique.h"
#include "Containers/Map.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Operations/MeshMeshCut.h"
#include "SegmentTypes.h"
#include "Spatial/PointHashGrid3.h"
#include "Spatial/SparseDynamicPointOctree3.h"
#include "Util/IndexDijkstra.h"
#include "Util/IndexUtil.h"
#include "Util/SizedDisjointSet.h"

using namespace UE::Geometry;

namespace CutCurveSideClassifyLocals
{

// Dijkstra store with a Parent map to support tracing paths back to the source
struct FParentStore : FDijkstraSparseStore
{
	// Map from node index to index of the node it was reached from
	TMap<int32, int32> Parent;

	void Reset()
	{
		Parent.Reset();
		FDijkstraSparseStore::Reset();
	}

	void OnRelaxed(int32 FromIndex, int32 ToIndex)
	{
		Parent.Add(ToIndex, FromIndex);
	}
};

// Find a short path of existing edges between two vertices and mark it as a classification barrier.
// Paths that stray from the straight line between the two vertices are penalized, scaling edge cost by (1+StrayDistance/ExpectedPathLength).
// Gives up on paths costing more than MaxPathLengthFactor times Max(ExpectedPathLength, a heuristic floor of local min edge lengths).
static bool BridgeGap(const FDynamicMesh3& Mesh, int32 FromVID, int32 ToVID, double ExpectedPathLength, double MaxPathLengthFactor, TSet<int32>& BarrierEdges)
{
	if (!Mesh.IsVertex(FromVID) || !Mesh.IsVertex(ToVID))
	{
		return false;
	}
	if (FromVID == ToVID)
	{
		return true;
	}

	const FVector3d FromPos = Mesh.GetVertex(FromVID);
	const FSegment3d GapSegment(FromPos, Mesh.GetVertex(ToVID));
	// Gets shortest local edge length, i.e. the shortest step path can take from a vertex
	auto NearestNeighborDistance = [&Mesh](int32 VID)
	{
		double MinLengthSq = FMathd::MaxReal;
		const FVector3d Pos = Mesh.GetVertex(VID);
		for (int32 NbrVID : Mesh.VtxVerticesItr(VID))
		{
			MinLengthSq = FMath::Min(MinLengthSq, DistanceSquared(Pos, Mesh.GetVertex(NbrVID)));
		}
		return MinLengthSq < FMathd::MaxReal ? FMath::Sqrt(MinLengthSq) : 0.0; // an isolated vertex has nowhere to step
	};
	double MaxNearestNeighborDist = FMath::Max(NearestNeighborDistance(FromVID), NearestNeighborDistance(ToVID));
	ExpectedPathLength = FMath::Max3(ExpectedPathLength, MaxNearestNeighborDist, FMathd::ZeroTolerance); // guard the penalty divide below
	const double MaxPathCost = ExpectedPathLength * MaxPathLengthFactor;

	FParentStore Store;
	bool bFoundPath = false;
	MultiSourceDijkstra(Store, { TPair<int32, double>(FromVID, 0.0) }, MaxPathCost,
		[&Mesh, &GapSegment, ExpectedPathLength](int32 VID, TFunctionRef<void(int32, double)> Relax)
		{
			const FVector3d Pos = Mesh.GetVertex(VID);
			for (int32 EID : Mesh.VtxEdgesItr(VID))
			{
				const int32 NextVID = IndexUtil::FindEdgeOtherVertex(Mesh.GetEdgeV(EID), VID);
				const FVector3d NextPos = Mesh.GetVertex(NextVID);
				// penalize distance from the straight-line segment to the target, to encourage paths to hug the missing curve
				const double Deviation = FMath::Sqrt(GapSegment.DistanceSquared(NextPos));
				Relax(NextVID, Distance(Pos, NextPos) * (1.0 + Deviation / ExpectedPathLength));
			}
		},
		[ToVID, &bFoundPath](int32 VID, double Cost)
		{
			bFoundPath = VID == ToVID;
			return !bFoundPath; // MaxPathCost bounds the rest of the search
		});

	if (!bFoundPath)
	{
		return false;
	}

	TArray<int32, TInlineAllocator<32>> PathEdges;
	for (int32 WalkVID = ToVID; WalkVID != FromVID; )
	{
		const int32* ParentVID = Store.Parent.Find(WalkVID);
		const int32 EID = ParentVID ? Mesh.FindEdge(WalkVID, *ParentVID) : IndexConstants::InvalidID;
		if (EID == IndexConstants::InvalidID)
		{
			return false;
		}
		PathEdges.Add(EID);
		WalkVID = *ParentVID;
	}
	for (int32 EID : PathEdges)
	{
		BarrierEdges.Add(EID);
	}
	return true;
}

// Computes penalties to delay propagation of votes from curve ends, to let votes from intact curve interiors claim contested triangles first.
// The penalty at a curve end is PenaltyFactor * (nearest other curve end distance), and falls off with distance along the curve.
static void ComputeCurveEndPenalties(const FDynamicMesh3& Mesh, const TBitArray<>& BarrierEdgeMask,
	const TArray<int32>& CurveEndVIDs, double PenaltyFactor, TMap<int32, double>& OutVertexPenalties)
{
	OutVertexPenalties.Reset();
	if (CurveEndVIDs.Num() < 2 || PenaltyFactor <= 0)
	{
		return; // a lone curve end faces nothing, so there is no gap width to scale by
	}

	// A badly broken cut can leave many curve ends, clustered where the cut failed, so find the nearest other
	// end through a tree that subdivides with the local density
	FAxisAlignedBox3d CurveEndBounds;
	for (int32 CurveEndVID : CurveEndVIDs)
	{
		CurveEndBounds.Contain(Mesh.GetVertex(CurveEndVID));
	}
	const double BoundsDiagonal = FMath::Max(CurveEndBounds.DiagonalLength(), FMathd::ZeroTolerance);
	auto GetCurveEndPos = [&Mesh, &CurveEndVIDs](int32 Idx)
	{
		return Mesh.GetVertex(CurveEndVIDs[Idx]);
	};
	FSparseDynamicPointOctree3 CurveEndTree;
	CurveEndTree.RootDimension = BoundsDiagonal; // a handful of root cells span the ends; depth takes it from there
	CurveEndTree.MaxPointsPerCell = 8;
	for (int32 Idx = 0; Idx < CurveEndVIDs.Num(); ++Idx)
	{
		CurveEndTree.InsertPoint_DynamicExpand(Idx, GetCurveEndPos);
	}

	TArray<const FSparsePointOctreeCell*> QueryCells; // reused across queries
	for (int32 Idx = 0; Idx < CurveEndVIDs.Num(); ++Idx)
	{
		const FVector3d CurveEndPos = GetCurveEndPos(Idx);
		const int32 NearestIdx = CurveEndTree.FindClosestPoint(CurveEndPos, 2.0 * BoundsDiagonal /* search the full domain */,
			[Idx](int32 OtherIdx)
			{
				return OtherIdx != Idx;
			},
			[&GetCurveEndPos, &CurveEndPos](int32 OtherIdx)
			{
				return DistanceSquared(CurveEndPos, GetCurveEndPos(OtherIdx));
			},
			&QueryCells);
		if (!ensure(NearestIdx != INDEX_NONE)) // shouldn't fail, we early-out above if there is no other curve end
		{
			continue;
		}

		const double MaxPenalty = PenaltyFactor * Distance(CurveEndPos, GetCurveEndPos(NearestIdx));
		FDijkstraSparseStore Store; // bounded by MaxPenalty, so only a short stretch of curve is reached
		MultiSourceDijkstra(Store, { TPair<int32, double>(CurveEndVIDs[Idx], 0.0) }, MaxPenalty,
			[&Mesh, &BarrierEdgeMask](int32 VID, TFunctionRef<void(int32, double)> Relax)
			{
				const FVector3d Pos = Mesh.GetVertex(VID);
				for (int32 EID : Mesh.VtxEdgesItr(VID))
				{
					if (!BarrierEdgeMask[EID])
					{
						continue; // walk along the curves only
					}
					const int32 NextVID = IndexUtil::FindEdgeOtherVertex(Mesh.GetEdgeV(EID), VID);
					Relax(NextVID, Distance(Pos, Mesh.GetVertex(NextVID)));
				}
			},
			[&OutVertexPenalties, MaxPenalty](int32 VID, double Cost)
			{
				double& Penalty = OutVertexPenalties.FindOrAdd(VID, 0.0);
				Penalty = FMath::Max(Penalty, MaxPenalty - Cost);
			});
	}
}

// Visit the triangles across a triangle's edges, staying within a region by not crossing barrier edges
template<typename FuncType>
static void EnumerateNonBarrierNeighbors(const FDynamicMesh3& Mesh, const TBitArray<>& BarrierEdgeMask, int32 TID, FuncType&& NeighborFn)
{
	FIndex3i TriEdges = Mesh.GetTriEdges(TID);
	for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
	{
		const int32 EID = TriEdges[SubIdx];
		if (BarrierEdgeMask[EID])
		{
			continue;
		}
		FIndex2i EdgeT = Mesh.GetEdgeT(EID);
		const int32 NextTID = (EdgeT.A == TID) ? EdgeT.B : EdgeT.A;
		if (NextTID != IndexConstants::InvalidID)
		{
			NeighborFn(NextTID);
		}
	}
}

// Dijkstra store that also carries Sides, to locally propagate side votes to nearest connected tris
struct FSideCostStore : FDijkstraDenseStore
{
	TArray<FCutCurveSideClassify::ESide> Sides;

	explicit FSideCostStore(int32 IndexBound) : FDijkstraDenseStore(IndexBound)
	{
		Sides.Init(FCutCurveSideClassify::ESide::Unknown, IndexBound);
	}

	void Reset()
	{
		for (int32 Index : GetReached())
		{
			Sides[Index] = FCutCurveSideClassify::ESide::Unknown;
		}
		FDijkstraDenseStore::Reset();
	}

	void OnRelaxed(int32 FromIndex, int32 ToIndex)
	{
		Sides[ToIndex] = Sides[FromIndex];
	}
};

// Split a region that its bounding curves failed to separate.
// Dijkstra-propagates triangle sides from boundaries to their connected triangles.
// Sides near a curve end start with a penalty cost, to delay their propagation and favor labels from mid-curve.
static void QuarantineRegion(const FDynamicMesh3& Mesh, const TArray<FVector3d>& Centroids,
	const TBitArray<>& BarrierEdgeMask, const TArray<int32>& TriangleRegion, int32 RegionIdx,
	const TArray<TPair<int32, FCutCurveSideClassify::ESide>>& Seeds, const TMap<int32, double>& SeedPenalties,
	FSideCostStore& Store, TArray<FCutCurveSideClassify::ESide>& TriangleSides)
{
	using ESide = FCutCurveSideClassify::ESide;

	Store.Reset();

	// one search from every vote at once: whichever side reaches a triangle first is the nearest vote
	TArray<TPair<int32, double>> SeedCosts;
	SeedCosts.Reserve(Seeds.Num());
	for (const TPair<int32, ESide>& Seed : Seeds)
	{
		SeedCosts.Emplace(Seed.Key, SeedPenalties.FindRef(Seed.Key));
		Store.Sides[Seed.Key] = Seed.Value;
	}
	MultiSourceDijkstra(Store, SeedCosts, TMathUtil<double>::MaxReal,
		[&Mesh, &Centroids, &BarrierEdgeMask, &TriangleRegion, RegionIdx](int32 TID, TFunctionRef<void(int32, double)> Relax)
		{
			const FVector3d Centroid = Centroids[TID];
			EnumerateNonBarrierNeighbors(Mesh, BarrierEdgeMask, TID,
				[&Centroids, &TriangleRegion, RegionIdx, &Relax, &Centroid](int32 NextTID)
				{
					if (TriangleRegion[NextTID] == RegionIdx)
					{
						Relax(NextTID, Distance(Centroid, Centroids[NextTID]));
					}
				});
		},
		[](int32, double) // sides are read back from the store
		{
		});

	for (int32 TID : Store.GetReached())
	{
		if (Store.IsFinalized(TID) && Store.Sides[TID] != ESide::Unknown)
		{
			TriangleSides[TID] = Store.Sides[TID];
		}
	}
}

// Push the given regions' representative triangles away from their barrier edges, as far as the surface allows within a local limit.
// This is useful e.g. to push seeds the caller samples for inside tests away from surface-grazing curves.
static void MoveSeedsAwayFromBarriers(const FDynamicMesh3& Mesh, const TBitArray<>& BarrierEdgeMask,
	const TSet<int32>& BarrierEdges, const TArray<int32>& TriangleRegion, const TArray<int32>& RegionIndices,
	TArray<FCutCurveSideClassify::FRegion>& Regions)
{
	TBitArray<> MoveRegionMask(false, Regions.Num());
	for (int32 RegionIdx : RegionIndices)
	{
		MoveRegionMask[RegionIdx] = true;
	}

	TArray<TPair<int32, double>> SeedCosts;
	TArray<FAxisAlignedBox3d> RegionBarrierBounds;
	RegionBarrierBounds.SetNum(Regions.Num());
	for (int32 EID : BarrierEdges)
	{
		FIndex2i EdgeT = Mesh.GetEdgeT(EID);
		for (int32 SideIdx = 0; SideIdx < 2; ++SideIdx)
		{
			const int32 TID = EdgeT[SideIdx];
			if (TID != IndexConstants::InvalidID && MoveRegionMask[TriangleRegion[TID]])
			{
				SeedCosts.Emplace(TID, 0.0);
				FIndex2i EdgeV = Mesh.GetEdgeV(EID);
				FAxisAlignedBox3d& Bounds = RegionBarrierBounds[TriangleRegion[TID]];
				Bounds.Contain(Mesh.GetVertex(EdgeV.A));
				Bounds.Contain(Mesh.GetVertex(EdgeV.B));
			}
		}
	}
	if (SeedCosts.IsEmpty())
	{
		return; // nothing bounds these regions, so their existing seeds are as good as any
	}

	// Only points near the barriers are ambiguous, so stop once clear of them rather than searching a whole region.
	// We use 1/4 of a region's own barrier extent as a rough heuristic of the ambiguous region's scale.
	TArray<double> RegionMaxDistance;
	RegionMaxDistance.SetNumZeroed(Regions.Num());
	for (int32 RegionIdx : RegionIndices)
	{
		const FAxisAlignedBox3d& Bounds = RegionBarrierBounds[RegionIdx];
		RegionMaxDistance[RegionIdx] = Bounds.IsEmpty() ? 0.0 : 0.25 * Bounds.DiagonalLength();
	}

	// Note barriers separate the regions, so a search from one region's boundary cannot reach another region
	FDijkstraDenseStore Store(Mesh.MaxTriangleID());
	MultiSourceDijkstra(Store, SeedCosts, TMathUtil<double>::MaxReal,
		[&Mesh, &BarrierEdgeMask, &Store, &TriangleRegion, &RegionMaxDistance](int32 TID, TFunctionRef<void(int32, double)> Relax)
		{
			if (Store.GetBest(TID) >= RegionMaxDistance[TriangleRegion[TID]])
			{
				return; // clear of this region's barriers, so stop rather than cross the whole region
			}
			const FVector3d Centroid = Mesh.GetTriCentroid(TID);
			EnumerateNonBarrierNeighbors(Mesh, BarrierEdgeMask, TID,
				[&Mesh, &Relax, &Centroid](int32 NextTID)
				{
					Relax(NextTID, Distance(Centroid, Mesh.GetTriCentroid(NextTID)));
				});
		},
		[&TriangleRegion, &Regions](int32 TID, double Cost)
		{
			// finalized in non-decreasing cost order, so each region's last triangle is its farthest
			Regions[TriangleRegion[TID]].SeedTriangleID = TID;
		});
}

} // namespace CutCurveSideClassifyLocals


void FCutCurveSideClassify::FCutCurves::SetFromCut(const FMeshMeshCut& Cut, int32 MeshIndex)
{
	if (!ensure(MeshIndex == 0 || MeshIndex == 1))
	{
		return;
	}
	Mesh = Cut.Mesh[MeshIndex];
	VertexChains = &Cut.VertexChains[MeshIndex];
	SegmentToChain = &Cut.SegmentToChain[MeshIndex];
	SnapTolerance = Cut.SnapTolerance;
}

bool FCutCurveSideClassify::Compute()
{
	using namespace CutCurveSideClassifyLocals;

	TriangleRegion.Reset();
	TriangleSides.Reset();
	Regions.Reset();
	UnreachedRegions.Reset();
	BarrierEdges.Reset();
	Report = FReport();

	if (CutCurves.Mesh == nullptr || Intersections == nullptr)
	{
		return false;
	}
	const FDynamicMesh3& ClassifyMesh = *CutCurves.Mesh;
	const TArray<MeshIntersection::FSegmentIntersection>& Segments = Intersections->Segments;
	const int32 NumSegments = Segments.Num();
	Report.NumSegments = NumSegments;

	if (NumSegments > 0)
	{
		bool bHaveChains = CutCurves.VertexChains != nullptr && CutCurves.SegmentToChain != nullptr
			&& CutCurves.SegmentToChain->Num() == NumSegments;
		if (!bHaveChains || SegmentNormals.Num() != NumSegments)
		{
			return false;
		}
	}

	const double JunctionTolerance = FMath::Max(CutCurves.SnapTolerance, FMathd::ZeroTolerance);
	const double DegenerateTolSq = FMath::Square(2.0 * JunctionTolerance);

	//
	// 1. Convert CutCurves chains into barrier edges, and track missing chain edges as gaps
	//
	
	TArray<int32> CutCurveEdges; // barrier edges that came from a chain, without the bridged repair paths
	TMultiMap<int32, int32> BarrierEdgeToSegments; // note edges can be shared by chains, and get a vote per chain
	TArray<FIndex2i> EndpointVIDs; // chain vertex matching each segment endpoint, per segment
	EndpointVIDs.Init(FIndex2i::Invalid(), NumSegments);
	TArray<bool> FailedSegmentMask;
	FailedSegmentMask.Init(false, NumSegments);
	// vertex pairs to bridge, with the path length expected for each
	TArray<FIndex2i> PendingGaps;
	TArray<double> PendingGapLengths;
	auto AddPendingGap = [&PendingGaps, &PendingGapLengths, &ClassifyMesh](int32 VIDA, int32 VIDB, double ExpectedCurveLength)
	{
		PendingGaps.Add(FIndex2i(VIDA, VIDB));
		double StraightDist = (ClassifyMesh.IsVertex(VIDA) && ClassifyMesh.IsVertex(VIDB)) ?
			Distance(ClassifyMesh.GetVertex(VIDA), ClassifyMesh.GetVertex(VIDB)) : 0.0;
		PendingGapLengths.Add(FMath::Max(StraightDist, ExpectedCurveLength));
	};

	for (int32 SegIdx = 0; SegIdx < NumSegments; ++SegIdx)
	{
		const TArray<int>& VertexChains = *CutCurves.VertexChains;
		const MeshIntersection::FSegmentIntersection& Segment = Segments[SegIdx];
		bool bDegenerate = DistanceSquared(Segment.Point[0], Segment.Point[1]) <= DegenerateTolSq;

		int32 ChainStart = (*CutCurves.SegmentToChain)[SegIdx];
		int32 ChainLen = (VertexChains.IsValidIndex(ChainStart)) ? VertexChains[ChainStart] : 0;
		bool bHaveChain = ChainLen > 0 && VertexChains.IsValidIndex(ChainStart + ChainLen);

		// a segment with no usable chain of inserted vertices did not cut, unless it was too short to cut
		int32 FirstVID = bHaveChain ? VertexChains[ChainStart + 1] : IndexConstants::InvalidID;
		int32 LastVID = bHaveChain ? VertexChains[ChainStart + ChainLen] : IndexConstants::InvalidID;
		// without both endpoints the chain cannot be matched into junctions, but its interior edges are still barriers
		if (!ClassifyMesh.IsVertex(FirstVID) || !ClassifyMesh.IsVertex(LastVID))
		{
			if (!bDegenerate)
			{
				FailedSegmentMask[SegIdx] = true;
				Report.NumFailedSegments++;
			}
		}
		else
		{
			double FirstToPt0Sq = DistanceSquared(ClassifyMesh.GetVertex(FirstVID), Segment.Point[0]);
			double LastToPt0Sq = DistanceSquared(ClassifyMesh.GetVertex(LastVID), Segment.Point[0]);
			EndpointVIDs[SegIdx] = (FirstToPt0Sq <= LastToPt0Sq) ? FIndex2i(FirstVID, LastVID) : FIndex2i(LastVID, FirstVID);
		}
		if (!bHaveChain)
		{
			continue;
		}

		for (int32 ChainSubIdx = 1; ChainSubIdx < ChainLen; ++ChainSubIdx)
		{
			int32 VIDA = VertexChains[ChainStart + ChainSubIdx];
			int32 VIDB = VertexChains[ChainStart + ChainSubIdx + 1];
			if (VIDA == VIDB)
			{
				continue;
			}
			if (!ClassifyMesh.IsVertex(VIDA) || !ClassifyMesh.IsVertex(VIDB))
			{
				Report.NumChainGaps++;
				Report.NumUnrepairedGaps++;
				continue;
			}
			int32 EID = ClassifyMesh.FindEdge(VIDA, VIDB);
			if (EID != IndexConstants::InvalidID)
			{
				bool bWasBarrier = false;
				BarrierEdges.Add(EID, &bWasBarrier);
				if (!bWasBarrier)
				{
					CutCurveEdges.Add(EID);
				}
				BarrierEdgeToSegments.AddUnique(EID, SegIdx); // a chain doubling back over an edge still votes once
			}
			else
			{
				Report.NumChainGaps++;
				AddPendingGap(VIDA, VIDB, 0.0);
			}
		}
	}

	//
	// 2. Group segment endpoints into junctions, to detect gaps at junctions and distinguish junctions from open-ends
	// Also process + detect gaps for failed segments.
	//
	
	FSizedDisjointSet EndpointUF(2 * NumSegments);
	if (NumSegments > 0)
	{
		auto EndpointPos = [&Segments](int32 EntryIdx)
		{
			return Segments[EntryIdx / 2].Point[EntryIdx & 1];
		};
		// cell size affects results, not just speed: the query order below sets the junction union roots, and so the later gap-bridging order
		TPointHashGrid3d<int32> EndpointGrid(FMath::Max(JunctionTolerance * 16.0, 0.0001), INDEX_NONE);
		TArray<int32> NearbyEntries;
		for (int32 EntryIdx = 0; EntryIdx < 2 * NumSegments; ++EntryIdx)
		{
			FVector3d Pos = EndpointPos(EntryIdx);
			NearbyEntries.Reset();
			EndpointGrid.FindPointsInBall(Pos, JunctionTolerance,
				[&Pos, &EndpointPos](const int32& OtherEntry)
				{
					return DistanceSquared(Pos, EndpointPos(OtherEntry));
				},
				NearbyEntries,
				[](const int32&)
				{
					return false;
				});
			for (int32 OtherEntry : NearbyEntries)
			{
				EndpointUF.Union(EntryIdx, OtherEntry);
			}
			EndpointGrid.InsertPointUnsafe(EntryIdx, Pos);
		}
	}

	// Chain endpoint vertices present at each junction, in deterministic segment order
	TMap<int32, TArray<int32, TInlineAllocator<4>>> JunctionVIDs;
	TMap<int32, int32> JunctionEndpointCounts;
	for (int32 SegIdx = 0; SegIdx < NumSegments; ++SegIdx)
	{
		for (int32 EndIdx = 0; EndIdx < 2; ++EndIdx)
		{
			int32 VID = EndpointVIDs[SegIdx][EndIdx];
			if (VID != IndexConstants::InvalidID)
			{
				int32 JunctionRoot = EndpointUF.Find(2 * SegIdx + EndIdx);
				JunctionVIDs.FindOrAdd(JunctionRoot).AddUnique(VID);
				JunctionEndpointCounts.FindOrAdd(JunctionRoot, 0)++;
			}
		}
	}

	// Junctions where only one segment ends are the curves' loose ends: a hole rim in the other mesh, or the
	// point where an open cutter stops
	TArray<int32> CurveEndVIDs;
	for (const TPair<int32, int32>& Junction : JunctionEndpointCounts)
	{
		if (Junction.Value == 1)
		{
			const TArray<int32, TInlineAllocator<4>>& VIDs = JunctionVIDs[Junction.Key];
			if (!VIDs.IsEmpty())
			{
				CurveEndVIDs.Add(VIDs[0]);
			}
		}
	}
	CurveEndVIDs.Sort();
	CurveEndVIDs.SetNum(Algo::Unique(CurveEndVIDs), EAllowShrinking::No);

	// Seal junctions whose chain endpoints are distinct vertices not already joined by a barrier edge
	for (const TPair<int32, TArray<int32, TInlineAllocator<4>>>& Junction : JunctionVIDs)
	{
		const TArray<int32, TInlineAllocator<4>>& VIDs = Junction.Value;
		if (VIDs.Num() < 2)
		{
			continue;
		}
		FSizedDisjointSet LocalUF(VIDs.Num());
		for (int32 IdxA = 0; IdxA < VIDs.Num(); ++IdxA)
		{
			for (int32 IdxB = IdxA + 1; IdxB < VIDs.Num(); ++IdxB)
			{
				int32 EID = ClassifyMesh.FindEdge(VIDs[IdxA], VIDs[IdxB]);
				if (EID != IndexConstants::InvalidID && BarrierEdges.Contains(EID))
				{
					LocalUF.Union(IdxA, IdxB);
				}
			}
		}
		for (int32 Idx = 1; Idx < VIDs.Num(); ++Idx)
		{
			if (LocalUF.Find(Idx) != LocalUF.Find(0))
			{
				LocalUF.Union(Idx, 0);
				Report.NumJunctionGaps++;
				AddPendingGap(VIDs[0], VIDs[Idx], 0.0);
			}
		}
	}

	// Group failed segments into runs connected through shared junctions,
	// and bridge between the chain vertices anchored at the runs' boundary junctions
	{
		FSizedDisjointSet FailedRunUF(NumSegments);
		TMap<int32, int32> JunctionToFailedSegment;
		for (int32 SegIdx = 0; SegIdx < NumSegments; ++SegIdx)
		{
			if (!FailedSegmentMask[SegIdx])
			{
				continue;
			}
			for (int32 EndIdx = 0; EndIdx < 2; ++EndIdx)
			{
				int32 JunctionRoot = EndpointUF.Find(2 * SegIdx + EndIdx);
				if (int32* PriorSegment = JunctionToFailedSegment.Find(JunctionRoot))
				{
					FailedRunUF.Union(SegIdx, *PriorSegment);
				}
				else
				{
					JunctionToFailedSegment.Add(JunctionRoot, SegIdx);
				}
			}
		}

		struct FFailedRun
		{
			TArray<int32> AnchorVIDs;
			double Length = 0.0;
			int32 FirstSegment = IndexConstants::InvalidID;
		};
		TMap<int32, FFailedRun> FailedRuns;
		for (int32 SegIdx = 0; SegIdx < NumSegments; ++SegIdx)
		{
			if (!FailedSegmentMask[SegIdx])
			{
				continue;
			}
			FFailedRun& Run = FailedRuns.FindOrAdd(FailedRunUF.Find(SegIdx));
			if (Run.FirstSegment == IndexConstants::InvalidID)
			{
				Run.FirstSegment = SegIdx;
			}
			Run.Length += Distance(Segments[SegIdx].Point[0], Segments[SegIdx].Point[1]);
			for (int32 EndIdx = 0; EndIdx < 2; ++EndIdx)
			{
				int32 JunctionRoot = EndpointUF.Find(2 * SegIdx + EndIdx);
				if (const TArray<int32, TInlineAllocator<4>>* VIDs = JunctionVIDs.Find(JunctionRoot))
				{
					if (!VIDs->IsEmpty())
					{
						Run.AnchorVIDs.AddUnique((*VIDs)[0]);
					}
				}
			}
		}

		for (const TPair<int32, FFailedRun>& RunPair : FailedRuns)
		{
			const FFailedRun& Run = RunPair.Value;
			if (Run.AnchorVIDs.Num() < 2)
			{
				// no anchored chain vertices to bridge between; the whole curve component failed
				Report.NumUnrepairedGaps++;
				continue;
			}
			// connect each anchor to the nearest earlier anchor
			for (int32 AnchorIdx = 1; AnchorIdx < Run.AnchorVIDs.Num(); ++AnchorIdx)
			{
				FVector3d AnchorPos = ClassifyMesh.GetVertex(Run.AnchorVIDs[AnchorIdx]);
				int32 NearestVID = Run.AnchorVIDs[0];
				double NearestDistSq = TMathUtil<double>::MaxReal;
				for (int32 PrevIdx = 0; PrevIdx < AnchorIdx; ++PrevIdx)
				{
					double DistSq = DistanceSquared(AnchorPos, ClassifyMesh.GetVertex(Run.AnchorVIDs[PrevIdx]));
					if (DistSq < NearestDistSq)
					{
						NearestDistSq = DistSq;
						NearestVID = Run.AnchorVIDs[PrevIdx];
					}
				}
				AddPendingGap(NearestVID, Run.AnchorVIDs[AnchorIdx], Run.Length);
			}
		}
	}
	
	//
	// 3. Bridge all pending gaps with classification-only (i.e. non-voting) barriers
	//

	for (int32 GapIdx = 0; GapIdx < PendingGaps.Num(); ++GapIdx)
	{
		const FIndex2i Gap = PendingGaps[GapIdx];
		if (BridgeGap(ClassifyMesh, Gap.A, Gap.B, PendingGapLengths[GapIdx], BridgePathLengthFactor, BarrierEdges))
		{
			Report.NumBridgedGaps++;
		}
		else
		{
			Report.NumUnrepairedGaps++;
		}
	}

	TBitArray<> BarrierEdgeMask(false, ClassifyMesh.MaxEdgeID());
	for (int32 EID : BarrierEdges)
	{
		BarrierEdgeMask[EID] = true;
	}

	//
	// 4. Group triangles into regions bounded by the barrier edges
	//

	const int32 MaxTriangleID = ClassifyMesh.MaxTriangleID();
	TriangleRegion.Init(INDEX_NONE, MaxTriangleID);
	TArray<int32> FloodStack;
	for (int32 SeedTID : ClassifyMesh.TriangleIndicesItr())
	{
		if (TriangleRegion[SeedTID] != INDEX_NONE)
		{
			continue;
		}
		const int32 RegionIdx = Regions.Num();
		Regions.AddDefaulted_GetRef().SeedTriangleID = SeedTID;
		int32 NumRegionTriangles = 0;

		FloodStack.Reset();
		FloodStack.Add(SeedTID);
		TriangleRegion[SeedTID] = RegionIdx;
		while (!FloodStack.IsEmpty())
		{
			const int32 TID = FloodStack.Pop(EAllowShrinking::No);
			NumRegionTriangles++;
			EnumerateNonBarrierNeighbors(ClassifyMesh, BarrierEdgeMask, TID,
				[this, RegionIdx, &FloodStack](int32 NextTID)
				{
					if (TriangleRegion[NextTID] == INDEX_NONE)
					{
						TriangleRegion[NextTID] = RegionIdx;
						FloodStack.Add(NextTID);
					}
				});
		}
		Regions[RegionIdx].NumTriangles = NumRegionTriangles;
	}

	//
	// 5. Compute initial orientation votes.
	// Each triangle adjacent to a cut curve edge votes inside/outside if it lies on the side facing away/toward the other surface's normal there
	//
	
	TMap<int32, FVector2d> TriangleVoteWeights; // per triangle, X = inside weight, Y = outside weight
	for (const TPair<int32, int32>& BarrierPair : BarrierEdgeToSegments)
	{
		int32 EID = BarrierPair.Key;
		const FVector3d& SegmentNormal = SegmentNormals[BarrierPair.Value];
		if (!IsNormalized(SegmentNormal))
		{
			continue; // left zero where the cutting triangle was missing or degenerate at capture time
		}
		FIndex2i EdgeV = ClassifyMesh.GetEdgeV(EID);
		FIndex2i EdgeT = ClassifyMesh.GetEdgeT(EID);
		FVector3d PosA = ClassifyMesh.GetVertex(EdgeV.A);
		FVector3d EdgeDir = ClassifyMesh.GetVertex(EdgeV.B) - PosA;
		double EdgeLen = EdgeDir.Length();
		if (EdgeLen < FMathd::ZeroTolerance)
		{
			continue;
		}
		EdgeDir /= EdgeLen;
		for (int32 SideIdx = 0; SideIdx < 2; ++SideIdx)
		{
			int32 TID = EdgeT[SideIdx];
			if (TID == IndexConstants::InvalidID)
			{
				continue;
			}
			int32 OppositeVID = IndexUtil::FindTriOtherVtx(EdgeV.A, EdgeV.B, ClassifyMesh.GetTriangle(TID));
			if (OppositeVID == IndexConstants::InvalidID)
			{
				continue;
			}
			// which way the triangle lies off the edge, with the along-edge part dropped
			FVector3d TowardTri = ClassifyMesh.GetVertex(OppositeVID) - PosA;
			TowardTri -= TowardTri.ProjectOnToNormal(EdgeDir);
			if (!TowardTri.Normalize(FMathd::ZeroTolerance))
			{
				continue; // a sliver folded flat onto the edge points nowhere
			}
			double SideSign = TowardTri.Dot(SegmentNormal); // negative on the inward side of the other surface
			if (FMath::Abs(SideSign) < TangentVoteTolerance)
			{
				continue;
			}
			FRegion& Region = Regions[TriangleRegion[TID]];
			double VoteWeight = EdgeLen * FMath::Abs(SideSign); // long edges and square crossings count for more
			FVector2d& TriangleWeights = TriangleVoteWeights.FindOrAdd(TID, FVector2d::Zero());
			if (SideSign < 0)
			{
				Region.InsideWeight += VoteWeight;
				TriangleWeights.X += VoteWeight;
			}
			else
			{
				Region.OutsideWeight += VoteWeight;
				TriangleWeights.Y += VoteWeight;
			}
		}
	}
	
	//
	// 6. Tally per-region votes, and mark conflicted or unreached regions for downstream handling
	// Also propagate region labels to per-triangle labels, and move seeds away from ambiguous locations for unreached regions.
	//

	for (int32 RegionIdx = 0; RegionIdx < Regions.Num(); ++RegionIdx)
	{
		FRegion& Region = Regions[RegionIdx];
		if (Region.InsideWeight <= 0.0 && Region.OutsideWeight <= 0.0)
		{
			Region.bUnreached = true;
			Region.Side = UnreachedRegionSide;
			UnreachedRegions.Add(RegionIdx);
			Report.NumUnreachedRegions++;
			continue;
		}
		Region.Side = (Region.InsideWeight > Region.OutsideWeight) ? ESide::Inside : ESide::Outside;
		double WeakerWeight = FMath::Min(Region.InsideWeight, Region.OutsideWeight);
		double StrongerWeight = FMath::Max(Region.InsideWeight, Region.OutsideWeight);
		Region.bConflicted = WeakerWeight > StrongerWeight * ConflictReportRatio;
		if (Region.bConflicted)
		{
			Report.NumConflictedRegions++;
		}
	}

	if (!UnreachedRegions.IsEmpty())
	{
		MoveSeedsAwayFromBarriers(ClassifyMesh, BarrierEdgeMask, BarrierEdges, TriangleRegion, UnreachedRegions, Regions);
	}

	TriangleSides.Init(ESide::Unknown, MaxTriangleID);
	for (int32 TID : ClassifyMesh.TriangleIndicesItr())
	{
		TriangleSides[TID] = Regions[TriangleRegion[TID]].Side;
	}
	
	//
	// 7. For conflicted regions, dijkstra-propagate local-best labels out from the cut curves
	// (with penalty heuristics to reduce leaking of bad labels through gaps/ambiguity)
	//

	if (bQuarantineConflictedRegions && Report.NumConflictedRegions > 0)
	{
		TMap<int32, double> VertexPenalties;
		ComputeCurveEndPenalties(ClassifyMesh, BarrierEdgeMask, CurveEndVIDs, CurveEndPenaltyFactor, VertexPenalties);

		TMap<int32, TArray<TPair<int32, ESide>>> RegionSeeds;
		TMap<int32, double> SeedPenalties;
		for (const TPair<int32, FVector2d>& TriangleWeights : TriangleVoteWeights)
		{
			int32 RegionIdx = TriangleRegion[TriangleWeights.Key];
			if (Regions[RegionIdx].bConflicted)
			{
				ESide SeedSide = (TriangleWeights.Value.X > TriangleWeights.Value.Y) ? ESide::Inside : ESide::Outside;
				RegionSeeds.FindOrAdd(RegionIdx).Emplace(TriangleWeights.Key, SeedSide);

				// a seed is as suspect as the closest curve end along any curve it sits on
				double SeedPenalty = 0;
				FIndex3i TriEdges = ClassifyMesh.GetTriEdges(TriangleWeights.Key);
				for (int32 SubIdx = 0; SubIdx < 3; ++SubIdx)
				{
					if (BarrierEdgeMask[TriEdges[SubIdx]])
					{
						FIndex2i EdgeV = ClassifyMesh.GetEdgeV(TriEdges[SubIdx]);
						SeedPenalty = FMath::Max(SeedPenalty,
							FMath::Max(VertexPenalties.FindRef(EdgeV.A), VertexPenalties.FindRef(EdgeV.B)));
					}
				}
				if (SeedPenalty > 0)
				{
					SeedPenalties.Add(TriangleWeights.Key, SeedPenalty);
				}
			}
		}
		TArray<int32> QuarantineRegionIndices;
		RegionSeeds.GetKeys(QuarantineRegionIndices);
		QuarantineRegionIndices.Sort();

		// the searches below stay inside the quarantined regions, so only those centroids are ever read
		TBitArray<> QuarantinedRegionMask(false, Regions.Num());
		for (int32 RegionIdx : QuarantineRegionIndices)
		{
			QuarantinedRegionMask[RegionIdx] = true;
		}
		TArray<FVector3d> Centroids;
		Centroids.SetNumUninitialized(MaxTriangleID);
		for (int32 TID : ClassifyMesh.TriangleIndicesItr())
		{
			if (QuarantinedRegionMask[TriangleRegion[TID]])
			{
				Centroids[TID] = ClassifyMesh.GetTriCentroid(TID);
			}
		}
		FSideCostStore Store(MaxTriangleID);

		for (int32 RegionIdx : QuarantineRegionIndices)
		{
			TArray<TPair<int32, ESide>>& Seeds = RegionSeeds[RegionIdx];
			Seeds.Sort([](const TPair<int32, ESide>& A, const TPair<int32, ESide>& B)
				{
					return A.Key < B.Key;
				});
			QuarantineRegion(ClassifyMesh, Centroids, BarrierEdgeMask, TriangleRegion, RegionIdx, Seeds,
				SeedPenalties, Store, TriangleSides);
			Regions[RegionIdx].bQuarantined = true;
			Report.NumQuarantinedRegions++;
		}
	}

	//
	// 8. Count inconsistencies in the final result for Report.
	// Crossing a cut curve edge should flip the side; violations indicate leaks or bad votes
	//

	for (int32 CutCurveEID : CutCurveEdges)
	{
		FIndex2i EdgeT = ClassifyMesh.GetEdgeT(CutCurveEID);
		if (EdgeT.B == IndexConstants::InvalidID)
		{
			continue;
		}
		if (TriangleRegion[EdgeT.A] == TriangleRegion[EdgeT.B])
		{
			Report.NumNonSeparatingCrossings++;
		}
		bool bEitherUnreached = Regions[TriangleRegion[EdgeT.A]].bUnreached || Regions[TriangleRegion[EdgeT.B]].bUnreached;
		if (!bEitherUnreached && TriangleSides[EdgeT.A] == TriangleSides[EdgeT.B])
		{
			Report.NumInconsistentCrossings++;
		}
	}

	Report.bClassified = true;
	return true;
}

void FCutCurveSideClassify::SetRegionSides(TArrayView<const TPair<int32, ESide>> RegionSides)
{
	TBitArray<> NewSideMask(false, Regions.Num());
	bool bAnyChanged = false;
	for (const TPair<int32, ESide>& RegionSide : RegionSides)
	{
		if (Regions.IsValidIndex(RegionSide.Key))
		{
			Regions[RegionSide.Key].Side = RegionSide.Value;
			NewSideMask[RegionSide.Key] = true;
			bAnyChanged = true;
		}
	}
	if (!bAnyChanged)
	{
		return;
	}

	for (int32 TID = 0; TID < TriangleRegion.Num(); ++TID)
	{
		const int32 RegionIdx = TriangleRegion[TID];
		if (RegionIdx != INDEX_NONE && NewSideMask[RegionIdx])
		{
			TriangleSides[TID] = Regions[RegionIdx].Side;
		}
	}
}

void FCutCurveSideClassify::InitializeBeforeCut(const MeshIntersection::FIntersectionsQueryResult& InIntersections,
	const FDynamicMesh3& CuttingMesh, int32 ClassifySide)
{
	if (!ensure(ClassifySide == 0 || ClassifySide == 1))
	{
		return;
	}
	Intersections = &InIntersections;

	const int32 CuttingSide = 1 - ClassifySide;
	SegmentNormals.SetNumUninitialized(InIntersections.Segments.Num());
	for (int32 SegIdx = 0; SegIdx < InIntersections.Segments.Num(); ++SegIdx)
	{
		int32 CuttingTID = InIntersections.Segments[SegIdx].TriangleID[CuttingSide];
		SegmentNormals[SegIdx] = CuttingMesh.IsTriangle(CuttingTID) ? CuttingMesh.GetTriNormal(CuttingTID) : FVector3d::Zero();
	}
}
