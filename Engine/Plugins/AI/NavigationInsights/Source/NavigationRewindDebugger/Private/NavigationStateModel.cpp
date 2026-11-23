// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationStateModel.h"

#include "AI/Navigation/NavAgentSelector.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Containers/UnrealString.h"
#include "Math/Box2D.h"
#include "Misc/Char.h"
#include "Misc/Parse.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationPathfindingAnalysis.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPerfStats.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

void FNavigationPathfindingTarget::SetLinkInstance(const FNavigationRecordedLink& Link)
{
	LinkInstance = FNavigationPathfindingLinkInstance{Link.Start, Link.End, Link.SecondaryStart, Link.SecondaryEnd, Link.bSegment};
}

bool FNavigationPathfindingTarget::MatchesLink(const FNavigationRecordedLink& Link) const
{
	return Link.Id == ItemId && (!LinkInstance.IsSet() || LinkInstance.GetValue() ==
		FNavigationPathfindingLinkInstance{Link.Start, Link.End, Link.SecondaryStart, Link.SecondaryEnd, Link.bSegment});
}

TArray<FNavigationConnection> FNavigationCursorMesh::GetConnections(
	const FNavigationPathfindingTarget& Target, const UE::Navigation::FPathfindingRecord& Query,
	TConstArrayView<FNavigationPathfindingSegment> Segments) const
{
	using EKind = ENavigationPathfindingTargetKind;
	TArray<FNavigationConnection> Connections;
	const FNavigationRecordedLink* SelectedLink = nullptr;
	int32 TraversedIndex = 0;
	int32 MatchingLinkInstances = 0;
	if (Target.Kind == EKind::Link)
	{
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
		{
			if (!Tile.Value.HasCurrentPolygons() || !IsTileGeometryVisible(Tile.Key))
			{
				continue;
			}
			for (const FNavigationRecordedLink& Link : Tile.Value.Polygons->Links)
			{
				const bool bOnPath = FNavigationPathfindingDrawData::IsLinkOnPath(Query, Link);
				if (bOnPath || Target.LinkInstance.IsSet())
				{
					if (Target.MatchesLink(Link) && (Target.LinkInstance.IsSet()
						|| Target.Index == INDEX_NONE || TraversedIndex == Target.Index))
					{
						SelectedLink = &Link;
						++MatchingLinkInstances;
					}
					TraversedIndex += bOnPath ? 1 : 0;
				}
			}
		}
	}
	if (MatchingLinkInstances != 1)
	{
		SelectedLink = nullptr;
	}
	const bool bCanUseRecordedTraversal = SelectedLink || Target.TraversalPointIndex != INDEX_NONE
		|| (MatchingLinkInstances == 0 && !Target.LinkInstance.IsSet());
	const auto Add = [this, &Connections, &Target, &Query, SelectedLink](EKind Kind, uint64 ItemId,
		int32 Index = INDEX_NONE, int32 TraversalPointIndex = INDEX_NONE)
	{
		FNavigationConnection Connection;
		Connection.PathfindingTarget = {Target.Query, Kind, ItemId, Index};
		Connection.PathfindingTarget.TraversalPointIndex = TraversalPointIndex;
		int32 MatchingLinks = 0;
		int32 TraversedIndex = 0;
		if (Kind == EKind::Polygon || Kind == EKind::Link)
		{
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
			{
				const FNavigationTilePolygons* const Polygons = Tile.Value.Polygons.Get();
				if (!Tile.Value.HasCurrentPolygons() || !IsTileGeometryVisible(Tile.Key))
				{
					continue;
				}
				if (Kind == EKind::Polygon && ItemId >= Polygons->PolyRefBase
					&& ItemId - Polygons->PolyRefBase < static_cast<uint64>(Polygons->Areas.Num()))
				{
					Connection.Tile = Tile.Key;
					Connection.PolygonIndex = static_cast<int32>(ItemId - Polygons->PolyRefBase);
					break;
				}
				if (Kind == EKind::Link)
				{
					for (int32 LinkIndex = 0; LinkIndex < Polygons->Links.Num(); ++LinkIndex)
					{
						const FNavigationRecordedLink& Link = Polygons->Links[LinkIndex];
						const bool bOnPath = FNavigationPathfindingDrawData::IsLinkOnPath(Query, Link);
						if (!bOnPath && Index != INDEX_NONE)
						{
							continue;
						}

						if (Link.Id == ItemId && (Index == INDEX_NONE || TraversedIndex == Index)
							&& (Target.Kind != EKind::Link || ItemId != Target.ItemId || Target.MatchesLink(Link))
							&& (!SelectedLink || ItemId != SelectedLink->Id || &Link == SelectedLink))
						{
							++MatchingLinks;
							Connection.Tile = Tile.Key;
							Connection.LinkIndex = LinkIndex;
							Connection.PathfindingTarget.SetLinkInstance(Link);
						}
						TraversedIndex += bOnPath ? 1 : 0;
					}
				}
			}
		}
		if (MatchingLinks > 1)
		{
			Connection.Tile = {};
			Connection.LinkIndex = INDEX_NONE;
			Connection.PathfindingTarget.LinkInstance.Reset();
		}
		if (Kind == EKind::Link && SelectedLink && ItemId == SelectedLink->Id)
		{
			Connection.PathfindingTarget.Index = Target.Index;
			Connection.PathfindingTarget.TraversalPointIndex = Target.TraversalPointIndex;
		}
		Connections.Add(MoveTemp(Connection));
	};
	const auto AddSegment = [&Add, Segments](int32 Index)
	{
		if (Segments.IsValidIndex(Index))
		{
			Add(EKind::Segment, 0, Index);
		}
	};
	const auto AddSegmentLink = [this, &Add, &Query](const FNavigationPathfindingSegment& Segment)
	{
		int32 TraversedIndex = 0;
		int32 MatchingIndex = INDEX_NONE;
		int32 Matches = 0;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
		{
			if (!Tile.Value.HasCurrentPolygons() || !IsTileGeometryVisible(Tile.Key))
			{
				continue;
			}

			for (const FNavigationRecordedLink& Link : Tile.Value.Polygons->Links)
			{
				if (!FNavigationPathfindingDrawData::IsLinkOnPath(Query, Link))
				{
					continue;
				}

				if (FNavigationPathfindingDrawData::IsLinkTraversal(Link, Segment.LinkId, Segment.Start, Segment.End))
				{
					MatchingIndex = TraversedIndex;
					++Matches;
				}
				++TraversedIndex;
			}
		}

		if (Matches == 1)
		{
			Add(EKind::Link, Segment.LinkId, MatchingIndex, Segment.Index);
		}
		else
		{
			// Recorded traversal evidence survives absent or ambiguous link geometry.
			Add(EKind::Link, Segment.LinkId, INDEX_NONE, Segment.Index);
		}
	};
	if (Target.Kind == EKind::Query)
	{
		Add(EKind::RequestedStart, 0);
		Add(EKind::RequestedEnd, 0);
		for (int32 PointIndex = 0; PointIndex < Query.Points.Num(); ++PointIndex)
		{
			Add(EKind::Point, Query.Points[PointIndex].Polygon, PointIndex);
		}

		for (const FNavigationPathfindingSegment& Segment : Segments)
		{
			AddSegment(Segment.Index);
		}

		for (uint64 Polygon : Query.Diagnostics.Corridor)
		{
			Add(EKind::Polygon, Polygon);
		}

		for (const FNavigationPathfindingSegment& Segment : Segments)
		{
			if (Segment.LinkId)
			{
				AddSegmentLink(Segment);
			}
		}
	}
	else if (Target.Kind == EKind::DestinationGap && Query.bPartial && !Query.Points.IsEmpty())
	{
		Add(EKind::Point, Query.Points.Last().Polygon, Query.Points.Num() - 1);
		Add(EKind::RequestedEnd, 0);
	}
	else if (Target.Kind == EKind::Point && Query.Points.IsValidIndex(Target.Index))
	{
		AddSegment(Target.Index - 1);
		AddSegment(Target.Index);
		const UE::Navigation::FPathfindingPoint& Point = Query.Points[Target.Index];
		if (Point.Polygon)
		{
			Add(EKind::Polygon, Point.Polygon);
		}

		if (Point.Link)
		{
			if (Segments.IsValidIndex(Target.Index))
			{
				AddSegmentLink(Segments[Target.Index]);
			}
		}
	}
	else if (Target.Kind == EKind::Segment && Segments.IsValidIndex(Target.Index))
	{
		Add(EKind::Point, Query.Points[Target.Index].Polygon, Target.Index);
		Add(EKind::Point, Query.Points[Target.Index + 1].Polygon, Target.Index + 1);
		AddSegment(Target.Index - 1);
		AddSegment(Target.Index + 1);
		const FNavigationPathfindingSegment& Segment = Segments[Target.Index];
		for (uint64 Polygon : Segment.CrossedPolygons)
		{
			Add(EKind::Polygon, Polygon);
		}

		if (Segment.LinkId)
		{
			AddSegmentLink(Segment);
		}
	}
	else if (Target.Kind == EKind::RequestedStart || Target.Kind == EKind::RequestedEnd
		|| Target.Kind == EKind::ProjectedStart || Target.Kind == EKind::ProjectedEnd
		|| Target.Kind == EKind::StartExtent || Target.Kind == EKind::EndExtent)
	{
		const bool bStart = Target.Kind == EKind::RequestedStart || Target.Kind == EKind::ProjectedStart
			|| Target.Kind == EKind::StartExtent;
		if (!Query.Points.IsEmpty())
		{
			const int32 PointIndex = bStart ? 0 : Query.Points.Num() - 1;
			Add(EKind::Point, Query.Points[PointIndex].Polygon, PointIndex);
			AddSegment(bStart ? 0 : Segments.Num() - 1);
		}

		const uint64 Polygon = bStart ? Query.Diagnostics.StartPoly : Query.Diagnostics.EndPoly;
		if (Polygon)
		{
			Add(EKind::Polygon, Polygon);
		}
	}
	else if (Target.Kind == EKind::Polygon || Target.Kind == EKind::Link)
	{
		Add(Target.Kind, Target.ItemId);
		const FNavigationConnection Source = Connections.Pop();
		const FNavigationCursorTile* const Tile = Tiles.Find(Source.Tile);
		const FNavigationTilePolygons* const Polygons = Tile ? Tile->Polygons.Get() : nullptr;
		if (Target.Kind == EKind::Polygon && Source.PolygonIndex != INDEX_NONE)
		{
			Connections = GetPolygonConnections(Source.Tile, Source.PolygonIndex);
		}
		else if (Polygons && Polygons->Links.IsValidIndex(Source.LinkIndex))
		{
			Connections = GetLinkConnections(Polygons->Links[Source.LinkIndex]);
		}

		for (FNavigationConnection& Connection : Connections)
		{
			const FNavigationCursorTile* const ConnectedTile = Tiles.Find(Connection.Tile);
			const FNavigationTilePolygons* const ConnectedPolygons = ConnectedTile ? ConnectedTile->Polygons.Get() : nullptr;
			if (ConnectedPolygons && ConnectedPolygons->Links.IsValidIndex(Connection.LinkIndex))
			{
				Connection.PathfindingTarget = {Target.Query, EKind::Link, ConnectedPolygons->Links[Connection.LinkIndex].Id};
				Connection.PathfindingTarget.SetLinkInstance(ConnectedPolygons->Links[Connection.LinkIndex]);
			}
			else if (ConnectedPolygons && ConnectedPolygons->Areas.IsValidIndex(Connection.PolygonIndex))
			{
				Connection.PathfindingTarget = {Target.Query, EKind::Polygon,
					ConnectedPolygons->PolyRefBase + Connection.PolygonIndex};
			}
		}

		for (const FNavigationPathfindingSegment& Segment : Segments)
		{
			if (Target.Kind == EKind::Polygon ? Segment.CrossedPolygons.Contains(Target.ItemId) :
				bCanUseRecordedTraversal && Segment.bIsNavLink && Segment.LinkId == Target.ItemId
					&& (Target.TraversalPointIndex == INDEX_NONE || Target.TraversalPointIndex == Segment.Index)
					&& (!SelectedLink || FNavigationPathfindingDrawData::IsLinkTraversal(*SelectedLink,
						Segment.LinkId, Segment.Start, Segment.End)))
			{
				AddSegment(Segment.Index);
			}
		}

		for (int32 Index = 0; Index < Query.Points.Num(); ++Index)
		{
			const UE::Navigation::FPathfindingPoint& Point = Query.Points[Index];
			if (Target.ItemId && (Target.Kind == EKind::Polygon ? Point.Polygon == Target.ItemId :
				bCanUseRecordedTraversal && Query.Points.IsValidIndex(Index + 1) && Point.Link == Target.ItemId
					&& (Target.TraversalPointIndex == INDEX_NONE || Target.TraversalPointIndex == Index)
					&& (!SelectedLink || FNavigationPathfindingDrawData::IsLinkTraversal(*SelectedLink, Point.Link,
						Point.Location, Query.Points[Index + 1].Location))))
			{
				Add(EKind::Point, Point.Polygon, Index);
			}
		}
	}

	if (Target.Kind == EKind::Query || Target.Kind == EKind::RequestedStart || Target.Kind == EKind::RequestedEnd ||
		Target.Kind == EKind::Point || Target.Kind == EKind::ProjectedStart || Target.Kind == EKind::ProjectedEnd ||
		Target.Kind == EKind::StartExtent || Target.Kind == EKind::EndExtent)
	{
		const bool bStart = Target.Kind == EKind::Query || Target.Kind == EKind::RequestedStart ||
			Target.Kind == EKind::ProjectedStart || Target.Kind == EKind::StartExtent ||
			(Target.Kind == EKind::Point && Target.Index == 0);
		const bool bEnd = Target.Kind == EKind::Query || Target.Kind == EKind::RequestedEnd ||
			Target.Kind == EKind::ProjectedEnd || Target.Kind == EKind::EndExtent ||
			(Target.Kind == EKind::Point && Target.Index == Query.Points.Num() - 1);
		if (bStart && Target.Kind != EKind::Query && Target.Kind != EKind::RequestedStart)
		{
			Add(EKind::RequestedStart, 0);
		}

		if (bEnd && Target.Kind != EKind::Query && Target.Kind != EKind::RequestedEnd)
		{
			Add(EKind::RequestedEnd, 0);
		}

		if (bStart && (Query.bStartNotNavigable || Query.Diagnostics.Stage == ENavigationPathfindingStage::StartProjection))
		{
			Add(EKind::StartExtent, 0);
		}

		if (bEnd && (Query.bEndNotNavigable || Query.Diagnostics.Stage == ENavigationPathfindingStage::EndProjection))
		{
			Add(EKind::EndExtent, 0);
		}

		if (bStart && Query.Diagnostics.bHasStartProjection)
		{
			Add(EKind::ProjectedStart, 0);
		}

		if (bEnd && Query.Diagnostics.bHasEndProjection)
		{
			Add(EKind::ProjectedEnd, 0);
		}

		if (bEnd && Query.bPartial && !Query.Points.IsEmpty() &&
			FVector::DistSquared(Query.Points.Last().Location, Query.End) > 1.)
		{
			Add(EKind::DestinationGap, 0);
		}
	}

	Connections.RemoveAll([Target](const FNavigationConnection& Connection)
	{
		const FNavigationPathfindingTarget& Item = Connection.PathfindingTarget;
		return Item.Query == Target.Query && Item.Kind == Target.Kind &&
			((Item.Kind == EKind::Point || Item.Kind == EKind::Segment) ? Item.Index == Target.Index : Item.ItemId == Target.ItemId);
	});

	return Connections;
}

bool FNavigationCursorMesh::IsTileInViewerWindow(const FNavigationTileKey& Tile) const
{
	for (const TPair<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>& Window : ViewerWindows)
	{
		if (Tile.X >= Window.Value.Key.X && Tile.X <= Window.Value.Value.X
			&& Tile.Y >= Window.Value.Key.Y && Tile.Y <= Window.Value.Value.Y)
		{
			return true;
		}
	}
	return false;
}

bool FNavigationCursorMesh::IsTileGeometryVisible(const FNavigationTileKey& Tile) const
{
	if (IsTileInViewerWindow(Tile))
	{
		return true;
	}

	const FNavigationCursorTile* const CursorTile = Tiles.Find(Tile);
	return CursorTile && CursorTile->bPathPinned;
}

namespace UE::Navigation::Rewind
{
	static TArray<TArray<int32>> GetTrianglesByPolygon(const FNavigationTilePolygons& Polygons);
	static TArray<TPair<FVector, FVector>> GetPolygonEdges(const FNavigationTilePolygons& Polygons,
		int32 PolygonIndex, const TArray<int32>* SelectedTriangles);

	static double GetPointSurfaceDistance(const FVector& Point, const FVector& A, const FVector& B, const FVector& C)
	{
		const auto Side = [&Point](const FVector& Start, const FVector& End)
		{
			return (End.X - Start.X) * (Point.Y - Start.Y) - (End.Y - Start.Y) * (Point.X - Start.X);
		};
		const double AB = Side(A, B);
		const double BC = Side(B, C);
		const double CA = Side(C, A);
		const bool bInside = (AB >= 0. && BC >= 0. && CA >= 0.) || (AB <= 0. && BC <= 0. && CA <= 0.);
		const double Area = AB + BC + CA;
		return bInside && !FMath::IsNearlyZero(Area) ? FMath::Abs(Point.Z - (BC * A.Z + CA * B.Z + AB * C.Z) / Area) : 50.;
	}
}

/** Immutable geometry for one inspection; links share polygon outlines and a spatial triangle index. */
struct FNavigationConnectionIndex
{
	struct FTileGeometry
	{
		const FNavigationTilePolygons* Polygons = nullptr;
		TArray<TArray<int32>> TrianglesByPolygon;
		TArray<TArray<TPair<FVector, FVector>>> EdgesByPolygon;
	};
	struct FTriangle
	{
		FNavigationConnection Connection;
		FVector A;
		FVector B;
		FVector C;
		FBox Bounds = FBox(ForceInit);
	};
	struct FNode
	{
		FBox Bounds = FBox(ForceInit);
		int32 First = 0;
		int32 Count = 0;
		int32 Left = INDEX_NONE;
		int32 Right = INDEX_NONE;
	};

	/** Indexes the tiles that pass the filter, or every tile without one. A filter keeps the cost local to one item. */
	explicit FNavigationConnectionIndex(const FNavigationCursorMesh& Mesh, uint64* InVisits = nullptr,
		TFunction<bool(const FNavigationTileKey&, const FNavigationCursorTile&)> Filter = nullptr)
		: Visits(InVisits)
	{
		using namespace UE::Navigation::Rewind;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
		{
			if (!Tile.Value.HasCurrentPolygons() || !Mesh.IsTileGeometryVisible(Tile.Key)
				|| (Filter && !Filter(Tile.Key, Tile.Value)))
			{
				continue;
			}

			FTileGeometry& Geometry = Tiles.Add(Tile.Key);
			Geometry.Polygons = Tile.Value.Polygons.Get();
			Geometry.TrianglesByPolygon = GetTrianglesByPolygon(*Geometry.Polygons);
			Geometry.EdgesByPolygon.SetNum(Geometry.Polygons->Areas.Num());
			for (int32 PolygonIndex = 0; PolygonIndex < Geometry.EdgesByPolygon.Num(); ++PolygonIndex)
			{
				Geometry.EdgesByPolygon[PolygonIndex] = GetPolygonEdges(*Geometry.Polygons,
					PolygonIndex, &Geometry.TrianglesByPolygon[PolygonIndex]);
				for (const int32 TriangleIndex : Geometry.TrianglesByPolygon[PolygonIndex])
				{
					CountVisit();
					const FNavigationTilePolygons& Polygons = *Geometry.Polygons;
					if (!Polygons.TriangleIndices.IsValidIndex(TriangleIndex * 3 + 2))
					{
						continue;
					}

					FTriangle& Triangle = Triangles.AddDefaulted_GetRef();
					Triangle.Connection = {Tile.Key, PolygonIndex};
					Triangle.A = Polygons.Vertices[Polygons.TriangleIndices[TriangleIndex * 3]];
					Triangle.B = Polygons.Vertices[Polygons.TriangleIndices[TriangleIndex * 3 + 1]];
					Triangle.C = Polygons.Vertices[Polygons.TriangleIndices[TriangleIndex * 3 + 2]];
					Triangle.Bounds += Triangle.A;
					Triangle.Bounds += Triangle.B;
					Triangle.Bounds += Triangle.C;
					Triangle.Bounds = Triangle.Bounds.ExpandBy(FVector(0., 0., 50.));
				}
			}
		}

		if (!Triangles.IsEmpty())
		{
			Nodes.Reserve(Triangles.Num() * 2);
			Build(0, Triangles.Num());
		}
	}

	bool IsPointOnPolygon(const FNavigationConnection& Connection, const FVector& Point) const
	{
		const FTileGeometry* const Geometry = Tiles.Find(Connection.Tile);
		if (!Geometry || !Geometry->TrianglesByPolygon.IsValidIndex(Connection.PolygonIndex))
		{
			return false;
		}

		const FNavigationTilePolygons& Polygons = *Geometry->Polygons;
		for (const int32 Triangle : Geometry->TrianglesByPolygon[Connection.PolygonIndex])
		{
			CountVisit();
			if (Polygons.TriangleIndices.IsValidIndex(Triangle * 3 + 2)
				&& UE::Navigation::Rewind::GetPointSurfaceDistance(Point,
					Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3]],
					Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3 + 1]],
					Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3 + 2]]) < 50.)
			{
				return true;
			}
		}

		return false;
	}

	TOptional<FNavigationConnection> FindPolygonAt(const FVector& Point) const
	{
		TOptional<FNavigationConnection> Closest;
		double Distance = 50.;
		if (!Nodes.IsEmpty())
		{
			Find(0, Point, Closest, Distance);
		}

		return Closest;
	}

	TMap<FNavigationTileKey, FTileGeometry> Tiles;

private:
	void CountVisit() const
	{
		if (Visits)
		{
			++*Visits;
		}
	}

	int32 Build(int32 First, int32 Count)
	{
		FNode Node;
		Node.First = First;
		Node.Count = Count;
		for (int32 Index = First; Index < First + Count; ++Index)
		{
			Node.Bounds += Triangles[Index].Bounds;
		}

		const int32 NodeIndex = Nodes.Add(Node);
		if (Count > 8)
		{
			const FVector Extent = Node.Bounds.GetSize();
			const int32 Axis = Extent.X >= Extent.Y && Extent.X >= Extent.Z ? 0 : Extent.Y >= Extent.Z ? 1 : 2;
			Algo::Sort(MakeArrayView(Triangles).Slice(First, Count), [Axis](const FTriangle& Left, const FTriangle& Right)
			{
				return Left.Bounds.GetCenter()[Axis] < Right.Bounds.GetCenter()[Axis];
			});
			const int32 LeftCount = Count / 2;
			Nodes[NodeIndex].Left = Build(First, LeftCount);
			Nodes[NodeIndex].Right = Build(First + LeftCount, Count - LeftCount);
		}

		return NodeIndex;
	}

	void Find(int32 NodeIndex, const FVector& Point, TOptional<FNavigationConnection>& OutClosest, double& OutDistance) const
	{
		const FNode& Node = Nodes[NodeIndex];
		if (!Node.Bounds.IsInsideOrOn(Point))
		{
			return;
		}

		if (Node.Left != INDEX_NONE)
		{
			Find(Node.Left, Point, OutClosest, OutDistance);
			Find(Node.Right, Point, OutClosest, OutDistance);

			return;
		}

		for (int32 Index = Node.First; Index < Node.First + Node.Count; ++Index)
		{
			CountVisit();
			const FTriangle& Triangle = Triangles[Index];
			const double Distance = UE::Navigation::Rewind::GetPointSurfaceDistance(Point, Triangle.A, Triangle.B, Triangle.C);
			const FNavigationConnection& Candidate = Triangle.Connection;
			const bool bEarlier = OutClosest.IsSet() && (Candidate.Tile.X != OutClosest->Tile.X ? Candidate.Tile.X < OutClosest->Tile.X :
				Candidate.Tile.Y != OutClosest->Tile.Y ? Candidate.Tile.Y < OutClosest->Tile.Y :
				Candidate.Tile.Layer != OutClosest->Tile.Layer ? Candidate.Tile.Layer < OutClosest->Tile.Layer :
				Candidate.PolygonIndex < OutClosest->PolygonIndex);
			if (Distance < 50. && (Distance < OutDistance || (Distance == OutDistance && bEarlier)))
			{
				OutDistance = Distance;
				OutClosest = Candidate;
			}
		}
	}

	uint64* Visits;
	TArray<FTriangle> Triangles;
	TArray<FNode> Nodes;
};

bool FNavigationCursorMesh::IsPointOnPolygon(
	const FNavigationTileKey& Tile, int32 PolygonIndex, const FVector& Point, double* OutSurfaceDistance) const
{
	const FNavigationCursorTile* const CursorTile = Tiles.Find(Tile);
	const FNavigationTilePolygons* const Polygons = CursorTile ? CursorTile->Polygons.Get() : nullptr;
	if (!CursorTile || !CursorTile->HasCurrentPolygons() || !IsTileGeometryVisible(Tile)
		|| !Polygons->Areas.IsValidIndex(PolygonIndex))
	{
		return false;
	}
	double SurfaceDistance = 50.;
	for (int32 Triangle = 0; Triangle < Polygons->TrianglePolygons.Num(); ++Triangle)
	{
		if (Polygons->TrianglePolygons[Triangle] != PolygonIndex
			|| !Polygons->TriangleIndices.IsValidIndex(Triangle * 3 + 2))
		{
			continue;
		}
		const FVector& A = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3]];
		const FVector& B = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3 + 1]];
		const FVector& C = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3 + 2]];
		SurfaceDistance = FMath::Min(SurfaceDistance, UE::Navigation::Rewind::GetPointSurfaceDistance(Point, A, B, C));
	}
	if (OutSurfaceDistance)
	{
		*OutSurfaceDistance = SurfaceDistance;
	}
	return SurfaceDistance < 50.;
}

TOptional<FNavigationConnection> FNavigationCursorMesh::FindPolygonAt(const FVector& Point) const
{
	TOptional<FNavigationConnection> Closest;
	double ClosestDistance = 50.;
	for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
	{
		if (!Tile.Value.HasCurrentPolygons() || !IsTileGeometryVisible(Tile.Key))
		{
			continue;
		}
		const FNavigationTilePolygons& Polygons = *Tile.Value.Polygons;
		for (int32 Triangle = 0; Triangle < Polygons.TrianglePolygons.Num(); ++Triangle)
		{
			const int32 PolygonIndex = Polygons.TrianglePolygons[Triangle];
			if (!Polygons.Areas.IsValidIndex(PolygonIndex) || !Polygons.TriangleIndices.IsValidIndex(Triangle * 3 + 2))
			{
				continue;
			}
			const FVector& A = Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3]];
			const FVector& B = Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3 + 1]];
			const FVector& C = Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3 + 2]];
			const double SurfaceDistance = UE::Navigation::Rewind::GetPointSurfaceDistance(Point, A, B, C);
			if (SurfaceDistance < 50.)
			{
				const bool bEarlier = Closest.IsSet() && (Tile.Key.X != Closest->Tile.X ? Tile.Key.X < Closest->Tile.X :
					Tile.Key.Y != Closest->Tile.Y ? Tile.Key.Y < Closest->Tile.Y :
					Tile.Key.Layer != Closest->Tile.Layer ? Tile.Key.Layer < Closest->Tile.Layer : PolygonIndex < Closest->PolygonIndex);
				if (SurfaceDistance < ClosestDistance || (SurfaceDistance == ClosestDistance && bEarlier))
				{
					ClosestDistance = SurfaceDistance;
					Closest = FNavigationConnection{Tile.Key, PolygonIndex};
				}
			}
		}
	}
	return Closest;
}

FBox FNavigationCursorMesh::GetPolygonBounds(
	const FNavigationTileKey& Tile, int32 PolygonIndex, double* OutSize) const
{
	FBox Bounds(ForceInit);
	if (OutSize)
	{
		*OutSize = 0.;
	}
	const FNavigationCursorTile* const CursorTile = Tiles.Find(Tile);
	const FNavigationTilePolygons* const Polygons = CursorTile ? CursorTile->Polygons.Get() : nullptr;
	if (!CursorTile || !CursorTile->HasCurrentPolygons() || !IsTileGeometryVisible(Tile))
	{
		return Bounds;
	}
	for (int32 Triangle = 0; Triangle < Polygons->TrianglePolygons.Num(); ++Triangle)
	{
		if (Polygons->TrianglePolygons[Triangle] != PolygonIndex
			|| !Polygons->TriangleIndices.IsValidIndex(Triangle * 3 + 2))
		{
			continue;
		}
		const FVector& A = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3]];
		const FVector& B = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3 + 1]];
		const FVector& C = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3 + 2]];
		Bounds += A;
		Bounds += B;
		Bounds += C;
		if (OutSize)
		{
			*OutSize += FVector::CrossProduct(B - A, C - A).Size() * 0.5;
		}
	}
	return Bounds;
}

namespace UE::Navigation::Rewind
{
	static TArray<TArray<int32>> GetTrianglesByPolygon(const FNavigationTilePolygons& Polygons);
	static TArray<TPair<FVector, FVector>> GetPolygonEdges(const FNavigationTilePolygons& Polygons,
		int32 PolygonIndex, const TArray<int32>* SelectedTriangles = nullptr);
}

TArray<FNavigationConnection> FNavigationCursorMesh::GetLinkConnections(const FNavigationRecordedLink& Link,
	const FNavigationConnection* OnlyPolygon, const FNavigationConnectionIndex* Geometry) const
{
	TUniquePtr<FNavigationConnectionIndex> OwnedGeometry;
	if (!Geometry)
	{
		// Only the tiles under the link can hold its end polygons, so the index skips the rest of the navmesh.
		FBox LinkBounds(ForceInit);
		LinkBounds += Link.Start;
		LinkBounds += Link.End;
		if (Link.bSegment)
		{
			LinkBounds += Link.SecondaryStart;
			LinkBounds += Link.SecondaryEnd;
		}
		LinkBounds = LinkBounds.ExpandBy(FVector(100., 100., 0.));
		OwnedGeometry = MakeUnique<FNavigationConnectionIndex>(*this, nullptr,
			[&LinkBounds](const FNavigationTileKey&, const FNavigationCursorTile& Tile)
			{
				return !Tile.Bounds.IsValid || (Tile.Bounds.Min.X <= LinkBounds.Max.X && Tile.Bounds.Max.X >= LinkBounds.Min.X
					&& Tile.Bounds.Min.Y <= LinkBounds.Max.Y && Tile.Bounds.Max.Y >= LinkBounds.Min.Y);
			});
		Geometry = OwnedGeometry.Get();
	}

	TArray<FNavigationConnection> Connections;
	for (int32 Endpoint = 0; Endpoint < 2; ++Endpoint)
	{
		if (!(Endpoint == 0 ? Link.bValidStart : Link.bValidEnd))
		{
			continue;
		}
		const FVector& Primary = Endpoint == 0 ? Link.Start : Link.End;
		const FVector& Secondary = Endpoint == 0 ? Link.SecondaryStart : Link.SecondaryEnd;
		TArray<FVector> Samples = {Primary};
		if (Link.bSegment)
		{
			Samples.Add(Secondary);
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
			{
				if (!Tile.Value.HasCurrentPolygons() || !IsTileGeometryVisible(Tile.Key))
				{
					continue;
				}
				if (OnlyPolygon && Tile.Key != OnlyPolygon->Tile)
				{
					continue;
				}
				const FNavigationTilePolygons& Polygons = *Tile.Value.Polygons;
				// A tile outside the index lies away from the link, so none of its edges cross it.
				const FNavigationConnectionIndex::FTileGeometry* const TileGeometry = Geometry->Tiles.Find(Tile.Key);
				if (!TileGeometry)
				{
					continue;
				}
				for (int32 PolygonIndex = 0; PolygonIndex < Polygons.Areas.Num(); ++PolygonIndex)
				{
					if (OnlyPolygon && PolygonIndex != OnlyPolygon->PolygonIndex)
					{
						continue;
					}
					for (const TPair<FVector, FVector>& Edge : TileGeometry->EdgesByPolygon[PolygonIndex])
					{
						FVector Intersection;
						if (FMath::SegmentIntersection2D(Primary, Secondary, Edge.Key, Edge.Value, Intersection))
						{
							Samples.Add(Intersection);
						}
						for (const FVector& Point : {Edge.Key, Edge.Value})
						{
							if (FVector::DistSquared(Point, FMath::ClosestPointOnSegment(Point, Primary, Secondary)) <= 1.)
							{
								Samples.Add(Point);
							}
						}
					}
				}
			}
			const FVector Direction = Secondary - Primary;
			Samples.Sort([Primary, Direction](const FVector& Left, const FVector& Right)
			{
				return FVector::DotProduct(Left - Primary, Direction) < FVector::DotProduct(Right - Primary, Direction);
			});
			const int32 BoundaryCount = Samples.Num();
			for (int32 Index = 1; Index < BoundaryCount; ++Index)
			{
				Samples.Add((Samples[Index - 1] + Samples[Index]) * 0.5);
			}
		}
		for (const FVector& Point : Samples)
		{
			if (OnlyPolygon && !Geometry->IsPointOnPolygon(*OnlyPolygon, Point))
			{
				continue;
			}
			TOptional<FNavigationConnection> Polygon = Geometry->FindPolygonAt(Point);
			if (OnlyPolygon && (!Polygon.IsSet() || Polygon->Tile != OnlyPolygon->Tile
				|| Polygon->PolygonIndex != OnlyPolygon->PolygonIndex))
			{
				continue;
			}

			if (Polygon.IsSet() && !Connections.ContainsByPredicate([&Polygon](const FNavigationConnection& Existing)
			{
				return Existing.Tile == Polygon->Tile && Existing.PolygonIndex == Polygon->PolygonIndex;
			}))
			{
				Polygon->bIncoming = Endpoint == 1;
				Connections.Add(Polygon.GetValue());
			}
		}
	}
	return Connections;
}

namespace UE::Navigation::Rewind
{
	static TArray<TArray<int32>> GetTrianglesByPolygon(const FNavigationTilePolygons& Polygons)
	{
		TArray<TArray<int32>> TrianglesByPolygon;
		TrianglesByPolygon.SetNum(Polygons.Areas.Num());
		for (int32 Triangle = 0; Triangle < Polygons.TrianglePolygons.Num(); ++Triangle)
		{
			const int32 PolygonIndex = Polygons.TrianglePolygons[Triangle];
			if (TrianglesByPolygon.IsValidIndex(PolygonIndex))
			{
				TrianglesByPolygon[PolygonIndex].Add(Triangle);
			}
		}

		return TrianglesByPolygon;
	}

	static TArray<TPair<FVector, FVector>> GetPolygonEdges(const FNavigationTilePolygons& Polygons,
		int32 PolygonIndex, const TArray<int32>* SelectedTriangles)
	{
		TArray<TPair<FVector, FVector>> Edges;
		const int32 TriangleCount = SelectedTriangles ? SelectedTriangles->Num() : Polygons.TrianglePolygons.Num();
		for (int32 TrianglePosition = 0; TrianglePosition < TriangleCount; ++TrianglePosition)
		{
			const int32 Triangle = SelectedTriangles ? (*SelectedTriangles)[TrianglePosition] : TrianglePosition;
			if (Polygons.TrianglePolygons[Triangle] != PolygonIndex
				|| !Polygons.TriangleIndices.IsValidIndex(Triangle * 3 + 2))
			{
				continue;
			}
			for (int32 Side = 0; Side < 3; ++Side)
			{
				const FVector& A = Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3 + Side]];
				const FVector& B = Polygons.Vertices[Polygons.TriangleIndices[Triangle * 3 + (Side + 1) % 3]];
				const int32 Existing = Edges.IndexOfByPredicate([&A, &B](const TPair<FVector, FVector>& Edge)
				{
					return (Edge.Key.Equals(A, 0.1) && Edge.Value.Equals(B, 0.1))
						|| (Edge.Key.Equals(B, 0.1) && Edge.Value.Equals(A, 0.1));
				});
				if (Existing != INDEX_NONE)
				{
					Edges.RemoveAtSwap(Existing);
				}
				else
				{
					Edges.Emplace(A, B);
				}
			}
		}
		return Edges;
	}

	static double GetSharedEdgeLength(const TPair<FVector, FVector>& Edge, const TPair<FVector, FVector>& Other,
		double MaxHeightGap = 1.)
	{
		if (MaxHeightGap > 1.)
		{
			const FVector2D A(Edge.Key);
			const FVector2D B(Edge.Value);
			const FVector2D C(Other.Key);
			const FVector2D D(Other.Value);
			const FVector2D Direction = (B - A).GetSafeNormal();
			if (Direction.IsNearlyZero() || FMath::Abs(FVector2D::CrossProduct(C - A, Direction)) > 1.
				|| FMath::Abs(FVector2D::CrossProduct(D - A, Direction)) > 1.)
			{
				return 0.;
			}
			const double Length = (B - A).Length();
			const double Start = FVector2D::DotProduct(C - A, Direction);
			const double End = FVector2D::DotProduct(D - A, Direction);
			const double Low = FMath::Max(0., FMath::Min(Start, End));
			const double High = FMath::Min(Length, FMath::Max(Start, End));
			if (High <= Low || FMath::IsNearlyZero(End - Start))
			{
				return 0.;
			}
			const auto HeightDifference = [&Edge, &Other, Length, Start, End](double Position)
			{
				return FMath::Lerp(Edge.Key.Z, Edge.Value.Z, Position / Length)
					- FMath::Lerp(Other.Key.Z, Other.Value.Z, (Position - Start) / (End - Start));
			};
			const double LowDifference = HeightDifference(Low);
			const double HighDifference = HeightDifference(High);
			const double DifferenceChange = HighDifference - LowDifference;
			if (FMath::IsNearlyZero(DifferenceChange))
			{
				return FMath::Abs(LowDifference) <= MaxHeightGap ? High - Low : 0.;
			}
			const double FirstCrossing = (-MaxHeightGap - LowDifference) / DifferenceChange;
			const double SecondCrossing = (MaxHeightGap - LowDifference) / DifferenceChange;
			const double ValidStart = FMath::Clamp(FMath::Min(FirstCrossing, SecondCrossing), 0., 1.);
			const double ValidEnd = FMath::Clamp(FMath::Max(FirstCrossing, SecondCrossing), 0., 1.);
			return (High - Low) * (ValidEnd - ValidStart);
		}
		const FVector Direction = (Edge.Value - Edge.Key).GetSafeNormal();
		if (Direction.IsNearlyZero()
			|| FVector::CrossProduct(Other.Key - Edge.Key, Direction).Size() > 1.
			|| FVector::CrossProduct(Other.Value - Edge.Key, Direction).Size() > 1.)
		{
			return 0.;
		}
		const double Start = FVector::DotProduct(Other.Key - Edge.Key, Direction);
		const double End = FVector::DotProduct(Other.Value - Edge.Key, Direction);
		return FMath::Max(0., FMath::Min((Edge.Value - Edge.Key).Size(), FMath::Max(Start, End))
			- FMath::Max(0., FMath::Min(Start, End)));
	}

	static const TCHAR* KindNames[] =
	{
		TEXT("Lifecycle"), TEXT("Info"), TEXT("Bounds"), TEXT("Dirty"), TEXT("Tiles"),
		TEXT("Invokers"), TEXT("Frame"), TEXT("Issue"), TEXT("Baseline"), TEXT("Path"), TEXT("Polygons"), TEXT("ViewerWindow"),
		TEXT("Pathfind"), TEXT("PathInvalidated"), TEXT("PathAsync"), TEXT("ViewerMetadata"), TEXT("DirtyMarks"),
		TEXT("PathTileDropped")
	};

	static const FName SlowBuildSetting("slow_tile_build_ms");

	static TMap<FName, FString> ReadFields(const FString& Row)
	{
		TMap<FName, FString> Fields;
		int32 Colon = INDEX_NONE;
		if (!Row.FindChar(TEXT(':'), Colon))
		{
			return Fields;
		}

		const TCHAR* Cursor = *Row + Colon + 1;
		while (*Cursor)
		{
			while (FChar::IsWhitespace(*Cursor))
			{
				++Cursor;
			}

			const TCHAR* const Start = Cursor;
			while (*Cursor && *Cursor != TEXT('=') && !FChar::IsWhitespace(*Cursor))
			{
				++Cursor;
			}

			if (*Cursor != TEXT('='))
			{
				break;
			}

			const int32 KeyLength = static_cast<int32>(Cursor - Start);
			if (KeyLength >= NAME_SIZE)
			{
				return {};
			}

			const FName Key(FString::ConstructFromPtrSize(Start, KeyLength));
			++Cursor;
			FString Value;
			if (*Cursor == TEXT('"'))
			{
				++Cursor;
				while (*Cursor && *Cursor != TEXT('"'))
				{
					if (*Cursor == TEXT('\\') && Cursor[1])
					{
						++Cursor;
					}

					Value.AppendChar(*Cursor++);
				}

				if (*Cursor)
				{
					++Cursor;
				}
			}
			else
			{
				const TCHAR* const ValueStart = Cursor;
				while (*Cursor && !FChar::IsWhitespace(*Cursor))
				{
					++Cursor;
				}

				Value = FString::ConstructFromPtrSize(ValueStart, static_cast<int32>(Cursor - ValueStart));
			}

			Fields.Add(Key, MoveTemp(Value));
		}

		return Fields;
	}

	// LexTryParseString accepts numeric prefixes; grid metadata requires complete numbers.
	static bool ReadGridNumber(const FString* Text, double& OutValue)
	{
		if (!Text)
		{
			return false;
		}

		const TCHAR* Cursor = **Text;
		if (*Cursor == TEXT('+') || *Cursor == TEXT('-'))
		{
			++Cursor;
		}

		bool bHasDigits = false;
		while (FChar::IsDigit(*Cursor))
		{
			bHasDigits = true;
			++Cursor;
		}

		if (*Cursor == TEXT('.'))
		{
			++Cursor;
			while (FChar::IsDigit(*Cursor))
			{
				bHasDigits = true;
				++Cursor;
			}
		}

		if (!bHasDigits)
		{
			return false;
		}

		if (*Cursor == TEXT('e') || *Cursor == TEXT('E'))
		{
			++Cursor;
			if (*Cursor == TEXT('+') || *Cursor == TEXT('-'))
			{
				++Cursor;
			}

			const TCHAR* const ExponentStart = Cursor;
			while (FChar::IsDigit(*Cursor))
			{
				++Cursor;
			}

			if (Cursor == ExponentStart)
			{
				return false;
			}
		}

		return *Cursor == TEXT('\0') && LexTryParseString(OutValue, **Text) && FMath::IsFinite(OutValue);
	}

	static bool ReadNumbers(const FString* Text, int32 Count, TArray<double>& OutValues)
	{
		if (!Text || Text->IsEmpty())
		{
			return false;
		}

		TArray<FString> Parts;
		Text->ParseIntoArray(Parts, TEXT(","), false);
		if (Parts.Num() != Count)
		{
			return false;
		}

		for (const FString& Part : Parts)
		{
			double Value = 0.;
			if (!LexTryParseString(Value, *Part) || !FMath::IsFinite(Value))
			{
				return false;
			}

			OutValues.Add(Value);
		}

		return true;
	}

	/** An incomplete or inverted box stays invalid. */
	static FBox ReadBounds(const TMap<FName, FString>& Fields)
	{
		static const FName Keys[] = {"min_x", "min_y", "min_z", "max_x", "max_y", "max_z"};
		double Values[UE_ARRAY_COUNT(Keys)];
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Keys); ++Index)
		{
			const FString* const Text = Fields.Find(Keys[Index]);
			if (!Text || !LexTryParseString(Values[Index], **Text) || !FMath::IsFinite(Values[Index]))
			{
				return FBox(ForceInit);
			}
		}

		if (Values[0] > Values[3] || Values[1] > Values[4] || Values[2] > Values[5])
		{
			return FBox(ForceInit);
		}

		return FBox(FVector(Values[0], Values[1], Values[2]), FVector(Values[3], Values[4], Values[5]));
	}

	static void MarkTileDirty(FNavigationCursorTile& Tile, double Time)
	{
		Tile.bQueuedByInvoker = false;
		if (!Tile.bDirty)
		{
			Tile.bDirty = true;
			Tile.DirtySince = Time;
		}
	}

	static void VisitMarkedColumnTiles(
		FNavigationCursorMesh& Mesh,
		const FNavigationDirtyRequest& Request,
		TFunctionRef<void(const FNavigationTileKey&, FNavigationCursorTile&)> Visit)
	{
		const TConstArrayView<FIntPoint> Columns = Request.GetMarkedTiles();
		const int64 LayerCount = static_cast<int64>(Mesh.MaxTileLayer) - Mesh.MinTileLayer + 1;
		const int64 Probes = Columns.Num() * LayerCount;
		FNavigationStateWorkCounters& Counters = FNavigationStateModel::GetWorkCounters();
		if (Probes > Mesh.Tiles.Num())
		{
			Counters.DirtyTileVisits += Mesh.Tiles.Num();
			for (TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
			{
				if (Request.HasMarkedColumn(FIntPoint(Tile.Key.X, Tile.Key.Y)))
				{
					Visit(Tile.Key, Tile.Value);
				}
			}
			return;
		}

		Counters.DirtyTileVisits += Probes;
		for (const FIntPoint& Column : Columns)
		{
			for (int64 Layer = Mesh.MinTileLayer; Layer <= Mesh.MaxTileLayer; ++Layer)
			{
				const FNavigationTileKey Key{Column.X, Column.Y, static_cast<int32>(Layer)};
				if (FNavigationCursorTile* const Tile = Mesh.Tiles.Find(Key))
				{
					Visit(Key, *Tile);
				}
			}
		}
	}

	/** Marks pending exact requests across builds; overlap-only requests apply after the last rebuild. */
	static void MarkTileDirtyFromRequests(FNavigationCursorTile& Tile, const FNavigationTileKey& Key, const FBox& TileBounds,
		const TArray<FNavigationDirtyRequest>& Requests, double Time)
	{
		if (Tile.bDirty)
		{
			return;
		}

		// A request made during a build can remain pending after that build completes.
		double DirtySince = -DBL_MAX;
		for (int32 Index = Requests.Num() - 1; Index >= 0; --Index)
		{
			if ((Requests[Index].Time > Tile.LastRebuilt || Requests[Index].HasAllMarkedTiles())
				&& Requests[Index].Time <= Time && (Requests[Index].CompletedTime < 0. || Requests[Index].CompletedTime > Time)
				&& !Requests[Index].RebuiltTiles.Contains(FNavigationTileKey{Key.X, Key.Y, 0})
				&& Requests[Index].MarksTile(Key, TileBounds))
			{
				DirtySince = Requests[Index].Time;
			}
		}
		if (DirtySince != -DBL_MAX)
		{
			MarkTileDirty(Tile, DirtySince);
		}
	}

	/** Reads "Index:Text" items of a comma-separated list. */
	static void ReadIndexedList(const FString& List, TFunctionRef<void(int32, FString&&)> Callback)
	{
		TArray<FString> Items;
		List.ParseIntoArray(Items, TEXT(","));
		for (FString& Item : Items)
		{
			FString IndexText;
			FString Text;
			int32 Index = 0;
			if (Item.Split(TEXT(":"), &IndexText, &Text) && LexTryParseString(Index, *IndexText))
			{
				Callback(Index, MoveTemp(Text));
			}
		}
	}

	/** Navmesh-wide recorded extents for focus bounds, scanned at most once per query. */
	struct FFocusExtents
	{
		explicit FFocusExtents(const FNavigationCursorMesh& InMesh)
			: Mesh(InMesh)
		{
		}

		/** Z range of every recorded polygon in X (min) and Y (max); X > Y when none was recorded. */
		const FVector2D& GetPolygonZ()
		{
			Scan();
			return PolygonZ;
		}

		void VisitColumnTiles(const FIntPoint& Column, TFunctionRef<void(const FNavigationCursorTile&)> Visit)
		{
			FNavigationStateWorkCounters& Counters = FNavigationStateModel::GetWorkCounters();
			++Counters.ColumnFocusLookups;
			if (!bVisitedColumn)
			{
				// A single focus lookup can scan without allocating an index.
				bVisitedColumn = true;
				Counters.FocusTileVisits += Mesh.Tiles.Num();
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Entry : Mesh.Tiles)
				{
					if (Entry.Key.X == Column.X && Entry.Key.Y == Column.Y)
					{
						Visit(Entry.Value);
					}
				}
				return;
			}

			if (!TilesByColumn.IsSet())
			{
				TilesByColumn.Emplace();
				Counters.FocusTileVisits += Mesh.Tiles.Num();
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Entry : Mesh.Tiles)
				{
					TilesByColumn->FindOrAdd(FIntPoint(Entry.Key.X, Entry.Key.Y)).Add(&Entry.Value);
				}
			}

			if (const FColumnTiles* const Tiles = TilesByColumn->Find(Column))
			{
				Counters.FocusTileVisits += Tiles->Num();
				for (const FNavigationCursorTile* Tile : *Tiles)
				{
					Visit(*Tile);
				}
			}
		}

	private:
		using FColumnTiles = TArray<const FNavigationCursorTile*, TInlineAllocator<2>>;

		void Scan()
		{
			if (bScanned)
			{
				return;
			}

			bScanned = true;
			FNavigationStateModel::GetWorkCounters().FocusTileVisits += Mesh.Tiles.Num();
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
			{
				if (Tile.Value.HasCurrentPolygons() && Tile.Value.Polygons->FittedBounds.IsValid)
				{
					const FBox& Fitted = Tile.Value.Polygons->FittedBounds;
					PolygonZ.X = FMath::Min(PolygonZ.X, Fitted.Min.Z);
					PolygonZ.Y = FMath::Max(PolygonZ.Y, Fitted.Max.Z);
				}
			}
		}

		const FNavigationCursorMesh& Mesh;
		TOptional<TMap<FIntPoint, FColumnTiles>> TilesByColumn;
		FVector2D PolygonZ = FVector2D(DBL_MAX, -DBL_MAX);
		bool bVisitedColumn = false;
		bool bScanned = false;
	};

	static FBox GetColumnFocusBounds(const FNavigationCursorMesh& Mesh, const FIntPoint& Column, FFocusExtents& Extents)
	{
		FBox Recorded(ForceInit);
		FBox Fitted(ForceInit);
		Extents.VisitColumnTiles(Column, [&Recorded, &Fitted](const FNavigationCursorTile& Tile)
		{
			if (Tile.Bounds.IsValid)
			{
				Recorded += Tile.Bounds;
			}
			if (Tile.HasCurrentPolygons() && Tile.Polygons->FittedBounds.IsValid)
			{
				Fitted += Tile.Polygons->FittedBounds;
			}
		});

		FBox Area = Recorded.IsValid ? Recorded : Fitted;
		if (Mesh.TileGrid.IsSet() && Mesh.TileGrid->IsValid())
		{
			// Recast X is -UE X and Recast Z is -UE Y, as in UNavigationRewindRenderingComponent.
			const FNavigationRecordedTileGrid& Grid = Mesh.TileGrid.GetValue();
			Area = FBox(FVector(-Grid.RecastOrigin.X - (Column.X + 1.) * Grid.TileSize, -Grid.RecastOrigin.Z - (Column.Y + 1.) * Grid.TileSize, 0.),
				FVector(-Grid.RecastOrigin.X - Column.X * Grid.TileSize, -Grid.RecastOrigin.Z - Column.Y * Grid.TileSize, 0.));
		}
		if (!Area.IsValid)
		{
			return FBox(ForceInit);
		}

		// Recorded tile bounds span the whole navigation height, which puts the camera kilometers away.
		FVector2D ZRange(DBL_MAX, -DBL_MAX);
		if (Fitted.IsValid)
		{
			ZRange = FVector2D(Fitted.Min.Z, Fitted.Max.Z);
		}
		else if (Extents.GetPolygonZ().X <= Extents.GetPolygonZ().Y)
		{
			ZRange = Extents.GetPolygonZ();
		}
		else if (Recorded.IsValid)
		{
			ZRange = FVector2D(Recorded.Min.Z, Recorded.Max.Z);
		}
		else
		{
			return FBox(ForceInit);
		}

		return FBox(FVector(Area.Min.X, Area.Min.Y, ZRange.X), FVector(Area.Max.X, Area.Max.Y, ZRange.Y));
	}

	/**
	 * The marked tile nearest to the center of what the request asked for, cut to the request where they overlap. A request
	 * for a whole navmesh marks thousands of tiles, and framing all of them puts the camera kilometers away.
	 */
	static FBox GetRequestFocusBounds(const FNavigationCursorMesh& Mesh, const FNavigationDirtyRequest& Request, FFocusExtents& Extents)
	{
		const FBox Requested = Request.Bounds;
		const FVector2D Center = Requested.IsValid ? FVector2D(Requested.GetCenter()) : FVector2D::ZeroVector;
		const auto GetDistance = [&Center](const FBox& Box)
		{
			return FBox2D(FVector2D(Box.Min), FVector2D(Box.Max)).ComputeSquaredDistanceToPoint(Center);
		};
		FBox Marked(ForceInit);
		double NearestDistance = DBL_MAX;
		if (Request.HasAllMarkedTiles())
		{
			for (const FIntPoint& Column : Request.GetMarkedTiles())
			{
				const FBox ColumnBounds = GetColumnFocusBounds(Mesh, Column, Extents);
				if (ColumnBounds.IsValid && GetDistance(ColumnBounds) < NearestDistance)
				{
					NearestDistance = GetDistance(ColumnBounds);
					Marked = ColumnBounds;
				}
			}
		}
		else
		{
			// Without a tile list, the nearest recorded tile under the request stands for the marked ones.
			TOptional<FIntPoint> Nearest;
			FNavigationStateModel::GetWorkCounters().FocusTileVisits += Mesh.Tiles.Num();
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
			{
				if (Request.MarksTile(Tile.Key, Tile.Value.Bounds) && GetDistance(Tile.Value.Bounds) < NearestDistance)
				{
					NearestDistance = GetDistance(Tile.Value.Bounds);
					Nearest = FIntPoint(Tile.Key.X, Tile.Key.Y);
				}
			}
			if (Nearest.IsSet())
			{
				Marked = GetColumnFocusBounds(Mesh, Nearest.GetValue(), Extents);
			}
		}

		if (!Marked.IsValid)
		{
			return Requested;
		}
		return Requested.IsValid && Requested.Intersect(Marked) ? Requested.Overlap(Marked) : Marked;
	}
}

void FNavigationDirtyRequest::SetMarkedTiles(TArray<FIntPoint> InMarkedTiles)
{
	MarkedTiles = MoveTemp(InMarkedTiles);
	MarkedColumnLookup.Reset();
	if (MarkedTiles.Num() > MaxLinearMarkedColumns)
	{
		MarkedColumnLookup.Append(MarkedTiles);
	}
}

void FNavigationDirtyRequest::AppendMarkedTiles(TConstArrayView<FIntPoint> Columns)
{
	for (const FIntPoint& Column : Columns)
	{
		if (HasMarkedColumn(Column))
		{
			continue;
		}

		MarkedTiles.Add(Column);
		if (!MarkedColumnLookup.IsEmpty())
		{
			MarkedColumnLookup.Add(Column);
		}
		else if (MarkedTiles.Num() > MaxLinearMarkedColumns)
		{
			MarkedColumnLookup.Append(MarkedTiles);
		}
	}
}

bool FNavigationDirtyRequest::HasMarkedColumn(const FIntPoint& Column) const
{
	FNavigationStateWorkCounters& Counters = FNavigationStateModel::GetWorkCounters();
	if (!MarkedColumnLookup.IsEmpty())
	{
		++Counters.MarkedColumnChecks;
		return MarkedColumnLookup.Contains(Column);
	}

	Counters.MarkedColumnChecks += MarkedTiles.Num();
	return MarkedTiles.Contains(Column);
}

bool FNavigationDirtyRequest::HasAllMarkedTiles() const
{
	return MarkedTiles.Num() == TileMarks;
}

bool FNavigationDirtyRequest::MarksTile(const FNavigationTileKey& Tile, const FBox& TileBounds) const
{
	if (HasMarkedColumn(FIntPoint(Tile.X, Tile.Y)))
	{
		return true;
	}

	return !HasAllMarkedTiles() && TileBounds.IsValid && Bounds.IsValid && Bounds.IntersectXY(TileBounds);
}

int32 FNavigationDirtyRequest::GetExpectedRebuiltTiles() const
{
	// Each dirty area records unique tile coordinates, even when the stored list is capped.
	return HasAllMarkedTiles() ? MarkedTiles.Num() : TileMarks;
}

void FNavigationDirtyTotals::Add(const FNavigationDirtyRequest& Request)
{
	++Requests;
	if (Request.Time >= LastTime)
	{
		LastTime = Request.Time;
		LastSourcePath = Request.SourcePath;
		bLastSourceSpawnedAtRuntime = Request.bSpawnedAtRuntime;
		LastCompletedTime = Request.CompletedTime;
		bLastProgressRetained = true;
		LastBounds = Request.Bounds;
		LastFlags = Request.Flags;
		LastTiles = Request.GetExpectedRebuiltTiles();
	}
}

void FNavigationDirtyTotals::Add(const FNavigationDirtyTotals& Other)
{
	Requests += Other.Requests;
	if (Other.Requests > 0 && Other.LastTime >= LastTime)
	{
		LastTime = Other.LastTime;
		LastSourcePath = Other.LastSourcePath;
		bLastSourceSpawnedAtRuntime = Other.bLastSourceSpawnedAtRuntime;
		LastCompletedTime = Other.LastCompletedTime;
		LastBounds = Other.LastBounds;
		LastFlags = Other.LastFlags;
		LastTiles = Other.LastTiles;
		LastWaitingTiles = Other.LastWaitingTiles;
		bLastProgressRetained = Other.bLastProgressRetained;
	}
}

ENavigationRecordKind FNavigationStateModel::GetKind(const FString& Row)
{
	int32 Colon = INDEX_NONE;
	if (Row.FindChar(TEXT(':'), Colon))
	{
		const FName Kind(Row.Left(Colon));
		for (int32 KindIndex = 0; KindIndex < UE_ARRAY_COUNT(UE::Navigation::Rewind::KindNames); ++KindIndex)
		{
			if (Kind == FName(UE::Navigation::Rewind::KindNames[KindIndex]))
			{
				return static_cast<ENavigationRecordKind>(KindIndex);
			}
		}
	}

	return ENavigationRecordKind::Unknown;
}

FName FNavigationStateModel::GetKindName(ENavigationRecordKind Kind)
{
	const int32 Index = static_cast<int32>(Kind);
	return Index < UE_ARRAY_COUNT(UE::Navigation::Rewind::KindNames) ?
		FName(UE::Navigation::Rewind::KindNames[Index]) : NAME_None;
}

FColor FNavigationStateModel::GetSourceColor(const FString& Source)
{
	static const FColor Palette[] =
	{
		FColor(77, 191, 255), FColor(197, 139, 255), FColor(255, 177, 77),
		FColor(74, 215, 166), FColor(255, 119, 154), FColor(213, 209, 94)
	};
	return Palette[GetTypeHash(Source) % UE_ARRAY_COUNT(Palette)];
}

FString FNavigationStateModel::GetIssueTitle(const FString& Rule)
{
	static const TCHAR* const Titles[][2] =
	{
		{TEXT("PersistentSource"), TEXT("Keeps dirtying navigation")},
		{TEXT("GrowingQueue"), TEXT("Rebuild queue growing")},
		{TEXT("SlowTile"), TEXT("Slow tile update")},
		{TEXT("LargeDirtyArea"), TEXT("Large dirty area")}
	};
	for (const TCHAR* const* Title : Titles)
	{
		if (Rule == Title[0])
		{
			return Title[1];
		}
	}

	return Rule.IsEmpty() ? FString(TEXT("Issue")) : Rule;
}

FString FNavigationStateModel::FormatTimeFromCursor(double CursorTime, double Time)
{
	const double Delta = CursorTime - Time;
	if (FMath::Abs(Delta) < 0.05)
	{
		return TEXT("0.0 s ago");
	}

	return Delta < 0. ? FString::Printf(TEXT("in %.1f s"), -Delta) : FString::Printf(TEXT("%.1f s ago"), Delta);
}

FString FNavigationStateModel::FormatFoldedHistory(double FoldedBefore)
{
	return FString::Printf(TEXT("History before %.2f s was folded to save memory"), FoldedBefore);
}

bool FNavigationStateModel::DecodeRow(uint64 NavDataId, double Time,
	const FString& Row, FNavigationStateEvent& OutEvent)
{
	OutEvent = FNavigationStateEvent();
	OutEvent.NavDataId = NavDataId;
	OutEvent.Time = Time;
	OutEvent.Kind = GetKind(Row);
	if (OutEvent.Kind == ENavigationRecordKind::Unknown)
	{
		return false;
	}

	const TMap<FName, FString> Fields = UE::Navigation::Rewind::ReadFields(Row);
	OutEvent.Source = Fields.FindRef("source");
	OutEvent.SourcePath = Fields.FindRef("source_path");
	OutEvent.bSpawnedAtRuntime = Fields.FindRef("spawned") == TEXT("1");
	LexTryParseString(OutEvent.TileMarks, *Fields.FindRef("tile_marks"));
	LexTryParseString(OutEvent.BuildMilliseconds, *Fields.FindRef("build_ms"));
	LexTryParseString(OutEvent.PendingCount, *Fields.FindRef("pending"));
	LexTryParseString(OutEvent.RunningCount, *Fields.FindRef("running"));
	if (OutEvent.Kind != ENavigationRecordKind::Tiles || Fields.FindRef("z_known") == TEXT("1"))
	{
		OutEvent.Bounds = UE::Navigation::Rewind::ReadBounds(Fields);
	}

	TArray<double> Values;
	if (UE::Navigation::Rewind::ReadNumbers(Fields.Find("color"), 4, Values))
	{
		OutEvent.Color = FColor(
			static_cast<uint8>(FMath::Clamp(Values[0], 0., 255.)),
			static_cast<uint8>(FMath::Clamp(Values[1], 0., 255.)),
			static_cast<uint8>(FMath::Clamp(Values[2], 0., 255.)),
			static_cast<uint8>(FMath::Clamp(Values[3], 0., 255.)));
		OutEvent.bHasColor = true;
	}

	if (OutEvent.Kind == ENavigationRecordKind::Tiles)
	{
		OutEvent.bClearBounds = Fields.FindRef("z_known") != TEXT("1");
		const FString* const X = Fields.Find("x");
		const FString* const Y = Fields.Find("y");
		const FString* const Layer = Fields.Find("layer");
		const FString* const State = Fields.Find("state");
		if (!X || !Y || !Layer || !State || !LexTryParseString(OutEvent.Tile.X, **X)
			|| !LexTryParseString(OutEvent.Tile.Y, **Y) || !LexTryParseString(OutEvent.Tile.Layer, **Layer))
		{
			return false;
		}

		const FName StateName(**State);
		const FName States[] = {"Dirty", "Queued", "Running", "Rebuilt", "Removed", "Idle"};
		bool bKnownState = false;
		for (int32 StateIndex = 0; StateIndex < UE_ARRAY_COUNT(States); ++StateIndex)
		{
			if (StateName == States[StateIndex])
			{
				OutEvent.TileState = static_cast<ENavigationTileState>(StateIndex);
				bKnownState = true;
				break;
			}
		}

		if (!bKnownState)
		{
			return false;
		}

		OutEvent.bQueuedByInvoker = OutEvent.TileState == ENavigationTileState::Queued && Fields.FindRef("invoker") == TEXT("1");
		OutEvent.bRunningBuildCancelled = OutEvent.TileState == ENavigationTileState::Queued
			&& Fields.FindRef("cancelled") == TEXT("1");
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Dirty || OutEvent.Kind == ENavigationRecordKind::DirtyMarks)
	{
		LexTryParseString(OutEvent.DirtySequence, *Fields.FindRef("sequence"));
		int32 Flags = 0;
		LexTryParseString(Flags, *Fields.FindRef("flags"));
		OutEvent.DirtyFlags = static_cast<ENavigationDirtyFlag>(static_cast<uint8>(Flags));
		OutEvent.bSpawnedAtRuntime = Fields.FindRef("spawned") == TEXT("1");
		UE::Navigation::Rewind::ReadIndexedList(Fields.FindRef("marked_tiles"), [&OutEvent](int32 X, FString&& YText)
		{
			int32 Y = 0;
			if (LexTryParseString(Y, *YText))
			{
				OutEvent.MarkedTiles.AddUnique(FIntPoint(X, Y));
			}
		});
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Lifecycle)
	{
		OutEvent.bRemoved = FName(*Fields.FindRef("state")) == FName("Removed");
		OutEvent.bReset = OutEvent.bRemoved;
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Baseline)
	{
		OutEvent.bReset = FName(*Fields.FindRef("state")) == FName("Begin");
		LexTryParseString(OutEvent.SnapshotOmitted, *Fields.FindRef("omitted"));
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Issue)
	{
		OutEvent.IssueKey = Fields.FindRef("id");
		OutEvent.Detail = Fields.FindRef("message");
		OutEvent.Rule = Fields.FindRef("rule");
		OutEvent.Fix = Fields.FindRef("fix");
		OutEvent.bIssueRaised = Fields.FindRef("active") == TEXT("1");
		FIntPoint IssueTile;
		if (Fields.Contains("tile_x") && Fields.Contains("tile_y") && LexTryParseString(IssueTile.X, *Fields.FindRef("tile_x"))
			&& LexTryParseString(IssueTile.Y, *Fields.FindRef("tile_y")))
		{
			OutEvent.IssueTile = IssueTile;
		}
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Info)
	{
		const FName GridKeys[] = {"recast_origin_x", "recast_origin_y", "recast_origin_z", "tile_size"};
		Values.Reset();
		for (FName Key : GridKeys)
		{
			const FString* const Text = Fields.Find(Key);
			double Value = 0.;
			if (!UE::Navigation::Rewind::ReadGridNumber(Text, Value))
			{
				break;
			}

			Values.Add(Value);
		}

		if (Values.Num() == UE_ARRAY_COUNT(GridKeys) && Values[3] > 0.)
		{
			OutEvent.TileGrid = FNavigationRecordedTileGrid{
				FVector(Values[0], Values[1], Values[2]), Values[3]};
		}

		OutEvent.AgentName = Fields.FindRef("agent");
		LexTryParseString(OutEvent.AgentRadius, *Fields.FindRef("agent_radius"));
		LexTryParseString(OutEvent.AgentHeight, *Fields.FindRef("agent_height"));
		LexTryParseString(OutEvent.AgentStepHeight, *Fields.FindRef("step"));
		OutEvent.NavDataClass = Fields.FindRef("class");
		LexTryParseString(OutEvent.CellSize, *Fields.FindRef("cell_size"));
		LexTryParseString(OutEvent.CellHeight, *Fields.FindRef("cell_height"));
		LexTryParseString(OutEvent.ActiveTiles, *Fields.FindRef("active_tiles"));
		UE::Navigation::Rewind::ReadIndexedList(Fields.FindRef("areas"), [&OutEvent](int32 Id, FString&& Text)
		{
			if (Id < 0 || Id > MAX_uint8)
			{
				return;
			}

			// Each area is "Id:ClassPath:AgentBits"; class paths may contain ':' themselves.
			FString ClassPath;
			FString BitsText;
			uint32 AgentBits = 0;
			if (Text.Split(TEXT(":"), &ClassPath, &BitsText, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
				&& LexTryParseString(AgentBits, *BitsText))
			{
				OutEvent.AreaSupportedAgents.Add(static_cast<uint8>(Id), AgentBits & FNavAgentSelector::AllAgentsMask);
				Text = MoveTemp(ClassPath);
			}

			OutEvent.AreaClasses.Add(static_cast<uint8>(Id), MoveTemp(Text));
		});
		UE::Navigation::Rewind::ReadIndexedList(Fields.FindRef("agents"), [&OutEvent](int32 Index, FString&& Name)
		{
			if (Index >= 0 && Index < FNavAgentSelector::AgentsMaxCount)
			{
				if (Index >= OutEvent.AgentNames.Num())
				{
					OutEvent.AgentNames.SetNum(Index + 1);
				}

				OutEvent.AgentNames[Index] = MoveTemp(Name);
			}
		});
		if (!Fields.Contains("agent_index") || !LexTryParseString(OutEvent.AgentIndex, *Fields.FindRef("agent_index")))
		{
			OutEvent.AgentIndex = INDEX_NONE;
		}
		for (const TPair<FName, FString>& Field : Fields)
		{
			const FString Name = Field.Key.ToString();
			double Value = 0.;
			if ((Name.Contains(TEXT(".")) || Field.Key == UE::Navigation::Rewind::SlowBuildSetting)
				&& LexTryParseString(Value, *Field.Value) && FMath::IsFinite(Value))
			{
				OutEvent.Settings.Add(Field.Key, Value);
			}
		}
	}

	return true;
}

/**
 * Orders events of one timestamp. Channels can arrive in either order; a baseline must precede its same-tick tile
 * snapshots, and snapshots follow same-tick state rows so the newest polygons win.
 */
static int32 GetStateEventTieOrder(const FNavigationStateEvent& Event)
{
	if (Event.Kind == ENavigationRecordKind::Baseline && Event.bReset)
	{
		return 0;
	}

	if (Event.Kind == ENavigationRecordKind::Dirty)
	{
		return 1;
	}

	if (Event.Kind == ENavigationRecordKind::DirtyMarks)
	{
		return 2;
	}

	return Event.Polygons ? 4 : 3;
}

void FNavigationStateModel::Append(FNavigationStateEvent Event)
{
	const double* const MeshCut = TrimmedByNavData.Find(Event.NavDataId);
	if (!FMath::IsFinite(Event.Time) || Event.Time < FMath::Max(TrimmedBefore, MeshCut ? *MeshCut : -DBL_MAX))
	{
		return;
	}

	// Delayed trace chunks can insert a delta before any cached state.
	Keyframes.RemoveAll([Time = Event.Time](const FKeyframe& Keyframe)
	{
		return Keyframe.State.Time >= Time;
	});
	TrimmedByNavData.FindOrAdd(Event.NavDataId, -DBL_MAX);
	// A live recording appends in time order, which keeps the array sorted without another sort.
	const bool bOrderedAppend = Events.IsEmpty() || Events.Last().Time < Event.Time
		|| (Events.Last().Time == Event.Time && GetStateEventTieOrder(Events.Last()) <= GetStateEventTieOrder(Event));
	Events.Add(MoveTemp(Event));
	bNeedsSort |= !bOrderedAppend;
	if (!bOrderedAppend)
	{
		++ReplayCounters.OutOfOrderAppends;
		++StructureRevision;
	}

	++Revision;
}

void FNavigationStateModel::Reset()
{
	Events.Reset();
	Keyframes.Reset();
	DirtyRequestReplays.Reset();
	BaseState = FNavigationCursorState();
	FoldedPolygonSnapshots.Reset();
	TrimmedBefore = -DBL_MAX;
	TrimmedByNavData.Reset();
	KeyframeSpacing = 0.;
	CachedInterval = 0.;
	bNeedsSort = false;
	LastReplayCount = 0;
	++StructureRevision;
	++Revision;
}

int64 FNavigationStateMemoryStats::GetPathfindingRecordBytes(const UE::Navigation::FPathfindingRecord& Record)
{
	return sizeof(UE::Navigation::FPathfindingRecord) + Record.Points.GetAllocatedSize()
		+ Record.CallerResultLabel.GetAllocatedSize() + Record.Diagnostics.Corridor.GetAllocatedSize()
		+ Record.Diagnostics.CorridorAreas.GetAllocatedSize() + Record.Diagnostics.CorridorFlags.GetAllocatedSize()
		+ Record.Diagnostics.CorridorCosts.GetAllocatedSize();
}

int64 FNavigationStateMemoryStats::GetPolygonPayloadBytes(const FNavigationTilePolygons& Payload)
{
	return sizeof(FNavigationTilePolygons) + Payload.Vertices.GetAllocatedSize()
		+ Payload.TriangleIndices.GetAllocatedSize() + Payload.OutlineIndices.GetAllocatedSize()
		+ Payload.ConnectedEdgeIndices.GetAllocatedSize() + Payload.BoundaryEdgeIndices.GetAllocatedSize()
		+ Payload.Areas.GetAllocatedSize() + Payload.TrianglePolygons.GetAllocatedSize()
		+ Payload.Centers.GetAllocatedSize() + Payload.Flags.GetAllocatedSize() + Payload.Links.GetAllocatedSize();
}

int64 FNavigationStateEvent::GetAllocatedSize() const
{
	int64 Bytes = IssueKey.GetAllocatedSize() + Detail.GetAllocatedSize() + Source.GetAllocatedSize()
		+ SourcePath.GetAllocatedSize() + Rule.GetAllocatedSize() + Fix.GetAllocatedSize() + AgentName.GetAllocatedSize()
		+ NavDataClass.GetAllocatedSize() + AreaClasses.GetAllocatedSize() + AgentNames.GetAllocatedSize()
		+ AreaSupportedAgents.GetAllocatedSize() + MarkedTiles.GetAllocatedSize() + ViewerSource.DisplayName.GetAllocatedSize()
		+ Settings.GetAllocatedSize() + Message.GetAllocatedSize() + Metrics.GetAllocatedSize();
	for (const TPair<uint8, FString>& Area : AreaClasses)
	{
		Bytes += Area.Value.GetAllocatedSize();
	}
	for (const FString& Name : AgentNames)
	{
		Bytes += Name.GetAllocatedSize();
	}
	return Bytes;
}

FNavigationStateMemoryStats FNavigationStateModel::GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads SharedPayloads) const
{
	FNavigationStateMemoryStats Stats;
	TSet<const FNavigationTilePolygons*> Payloads;
	const auto CountPolygons = [&Stats, &Payloads, SharedPayloads](const TSharedPtr<const FNavigationTilePolygons>& Polygons)
	{
		if (SharedPayloads == FNavigationStateMemoryStats::ESharedPayloads::Exclude || !Polygons || Payloads.Contains(Polygons.Get()))
		{
			return;
		}

		Payloads.Add(Polygons.Get());
		++Stats.PolygonPayloadCount;
		Stats.PolygonPayloadBytes += FNavigationStateMemoryStats::GetPolygonPayloadBytes(*Polygons);
	};

	Stats.EventCount = Events.Num();
	Stats.EventStructBytes = Events.GetAllocatedSize();
	for (const FNavigationStateEvent& Event : Events)
	{
		const int64 MessageBytes = Event.Message.GetAllocatedSize();
		Stats.EventHeapBytes += Event.GetAllocatedSize() - MessageBytes;
		Stats.MessageBytes += MessageBytes;
		CountPolygons(Event.Polygons);
		if (SharedPayloads == FNavigationStateMemoryStats::ESharedPayloads::Include && Event.Pathfinding)
		{
			++Stats.PathfindingRecordCount;
			Stats.PathfindingRecordBytes += FNavigationStateMemoryStats::GetPathfindingRecordBytes(*Event.Pathfinding);
		}
	}

	Stats.KeyframeCount = Keyframes.Num();
	Stats.KeyframeBytes = Keyframes.GetAllocatedSize();
	for (const FKeyframe& Keyframe : Keyframes)
	{
		Stats.KeyframeBytes += Keyframe.State.Meshes.GetAllocatedSize();
		for (const TPair<uint64, FNavigationCursorMesh>& Mesh : Keyframe.State.Meshes)
		{
			Stats.KeyframeTileCount += Mesh.Value.Tiles.Num();
			Stats.KeyframeBytes += Mesh.Value.Tiles.GetAllocatedSize() + Mesh.Value.DirtyRequests.GetAllocatedSize()
				+ Mesh.Value.Issues.GetAllocatedSize() + Mesh.Value.IssueDetails.GetAllocatedSize()
				+ Mesh.Value.FoldedDirtySources.GetAllocatedSize();
			for (const FNavigationDirtyRequest& Request : Mesh.Value.DirtyRequests)
			{
				Stats.KeyframeBytes += Request.GetMarkedColumnLookupAllocatedSize();
			}
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Value.Tiles)
			{
				Stats.KeyframeBytes += Tile.Value.RecentBuildMilliseconds.GetAllocatedSize();
				CountPolygons(Tile.Value.Polygons);
			}
		}
	}

	return Stats;
}

bool FNavigationStateModel::AdvanceState(FNavigationCursorState& InOutState,
	FNavigationStateReplayPosition& InOutPosition, double Time)
{
	if (InOutPosition.StructureRevision != StructureRevision || Time < InOutPosition.Time || bNeedsSort)
	{
		return false;
	}

	LastReplayCount = 0;
	while (Events.IsValidIndex(InOutPosition.NextEvent) && Events[InOutPosition.NextEvent].Time <= Time)
	{
		const FNavigationStateEvent& Event = Events[InOutPosition.NextEvent++];
		Apply(Event, InOutState);
		InOutState.Time = Event.Time;
		++LastReplayCount;
	}

	InOutState.Time = Time;
	InOutPosition.Time = Time;
	return true;
}

const FNavigationCursorState& FNavigationViewportStateCache::ReadAt(FNavigationStateModel& Model,
	uint64 SessionGeneration, double Time, double KeyframeInterval)
{
	const uint64 Revision = Model.GetRevision();
	if (CachedModel == &Model && CachedGeneration == SessionGeneration
		&& CachedInterval == KeyframeInterval && (CachedRevision != Revision || CachedTime != Time)
		&& Model.AdvanceState(State, Position, Time))
	{
		// A live recording only appends, so the cached replay continues with the new events.
		CachedRevision = Revision;
		CachedTime = Time;
		return State;
	}

	if (CachedModel != &Model || CachedGeneration != SessionGeneration || CachedRevision != Revision
		|| CachedTime != Time || CachedInterval != KeyframeInterval)
	{
		Model.ReadAt(Time, KeyframeInterval, State, &Position);
		CachedModel = &Model;
		CachedGeneration = SessionGeneration;
		CachedRevision = Revision;
		CachedTime = Time;
		CachedInterval = KeyframeInterval;
	}

	return State;
}

void FNavigationStateModel::SortEvents()
{
	if (!bNeedsSort)
	{
		return;
	}

	Algo::StableSort(Events, [](const FNavigationStateEvent& Left, const FNavigationStateEvent& Right)
	{
		if (Left.Time != Right.Time)
		{
			return Left.Time < Right.Time;
		}

		return GetStateEventTieOrder(Left) < GetStateEventTieOrder(Right);
	});
	bNeedsSort = false;
	++ReplayCounters.Sorts;
	++StructureRevision;
}

FNavigationStateWorkCounters& FNavigationStateModel::GetWorkCounters()
{
	static FNavigationStateWorkCounters Counters;
	return Counters;
}

void FNavigationStateModel::ShrinkEventsAfterFold()
{
	// A fold removes a large batch, and an event is hundreds of bytes, so the freed capacity would otherwise stay held.
	if (Events.GetSlack() > Events.Num())
	{
		Events.Shrink();
	}
}

void FNavigationStateModel::FoldBefore(double Time)
{
	if (Time <= TrimmedBefore)
	{
		return;
	}
	SortEvents();
	int32 Folded = 0;
	while (Events.IsValidIndex(Folded) && Events[Folded].Time < Time)
	{
		const FNavigationStateEvent& Event = Events[Folded++];
		if (Event.Polygons)
		{
			++FoldedPolygonSnapshots.FindOrAdd(Event.NavDataId);
		}

		++GetWorkCounters().FoldedEvents;
		Apply(Event, BaseState);
		BaseState.Time = Event.Time;
	}

	FFoldRemap Remap;
	Remap.OldToNew.SetNumUninitialized(Events.Num() + 1);
	for (int32 Index = 0; Index < Remap.OldToNew.Num(); ++Index)
	{
		Remap.OldToNew[Index] = FMath::Max(0, Index - Folded);
	}
	Remap.LastRemovedAny = Folded - 1;
	Remap.bPrefix = true;
	TrimmedBefore = Time;
	Events.RemoveAt(0, Folded);
	ShrinkEventsAfterFold();
	const auto FoldState = [Time](FNavigationCursorState& State)
	{
		++GetWorkCounters().FoldedStates;
		for (TPair<uint64, FNavigationCursorMesh>& Entry : State.Meshes)
		{
			Entry.Value.FoldDirtyRequestsBefore(Time);
		}
	};
	FoldState(BaseState);
	const uint64 PreviousStructureRevision = StructureRevision++;
	// Every mesh lost the same prefix, so a cache that had read past it stays valid.
	RemapCachesAfterFold(Remap, FoldState, [Time](uint64) { return Time; }, PreviousStructureRevision);
	++Revision;
}

void FNavigationStateModel::FoldBefore(const TMap<uint64, double>& Cuts)
{
	bool bChanged = false;
	for (const TPair<uint64, double>& Cut : Cuts)
	{
		double& Previous = TrimmedByNavData.FindOrAdd(Cut.Key, -DBL_MAX);
		bChanged |= Cut.Value > Previous;
		Previous = FMath::Max(Previous, Cut.Value);
	}
	if (!bChanged)
	{
		return;
	}
	SortEvents();
	// Compacts the events in place and records where each one went, so cached positions can follow.
	FFoldRemap Remap;
	const int32 OldCount = Events.Num();
	Remap.OldToNew.SetNumUninitialized(OldCount + 1);
	int32 Kept = 0;
	for (int32 Index = 0; Index < OldCount; ++Index)
	{
		Remap.OldToNew[Index] = Kept;
		FNavigationStateEvent& Event = Events[Index];
		const double* const Cut = TrimmedByNavData.Find(Event.NavDataId);
		if (Cut && Event.Time < FMath::Max(TrimmedBefore, *Cut))
		{
			if (Event.Polygons)
			{
				++FoldedPolygonSnapshots.FindOrAdd(Event.NavDataId);
			}
			++GetWorkCounters().FoldedEvents;
			Apply(Event, BaseState);
			Remap.LastRemovedByMesh.FindOrAdd(Event.NavDataId) = Index;
			Remap.LastRemovedAny = Index;
			continue;
		}
		if (Kept != Index)
		{
			Events[Kept] = MoveTemp(Event);
		}
		++Kept;
	}
	Remap.OldToNew[OldCount] = Kept;
	Events.RemoveAt(Kept, OldCount - Kept);
	ShrinkEventsAfterFold();
	const auto GetMeshCut = [this](uint64 NavDataId)
	{
		const double* const Cut = TrimmedByNavData.Find(NavDataId);
		return Cut ? FMath::Max(TrimmedBefore, *Cut) : -DBL_MAX;
	};
	const auto FoldState = [&GetMeshCut](FNavigationCursorState& State)
	{
		++GetWorkCounters().FoldedStates;
		for (TPair<uint64, FNavigationCursorMesh>& Mesh : State.Meshes)
		{
			const double Cut = GetMeshCut(Mesh.Key);
			if (Cut > -DBL_MAX)
			{
				Mesh.Value.FoldDirtyRequestsBefore(Cut);
			}
		}
	};
	FoldState(BaseState);
	const uint64 PreviousStructureRevision = StructureRevision++;
	RemapCachesAfterFold(Remap, FoldState, GetMeshCut, PreviousStructureRevision);
	++Revision;
}

void FNavigationStateModel::RemapCachesAfterFold(const FFoldRemap& Remap,
	TFunctionRef<void(FNavigationCursorState&)> FoldState, TFunctionRef<double(uint64)> GetMeshCut,
	uint64 PreviousStructureRevision)
{
	// A keyframe is exact for the deltas before its offset, so it survives when it had applied every removed event.
	Keyframes.RemoveAll([&Remap](const FKeyframe& Keyframe)
	{
		return Keyframe.NextEvent <= Remap.LastRemovedAny || Remap.OldToNew[Keyframe.NextEvent] == 0;
	});
	for (FKeyframe& Keyframe : Keyframes)
	{
		Keyframe.NextEvent = Remap.OldToNew[Keyframe.NextEvent];
		FoldState(Keyframe.State);
	}

	for (auto Replay = DirtyRequestReplays.CreateIterator(); Replay; ++Replay)
	{
		FDirtyRequestReplay& Cached = Replay.Value();
		int32 LastRemoved = Remap.bPrefix ? Remap.LastRemovedAny : INDEX_NONE;
		if (const int32* const Removed = Remap.LastRemovedByMesh.Find(Replay.Key()))
		{
			LastRemoved = *Removed;
		}
		if (Cached.StructureRevision != PreviousStructureRevision || Cached.NextEvent <= LastRemoved
			|| !Remap.OldToNew.IsValidIndex(Cached.NextEvent))
		{
			Replay.RemoveCurrent();
			continue;
		}

		Cached.NextEvent = Remap.OldToNew[Cached.NextEvent];
		Cached.StructureRevision = StructureRevision;
		FoldState(Cached.State);
		// A fresh replay folds these requests out of the base state, so it never closes them again.
		const double Cut = GetMeshCut(Replay.Key());
		Cached.Closed.RemoveAll([Cut](const FNavigationDirtyRequest& Request)
		{
			return Request.CompletedTime >= 0. && Request.CompletedTime < Cut;
		});
	}
}

void FNavigationStateModel::Apply(const FNavigationStateEvent& Event, FNavigationCursorState& State) const
{
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(Event.NavDataId);
	if (Event.bReset)
	{
		Mesh.Tiles.Reset();
		Mesh.Issues.Reset();
		Mesh.IssueDetails.Reset();
		Mesh.DirtyRequests.Reset();
		Mesh.FoldedDirtySources.Reset();
		Mesh.ViewerWindows.Reset();
		Mesh.ViewerSources.Reset();
		Mesh.TileGrid.Reset();
	}

	if (Event.Kind == ENavigationRecordKind::Lifecycle || Event.Kind == ENavigationRecordKind::Baseline)
	{
		Mesh.bRemoved = Event.bRemoved;
		Mesh.RemovedTime = Event.bRemoved ? Event.Time : -1.;
	}
	if (Event.Kind == ENavigationRecordKind::Info && !Event.AgentName.IsEmpty())
	{
		Mesh.AgentName = Event.AgentName;
		Mesh.AgentRadius = Event.AgentRadius;
		Mesh.AgentHeight = Event.AgentHeight;
		Mesh.AgentStepHeight = Event.AgentStepHeight;
		Mesh.NavDataClass = Event.NavDataClass;
		Mesh.CellSize = Event.CellSize;
		Mesh.CellHeight = Event.CellHeight;
		Mesh.AreaClasses = Event.AreaClasses;
		Mesh.AgentNames = Event.AgentNames;
		Mesh.AgentIndex = Event.AgentIndex;
		Mesh.AreaSupportedAgents = Event.AreaSupportedAgents;
	}
	if (Event.Kind == ENavigationRecordKind::Info)
	{
		// ChannelSettings uses NavDataId 0; every mesh-scoped Info row replaces the complete recorded grid.
		Mesh.TileGrid = Event.TileGrid;
	}

	if (Event.Kind == ENavigationRecordKind::ViewerWindow)
	{
		using FWindowMap = TMap<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>;
		const FWindowMap OldWindows = Mesh.ViewerWindows;
		const auto InWindows = [](const FWindowMap& Windows, const FNavigationTileKey& Tile)
		{
			for (const TPair<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>& Window : Windows)
			{
				if (Tile.X >= Window.Value.Key.X && Tile.X <= Window.Value.Value.X
					&& Tile.Y >= Window.Value.Key.Y && Tile.Y <= Window.Value.Value.Y)
				{
					return true;
				}
			}
			return false;
		};
		// Visits the tiles inside the windows, possibly more than once. A window covers a few tiles while a navmesh
		// can hold tens of thousands, and this runs for every window event, so the window is probed unless the mesh is smaller.
		const auto VisitWindowTiles = [&Mesh, &InWindows](const FWindowMap& Windows,
			TFunctionRef<void(const FNavigationTileKey&, FNavigationCursorTile&)> Visit)
		{
			const int64 Layers = static_cast<int64>(Mesh.MaxTileLayer) - Mesh.MinTileLayer + 1;
			int64 RemainingProbes = Mesh.Tiles.Num();
			for (const TPair<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>& Window : Windows)
			{
				const int64 Width = static_cast<int64>(Window.Value.Value.X) - Window.Value.Key.X + 1;
				const int64 Height = static_cast<int64>(Window.Value.Value.Y) - Window.Value.Key.Y + 1;
				if (Width <= 0 || Height <= 0 || Layers <= 0)
				{
					continue;
				}
				if (Width > RemainingProbes / Height / Layers)
				{
					RemainingProbes = -1;
					break;
				}
				RemainingProbes -= Width * Height * Layers;
			}
			if (RemainingProbes < 0)
			{
				for (TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
				{
					if (InWindows(Windows, Tile.Key))
					{
						Visit(Tile.Key, Tile.Value);
					}
				}
				return;
			}

			for (const TPair<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>& Window : Windows)
			{
				for (int64 Y = Window.Value.Key.Y; Y <= Window.Value.Value.Y; ++Y)
				{
					for (int64 X = Window.Value.Key.X; X <= Window.Value.Value.X; ++X)
					{
						for (int64 Layer = Mesh.MinTileLayer; Layer <= Mesh.MaxTileLayer; ++Layer)
						{
							const FNavigationTileKey Key{static_cast<int32>(X), static_cast<int32>(Y), static_cast<int32>(Layer)};
							if (FNavigationCursorTile* const Tile = Mesh.Tiles.Find(Key))
							{
								Visit(Key, *Tile);
							}
						}
					}
				}
			}
		};
		VisitWindowTiles(OldWindows, [](const FNavigationTileKey&, FNavigationCursorTile& Tile)
		{
			Tile.bWasInViewerWindow = true;
		});
		if (Event.bRemoved)
		{
			Mesh.ViewerWindows.Remove(Event.ViewerId);
			Mesh.ViewerSources.Remove(Event.ViewerId);
		}
		else
		{
			Mesh.ViewerWindows.Add(Event.ViewerId, {Event.Tile, Event.WindowMax});
		}
		// Re-entering a window requires a new capture; a tile might have disappeared while nobody observed it.
		TArray<FNavigationTileKey> PreviouslyHidden;
		VisitWindowTiles(Mesh.ViewerWindows, [&OldWindows, &InWindows, &PreviouslyHidden](
			const FNavigationTileKey& Key, FNavigationCursorTile& Tile)
		{
			if (Tile.bWasInViewerWindow && !InWindows(OldWindows, Key))
			{
				PreviouslyHidden.Add(Key);
			}
		});
		for (const FNavigationTileKey& Tile : PreviouslyHidden)
		{
			Mesh.Tiles.FindChecked(Tile).Polygons.Reset();
		}
		VisitWindowTiles(Mesh.ViewerWindows, [](const FNavigationTileKey&, FNavigationCursorTile& Tile)
		{
			Tile.bWasInViewerWindow = true;
		});
	}
	if (Event.Kind == ENavigationRecordKind::ViewerMetadata)
	{
		Mesh.ViewerSources.Add(Event.ViewerId, Event.ViewerSource);
	}

	if (Event.bHasColor)
	{
		Mesh.Color = Event.Color;
	}

	if (!Event.Setting.IsNone())
	{
		Mesh.Settings.Add(Event.Setting, Event.SettingValue);
		Mesh.SettingTimes.Add(Event.Setting, Event.Time);
		Mesh.SettingDefaults.FindOrAdd(Event.Setting, Event.SettingValue);
	}

	for (const TPair<FName, double>& Setting : Event.Settings)
	{
		Mesh.Settings.Add(Setting.Key, Setting.Value);
		Mesh.SettingTimes.Add(Setting.Key, Event.Time);
		Mesh.SettingDefaults.FindOrAdd(Setting.Key, Setting.Value);
	}

	if (Event.Kind == ENavigationRecordKind::Dirty && Event.Bounds.IsValid)
	{
		FNavigationDirtyRequest& Request = Mesh.DirtyRequests.AddDefaulted_GetRef();
		Request.Time = Event.Time;
		Request.Sequence = Event.DirtySequence;
		Request.Source = Event.Source;
		Request.SourcePath = Event.SourcePath;
		Request.Bounds = Event.Bounds;
		Request.Flags = Event.DirtyFlags;
		Request.bSpawnedAtRuntime = Event.bSpawnedAtRuntime;
		Request.TileMarks = Event.TileMarks;
		Request.SetMarkedTiles(Event.MarkedTiles);
		Request.CompletedTime = Event.TileMarks == 0 ? Event.Time : -1.;
		// Without the full tile list, XY overlap also hits tiles the engine skipped (inactive, outside the navigation
		// bounds or the tile limit) and will never rebuild; those tiles become dirty only once they are queued.
		if (Request.HasAllMarkedTiles())
		{
			UE::Navigation::Rewind::VisitMarkedColumnTiles(Mesh, Request,
				[&Request](const FNavigationTileKey&, FNavigationCursorTile& Tile)
				{
					UE::Navigation::Rewind::MarkTileDirty(Tile, Request.Time);
					if (Tile.State == ENavigationTileState::Queued)
					{
						// The recorder writes no Queued row when a request marks a tile that is already queued.
						Tile.LastQueued = Request.Time;
					}
				});
		}

	}

	if (Event.Kind == ENavigationRecordKind::DirtyMarks && Event.DirtySequence != 0)
	{
		FNavigationDirtyRequest* const Request = Mesh.DirtyRequests.FindByPredicate(
			[&Event](const FNavigationDirtyRequest& Candidate)
			{
				return Candidate.Sequence == Event.DirtySequence && Candidate.Time == Event.Time
					&& Candidate.TileMarks == Event.TileMarks;
			});
		if (Request)
		{
			Request->AppendMarkedTiles(Event.MarkedTiles);

			if (Request->HasAllMarkedTiles())
			{
				for (auto Rebuilt = Request->RebuiltTiles.CreateIterator(); Rebuilt; ++Rebuilt)
				{
					if (!Request->HasMarkedColumn(FIntPoint(Rebuilt->X, Rebuilt->Y)))
					{
						Rebuilt.RemoveCurrent();
					}
				}

				UE::Navigation::Rewind::VisitMarkedColumnTiles(Mesh, *Request,
					[Request](const FNavigationTileKey& Key, FNavigationCursorTile& Tile)
					{
						if (!Request->RebuiltTiles.Contains({Key.X, Key.Y, 0}))
						{
							UE::Navigation::Rewind::MarkTileDirty(Tile, Request->Time);
						}
					});
			}
		}
	}

	if (Event.Kind == ENavigationRecordKind::Issue)
	{
		if (Event.bIssueRaised)
		{
			Mesh.Issues.Add(Event.IssueKey, Event.Detail);
			Mesh.IssueDetails.Add(Event.IssueKey, {Event.Time, Event.Detail, Event.Rule,
				Event.Fix, Event.Source, Event.SourcePath, Event.IssueTile, Event.bSpawnedAtRuntime});
		}
		else
		{
			Mesh.Issues.Remove(Event.IssueKey);
			Mesh.IssueDetails.Remove(Event.IssueKey);
		}
	}

	if (Event.Kind != ENavigationRecordKind::Tiles)
	{
		return;
	}

	if (Event.TileState == ENavigationTileState::Removed)
	{
		FNavigationCursorTile* const Removed = Mesh.Tiles.Find(Event.Tile);
		if (!Removed)
		{
			return;
		}

		// Each channel clears only what it owns, so a same-time removal row cannot erase a newer snapshot.
		if (Event.bPolygonChannel)
		{
			Removed->Polygons.Reset();
			Removed->PolygonTime = 0.;
			Removed->bPathPinned = false;
		}
		else
		{
			FNavigationCursorTile Cleared;
			Cleared.Bounds = Removed->Bounds;
			Cleared.Polygons = MoveTemp(Removed->Polygons);
			Cleared.PolygonTime = Removed->PolygonTime;
			Cleared.bPathPinned = Removed->bPathPinned;
			Cleared.LastRebuilt = Removed->LastRebuilt;
			Cleared.bWasInViewerWindow = Removed->bWasInViewerWindow;
			*Removed = MoveTemp(Cleared);
		}

		if (!Removed->bHasState && !Removed->Polygons)
		{
			Mesh.Tiles.Remove(Event.Tile);
		}

		return;
	}

	FNavigationCursorTile& Tile = Mesh.Tiles.FindOrAdd(Event.Tile);
	Mesh.MinTileLayer = FMath::Min(Mesh.MinTileLayer, Event.Tile.Layer);
	Mesh.MaxTileLayer = FMath::Max(Mesh.MaxTileLayer, Event.Tile.Layer);
	if (Event.Polygons)
	{
		Tile.Polygons = Event.Polygons;
		Tile.PolygonTime = Event.Time;
		Tile.bPathPinned = Event.bPathPinned;
	}
	else
	{
		Tile.bHasState = true;
		Tile.State = Event.TileState;
		Tile.StateTime = Event.Time;
		Tile.bQueuedByInvoker = Event.bQueuedByInvoker;
		if (Event.TileState == ENavigationTileState::Queued)
		{
			Tile.bQueued = true;
			Tile.bRunning &= !Event.bRunningBuildCancelled;
		}
		else if (Event.TileState == ENavigationTileState::Running)
		{
			Tile.bQueued = false;
			Tile.bRunning = true;
		}
		else if (Event.TileState == ENavigationTileState::Rebuilt)
		{
			Tile.bQueued &= Tile.bRunning;
			Tile.bRunning = false;
		}
		if (Event.TileState == ENavigationTileState::Queued)
		{
			// The producer emits Queued immediately after Rebuilt; coalescing drops that earlier completion row.
			Tile.LastQueued = Event.Time;
			// A Queued row in the rebuild's own frame means a request still waits, so same-frame completions were early.
			const FIntPoint Column(Event.Tile.X, Event.Tile.Y);
			for (FNavigationDirtyRequest& Request : Mesh.DirtyRequests)
			{
				if (Request.Time == Event.Time && Request.SameFrameRebuiltTiles.Remove(Column) > 0)
				{
					Request.RebuiltTiles.Remove({Column.X, Column.Y, 0});
					if (Request.CompletedTime == Event.Time)
					{
						Request.CompletedTime = -1.;
					}
				}
			}
		}
		if (Event.TileState == ENavigationTileState::Dirty)
		{
			UE::Navigation::Rewind::MarkTileDirty(Tile, Event.Time);
		}
		if (Event.TileState == ENavigationTileState::Rebuilt)
		{
			// The recorder folds a Queued row into a Rebuilt row of the same flush, so a rebuild without a queued
			// row since the last one was queued at its own time.
			if (Tile.LastQueued <= Tile.LastRebuilt)
			{
				Tile.LastQueued = Event.Time;
			}
			UE::Navigation::Rewind::MarkTileDirtyFromRequests(Tile, Event.Tile, Event.Bounds.IsValid ? Event.Bounds : Tile.Bounds,
				Mesh.DirtyRequests, Event.Time);
			Tile.LastRebuilt = Event.Time;
			Tile.BuildMilliseconds = Event.BuildMilliseconds;
			const double BuildStarted = Event.BuildMilliseconds >= 0. ? Event.Time - Event.BuildMilliseconds / 1000. : Event.Time;
			Tile.LastWait = Tile.DirtySince != -DBL_MAX && Tile.DirtySince <= BuildStarted ? Event.Time - Tile.DirtySince : -1.;
			// OnTileBuildFinished emits Queued immediately after Rebuilt when a newer dirty request remains.
			Tile.bDirty = false;
			Tile.DirtySince = -DBL_MAX;
			Mesh.SlowBuilds += FNavigationCursorMesh::IsSlowBuild(Event, Mesh.GetSlowBuildThreshold()) ? 1 : 0;
			if (Event.BuildMilliseconds >= 0.)
			{
				++Tile.Rebuilds;
				Tile.TotalBuildMilliseconds += Event.BuildMilliseconds;
				Tile.MaxBuildMilliseconds = FMath::Max(Tile.MaxBuildMilliseconds, Event.BuildMilliseconds);
				if (Tile.RecentBuildMilliseconds.Num() == FNavigationCursorTile::RecentBuildLimit)
				{
					Tile.RecentBuildMilliseconds.RemoveAt(0);
				}
				Tile.RecentBuildMilliseconds.Add(Event.BuildMilliseconds);
			}
		}
	}

	// Runs before the bounds update: a row with unknown Z clears the drawn box, but the tile still covers the same XY.
	if (Tile.State != ENavigationTileState::Rebuilt)
	{
		UE::Navigation::Rewind::MarkTileDirtyFromRequests(Tile, Event.Tile, Event.Bounds.IsValid ? Event.Bounds : Tile.Bounds,
			Mesh.DirtyRequests, Event.Time);
	}
	if (Event.Bounds.IsValid)
	{
		Tile.Bounds = Event.Bounds;
	}
	else if (Event.bClearBounds && !Tile.Polygons)
	{
		Tile.Bounds = FBox(ForceInit);
	}

	if (!Event.Polygons && Event.TileState == ENavigationTileState::Rebuilt && Event.BuildMilliseconds >= 0.)
	{
		const double BuildStarted = Event.Time - Event.BuildMilliseconds / 1000.;
		for (FNavigationDirtyRequest& Request : Mesh.DirtyRequests)
		{
			// Timestamps are world time, which stays constant within a frame. A request from the rebuild's own frame
			// was marked before the build unless a Queued row for the tile follows; the Queued handling undoes that.
			const bool bSameFrame = Request.Time == Event.Time;
			if (Request.CompletedTime < 0. && (Request.Time <= BuildStarted || bSameFrame)
				&& Request.MarksTile(Event.Tile, Tile.Bounds))
			{
				// Dirty tile marks identify columns; multiple rebuilt layers complete the same mark.
				Request.RebuiltTiles.Add({Event.Tile.X, Event.Tile.Y, 0});
				if (Request.Time > BuildStarted)
				{
					Request.SameFrameRebuiltTiles.AddUnique(FIntPoint(Event.Tile.X, Event.Tile.Y));
				}
				if (Request.HasAllMarkedTiles() && Request.RebuiltTiles.Num() >= Request.GetExpectedRebuiltTiles())
				{
					Request.CompletedTime = Event.Time;
				}
			}
		}
		UE::Navigation::Rewind::MarkTileDirtyFromRequests(Tile, Event.Tile, Tile.Bounds, Mesh.DirtyRequests, Event.Time);
	}
}

void FNavigationStateModel::ReadAt(double Time, double KeyframeInterval,
	FNavigationCursorState& OutState, FNavigationStateReplayPosition* OutPosition)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_ReadAt);
	UE::Navigation::Rewind::Perf::FScope PerfScope(UE::Navigation::Rewind::Perf::ESlot::CursorRead);
	if (OutPosition)
	{
		*OutPosition = FNavigationStateReplayPosition();
	}

	const double Interval = FMath::Max(0.05, KeyframeInterval);
	if (CachedInterval != Interval)
	{
		CachedInterval = Interval;
		KeyframeSpacing = Interval;
		Keyframes.Reset();
	}

	// The base state holds everything up to the fold, so it would show later data at an earlier time.
	LastReplayCount = 0;
	if (Time < TrimmedBefore)
	{
		OutState = FNavigationCursorState();
		OutState.Time = Time;
		OutState.bFolded = true;
		return;
	}

	SortEvents();
	int32 EventIndex = 0;
	// Copy only the nearest keyframe; copying every candidate made each read cost milliseconds.
	const FKeyframe* NearestKeyframe = nullptr;
	for (const FKeyframe& Keyframe : Keyframes)
	{
		if (Keyframe.State.Time <= Time
			&& Keyframe.NextEvent > EventIndex)
		{
			NearestKeyframe = &Keyframe;
			EventIndex = Keyframe.NextEvent;
		}
	}

	OutState = NearestKeyframe ? NearestKeyframe->State : BaseState;

	double LastKeyframeTime = EventIndex == 0 ? -DBL_MAX : OutState.Time;
	while (Events.IsValidIndex(EventIndex) && Events[EventIndex].Time <= Time)
	{
		const FNavigationStateEvent& Event = Events[EventIndex++];
		Apply(Event, OutState);
		OutState.Time = Event.Time;
		++LastReplayCount;
		// Cache only after all deltas at a timestamp, so an exact-time seek is complete.
		if ((!Events.IsValidIndex(EventIndex) || Events[EventIndex].Time > Event.Time)
			&& Event.Time - LastKeyframeTime >= KeyframeSpacing
			&& (Keyframes.IsEmpty() || EventIndex > Keyframes.Last().NextEvent))
		{
			if (Keyframes.Num() >= 128)
			{
				for (int32 Index = Keyframes.Num() - 1; Index >= 0; --Index)
				{
					if ((Index & 1) != 0)
					{
						Keyframes.RemoveAt(Index);
					}
				}
				KeyframeSpacing *= 2.;
			}
			FKeyframe& Keyframe = Keyframes.AddDefaulted_GetRef();
			Keyframe.NextEvent = EventIndex;
			Keyframe.State = OutState;
			LastKeyframeTime = Event.Time;
		}
	}

	OutState.Time = Time;
	++ReplayCounters.ReadAtCalls;
	ReplayCounters.ReadAtFromBase += NearestKeyframe ? 0 : 1;
	ReplayCounters.ReadAtEventsReplayed += LastReplayCount;
	ReplayCounters.ReadAtLong += LastReplayCount > 2000 ? 1 : 0;
	if (OutPosition)
	{
		OutPosition->StructureRevision = StructureRevision;
		OutPosition->NextEvent = EventIndex;
		OutPosition->Time = Time;
	}

	bool bHadFoldedMesh = false;
	for (auto Mesh = OutState.Meshes.CreateIterator(); Mesh; ++Mesh)
	{
		const double* const Cut = TrimmedByNavData.Find(Mesh.Key());
		if (Cut && Time < FMath::Max(TrimmedBefore, *Cut))
		{
			bHadFoldedMesh = true;
			Mesh.RemoveCurrent();
		}
	}

	if (bHadFoldedMesh && OutPosition)
	{
		OutPosition->StructureRevision = MAX_uint64;
	}

	bool bHasNavMeshState = false;
	for (const TPair<uint64, FNavigationCursorMesh>& Mesh : OutState.Meshes)
	{
		bHasNavMeshState |= Mesh.Key != 0;
	}

	OutState.bFolded = bHadFoldedMesh && !bHasNavMeshState;
}

void FNavigationStateModel::GetDirtyRequests(uint64 NavDataId, double Begin, double End,
	TArray<FNavigationDirtyRequest>& OutRequests)
{
	OutRequests.Reset();
	SortEvents();
	for (auto Stale = DirtyRequestReplays.CreateIterator(); Stale; ++Stale)
	{
		if (Stale.Value().StructureRevision != StructureRevision)
		{
			Stale.RemoveCurrent();
		}
	}

	// A read earlier than the cached replay cannot reuse it, and replaying into a scratch copy keeps the live one.
	FDirtyRequestReplay ScratchReplay;
	FDirtyRequestReplay* ReplayPtr = &DirtyRequestReplays.FindOrAdd(NavDataId);
	const bool bNewReplay = ReplayPtr->StructureRevision != StructureRevision;
	if (!bNewReplay && ReplayPtr->NextEvent > 0 && Events[ReplayPtr->NextEvent - 1].Time > End)
	{
		ReplayPtr = &ScratchReplay;
	}
	FDirtyRequestReplay& Replay = *ReplayPtr;
	if (Replay.StructureRevision != StructureRevision)
	{
		Replay = FDirtyRequestReplay();
		Replay.StructureRevision = StructureRevision;
		++DirtyReplayRebuildCount;
		if (const FNavigationCursorMesh* const BaseMesh = BaseState.Meshes.Find(NavDataId))
		{
			Replay.State.Meshes.Add(NavDataId, *BaseMesh);
		}
	}

	AdvanceDirtyRequestReplay(NavDataId, End, Replay);
	for (const FNavigationDirtyRequest& Request : Replay.Closed)
	{
		if (Request.Time <= End && (Request.CompletedTime < 0. || Request.CompletedTime >= Begin))
		{
			OutRequests.Add(Request);
		}
	}

	const FNavigationCursorMesh* const Mesh = Replay.State.Meshes.Find(NavDataId);
	if (!Mesh)
	{
		return;
	}

	for (const FNavigationDirtyRequest& Request : Mesh->DirtyRequests)
	{
		if (Request.Time <= End && (Request.CompletedTime < 0. || Request.CompletedTime >= Begin))
		{
			OutRequests.Add(Request);
		}
	}
}

void FNavigationStateModel::AdvanceDirtyRequestReplay(uint64 NavDataId, double End,
	FDirtyRequestReplay& InOutReplay)
{
	while (Events.IsValidIndex(InOutReplay.NextEvent) && Events[InOutReplay.NextEvent].Time <= End)
	{
		const FNavigationStateEvent& Event = Events[InOutReplay.NextEvent++];
		++DirtyReplayEventsApplied;
		if (Event.NavDataId != NavDataId)
		{
			continue;
		}

		if (Event.bReset)
		{
			const FNavigationCursorMesh* const Mesh = InOutReplay.State.Meshes.Find(NavDataId);
			if (Mesh)
			{
				for (const FNavigationDirtyRequest& Request : Mesh->DirtyRequests)
				{
					FNavigationDirtyRequest& Closed = InOutReplay.Closed.Add_GetRef(Request);
					Closed.CompletedTime = Request.CompletedTime < 0. && Event.Time >= 0. ? Event.Time : Request.CompletedTime;
				}
			}
		}

		Apply(Event, InOutReplay.State);
	}
}

void FNavigationStateModel::GetTileBuilds(uint64 NavDataId, const FNavigationTileKey& Tile,
	double Begin, double End, TArray<FNavigationBuildBar>& OutBars)
{
	OutBars.Reset();
	SortEvents();
	for (const FNavigationStateEvent& Event : Events)
	{
		if (Event.Time > End)
		{
			break;
		}
		if (Event.Time >= Begin && Event.NavDataId == NavDataId && Event.Tile == Tile
			&& Event.Kind == ENavigationRecordKind::Tiles && !Event.bReset && !Event.Polygons
			&& Event.TileState == ENavigationTileState::Rebuilt && Event.BuildMilliseconds >= 0.)
		{
			OutBars.Add({Event.Time, Event.BuildMilliseconds});
		}
	}
}

void FNavigationStateModel::GetBuildBars(uint64 NavDataId, double Begin, double End, TArray<FNavigationBuildBar>& OutBars)
{
	OutBars.Reset();
	SortEvents();
	const FNavigationCursorMesh* const BaseMesh = BaseState.Meshes.Find(NavDataId);
	TOptional<double> Threshold = BaseMesh ? BaseMesh->GetSlowBuildThreshold() : TOptional<double>();
	for (const FNavigationStateEvent& Event : Events)
	{
		if (Event.Time > End)
		{
			break;
		}

		if (Event.NavDataId != NavDataId)
		{
			continue;
		}

		// Follows the setting updates in Apply, so a bar is slow exactly when the cursor state counts it.
		if (Event.Setting == UE::Navigation::Rewind::SlowBuildSetting)
		{
			Threshold = Event.SettingValue;
		}
		if (const double* const Value = Event.Settings.Find(UE::Navigation::Rewind::SlowBuildSetting))
		{
			Threshold = *Value;
		}
		if (Event.Time >= Begin && Event.Kind == ENavigationRecordKind::Tiles && !Event.Polygons
			&& Event.TileState == ENavigationTileState::Rebuilt && Event.BuildMilliseconds >= 0.)
		{
			OutBars.Add({Event.Time, Event.BuildMilliseconds, FNavigationCursorMesh::IsSlowBuild(Event, Threshold)});
		}
	}
}

FNavigationCursorCounts FNavigationCursorMesh::CountAt(double Time, double RebuiltHold) const
{
	FNavigationCursorCounts Counts;
	for (const TPair<FString, FNavigationActiveIssue>& Issue : IssueDetails)
	{
		Counts.Issues += Issue.Value.Time <= Time;
	}

	TSet<FIntPoint> Dirty;
	TSet<FIntPoint> Queued;
	TSet<FIntPoint> Running;
	TSet<FIntPoint> Rebuilt;
	TSet<FIntPoint> Polygons;
	for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
	{
		const FIntPoint Column(Tile.Key.X, Tile.Key.Y);
		if (Tile.Value.bDirty)
		{
			Dirty.Add(Column);
		}
		if (Tile.Value.bQueued || Tile.Value.State == ENavigationTileState::Queued)
		{
			Queued.Add(Column);
		}
		if (Tile.Value.bRunning || Tile.Value.State == ENavigationTileState::Running)
		{
			Running.Add(Column);
		}
		if (Tile.Value.LastRebuilt <= Time && Time - Tile.Value.LastRebuilt < RebuiltHold)
		{
			Rebuilt.Add(Column);
		}
		if (Tile.Value.HasCurrentPolygons() && IsTileGeometryVisible(Tile.Key))
		{
			Polygons.Add(Column);
		}
	}

	Counts.Dirty = Dirty.Num();
	Counts.Queued = Queued.Num();
	Counts.Running = Running.Num();
	Counts.Rebuilt = Rebuilt.Num();
	Counts.Polygons = Polygons.Num();

	return Counts;
}

TOptional<double> FNavigationCursorMesh::GetSlowBuildThreshold() const
{
	const double* const Threshold = Settings.Find(UE::Navigation::Rewind::SlowBuildSetting);
	return Threshold ? TOptional<double>(*Threshold) : TOptional<double>();
}

bool FNavigationCursorMesh::IsSlowBuild(const FNavigationStateEvent& Event, const TOptional<double>& Threshold)
{
	return Event.Kind == ENavigationRecordKind::Tiles && !Event.Polygons && Event.TileState == ENavigationTileState::Rebuilt
		&& Threshold.IsSet() && Event.BuildMilliseconds > Threshold.GetValue();
}

void FNavigationCursorMesh::FoldDirtyRequestsBefore(double Time)
{
	UE::Navigation::Rewind::FFocusExtents Extents(*this);
	TArray<double> UnfinishedTimes;
	for (const FNavigationDirtyRequest& Request : DirtyRequests)
	{
		if (Request.Time < Time && (Request.CompletedTime < 0. || Request.CompletedTime >= Time))
		{
			UnfinishedTimes.Add(Request.Time);
		}
	}
	constexpr int32 MaximumUnfinishedRequests = 4096;
	UnfinishedTimes.Sort();
	const double UnfinishedCut = UnfinishedTimes.Num() > MaximumUnfinishedRequests ?
		UnfinishedTimes[UnfinishedTimes.Num() - MaximumUnfinishedRequests - 1] : -DBL_MAX;
	const auto CanFold = [Time, UnfinishedCut](const FNavigationDirtyRequest& Request)
	{
		return Request.Time < Time && ((Request.CompletedTime >= 0. && Request.CompletedTime < Time)
			|| Request.Time <= UnfinishedCut);
	};
	FNavigationStateWorkCounters& Counters = FNavigationStateModel::GetWorkCounters();
	for (const FNavigationDirtyRequest& Request : DirtyRequests)
	{
		if (!CanFold(Request))
		{
			continue;
		}
		++Counters.FoldedDirtyRequests;
		// Cumulative totals retain memory per source name and tile column for the recording.
		FNavigationFoldedDirtySource& Folded = FoldedDirtySources.FindOrAdd(Request.Source);
		if (Request.Time >= Folded.Totals.LastTime)
		{
			Folded.SourcePath = Request.SourcePath;
			Folded.bSpawnedAtRuntime = Request.bSpawnedAtRuntime;
		}

		// The folded request is gone afterwards, so its focus bounds are kept while the tiles it marked are known.
		TOptional<FBox> FocusBounds;
		const auto AddRequest = [this, &Request, &Extents, &FocusBounds, Time](FNavigationDirtyTotals& Totals)
		{
			const bool bNewest = Request.Time >= Totals.LastTime;
			Totals.Add(Request);
			if (bNewest)
			{
				if (!FocusBounds.IsSet())
				{
					FocusBounds = UE::Navigation::Rewind::GetRequestFocusBounds(*this, Request, Extents);
				}
				Totals.LastBounds = FocusBounds.GetValue();
				Totals.bLastProgressRetained = Request.CompletedTime >= 0. && Request.CompletedTime < Time;
			}
		};
		AddRequest(Folded.Totals);
		if (Request.HasAllMarkedTiles())
		{
			for (const FIntPoint& Column : Request.GetMarkedTiles())
			{
				AddRequest(Folded.TileTotals.FindOrAdd(Column));
			}
		}
		else
		{
			AddRequest(Folded.InexactTotals);
			TSet<FIntPoint> Columns;
			Counters.InexactTileVisits += Tiles.Num();
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
			{
				const FIntPoint Column(Tile.Key.X, Tile.Key.Y);
				if (!Columns.Contains(Column) && Request.MarksTile(Tile.Key, Tile.Value.Bounds))
				{
					Columns.Add(Column);
					AddRequest(Folded.InexactTileTotals.FindOrAdd(Column));
				}
			}

			Folded.InexactTiles = FMath::Max(Folded.InexactTiles, Request.TileMarks);
		}
	}

	DirtyRequests.RemoveAll(CanFold);
}

TArray<FNavigationDirtySourceSummary> FNavigationCursorMesh::GetDirtySources(const FNavigationTileKey* Tile,
	const FBox& TileBounds, double MaxTime, double MinTime, bool bIncludeNewestRequestScans) const
{
	TMap<FString, FNavigationDirtySourceSummary> Sources;
	TMap<FString, TSet<FIntPoint>> SourceTiles;
	TMap<FString, int32> InexactTiles;
	TMap<FString, int32> NewestRequests;
	const auto Merge = [&Sources](const FString& Source, const FString& Path, bool bSpawned, const FNavigationDirtyTotals& Totals)
	{
		FNavigationDirtySourceSummary& Summary = Sources.FindOrAdd(Source);
		Summary.Source = Source;
		if (Totals.LastTime >= Summary.Totals.LastTime)
		{
			Summary.SourcePath = Path;
			Summary.bSpawnedAtRuntime = bSpawned;
		}

		Summary.Totals.Add(Totals);
	};

	for (const TPair<FString, FNavigationFoldedDirtySource>& Folded : FoldedDirtySources)
	{
		// Folded totals cannot be split by time, so a source folded after MaxTime is left out entirely.
		if (MinTime != -DBL_MAX || Folded.Value.Totals.LastTime > MaxTime)
		{
			continue;
		}

		FNavigationDirtyTotals Totals;
		if (Tile)
		{
			if (const FNavigationDirtyTotals* const TileTotals = Folded.Value.TileTotals.Find(FIntPoint(Tile->X, Tile->Y)))
			{
				Totals.Add(*TileTotals);
			}
			if (const FNavigationDirtyTotals* const InexactTotals =
				Folded.Value.InexactTileTotals.Find(FIntPoint(Tile->X, Tile->Y)))
			{
				Totals.Add(*InexactTotals);
			}
		}
		else
		{
			Totals = Folded.Value.Totals;
			TSet<FIntPoint>& Columns = SourceTiles.FindOrAdd(Folded.Key);
			for (const TPair<FIntPoint, FNavigationDirtyTotals>& Column : Folded.Value.TileTotals)
			{
				Columns.Add(Column.Key);
			}
			InexactTiles.FindOrAdd(Folded.Key) = Folded.Value.InexactTiles;
		}

		if (Totals.Requests > 0)
		{
			Merge(Folded.Key, Totals.LastSourcePath, Totals.bLastSourceSpawnedAtRuntime, Totals);
		}
	}

	for (int32 Index = 0; Index < DirtyRequests.Num(); ++Index)
	{
		const FNavigationDirtyRequest& Request = DirtyRequests[Index];
		if (Request.Time < MinTime || Request.Time > MaxTime || (Tile && !Request.MarksTile(*Tile, TileBounds)))
		{
			continue;
		}

		FNavigationDirtyTotals Totals;
		Totals.Add(Request);
		Merge(Request.Source, Request.SourcePath, Request.bSpawnedAtRuntime, Totals);
		if (Sources.FindChecked(Request.Source).Totals.LastTime == Request.Time)
		{
			NewestRequests.Add(Request.Source, Index);
		}
		if (!Tile && Request.HasAllMarkedTiles())
		{
			SourceTiles.FindOrAdd(Request.Source).Append(Request.GetMarkedTiles());
		}
		else if (!Tile)
		{
			int32& Inexact = InexactTiles.FindOrAdd(Request.Source);
			Inexact = FMath::Max(Inexact, Request.TileMarks);
		}
	}

	TArray<FNavigationDirtySourceSummary> Result;
	Sources.GenerateValueArray(Result);
	UE::Navigation::Rewind::FFocusExtents Extents(*this);
	for (FNavigationDirtySourceSummary& Summary : Result)
	{
		const TSet<FIntPoint>* const Columns = SourceTiles.Find(Summary.Source);
		Summary.Tiles = FMath::Max(Columns ? Columns->Num() : 0, InexactTiles.FindRef(Summary.Source));
		const int32* const Newest = bIncludeNewestRequestScans ? NewestRequests.Find(Summary.Source) : nullptr;
		if (Newest)
		{
			const FNavigationDirtyRequest& Request = DirtyRequests[*Newest];
			Summary.Totals.LastBounds = UE::Navigation::Rewind::GetRequestFocusBounds(*this, Request, Extents);
			Summary.Totals.LastWaitingTiles = CountWaitingTiles(Request);
		}
	}

	Algo::StableSort(Result, [](const FNavigationDirtySourceSummary& Left, const FNavigationDirtySourceSummary& Right)
	{
		return Left.Totals.LastTime > Right.Totals.LastTime;
	});
	return Result;
}

FBox FNavigationCursorMesh::GetTileFocusBounds(const FIntPoint& Column) const
{
	UE::Navigation::Rewind::FFocusExtents Extents(*this);
	return UE::Navigation::Rewind::GetColumnFocusBounds(*this, Column, Extents);
}

FBox FNavigationCursorMesh::GetRequestFocusBounds(const FNavigationDirtyRequest& Request) const
{
	UE::Navigation::Rewind::FFocusExtents Extents(*this);
	return UE::Navigation::Rewind::GetRequestFocusBounds(*this, Request, Extents);
}

int32 FNavigationCursorMesh::CountWaitingTiles(const FNavigationDirtyRequest& Request) const
{
	if (Request.CompletedTime >= 0.)
	{
		return 0;
	}

	const auto IsWaiting = [](const FNavigationCursorTile& Tile)
	{
		return Tile.bQueued || Tile.bRunning
			|| Tile.State == ENavigationTileState::Queued || Tile.State == ENavigationTileState::Running;
	};
	TSet<FIntPoint> Waiting;
	for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Tiles)
	{
		if (IsWaiting(Tile.Value) && !Request.RebuiltTiles.Contains({Tile.Key.X, Tile.Key.Y, 0})
			&& Request.MarksTile(Tile.Key, Tile.Value.Bounds))
		{
			Waiting.Add(FIntPoint(Tile.Key.X, Tile.Key.Y));
		}
	}

	return Waiting.Num();
}

FBox FNavigationCursorMesh::GetIssueBounds(const FNavigationActiveIssue& Issue) const
{
	if (Issue.Tile.IsSet())
	{
		const FBox Bounds = GetTileFocusBounds(Issue.Tile.GetValue());
		if (Bounds.IsValid)
		{
			return Bounds;
		}
	}

	if (Issue.Source.IsEmpty())
	{
		return FBox(ForceInit);
	}

	const FNavigationFoldedDirtySource* const Folded = FoldedDirtySources.Find(Issue.Source);
	const bool bHasFoldedBounds = Folded && Folded->Totals.LastTime <= Issue.Time;
	for (int32 Index = DirtyRequests.Num() - 1; Index >= 0; --Index)
	{
		const FNavigationDirtyRequest& Request = DirtyRequests[Index];
		if (Request.Source == Issue.Source && Request.Time <= Issue.Time)
		{
			if (bHasFoldedBounds && Folded->Totals.LastTime > Request.Time)
			{
				return Folded->Totals.LastBounds;
			}

			return GetRequestFocusBounds(Request);
		}
	}

	return bHasFoldedBounds ? Folded->Totals.LastBounds : FBox(ForceInit);
}

TArray<FNavigationConnection> FNavigationCursorMesh::GetPolygonConnections(
	const FNavigationTileKey& Tile, int32 PolygonIndex, uint64* OutGeometryVisits) const
{
	using namespace UE::Navigation::Rewind;
	TArray<FNavigationConnection> Connections;
	const FNavigationCursorTile* const SourceTile = Tiles.Find(Tile);
	const FNavigationTilePolygons* const Polygons = SourceTile ? SourceTile->Polygons.Get() : nullptr;
	if (!SourceTile || !SourceTile->HasCurrentPolygons() || !IsTileGeometryVisible(Tile)
		|| !Polygons->Areas.IsValidIndex(PolygonIndex))
	{
		return Connections;
	}
	const FNavigationConnection SelectedPolygon{Tile, PolygonIndex};
	// The polygon's edges touch only its own tile and the 8 around it, and a link end on the polygon lies inside them too.
	const FNavigationConnectionIndex Geometry(*this, OutGeometryVisits,
		[&Tile](const FNavigationTileKey& Other, const FNavigationCursorTile&)
		{
			return FMath::Abs(static_cast<int64>(Other.X) - Tile.X) <= 1 && FMath::Abs(static_cast<int64>(Other.Y) - Tile.Y) <= 1;
		});
	const TArray<TPair<FVector, FVector>>& Edges = Geometry.Tiles.FindChecked(Tile).EdgesByPolygon[PolygonIndex];
	const auto IsConnectedEdge = [](const FNavigationTilePolygons& Snapshot, const TPair<FVector, FVector>& Edge)
	{
		for (int32 Index = 0; Index + 1 < Snapshot.ConnectedEdgeIndices.Num(); Index += 2)
		{
			const int32 First = Snapshot.ConnectedEdgeIndices[Index];
			const int32 Second = Snapshot.ConnectedEdgeIndices[Index + 1];
			if (Snapshot.Vertices.IsValidIndex(First) && Snapshot.Vertices.IsValidIndex(Second)
				&& GetSharedEdgeLength(Edge, {Snapshot.Vertices[First], Snapshot.Vertices[Second]}) > 0.1)
			{
				return true;
			}
		}

		return false;
	};
	for (const TPair<FNavigationTileKey, FNavigationCursorTile>& OtherTile : Tiles)
	{
		const FNavigationTilePolygons* const Other = OtherTile.Value.Polygons.Get();
		if (!OtherTile.Value.HasCurrentPolygons() || !IsTileGeometryVisible(OtherTile.Key))
		{
			continue;
		}
		for (int32 LinkIndex = 0; LinkIndex < Other->Links.Num(); ++LinkIndex)
		{
			const FNavigationRecordedLink& Link = Other->Links[LinkIndex];
			const TArray<FNavigationConnection> LinkConnections = GetLinkConnections(Link, &SelectedPolygon, &Geometry);
			for (const FNavigationConnection& Connection : LinkConnections)
			{
				if (Connection.Tile == Tile && Connection.PolygonIndex == PolygonIndex)
				{
					Connections.Add({OtherTile.Key, INDEX_NONE, LinkIndex, Connection.bIncoming});
					break;
				}
			}
		}
		if (FMath::Abs(static_cast<int64>(OtherTile.Key.X) - Tile.X) > 1
			|| FMath::Abs(static_cast<int64>(OtherTile.Key.Y) - Tile.Y) > 1)
		{
			continue;
		}
		const FNavigationConnectionIndex::FTileGeometry& OtherGeometry = Geometry.Tiles.FindChecked(OtherTile.Key);
		for (int32 OtherIndex = 0; OtherIndex < Other->Areas.Num(); ++OtherIndex)
		{
			if ((OtherTile.Key == Tile && OtherIndex == PolygonIndex) || Other->Areas[OtherIndex] == RECAST_NULL_AREA)
			{
				continue;
			}
			double SharedLength = 0.;
			for (const TPair<FVector, FVector>& OtherEdge : OtherGeometry.EdgesByPolygon[OtherIndex])
			{
				if (!IsConnectedEdge(*Other, OtherEdge))
				{
					continue;
				}

				for (const TPair<FVector, FVector>& Edge : Edges)
				{
					if (IsConnectedEdge(*Polygons, Edge))
					{
						SharedLength += GetSharedEdgeLength(Edge, OtherEdge,
							OtherTile.Key == Tile ? 1. : FMath::Max(1., double(AgentStepHeight) + 1.));
					}
				}
			}
			if (SharedLength > 0.1)
			{
				Connections.Add({OtherTile.Key, OtherIndex, INDEX_NONE, false, SharedLength});
			}
		}
	}
	if (TileGrid.IsSet() && TileGrid->IsValid())
	{
		const FNavigationRecordedTileGrid& Grid = TileGrid.GetValue();
		const double MinX = -Grid.RecastOrigin.X - (Tile.X + 1.) * Grid.TileSize;
		const double MaxX = MinX + Grid.TileSize;
		const double MinY = -Grid.RecastOrigin.Z - (Tile.Y + 1.) * Grid.TileSize;
		const double MaxY = MinY + Grid.TileSize;
		for (const TPair<FVector, FVector>& Edge : Edges)
		{
			bool bConnectedEdge = false;
			for (int32 Index = 0; Index + 1 < Polygons->ConnectedEdgeIndices.Num(); Index += 2)
			{
				const int32 First = Polygons->ConnectedEdgeIndices[Index];
				const int32 Second = Polygons->ConnectedEdgeIndices[Index + 1];
				if (Polygons->Vertices.IsValidIndex(First) && Polygons->Vertices.IsValidIndex(Second)
					&& GetSharedEdgeLength(Edge, {Polygons->Vertices[First], Polygons->Vertices[Second]}) > 0.1)
				{
					bConnectedEdge = true;
					break;
				}
			}
			if (!bConnectedEdge)
			{
				continue;
			}
			FNavigationTileKey Next = Tile;
			if (FMath::IsNearlyEqual(Edge.Key.X, MinX, 1.) && FMath::IsNearlyEqual(Edge.Value.X, MinX, 1.))
			{
				++Next.X;
			}
			else if (FMath::IsNearlyEqual(Edge.Key.X, MaxX, 1.) && FMath::IsNearlyEqual(Edge.Value.X, MaxX, 1.))
			{
				--Next.X;
			}
			else if (FMath::IsNearlyEqual(Edge.Key.Y, MinY, 1.) && FMath::IsNearlyEqual(Edge.Value.Y, MinY, 1.))
			{
				++Next.Y;
			}
			else if (FMath::IsNearlyEqual(Edge.Key.Y, MaxY, 1.) && FMath::IsNearlyEqual(Edge.Value.Y, MaxY, 1.))
			{
				--Next.Y;
			}
			else
			{
				continue;
			}
			bool bRecorded = false;
			if (IsTileGeometryVisible(Next))
			{
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Candidate : Tiles)
				{
					if (Candidate.Key.X == Next.X && Candidate.Key.Y == Next.Y && Candidate.Value.HasCurrentPolygons())
					{
						const FNavigationTilePolygons& Other = *Candidate.Value.Polygons;
						const TArray<TArray<int32>> TrianglesByPolygon = GetTrianglesByPolygon(Other);
						for (int32 OtherIndex = 0; OtherIndex < Other.Areas.Num() && !bRecorded; ++OtherIndex)
						{
							for (const TPair<FVector, FVector>& OtherEdge : GetPolygonEdges(Other, OtherIndex, &TrianglesByPolygon[OtherIndex]))
							{
								if (IsConnectedEdge(Other, OtherEdge)
									&& GetSharedEdgeLength(Edge, OtherEdge, FMath::Max(1., AgentStepHeight + 1.)) > 0.1)
								{
									bRecorded = true;
									break;
								}
							}
						}
					}
				}
			}
			if (bRecorded)
			{
				continue;
			}

			// One row per unrecorded tile, however many detail edges touch it.
			FNavigationConnection* const Existing = Connections.FindByPredicate([&Next](const FNavigationConnection& Connection)
			{
				return Connection.PolygonIndex == INDEX_NONE && Connection.LinkIndex == INDEX_NONE && Connection.Tile == Next;
			});
			if (Existing)
			{
				Existing->SharedEdgeLength += (Edge.Value - Edge.Key).Size();
			}
			else
			{
				Connections.Add({Next, INDEX_NONE, INDEX_NONE, false, (Edge.Value - Edge.Key).Size()});
			}
		}
	}
	Connections.StableSort([](const FNavigationConnection& Left, const FNavigationConnection& Right)
	{
		if ((Left.LinkIndex != INDEX_NONE) != (Right.LinkIndex != INDEX_NONE))
		{
			return Left.LinkIndex != INDEX_NONE;
		}
		if (Left.Tile.X != Right.Tile.X)
		{
			return Left.Tile.X < Right.Tile.X;
		}
		if (Left.Tile.Y != Right.Tile.Y)
		{
			return Left.Tile.Y < Right.Tile.Y;
		}
		if (Left.Tile.Layer != Right.Tile.Layer)
		{
			return Left.Tile.Layer < Right.Tile.Layer;
		}
		return Left.LinkIndex != Right.LinkIndex ? Left.LinkIndex < Right.LinkIndex : Left.PolygonIndex < Right.PolygonIndex;
	});
	return Connections;
}
