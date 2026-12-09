// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationStateModel.h"

#include "AI/Navigation/NavAgentSelector.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "HAL/LowLevelMemTracker.h"
#include "Math/Box2D.h"
#include "Misc/Char.h"
#include "Misc/Crc.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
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
	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query.IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query.Points);
	if (Target.Kind == EKind::Query)
	{
		Add(EKind::RequestedStart, 0);
		Add(EKind::RequestedEnd, 0);
		for (int32 PointIndex = 0; PointIndex < QueryPoints.Num(); ++PointIndex)
		{
			Add(EKind::Point, QueryPoints[PointIndex].Polygon, PointIndex);
		}

		for (const FNavigationPathfindingSegment& Segment : Segments)
		{
			AddSegment(Segment.Index);
		}

		UE::Navigation::FUnpackedPathfindingCorridor UnpackedCorridor;
		if (Query.Diagnostics.IsCorridorPacked())
		{
			UE::Navigation::UnpackPathfindingCorridor(Query.Diagnostics, UnpackedCorridor);
		}
		const TArray<uint64>& Corridor = Query.Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Query.Diagnostics.Corridor;
		for (uint64 Polygon : Corridor)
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
	else if (Target.Kind == EKind::DestinationGap && Query.bPartial && !QueryPoints.IsEmpty())
	{
		Add(EKind::Point, QueryPoints.Last().Polygon, QueryPoints.Num() - 1);
		Add(EKind::RequestedEnd, 0);
	}
	else if (Target.Kind == EKind::Point && QueryPoints.IsValidIndex(Target.Index))
	{
		AddSegment(Target.Index - 1);
		AddSegment(Target.Index);
		const UE::Navigation::FPathfindingPoint& Point = QueryPoints[Target.Index];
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
		Add(EKind::Point, QueryPoints[Target.Index].Polygon, Target.Index);
		Add(EKind::Point, QueryPoints[Target.Index + 1].Polygon, Target.Index + 1);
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
		if (!QueryPoints.IsEmpty())
		{
			const int32 PointIndex = bStart ? 0 : QueryPoints.Num() - 1;
			Add(EKind::Point, QueryPoints[PointIndex].Polygon, PointIndex);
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

		for (int32 Index = 0; Index < QueryPoints.Num(); ++Index)
		{
			const UE::Navigation::FPathfindingPoint& Point = QueryPoints[Index];
			if (Target.ItemId && (Target.Kind == EKind::Polygon ? Point.Polygon == Target.ItemId :
				bCanUseRecordedTraversal && QueryPoints.IsValidIndex(Index + 1) && Point.Link == Target.ItemId
					&& (Target.TraversalPointIndex == INDEX_NONE || Target.TraversalPointIndex == Index)
					&& (!SelectedLink || FNavigationPathfindingDrawData::IsLinkTraversal(*SelectedLink, Point.Link,
						Point.Location, QueryPoints[Index + 1].Location))))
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
			(Target.Kind == EKind::Point && Target.Index == QueryPoints.Num() - 1);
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

		if (bEnd && Query.bPartial && !QueryPoints.IsEmpty() &&
			FVector::DistSquared(QueryPoints.Last().Location, Query.End) > 1.)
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

	static bool TryParseInt32View(FStringView Text, int32& OutValue)
	{
		if (Text.IsEmpty())
		{
			return false;
		}

		TStringBuilder<32> Buffer;
		Buffer.Append(Text);
		return LexTryParseString(OutValue, Buffer.ToString());
	}

	static bool TryParseUint64View(FStringView Text, uint64& OutValue)
	{
		if (Text.IsEmpty())
		{
			return false;
		}

		TStringBuilder<32> Buffer;
		Buffer.Append(Text);
		return LexTryParseString(OutValue, Buffer.ToString());
	}

	static bool TryParseDoubleView(FStringView Text, double& OutValue)
	{
		if (Text.IsEmpty())
		{
			return false;
		}

		TStringBuilder<64> Buffer;
		Buffer.Append(Text);
		return LexTryParseString(OutValue, Buffer.ToString());
	}

	/** Scans key=value fields from a row into string views without per-token heap allocations. */
	static bool ForEachRowField(const FString& Row,
		TFunctionRef<void(FStringView /*Key*/, FStringView /*Value*/, bool /*bHasEscapes*/)> Visitor)
	{
		int32 Colon = INDEX_NONE;
		if (!Row.FindChar(TEXT(':'), Colon))
		{
			return true;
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
				return false;
			}

			const FStringView Key(Start, KeyLength);
			++Cursor;
			if (*Cursor == TEXT('"'))
			{
				++Cursor;
				const TCHAR* const ValueStart = Cursor;
				bool bHasEscapes = false;
				while (*Cursor && *Cursor != TEXT('"'))
				{
					if (*Cursor == TEXT('\\') && Cursor[1])
					{
						bHasEscapes = true;
						Cursor += 2;
						continue;
					}

					++Cursor;
				}

				const FStringView Value(ValueStart, static_cast<int32>(Cursor - ValueStart));
				if (*Cursor)
				{
					++Cursor;
				}

				Visitor(Key, Value, bHasEscapes);
			}
			else
			{
				const TCHAR* const ValueStart = Cursor;
				while (*Cursor && !FChar::IsWhitespace(*Cursor))
				{
					++Cursor;
				}

				Visitor(Key, FStringView(ValueStart, static_cast<int32>(Cursor - ValueStart)), false);
			}
		}

		return true;
	}

	static FString UnescapeFieldValue(FStringView Value, bool bHasEscapes)
	{
		if (!bHasEscapes)
		{
			return FString(Value);
		}

		FString Result;
		Result.Reserve(Value.Len());
		for (int32 Index = 0; Index < Value.Len(); ++Index)
		{
			if (Value[Index] == TEXT('\\') && Index + 1 < Value.Len())
			{
				++Index;
			}

			Result.AppendChar(Value[Index]);
		}

		return Result;
	}

	static TMap<FName, FString> ReadFields(const FString& Row)
	{
		TMap<FName, FString> Fields;
		const bool bValid = ForEachRowField(Row, [&Fields](FStringView Key, FStringView Value, bool bHasEscapes)
		{
			const FName KeyName(Key.Len(), Key.GetData());
			Fields.Add(KeyName, UnescapeFieldValue(Value, bHasEscapes));
		});
		if (!bValid)
		{
			Fields.Reset();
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
		const FNavigationCursorMesh& Mesh, double Time)
	{
		if (Tile.bDirty)
		{
			return;
		}

		// A request made during a build can remain pending after that build completes.
		// ActiveDirtyRequestIndices uses RemoveAtSwap on completion, so scan for the earliest matching request explicitly.
		double DirtySince = DBL_MAX;
		for (int32 ActiveIndex = Mesh.ActiveDirtyRequestIndices.Num() - 1; ActiveIndex >= 0; --ActiveIndex)
		{
			const FNavigationDirtyRequest& Request = Mesh.DirtyRequests[Mesh.ActiveDirtyRequestIndices[ActiveIndex]];
			if ((Request.Time > Tile.LastRebuilt || Request.HasAllMarkedTiles())
				&& Request.Time <= Time && (Request.CompletedTime < 0. || Request.CompletedTime > Time)
				&& !Request.RebuiltTiles.Contains(FNavigationTileKey{Key.X, Key.Y, 0})
				&& Request.MarksTile(Key, TileBounds))
			{
				DirtySince = FMath::Min(DirtySince, Request.Time);
			}
		}
		if (DirtySince != DBL_MAX)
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
		const FStringView KindView(*Row, Colon);
		for (int32 KindIndex = 0; KindIndex < UE_ARRAY_COUNT(UE::Navigation::Rewind::KindNames); ++KindIndex)
		{
			if (KindView.Equals(UE::Navigation::Rewind::KindNames[KindIndex], ESearchCase::IgnoreCase))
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

FString FNavigationStateEvent::FormatRowText() const
{
	if (!Message.IsEmpty())
	{
		return Message;
	}
	if (Kind == ENavigationRecordKind::Tiles)
	{
		static const TCHAR* const StateNames[] = {
			TEXT("Dirty"), TEXT("Queued"), TEXT("Running"), TEXT("Rebuilt"), TEXT("Removed"), TEXT("Idle")
		};
		const int32 StateIndex = static_cast<int32>(TileState);
		const TCHAR* const StateName = StateIndex < UE_ARRAY_COUNT(StateNames) ? StateNames[StateIndex] : TEXT("Unknown");
		const FBox& EventBounds = GetBounds();
		FString Text = FString::Printf(TEXT("Tiles: x=%d y=%d layer=%d state=%s baseline=%d z_known=%d"),
			Tile.X, Tile.Y, Tile.Layer, StateName, bTileBaseline ? 1 : 0, EventBounds.IsValid ? 1 : 0);
		if (EventBounds.IsValid)
		{
			Text += FString::Printf(TEXT(" min_x=%.3f min_y=%.3f min_z=%.3f max_x=%.3f max_y=%.3f max_z=%.3f"),
				EventBounds.Min.X, EventBounds.Min.Y, EventBounds.Min.Z, EventBounds.Max.X, EventBounds.Max.Y, EventBounds.Max.Z);
		}
		if (bHasBuildMilliseconds || BuildMilliseconds != 0.)
		{
			Text += FString::Printf(TEXT(" build_ms=%.3f"), BuildMilliseconds);
		}
		if (bHasWaitMilliseconds)
		{
			Text += FString::Printf(TEXT(" wait_ms=%.3f"), WaitMilliseconds);
		}
		if (bHasQueuedByInvoker || bQueuedByInvoker)
		{
			Text += bQueuedByInvoker ? TEXT(" invoker=1") : TEXT(" invoker=0");
		}
		if (bHasRunningBuildCancelled || bRunningBuildCancelled)
		{
			Text += bRunningBuildCancelled ? TEXT(" cancelled=1") : TEXT(" cancelled=0");
		}
		if (Requeued.IsSet())
		{
			Text += FString::Printf(TEXT(" requeued=%d"), Requeued.GetValue() ? 1 : 0);
		}
		return Text;
	}
	if (Kind == ENavigationRecordKind::Dirty)
	{
		const FString& Source = GetSource();
		const FString& SourcePath = GetSourcePath();
		const TArray<FIntPoint>& MarkedTiles = GetMarkedTiles();
		TStringBuilder<256> MarkedText;
		for (const FIntPoint& Column : MarkedTiles)
		{
			MarkedText.Appendf(TEXT("%s%d:%d"), MarkedText.Len() > 0 ? TEXT(",") : TEXT(""), Column.X, Column.Y);
		}
		FString Text = FString::Printf(TEXT("Dirty: sequence=%llu source=%s source_path=%s flags=%d tile_marks=%d spawned=%d"),
			GetDirtySequence(), *Source, *SourcePath, static_cast<int32>(GetDirtyFlags()), GetTileMarks(),
			bSpawnedAtRuntime ? 1 : 0);
		if (MarkedText.Len() > 0)
		{
			Text += FString::Printf(TEXT(" marked_tiles=%s"), MarkedText.ToString());
		}
		const FBox& EventBounds = GetBounds();
		if (EventBounds.IsValid)
		{
			Text += FString::Printf(TEXT(" min_x=%.3f min_y=%.3f min_z=%.3f max_x=%.3f max_y=%.3f max_z=%.3f"),
				EventBounds.Min.X, EventBounds.Min.Y, EventBounds.Min.Z, EventBounds.Max.X, EventBounds.Max.Y, EventBounds.Max.Z);
		}
		return Text;
	}
	return Message;
}

FNavigationStateEvent FNavigationStateModel::DecodeRecordedEvent(FNavigationStateEvent Event)
{
	if (Event.bRow || Event.Message.IsEmpty() || !Event.GetMetrics().IsEmpty() || Event.GetPathfindingPtr()
		|| Event.GetPathInvalidationPtr() || Event.GetPathfindingAsyncPtr() || Event.GetPathTileDropPtr())
	{
		return Event;
	}

	// An event that already has a kind and row text is decoded; decoding the text again would drop typed fields such as MarkedTiles.
	if (Event.Kind != ENavigationRecordKind::Unknown)
	{
		Event.bRow = true;
		if (Event.Kind == ENavigationRecordKind::Tiles || Event.Kind == ENavigationRecordKind::Dirty)
		{
			Event.Message.Empty();
		}
		return Event;
	}

	FNavigationStateEvent Decoded;
	if (!DecodeRow(Event.NavDataId, Event.Time, Event.Message, Decoded))
	{
		Event.Kind = ENavigationRecordKind::Unknown;
		Event.bRow = true;
		return Event;
	}
	// Tiles and Dirty rows format search and display text from typed fields; other kinds keep raw text.
	if (Decoded.Kind != ENavigationRecordKind::Tiles && Decoded.Kind != ENavigationRecordKind::Dirty)
	{
		Decoded.Message = MoveTemp(Event.Message);
	}
	Decoded.ProviderEventIndex = Event.ProviderEventIndex;
	Decoded.bRow = true;
	return Decoded;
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

	if (OutEvent.Kind == ENavigationRecordKind::Tiles)
	{
		using namespace UE::Navigation::Rewind;
		FStringView SourceView;
		bool bSourceEscaped = false;
		FStringView SourcePathView;
		bool bSourcePathEscaped = false;
		FStringView ColorView;
		int32 TileMarks = 0;
		bool bHasX = false;
		bool bHasY = false;
		bool bHasLayer = false;
		bool bHasState = false;
		bool bZKnown = false;
		bool bHasInvoker = false;
		bool bInvoker = false;
		bool bHasCancelled = false;
		bool bCancelled = false;
		bool bHasRequeued = false;
		bool bRequeued = false;
		double BoundValues[6] = {};
		uint8 BoundMask = 0;

		const bool bValidFields = ForEachRowField(Row, [&](FStringView Key, FStringView Value, bool bHasEscapes)
		{
			if (Key.Equals(TEXTVIEW("x"), ESearchCase::IgnoreCase))
			{
				bHasX = TryParseInt32View(Value, OutEvent.Tile.X);
			}
			else if (Key.Equals(TEXTVIEW("y"), ESearchCase::IgnoreCase))
			{
				bHasY = TryParseInt32View(Value, OutEvent.Tile.Y);
			}
			else if (Key.Equals(TEXTVIEW("layer"), ESearchCase::IgnoreCase))
			{
				bHasLayer = TryParseInt32View(Value, OutEvent.Tile.Layer);
			}
			else if (Key.Equals(TEXTVIEW("state"), ESearchCase::IgnoreCase))
			{
				static const FStringView StateViews[] = {
					TEXTVIEW("Dirty"), TEXTVIEW("Queued"), TEXTVIEW("Running"),
					TEXTVIEW("Rebuilt"), TEXTVIEW("Removed"), TEXTVIEW("Idle")
				};
				bHasState = false;
				for (int32 StateIndex = 0; StateIndex < UE_ARRAY_COUNT(StateViews); ++StateIndex)
				{
					if (Value.Equals(StateViews[StateIndex], ESearchCase::IgnoreCase))
					{
						OutEvent.TileState = static_cast<ENavigationTileState>(StateIndex);
						bHasState = true;
						break;
					}
				}
			}
			else if (Key.Equals(TEXTVIEW("z_known"), ESearchCase::IgnoreCase))
			{
				bZKnown = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("baseline"), ESearchCase::IgnoreCase))
			{
				OutEvent.bTileBaseline = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("min_x"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[0]) && FMath::IsFinite(BoundValues[0]))
				{
					BoundMask |= 1 << 0;
				}
				else
				{
					BoundMask &= ~(1 << 0);
				}
			}
			else if (Key.Equals(TEXTVIEW("min_y"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[1]) && FMath::IsFinite(BoundValues[1]))
				{
					BoundMask |= 1 << 1;
				}
				else
				{
					BoundMask &= ~(1 << 1);
				}
			}
			else if (Key.Equals(TEXTVIEW("min_z"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[2]) && FMath::IsFinite(BoundValues[2]))
				{
					BoundMask |= 1 << 2;
				}
				else
				{
					BoundMask &= ~(1 << 2);
				}
			}
			else if (Key.Equals(TEXTVIEW("max_x"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[3]) && FMath::IsFinite(BoundValues[3]))
				{
					BoundMask |= 1 << 3;
				}
				else
				{
					BoundMask &= ~(1 << 3);
				}
			}
			else if (Key.Equals(TEXTVIEW("max_y"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[4]) && FMath::IsFinite(BoundValues[4]))
				{
					BoundMask |= 1 << 4;
				}
				else
				{
					BoundMask &= ~(1 << 4);
				}
			}
			else if (Key.Equals(TEXTVIEW("max_z"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[5]) && FMath::IsFinite(BoundValues[5]))
				{
					BoundMask |= 1 << 5;
				}
				else
				{
					BoundMask &= ~(1 << 5);
				}
			}
			else if (Key.Equals(TEXTVIEW("build_ms"), ESearchCase::IgnoreCase))
			{
				double BuildMs = 0.;
				if (TryParseDoubleView(Value, BuildMs))
				{
					OutEvent.BuildMilliseconds = static_cast<float>(BuildMs);
					OutEvent.bHasBuildMilliseconds = true;
				}
			}
			else if (Key.Equals(TEXTVIEW("wait_ms"), ESearchCase::IgnoreCase))
			{
				double WaitMs = -1.;
				if (TryParseDoubleView(Value, WaitMs))
				{
					OutEvent.WaitMilliseconds = static_cast<float>(WaitMs);
					OutEvent.bHasWaitMilliseconds = true;
				}
			}
			else if (Key.Equals(TEXTVIEW("invoker"), ESearchCase::IgnoreCase))
			{
				bHasInvoker = true;
				bInvoker = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("cancelled"), ESearchCase::IgnoreCase))
			{
				bHasCancelled = true;
				bCancelled = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("requeued"), ESearchCase::IgnoreCase))
			{
				bHasRequeued = true;
				bRequeued = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("spawned"), ESearchCase::IgnoreCase))
			{
				OutEvent.bSpawnedAtRuntime = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("source"), ESearchCase::IgnoreCase))
			{
				SourceView = Value;
				bSourceEscaped = bHasEscapes;
			}
			else if (Key.Equals(TEXTVIEW("source_path"), ESearchCase::IgnoreCase))
			{
				SourcePathView = Value;
				bSourcePathEscaped = bHasEscapes;
			}
			else if (Key.Equals(TEXTVIEW("tile_marks"), ESearchCase::IgnoreCase))
			{
				TileMarks = 0;
				TryParseInt32View(Value, TileMarks);
			}
			else if (Key.Equals(TEXTVIEW("color"), ESearchCase::IgnoreCase))
			{
				ColorView = Value;
			}
		});

		if (!bValidFields || !bHasX || !bHasY || !bHasLayer || !bHasState)
		{
			return false;
		}

		OutEvent.bClearBounds = !bZKnown;
		if (bZKnown && BoundMask == 0x3F
			&& BoundValues[0] <= BoundValues[3] && BoundValues[1] <= BoundValues[4] && BoundValues[2] <= BoundValues[5])
		{
			OutEvent.SetBounds(FBox(
				FVector(BoundValues[0], BoundValues[1], BoundValues[2]),
				FVector(BoundValues[3], BoundValues[4], BoundValues[5])));
		}

		if (bHasInvoker)
		{
			OutEvent.bHasQueuedByInvoker = true;
			OutEvent.bQueuedByInvoker = OutEvent.TileState == ENavigationTileState::Queued && bInvoker;
		}

		if (bHasCancelled)
		{
			OutEvent.bHasRunningBuildCancelled = true;
			OutEvent.bRunningBuildCancelled = OutEvent.TileState == ENavigationTileState::Queued && bCancelled;
		}

		if (bHasRequeued && OutEvent.TileState == ENavigationTileState::Rebuilt)
		{
			OutEvent.Requeued = bRequeued;
		}

		if (!SourceView.IsEmpty() || !SourcePathView.IsEmpty() || TileMarks != 0)
		{
			FNavigationStateEventDirtyPayload& DirtyPayload = OutEvent.GetOrAddDirtyPayload();
			if (!SourceView.IsEmpty())
			{
				DirtyPayload.InternedSource = bSourceEscaped
					? InternString(UnescapeFieldValue(SourceView, true))
					: InternString(SourceView);
			}

			if (!SourcePathView.IsEmpty())
			{
				DirtyPayload.InternedSourcePath = bSourcePathEscaped
					? InternString(UnescapeFieldValue(SourcePathView, true))
					: InternString(SourcePathView);
			}

			DirtyPayload.TileMarks = TileMarks;
		}

		if (!ColorView.IsEmpty())
		{
			const FString ColorText(ColorView);
			TArray<double> ColorValues;
			if (ReadNumbers(&ColorText, 4, ColorValues))
			{
				FNavigationStateEventRarePayload& Rare = OutEvent.GetOrAddRarePayload();
				Rare.Color = FColor(
					static_cast<uint8>(FMath::Clamp(ColorValues[0], 0., 255.)),
					static_cast<uint8>(FMath::Clamp(ColorValues[1], 0., 255.)),
					static_cast<uint8>(FMath::Clamp(ColorValues[2], 0., 255.)),
					static_cast<uint8>(FMath::Clamp(ColorValues[3], 0., 255.)));
				Rare.bHasColor = true;
			}
		}

		return true;
	}

	if (OutEvent.Kind == ENavigationRecordKind::Dirty || OutEvent.Kind == ENavigationRecordKind::DirtyMarks)
	{
		using namespace UE::Navigation::Rewind;
		FStringView SourceView;
		bool bSourceEscaped = false;
		FStringView SourcePathView;
		bool bSourcePathEscaped = false;
		FStringView MarkedTilesView;
		FStringView ColorView;
		uint64 DirtySequence = 0;
		int32 TileMarks = 0;
		int32 Flags = 0;
		double BoundValues[6] = {};
		uint8 BoundMask = 0;

		const bool bValidFields = ForEachRowField(Row, [&](FStringView Key, FStringView Value, bool bHasEscapes)
		{
			if (Key.Equals(TEXTVIEW("sequence"), ESearchCase::IgnoreCase))
			{
				DirtySequence = 0;
				TryParseUint64View(Value, DirtySequence);
			}
			else if (Key.Equals(TEXTVIEW("source"), ESearchCase::IgnoreCase))
			{
				SourceView = Value;
				bSourceEscaped = bHasEscapes;
			}
			else if (Key.Equals(TEXTVIEW("source_path"), ESearchCase::IgnoreCase))
			{
				SourcePathView = Value;
				bSourcePathEscaped = bHasEscapes;
			}
			else if (Key.Equals(TEXTVIEW("flags"), ESearchCase::IgnoreCase))
			{
				Flags = 0;
				TryParseInt32View(Value, Flags);
			}
			else if (Key.Equals(TEXTVIEW("tile_marks"), ESearchCase::IgnoreCase))
			{
				TileMarks = 0;
				TryParseInt32View(Value, TileMarks);
			}
			else if (Key.Equals(TEXTVIEW("spawned"), ESearchCase::IgnoreCase))
			{
				OutEvent.bSpawnedAtRuntime = Value.Equals(TEXTVIEW("1"));
			}
			else if (Key.Equals(TEXTVIEW("marked_tiles"), ESearchCase::IgnoreCase))
			{
				MarkedTilesView = Value;
			}
			else if (Key.Equals(TEXTVIEW("min_x"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[0]) && FMath::IsFinite(BoundValues[0]))
				{
					BoundMask |= 1 << 0;
				}
				else
				{
					BoundMask &= ~(1 << 0);
				}
			}
			else if (Key.Equals(TEXTVIEW("min_y"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[1]) && FMath::IsFinite(BoundValues[1]))
				{
					BoundMask |= 1 << 1;
				}
				else
				{
					BoundMask &= ~(1 << 1);
				}
			}
			else if (Key.Equals(TEXTVIEW("min_z"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[2]) && FMath::IsFinite(BoundValues[2]))
				{
					BoundMask |= 1 << 2;
				}
				else
				{
					BoundMask &= ~(1 << 2);
				}
			}
			else if (Key.Equals(TEXTVIEW("max_x"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[3]) && FMath::IsFinite(BoundValues[3]))
				{
					BoundMask |= 1 << 3;
				}
				else
				{
					BoundMask &= ~(1 << 3);
				}
			}
			else if (Key.Equals(TEXTVIEW("max_y"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[4]) && FMath::IsFinite(BoundValues[4]))
				{
					BoundMask |= 1 << 4;
				}
				else
				{
					BoundMask &= ~(1 << 4);
				}
			}
			else if (Key.Equals(TEXTVIEW("max_z"), ESearchCase::IgnoreCase))
			{
				if (TryParseDoubleView(Value, BoundValues[5]) && FMath::IsFinite(BoundValues[5]))
				{
					BoundMask |= 1 << 5;
				}
				else
				{
					BoundMask &= ~(1 << 5);
				}
			}
			else if (Key.Equals(TEXTVIEW("build_ms"), ESearchCase::IgnoreCase))
			{
				double BuildMs = 0.;
				if (TryParseDoubleView(Value, BuildMs))
				{
					OutEvent.BuildMilliseconds = static_cast<float>(BuildMs);
					OutEvent.bHasBuildMilliseconds = true;
				}
			}
			else if (Key.Equals(TEXTVIEW("wait_ms"), ESearchCase::IgnoreCase))
			{
				double WaitMs = -1.;
				if (TryParseDoubleView(Value, WaitMs))
				{
					OutEvent.WaitMilliseconds = static_cast<float>(WaitMs);
					OutEvent.bHasWaitMilliseconds = true;
				}
			}
			else if (Key.Equals(TEXTVIEW("color"), ESearchCase::IgnoreCase))
			{
				ColorView = Value;
			}
		});

		if (!bValidFields)
		{
			OutEvent = FNavigationStateEvent();
			OutEvent.NavDataId = NavDataId;
			OutEvent.Time = Time;
			OutEvent.Kind = GetKind(Row);
			OutEvent.GetOrAddDirtyPayload();
			return true;
		}

		if (BoundMask == 0x3F
			&& BoundValues[0] <= BoundValues[3] && BoundValues[1] <= BoundValues[4] && BoundValues[2] <= BoundValues[5])
		{
			OutEvent.SetBounds(FBox(
				FVector(BoundValues[0], BoundValues[1], BoundValues[2]),
				FVector(BoundValues[3], BoundValues[4], BoundValues[5])));
		}

		FNavigationStateEventDirtyPayload& DirtyPayload = OutEvent.GetOrAddDirtyPayload();
		if (!SourceView.IsEmpty())
		{
			DirtyPayload.InternedSource = bSourceEscaped
				? InternString(UnescapeFieldValue(SourceView, true))
				: InternString(SourceView);
		}

		if (!SourcePathView.IsEmpty())
		{
			DirtyPayload.InternedSourcePath = bSourcePathEscaped
				? InternString(UnescapeFieldValue(SourcePathView, true))
				: InternString(SourcePathView);
		}

		DirtyPayload.DirtySequence = DirtySequence;
		DirtyPayload.TileMarks = TileMarks;
		DirtyPayload.DirtyFlags = static_cast<ENavigationDirtyFlag>(static_cast<uint8>(Flags));

		if (!MarkedTilesView.IsEmpty())
		{
			int32 ItemStart = 0;
			while (ItemStart < MarkedTilesView.Len())
			{
				int32 CommaOffset = INDEX_NONE;
				FStringView Item = MarkedTilesView.RightChop(ItemStart);
				if (Item.FindChar(TEXT(','), CommaOffset))
				{
					Item = Item.Left(CommaOffset);
					ItemStart += CommaOffset + 1;
				}
				else
				{
					ItemStart = MarkedTilesView.Len();
				}

				int32 ColonOffset = INDEX_NONE;
				if (Item.FindChar(TEXT(':'), ColonOffset))
				{
					int32 TileX = 0;
					int32 TileY = 0;
					if (TryParseInt32View(Item.Left(ColonOffset), TileX)
						&& TryParseInt32View(Item.RightChop(ColonOffset + 1), TileY))
					{
						DirtyPayload.MarkedTiles.AddUnique(FIntPoint(TileX, TileY));
					}
				}
			}
		}

		if (!ColorView.IsEmpty())
		{
			const FString ColorText(ColorView);
			TArray<double> ColorValues;
			if (ReadNumbers(&ColorText, 4, ColorValues))
			{
				FNavigationStateEventRarePayload& Rare = OutEvent.GetOrAddRarePayload();
				Rare.Color = FColor(
					static_cast<uint8>(FMath::Clamp(ColorValues[0], 0., 255.)),
					static_cast<uint8>(FMath::Clamp(ColorValues[1], 0., 255.)),
					static_cast<uint8>(FMath::Clamp(ColorValues[2], 0., 255.)),
					static_cast<uint8>(FMath::Clamp(ColorValues[3], 0., 255.)));
				Rare.bHasColor = true;
			}
		}

		return true;
	}

	const TMap<FName, FString> Fields = UE::Navigation::Rewind::ReadFields(Row);
	const FString Source = Fields.FindRef("source");
	const FString SourcePath = Fields.FindRef("source_path");
	OutEvent.bSpawnedAtRuntime = Fields.FindRef("spawned") == TEXT("1");
	int32 TileMarks = 0;
	LexTryParseString(TileMarks, *Fields.FindRef("tile_marks"));
	if (!Source.IsEmpty() || !SourcePath.IsEmpty() || TileMarks != 0)
	{
		FNavigationStateEventDirtyPayload& DirtyPayload = OutEvent.GetOrAddDirtyPayload();
		if (!Source.IsEmpty())
		{
			DirtyPayload.InternedSource = InternString(Source);
		}
		if (!SourcePath.IsEmpty())
		{
			DirtyPayload.InternedSourcePath = InternString(SourcePath);
		}
		DirtyPayload.TileMarks = TileMarks;
	}
	double BuildMs = 0.;
	if (const FString* const BuildMsField = Fields.Find("build_ms"); BuildMsField && LexTryParseString(BuildMs, **BuildMsField))
	{
		OutEvent.BuildMilliseconds = static_cast<float>(BuildMs);
		OutEvent.bHasBuildMilliseconds = true;
	}
	double WaitMs = -1.;
	if (const FString* const WaitMsField = Fields.Find("wait_ms"); WaitMsField && LexTryParseString(WaitMs, **WaitMsField))
	{
		OutEvent.WaitMilliseconds = static_cast<float>(WaitMs);
		OutEvent.bHasWaitMilliseconds = true;
	}
	if (OutEvent.Kind != ENavigationRecordKind::Tiles || Fields.FindRef("z_known") == TEXT("1"))
	{
		OutEvent.SetBounds(UE::Navigation::Rewind::ReadBounds(Fields));
	}

	TArray<double> Values;
	if (UE::Navigation::Rewind::ReadNumbers(Fields.Find("color"), 4, Values))
	{
		FNavigationStateEventRarePayload& Rare = OutEvent.GetOrAddRarePayload();
		Rare.Color = FColor(
			static_cast<uint8>(FMath::Clamp(Values[0], 0., 255.)),
			static_cast<uint8>(FMath::Clamp(Values[1], 0., 255.)),
			static_cast<uint8>(FMath::Clamp(Values[2], 0., 255.)),
			static_cast<uint8>(FMath::Clamp(Values[3], 0., 255.)));
		Rare.bHasColor = true;
	}

	if (OutEvent.Kind == ENavigationRecordKind::Tiles)
	{
		OutEvent.bClearBounds = Fields.FindRef("z_known") != TEXT("1");
		OutEvent.bTileBaseline = Fields.FindRef("baseline") == TEXT("1");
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

		if (const FString* const Invoker = Fields.Find("invoker"))
		{
			OutEvent.bHasQueuedByInvoker = true;
			OutEvent.bQueuedByInvoker = OutEvent.TileState == ENavigationTileState::Queued && *Invoker == TEXT("1");
		}
		if (const FString* const Cancelled = Fields.Find("cancelled"))
		{
			OutEvent.bHasRunningBuildCancelled = true;
			OutEvent.bRunningBuildCancelled = OutEvent.TileState == ENavigationTileState::Queued && *Cancelled == TEXT("1");
		}
		if (const FString* const Requeued = OutEvent.TileState == ENavigationTileState::Rebuilt ? Fields.Find("requeued") : nullptr)
		{
			OutEvent.Requeued = *Requeued == TEXT("1");
		}
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Dirty || OutEvent.Kind == ENavigationRecordKind::DirtyMarks)
	{
		FNavigationStateEventDirtyPayload& DirtyPayload = OutEvent.GetOrAddDirtyPayload();
		LexTryParseString(DirtyPayload.DirtySequence, *Fields.FindRef("sequence"));
		int32 Flags = 0;
		LexTryParseString(Flags, *Fields.FindRef("flags"));
		DirtyPayload.DirtyFlags = static_cast<ENavigationDirtyFlag>(static_cast<uint8>(Flags));
		OutEvent.bSpawnedAtRuntime = Fields.FindRef("spawned") == TEXT("1");
		UE::Navigation::Rewind::ReadIndexedList(Fields.FindRef("marked_tiles"), [&DirtyPayload](int32 X, FString&& YText)
		{
			int32 Y = 0;
			if (LexTryParseString(Y, *YText))
			{
				DirtyPayload.MarkedTiles.AddUnique(FIntPoint(X, Y));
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
		int32 Omitted = 0;
		if (LexTryParseString(Omitted, *Fields.FindRef("omitted")) && Omitted != 0)
		{
			OutEvent.GetOrAddRarePayload().SnapshotOmitted = Omitted;
		}
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Issue)
	{
		FNavigationStateEventRarePayload& Rare = OutEvent.GetOrAddRarePayload();
		Rare.IssueKey = Fields.FindRef("id");
		Rare.Detail = Fields.FindRef("message");
		Rare.Rule = Fields.FindRef("rule");
		Rare.Fix = Fields.FindRef("fix");
		Rare.bIssueRaised = Fields.FindRef("active") == TEXT("1");
		FIntPoint IssueTile;
		if (Fields.Contains("tile_x") && Fields.Contains("tile_y") && LexTryParseString(IssueTile.X, *Fields.FindRef("tile_x"))
			&& LexTryParseString(IssueTile.Y, *Fields.FindRef("tile_y")))
		{
			Rare.IssueTile = IssueTile;
		}
	}
	else if (OutEvent.Kind == ENavigationRecordKind::Info)
	{
		FNavigationStateEventRarePayload& Rare = OutEvent.GetOrAddRarePayload();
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
			Rare.TileGrid = FNavigationRecordedTileGrid{
				FVector(Values[0], Values[1], Values[2]), Values[3]};
		}

		Rare.AgentName = Fields.FindRef("agent");
		LexTryParseString(Rare.AgentRadius, *Fields.FindRef("agent_radius"));
		LexTryParseString(Rare.AgentHeight, *Fields.FindRef("agent_height"));
		LexTryParseString(Rare.AgentStepHeight, *Fields.FindRef("step"));
		Rare.NavDataClass = Fields.FindRef("class");
		LexTryParseString(Rare.CellSize, *Fields.FindRef("cell_size"));
		LexTryParseString(Rare.CellHeight, *Fields.FindRef("cell_height"));
		LexTryParseString(Rare.ActiveTiles, *Fields.FindRef("active_tiles"));
		UE::Navigation::Rewind::ReadIndexedList(Fields.FindRef("areas"), [&Rare](int32 Id, FString&& Text)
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
				Rare.AreaSupportedAgents.Add(static_cast<uint8>(Id), AgentBits & FNavAgentSelector::AllAgentsMask);
				Text = MoveTemp(ClassPath);
			}

			Rare.AreaClasses.Add(static_cast<uint8>(Id), MoveTemp(Text));
		});
		UE::Navigation::Rewind::ReadIndexedList(Fields.FindRef("agents"), [&Rare](int32 Index, FString&& Name)
		{
			if (Index >= 0 && Index < FNavAgentSelector::AgentsMaxCount)
			{
				if (Index >= Rare.AgentNames.Num())
				{
					Rare.AgentNames.SetNum(Index + 1);
				}

				Rare.AgentNames[Index] = MoveTemp(Name);
			}
		});
		if (!Fields.Contains("agent_index") || !LexTryParseString(Rare.AgentIndex, *Fields.FindRef("agent_index")))
		{
			Rare.AgentIndex = INDEX_NONE;
		}
		for (const TPair<FName, FString>& Field : Fields)
		{
			const FString Name = Field.Key.ToString();
			double Value = 0.;
			if ((Name.Contains(TEXT(".")) || Field.Key == UE::Navigation::Rewind::SlowBuildSetting)
				&& LexTryParseString(Value, *Field.Value) && FMath::IsFinite(Value))
			{
				Rare.Settings.Add(Field.Key, Value);
			}
		}
		Rare.AreaClasses.Shrink();
		Rare.AreaSupportedAgents.Shrink();
		Rare.Settings.Shrink();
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

	return Event.GetPolygonsPtr() ? 4 : 3;
}

TSharedPtr<const FString, ESPMode::ThreadSafe> FNavigationStateModel::InternString(FStringView Value)
{
	if (Value.IsEmpty())
	{
		return nullptr;
	}
	static FCriticalSection PoolMutex;
	struct FCaseSensitivePoolKeyFuncs : BaseKeyFuncs<TPair<FString, TWeakPtr<const FString, ESPMode::ThreadSafe>>, FStringView, false>
	{
		static FStringView GetSetKey(const TPair<FString, TWeakPtr<const FString, ESPMode::ThreadSafe>>& Element)
		{
			return FStringView(Element.Key);
		}
		static bool Matches(FStringView A, FStringView B)
		{
			return A.Equals(B, ESearchCase::CaseSensitive);
		}
		static uint32 GetKeyHash(FStringView Key)
		{
			return FCrc::MemCrc32(Key.GetData(), Key.Len() * sizeof(TCHAR));
		}
	};
	static TMap<FString, TWeakPtr<const FString, ESPMode::ThreadSafe>, FDefaultSetAllocator, FCaseSensitivePoolKeyFuncs> Pool;
	static int32 NextPruneThreshold = 4096;
	FScopeLock Lock(&PoolMutex);
	const uint32 KeyHash = FCaseSensitivePoolKeyFuncs::GetKeyHash(Value);
	if (const TWeakPtr<const FString, ESPMode::ThreadSafe>* const Existing = Pool.FindByHash(KeyHash, Value))
	{
		if (TSharedPtr<const FString, ESPMode::ThreadSafe> Pinned = Existing->Pin())
		{
			return Pinned;
		}
	}
	// Periodically prune expired entries with a growing threshold so active sessions do not scan every insert.
	if (Pool.Num() > NextPruneThreshold)
	{
		for (auto It = Pool.CreateIterator(); It; ++It)
		{
			if (!It.Value().IsValid())
			{
				It.RemoveCurrent();
			}
		}
		NextPruneThreshold = FMath::Max(4096, Pool.Num() * 2);
	}
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
	FString Materialized(Value);
	TSharedRef<const FString, ESPMode::ThreadSafe> Shared = MakeShared<const FString, ESPMode::ThreadSafe>(Materialized);
	Pool.AddByHash(KeyHash, MoveTemp(Materialized), Shared);
	return Shared;
}

void FNavigationStateModel::Append(FNavigationStateEvent Event)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
	Append(FNavigationStateEventRef(MakeShared<FNavigationStateEvent, ESPMode::ThreadSafe>(MoveTemp(Event))));
}

void FNavigationStateModel::Append(FNavigationStateEventRef Event)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
	if (!FMath::IsFinite(Event->Time))
	{
		return;
	}

	// Delayed trace chunks can insert a delta before any cached state.
	bool bRemovedKeyframe = false;
	for (int32 Index = Keyframes.Num() - 1; Index >= 0; --Index)
	{
		if (Keyframes[Index].Time >= Event->Time)
		{
			Keyframes.RemoveAt(Index);
			bRemovedKeyframe = true;
		}
	}
	if (bRemovedKeyframe)
	{
		CachedKeyframeBytes = RecalculateCachedKeyframeBytes();
	}
	// A live recording appends in time order, which keeps the array sorted without another sort.
	const FNavigationStateEvent* const Last = Events.IsEmpty() ? nullptr : &Events.Last().Get();
	const bool bOrderedAppend = !Last || Last->Time < Event->Time
		|| (Last->Time == Event->Time && GetStateEventTieOrder(*Last) <= GetStateEventTieOrder(*Event));
	const bool bHasPolygons = Event->Kind == ENavigationRecordKind::Tiles && Event->GetPolygonsPtr() != nullptr;
	const bool bAffectsSnapshotSpans = Event->bReset
		|| (Event->Kind == ENavigationRecordKind::Tiles
			&& (bHasPolygons
				|| Event->TileState == ENavigationTileState::Rebuilt
				|| Event->TileState == ENavigationTileState::Removed));
	Events.Add(MoveTemp(Event));
	bNeedsSort |= !bOrderedAppend;
	bSnapshotSpansDirty |= bAffectsSnapshotSpans;
	if (bHasPolygons)
	{
		++SnapshotRevision;
	}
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
	TileSnapshotSpans.Reset();
	bSnapshotSpansDirty = false;
	CachedKeyframeBytes = 0;
	KeyframeAccessCounter = 0;
	DirtyRequestReplays.Reset();
	KeyframeSpacing = 0.;
	CachedInterval = 0.;
	bNeedsSort = false;
	LastReplayCount = 0;
	++StructureRevision;
	++SnapshotRevision;
	++Revision;
}

int64 FNavigationStateMemoryStats::GetPathfindingRecordBytes(const UE::Navigation::FPathfindingRecord& Record)
{
	return sizeof(UE::Navigation::FPathfindingRecord) + Record.Points.GetAllocatedSize()
		+ Record.PackedPoints.GetAllocatedSize()
		+ Record.CallerResultLabel.GetAllocatedSize() + Record.Diagnostics.Corridor.GetAllocatedSize()
		+ Record.Diagnostics.CorridorAreas.GetAllocatedSize() + Record.Diagnostics.CorridorFlags.GetAllocatedSize()
		+ Record.Diagnostics.CorridorCosts.GetAllocatedSize()
		+ Record.Diagnostics.PackedCorridor.GetAllocatedSize();
}

int64 FNavigationStateMemoryStats::GetPolygonPayloadBytes(const FNavigationTilePolygons& Payload)
{
	return sizeof(FNavigationTilePolygons) + Payload.Vertices.GetAllocatedSize()
		+ Payload.TriangleIndices.GetAllocatedSize() + Payload.OutlineIndices.GetAllocatedSize()
		+ Payload.ConnectedEdgeIndices.GetAllocatedSize() + Payload.BoundaryEdgeIndices.GetAllocatedSize()
		+ Payload.Areas.GetAllocatedSize() + Payload.TrianglePolygons.GetAllocatedSize()
		+ Payload.Centers.GetAllocatedSize() + Payload.Flags.GetAllocatedSize() + Payload.Links.GetAllocatedSize();
}

int64 FNavigationStateEventRarePayload::GetAllocatedSize() const
{
	int64 Bytes = IssueKey.GetAllocatedSize() + Detail.GetAllocatedSize() + Rule.GetAllocatedSize()
		+ Fix.GetAllocatedSize() + AgentName.GetAllocatedSize() + NavDataClass.GetAllocatedSize()
		+ AreaClasses.GetAllocatedSize() + AgentNames.GetAllocatedSize()
		+ AreaSupportedAgents.GetAllocatedSize() + ViewerSource.DisplayName.GetAllocatedSize()
		+ Settings.GetAllocatedSize();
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

int64 FNavigationStateEventDirtyPayload::GetAllocatedSize() const
{
	return Source.GetAllocatedSize() + SourcePath.GetAllocatedSize() + MarkedTiles.GetAllocatedSize();
}

int64 FNavigationStateEvent::GetAllocatedSize() const
{
	int64 Bytes = Message.GetAllocatedSize();
	if (const auto* const MetricsPtr = Payload.TryGet<TSharedPtr<const TArray<double>, ESPMode::ThreadSafe>>();
		MetricsPtr && *MetricsPtr)
	{
		Bytes += sizeof(TArray<double>) + (*MetricsPtr)->GetAllocatedSize();
	}
	if (const auto* const BoundsPtr = Payload.TryGet<TSharedPtr<const FBox, ESPMode::ThreadSafe>>();
		BoundsPtr && *BoundsPtr)
	{
		Bytes += sizeof(FBox);
	}
	if (DirtyPayload)
	{
		Bytes += sizeof(FNavigationStateEventDirtyPayload) + DirtyPayload->GetAllocatedSize();
	}
	if (RarePayload)
	{
		Bytes += sizeof(FNavigationStateEventRarePayload) + RarePayload->GetAllocatedSize();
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
	for (const FNavigationStateEventRef& EventRef : Events)
	{
		const FNavigationStateEvent& Event = *EventRef;
		if (SharedPayloads == FNavigationStateMemoryStats::ESharedPayloads::Include)
		{
			// The events themselves are shared with the provider, so the read model excludes them like other payloads.
			const int64 MessageBytes = Event.Message.GetAllocatedSize();
			Stats.EventStructBytes += sizeof(FNavigationStateEvent);
			Stats.EventHeapBytes += Event.GetAllocatedSize() - MessageBytes;
			Stats.MessageBytes += MessageBytes;
		}
		CountPolygons(Event.GetPolygons());
		if (SharedPayloads == FNavigationStateMemoryStats::ESharedPayloads::Include)
		{
			if (const UE::Navigation::FPathfindingRecord* const Query = Event.GetPathfindingPtr())
			{
				++Stats.PathfindingRecordCount;
				Stats.PathfindingRecordBytes += FNavigationStateMemoryStats::GetPathfindingRecordBytes(*Query);
			}
		}
	}

	Stats.KeyframeCount = Keyframes.Num();
	Stats.KeyframeBytes = Keyframes.GetAllocatedSize();
	TSet<const FKeyframeTileChunk*> CountedChunks;
	for (const FKeyframe& Keyframe : Keyframes)
	{
		Stats.KeyframeBytes += Keyframe.Meshes.GetAllocatedSize();
		for (const TPair<uint64, FKeyframeMesh>& MeshPair : Keyframe.Meshes)
		{
			const FKeyframeMesh& Mesh = MeshPair.Value;
			Stats.KeyframeBytes += EstimateMeshBytes(Mesh.Metadata, false) + Mesh.TileChunks.GetAllocatedSize();
			for (const TPair<FIntPoint, TSharedPtr<const FKeyframeTileChunk>>& ChunkPair : Mesh.TileChunks)
			{
				if (!ChunkPair.Value)
				{
					continue;
				}
				const FKeyframeTileChunk& Chunk = *ChunkPair.Value;
				Stats.KeyframeTileCount += Chunk.Tiles.Num();
				bool bAlreadyCounted = false;
				CountedChunks.Add(&Chunk, &bAlreadyCounted);
				if (!bAlreadyCounted)
				{
					Stats.KeyframeBytes += Chunk.AllocatedBytes;
				}
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Chunk.Tiles)
				{
					CountPolygons(Tile.Value.Polygons);
				}
			}
		}
	}

	Stats.KeyframeBytes += TileSnapshotSpans.GetAllocatedSize();
	for (const TPair<uint64, TMap<FNavigationTileKey, TArray<FTileSnapshotSpan>>>& MeshPair : TileSnapshotSpans)
	{
		Stats.KeyframeBytes += MeshPair.Value.GetAllocatedSize();
		for (const TPair<FNavigationTileKey, TArray<FTileSnapshotSpan>>& TilePair : MeshPair.Value)
		{
			Stats.KeyframeBytes += TilePair.Value.GetAllocatedSize();
		}
	}

	return Stats;
}

bool FNavigationStateModel::AdvanceState(FNavigationCursorState& InOutState,
	FNavigationStateReplayPosition& InOutPosition, double Time)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
	if (InOutPosition.StructureRevision != StructureRevision || Time < InOutPosition.Time || bNeedsSort)
	{
		return false;
	}

	LastReplayCount = 0;
	while (Events.IsValidIndex(InOutPosition.NextEvent) && Events[InOutPosition.NextEvent]->Time <= Time)
	{
		const FNavigationStateEvent& Event = *Events[InOutPosition.NextEvent++];
		Apply(Event, InOutState);
		InOutState.Time = Event.Time;
		++LastReplayCount;
	}

	ApplyValidSnapshotsAt(Time, InOutState);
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

	Algo::StableSort(Events, [](const FNavigationStateEventRef& Left, const FNavigationStateEventRef& Right)
	{
		if (Left->Time != Right->Time)
		{
			return Left->Time < Right->Time;
		}

		return GetStateEventTieOrder(*Left) < GetStateEventTieOrder(*Right);
	});
	bNeedsSort = false;
	bSnapshotSpansDirty = true;
	++ReplayCounters.Sorts;
	++StructureRevision;
}

void FNavigationStateModel::RebuildTileSnapshotSpans()
{
	if (!bSnapshotSpansDirty)
	{
		return;
	}

	TileSnapshotSpans.Reset();
	TMap<uint64, double> MeshResetTime;
	TMap<uint64, TMap<FNavigationTileKey, double>> LastRebuildByTile;
	TMap<uint64, TMap<FNavigationTileKey, int32>> ActiveSpanIndexByTile;

	const auto CloseTileSpans = [&ActiveSpanIndexByTile, this](uint64 NavDataId, const FNavigationTileKey& TileKey, double EndTime)
	{
		TMap<FNavigationTileKey, int32>* const MeshActive = ActiveSpanIndexByTile.Find(NavDataId);
		const int32* const ActiveIndex = MeshActive ? MeshActive->Find(TileKey) : nullptr;
		if (!ActiveIndex)
		{
			return;
		}

		TMap<FNavigationTileKey, TArray<FTileSnapshotSpan>>* const MeshSpans = TileSnapshotSpans.Find(NavDataId);
		TArray<FTileSnapshotSpan>* const Spans = MeshSpans ? MeshSpans->Find(TileKey) : nullptr;
		if (Spans && Spans->IsValidIndex(*ActiveIndex))
		{
			FTileSnapshotSpan& Span = (*Spans)[*ActiveIndex];
			if (Span.CaptureTime < EndTime)
			{
				Span.ValidUntil = FMath::Min(Span.ValidUntil, EndTime);
			}
		}

		MeshActive->Remove(TileKey);
	};

	for (const FNavigationStateEventRef& EventRef : Events)
	{
		const FNavigationStateEvent& Event = *EventRef;
		if (Event.bReset)
		{
			if (TMap<FNavigationTileKey, int32>* const MeshActive = ActiveSpanIndexByTile.Find(Event.NavDataId))
			{
				if (TMap<FNavigationTileKey, TArray<FTileSnapshotSpan>>* const MeshSpans = TileSnapshotSpans.Find(Event.NavDataId))
				{
					for (const TPair<FNavigationTileKey, int32>& ActivePair : *MeshActive)
					{
						TArray<FTileSnapshotSpan>* const Spans = MeshSpans->Find(ActivePair.Key);
						if (Spans && Spans->IsValidIndex(ActivePair.Value) && (*Spans)[ActivePair.Value].CaptureTime < Event.Time)
						{
							(*Spans)[ActivePair.Value].ValidUntil = FMath::Min((*Spans)[ActivePair.Value].ValidUntil, Event.Time);
						}
					}
				}

				MeshActive->Reset();
			}

			LastRebuildByTile.Remove(Event.NavDataId);
			MeshResetTime.Add(Event.NavDataId, Event.Time);
		}

		if (Event.Kind != ENavigationRecordKind::Tiles)
		{
			continue;
		}

		if (const TSharedPtr<const FNavigationTilePolygons> EventPolygons = Event.GetPolygons();
			EventPolygons && Event.TileState != ENavigationTileState::Removed)
		{
			// A snapshot that carries its own rebuild row is not valid before that rebuild.
			if (Event.TileState == ENavigationTileState::Rebuilt && !Event.bPolygonChannel)
			{
				CloseTileSpans(Event.NavDataId, Event.Tile, Event.Time);
				LastRebuildByTile.FindOrAdd(Event.NavDataId).Add(Event.Tile, Event.Time);
			}

			double ValidFrom = -DBL_MAX;
			if (const double* const ResetTime = MeshResetTime.Find(Event.NavDataId))
			{
				ValidFrom = FMath::Max(ValidFrom, *ResetTime);
			}

			if (const TMap<FNavigationTileKey, double>* const MeshRebuilds = LastRebuildByTile.Find(Event.NavDataId))
			{
				if (const double* const RebuildTime = MeshRebuilds->Find(Event.Tile))
				{
					ValidFrom = FMath::Max(ValidFrom, *RebuildTime);
				}
			}

			TArray<FTileSnapshotSpan>& Spans = TileSnapshotSpans.FindOrAdd(Event.NavDataId).FindOrAdd(Event.Tile);
			FTileSnapshotSpan Span;
			Span.ValidFrom = ValidFrom;
			Span.CaptureTime = Event.Time;
			Span.ValidUntil = DBL_MAX;
			Span.bPathPinned = Event.bPathPinned;
			Span.Polygons = EventPolygons;
			const int32 SpanIndex = Spans.Add(MoveTemp(Span));
			ActiveSpanIndexByTile.FindOrAdd(Event.NavDataId).Add(Event.Tile, SpanIndex);
		}
		else if (Event.TileState == ENavigationTileState::Rebuilt && !Event.bPolygonChannel)
		{
			CloseTileSpans(Event.NavDataId, Event.Tile, Event.Time);
			LastRebuildByTile.FindOrAdd(Event.NavDataId).Add(Event.Tile, Event.Time);
		}
		else if (Event.TileState == ENavigationTileState::Removed)
		{
			CloseTileSpans(Event.NavDataId, Event.Tile, Event.Time);
			if (!Event.bPolygonChannel)
			{
				LastRebuildByTile.FindOrAdd(Event.NavDataId).Add(Event.Tile, Event.Time);
			}
		}
	}

	bSnapshotSpansDirty = false;
}

void FNavigationStateModel::ApplyValidSnapshotsAt(double Time, FNavigationCursorState& OutState)
{
	RebuildTileSnapshotSpans();
	if (TileSnapshotSpans.IsEmpty())
	{
		return;
	}

	for (const TPair<uint64, TMap<FNavigationTileKey, TArray<FTileSnapshotSpan>>>& MeshPair : TileSnapshotSpans)
	{
		FNavigationCursorMesh* const Mesh = OutState.Meshes.Find(MeshPair.Key);
		if (!Mesh || Mesh->bRemoved)
		{
			continue;
		}

		for (const TPair<FNavigationTileKey, TArray<FTileSnapshotSpan>>& TilePair : MeshPair.Value)
		{
			const FNavigationCursorTile* const Existing = Mesh->Tiles.Find(TilePair.Key);
			if (Existing && Existing->HasCurrentPolygons())
			{
				continue;
			}

			// Find the earliest snapshot captured after Time whose validity range covers Time.
			for (const FTileSnapshotSpan& Span : TilePair.Value)
			{
				if (Span.CaptureTime <= Time)
				{
					continue;
				}

				if (Time >= Span.ValidFrom && Time < Span.ValidUntil)
				{
					FNavigationCursorTile& Tile = Mesh->Tiles.FindOrAdd(TilePair.Key);
					Mesh->MinTileLayer = FMath::Min(Mesh->MinTileLayer, TilePair.Key.Layer);
					Mesh->MaxTileLayer = FMath::Max(Mesh->MaxTileLayer, TilePair.Key.Layer);
					Tile.Polygons = Span.Polygons;
					Tile.PolygonTime = Span.CaptureTime;
					Tile.bPathPinned = Span.bPathPinned || !Mesh->IsTileInViewerWindow(TilePair.Key);
					if (!Tile.Bounds.IsValid && Span.Polygons->Bounds.IsValid)
					{
						Tile.Bounds = Span.Polygons->Bounds;
					}
					break;
				}
			}
		}
	}
}

FNavigationStateWorkCounters& FNavigationStateModel::GetWorkCounters()
{
	static FNavigationStateWorkCounters Counters;
	return Counters;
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
		Mesh.ActiveDirtyRequestIndices.Reset();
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
	const FNavigationStateEventRarePayload* const Rare = Event.RarePayload.Get();
	if (Event.Kind == ENavigationRecordKind::Info && Rare && !Rare->AgentName.IsEmpty())
	{
		Mesh.AgentName = Rare->AgentName;
		Mesh.AgentRadius = Rare->AgentRadius;
		Mesh.AgentHeight = Rare->AgentHeight;
		Mesh.AgentStepHeight = Rare->AgentStepHeight;
		Mesh.NavDataClass = Rare->NavDataClass;
		Mesh.CellSize = Rare->CellSize;
		Mesh.CellHeight = Rare->CellHeight;
		Mesh.AreaClasses = Rare->AreaClasses;
		Mesh.AgentNames = Rare->AgentNames;
		Mesh.AgentIndex = Rare->AgentIndex;
		Mesh.AreaSupportedAgents = Rare->AreaSupportedAgents;
	}
	if (Event.Kind == ENavigationRecordKind::Info)
	{
		// ChannelSettings uses NavDataId 0; every mesh-scoped Info row replaces the complete recorded grid.
		Mesh.TileGrid = Rare ? Rare->TileGrid : TOptional<FNavigationRecordedTileGrid>();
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
		const uint64 ViewerId = Rare ? Rare->ViewerId : 0;
		if (Event.bRemoved)
		{
			Mesh.ViewerWindows.Remove(ViewerId);
			Mesh.ViewerSources.Remove(ViewerId);
		}
		else
		{
			Mesh.ViewerWindows.Add(ViewerId, {Event.Tile, Rare ? Rare->WindowMax : FNavigationTileKey()});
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
	if (Event.Kind == ENavigationRecordKind::ViewerMetadata && Rare)
	{
		Mesh.ViewerSources.Add(Rare->ViewerId, Rare->ViewerSource);
	}

	if (Rare && Rare->bHasColor)
	{
		Mesh.Color = Rare->Color;
	}

	if (Rare && !Rare->Setting.IsNone())
	{
		Mesh.Settings.Add(Rare->Setting, Rare->SettingValue);
		Mesh.SettingTimes.Add(Rare->Setting, Event.Time);
		Mesh.SettingDefaults.FindOrAdd(Rare->Setting, Rare->SettingValue);
	}

	if (Rare)
	{
		for (const TPair<FName, double>& Setting : Rare->Settings)
		{
			Mesh.Settings.Add(Setting.Key, Setting.Value);
			Mesh.SettingTimes.Add(Setting.Key, Event.Time);
			Mesh.SettingDefaults.FindOrAdd(Setting.Key, Setting.Value);
		}
	}

	if (Event.Kind == ENavigationRecordKind::Dirty && Event.HasValidBounds())
	{
		const int32 RequestIndex = Mesh.DirtyRequests.Num();
		FNavigationDirtyRequest& Request = Mesh.DirtyRequests.AddDefaulted_GetRef();
		Request.Time = Event.Time;
		Request.Sequence = Event.GetDirtySequence();
		Request.Source = Event.GetSource();
		Request.SourcePath = Event.GetSourcePath();
		Request.Bounds = Event.GetBounds();
		Request.Flags = Event.GetDirtyFlags();
		Request.bSpawnedAtRuntime = Event.bSpawnedAtRuntime;
		Request.TileMarks = Event.GetTileMarks();
		Request.SetMarkedTiles(Event.GetMarkedTiles());
		Request.CompletedTime = Request.TileMarks == 0 ? Event.Time : -1.;
		if (Request.CompletedTime < 0.)
		{
			Mesh.ActiveDirtyRequestIndices.Add(RequestIndex);
		}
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

	if (Event.Kind == ENavigationRecordKind::DirtyMarks && Event.GetDirtySequence() != 0)
	{
		const uint64 DirtySequence = Event.GetDirtySequence();
		const int32 TileMarks = Event.GetTileMarks();
		FNavigationDirtyRequest* const Request = Mesh.DirtyRequests.FindByPredicate(
			[&Event, DirtySequence, TileMarks](const FNavigationDirtyRequest& Candidate)
			{
				return Candidate.Sequence == DirtySequence && Candidate.Time == Event.Time //-V1013
					&& Candidate.TileMarks == TileMarks;
			});
		if (Request)
		{
			Request->AppendMarkedTiles(Event.GetMarkedTiles());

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

	if (Event.Kind == ENavigationRecordKind::Issue && Rare)
	{
		if (Rare->bIssueRaised)
		{
			Mesh.Issues.Add(Rare->IssueKey, Rare->Detail);
			Mesh.IssueDetails.Add(Rare->IssueKey, {Event.Time, Rare->Detail, Rare->Rule,
				Rare->Fix, Event.GetSource(), Event.GetSourcePath(), Rare->IssueTile, static_cast<bool>(Event.bSpawnedAtRuntime)});
		}
		else
		{
			Mesh.Issues.Remove(Rare->IssueKey);
			Mesh.IssueDetails.Remove(Rare->IssueKey);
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
	if (const TSharedPtr<const FNavigationTilePolygons> EventPolygons = Event.GetPolygons())
	{
		Tile.Polygons = EventPolygons;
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
		if (Event.TileState == ENavigationTileState::Queued || Event.TileState == ENavigationTileState::Running)
		{
			const bool bIsQueued = Event.TileState == ENavigationTileState::Queued;
			if (bIsQueued)
			{
				// The producer emits Queued immediately after Rebuilt; coalescing drops that earlier completion row.
				Tile.LastQueued = Event.Time;
			}
			// A same-frame Queued row means a request still waits, so provisional completions were early.
			// In older recordings without the requeued marker, a coalesced-away Queued row leaves a Running row
			// after Rebuilt; undo provisional credit from that rebuild when Running follows without a requeued marker.
			const FIntPoint Column(Event.Tile.X, Event.Tile.Y);
			for (int32 ActiveIndex = Mesh.ActiveDirtyRequestIndices.Num() - 1; ActiveIndex >= 0; --ActiveIndex)
			{
				FNavigationDirtyRequest& Request = Mesh.DirtyRequests[Mesh.ActiveDirtyRequestIndices[ActiveIndex]];
				const double* const EncodedRebuiltTime = Request.ProvisionalRebuiltTiles.Find(Column);
				if (!EncodedRebuiltTime)
				{
					continue;
				}
				const double RebuiltTime = FMath::Abs(*EncodedRebuiltTime);
				const bool bUndoSameFrame = bIsQueued && RebuiltTime == Event.Time;
				// In older recordings without the requeued field, a Queued row after the rebuild could be coalesced away,
				// leaving Running; if a later Queued row already arrived for this column (Tile.LastQueued > RebuiltTime),
				// this Running belongs to a new dirty request, not the coalesced-away requeue.
				const bool bUndoLegacyRunning = !bIsQueued && !FMath::IsNegativeOrNegativeZero(*EncodedRebuiltTime)
					&& Event.Time >= RebuiltTime && Tile.LastQueued <= RebuiltTime;
				if (bUndoSameFrame || bUndoLegacyRunning)
				{
					Request.ProvisionalRebuiltTiles.Remove(Column);
					Request.RebuiltTiles.Remove({Column.X, Column.Y, 0});
					if (Request.CompletedTime >= 0.)
					{
						Request.CompletedTime = -1.;
					}
				}
				else if (!bIsQueued && !FMath::IsNegativeOrNegativeZero(*EncodedRebuiltTime) && Tile.LastQueued > RebuiltTime)
				{
					Request.ProvisionalRebuiltTiles.Remove(Column);
					if (Request.CompletedTime >= 0. && Request.ProvisionalRebuiltTiles.IsEmpty())
					{
						Mesh.ActiveDirtyRequestIndices.RemoveAtSwap(ActiveIndex, EAllowShrinking::No);
					}
				}
				else if (Request.CompletedTime >= 0. && Request.ProvisionalRebuiltTiles.IsEmpty())
				{
					Mesh.ActiveDirtyRequestIndices.RemoveAtSwap(ActiveIndex, EAllowShrinking::No);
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
			const FBox& EventBounds = Event.GetBounds();
			UE::Navigation::Rewind::MarkTileDirtyFromRequests(Tile, Event.Tile, EventBounds.IsValid ? EventBounds : Tile.Bounds,
				Mesh, Event.Time);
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
	const FBox& TileEventBounds = Event.GetBounds();
	if (Tile.State != ENavigationTileState::Rebuilt)
	{
		UE::Navigation::Rewind::MarkTileDirtyFromRequests(Tile, Event.Tile, TileEventBounds.IsValid ? TileEventBounds : Tile.Bounds,
			Mesh, Event.Time);
	}
	if (TileEventBounds.IsValid)
	{
		Tile.Bounds = TileEventBounds;
	}
	else if (Event.bClearBounds && !Tile.Polygons)
	{
		Tile.Bounds = FBox(ForceInit);
	}

	if (!Event.GetPolygonsPtr() && Event.TileState == ENavigationTileState::Rebuilt && Event.BuildMilliseconds >= 0.)
	{
		const double BuildStarted = Event.Time - Event.BuildMilliseconds / 1000.;
		for (int32 ActiveIndex = Mesh.ActiveDirtyRequestIndices.Num() - 1; ActiveIndex >= 0; --ActiveIndex)
		{
			FNavigationDirtyRequest& Request = Mesh.DirtyRequests[Mesh.ActiveDirtyRequestIndices[ActiveIndex]];
			// A completed request with a same-frame provisional credit can only be undone at that same timestamp;
			// once replay moves past it (or a newer rebuild confirms it), drop it from the active set.
			if (Request.CompletedTime >= 0.)
			{
				const FIntPoint Column(Event.Tile.X, Event.Tile.Y);
				const double* const Existing = Request.ProvisionalRebuiltTiles.Find(Column);
				if (Existing && FMath::Abs(*Existing) < Event.Time)
				{
					Request.ProvisionalRebuiltTiles.Remove(Column);
				}
				if (Request.ProvisionalRebuiltTiles.IsEmpty()
					|| (Event.Time > Request.CompletedTime && !Request.ProvisionalRebuiltTiles.Contains(Column)))
				{
					bool bHasPendingLegacy = false;
					for (const TPair<FIntPoint, double>& Entry : Request.ProvisionalRebuiltTiles)
					{
						if (!FMath::IsNegativeOrNegativeZero(Entry.Value) || FMath::Abs(Entry.Value) >= Event.Time)
						{
							bHasPendingLegacy = true;
							break;
						}
					}
					if (!bHasPendingLegacy)
					{
						Request.ProvisionalRebuiltTiles.Reset();
						Mesh.ActiveDirtyRequestIndices.RemoveAtSwap(ActiveIndex, EAllowShrinking::No);
					}
				}
				continue;
			}
			// The row time is world time but build_ms is wall-clock time, and world time advances less during clamped
			// or dilated frames. BuildStarted can then land before a request that the build covered, so it alone cannot
			// reject a request. The recorder marks a rebuild whose own frame queued the tile again, because a request
			// still waited; the trace queue can drop that Queued row alone. A same-frame Queued row still undoes a
			// provisional credit, and for older recordings (Requeued unset) a following Running row also undoes it
			// because the recorder may have coalesced away the Queued row.
			if (Request.Time <= Event.Time && Request.MarksTile(Event.Tile, Tile.Bounds))
			{
				const bool bCovered = Request.Time <= BuildStarted;
				if (!bCovered && Event.Requeued.Get(false))
				{
					// The tile's next rebuild credits the request instead.
					continue;
				}

				// Dirty tile marks identify columns; multiple rebuilt layers complete the same mark.
				bool bAlreadyCredited = false;
				Request.RebuiltTiles.Add({Event.Tile.X, Event.Tile.Y, 0}, &bAlreadyCredited);
				const FIntPoint Column(Event.Tile.X, Event.Tile.Y);
				if (bCovered)
				{
					Request.ProvisionalRebuiltTiles.Remove(Column);
				}
				// A provisional credit that reaches the column's next rebuild had no requeue in its frame, so it stands.
				// Store known requeued=0 as negative time so only same-frame Queued undoes it; unset Requeued stays
				// positive (sign bit 0) so a following Running row in an older recording can also undo it.
				else if (!bAlreadyCredited)
				{
					Request.ProvisionalRebuiltTiles.Add(Column, Event.Requeued.IsSet() ? -Event.Time : Event.Time);
				}
				else
				{
					// A later rebuild of the same column confirms an earlier provisional credit.
					const double* const Existing = Request.ProvisionalRebuiltTiles.Find(Column);
					if (Existing && FMath::Abs(*Existing) < Event.Time)
					{
						Request.ProvisionalRebuiltTiles.Remove(Column);
					}
				}
				if (Request.HasAllMarkedTiles() && Request.RebuiltTiles.Num() >= Request.GetExpectedRebuiltTiles())
				{
					Request.CompletedTime = Event.Time;
					if (Request.ProvisionalRebuiltTiles.IsEmpty())
					{
						Mesh.ActiveDirtyRequestIndices.RemoveAtSwap(ActiveIndex, EAllowShrinking::No);
					}
				}
			}
		}
		UE::Navigation::Rewind::MarkTileDirtyFromRequests(Tile, Event.Tile, Tile.Bounds, Mesh, Event.Time);
	}
}

int64 FNavigationStateModel::EstimateMeshBytes(const FNavigationCursorMesh& Mesh, bool bIncludeTiles)
{
	int64 Bytes = Mesh.AgentName.GetAllocatedSize() + Mesh.NavDataClass.GetAllocatedSize()
		+ Mesh.AreaClasses.GetAllocatedSize() + Mesh.AgentNames.GetAllocatedSize()
		+ Mesh.AreaSupportedAgents.GetAllocatedSize()
		+ Mesh.ViewerWindows.GetAllocatedSize() + Mesh.ViewerSources.GetAllocatedSize()
		+ (bIncludeTiles ? Mesh.Tiles.GetAllocatedSize() : 0)
		+ Mesh.Issues.GetAllocatedSize() + Mesh.IssueDetails.GetAllocatedSize()
		+ Mesh.DirtyRequests.GetAllocatedSize() + Mesh.ActiveDirtyRequestIndices.GetAllocatedSize()
		+ Mesh.FoldedDirtySources.GetAllocatedSize()
		+ Mesh.Settings.GetAllocatedSize() + Mesh.SettingDefaults.GetAllocatedSize() + Mesh.SettingTimes.GetAllocatedSize();
	for (const TPair<uint8, FString>& Area : Mesh.AreaClasses)
	{
		Bytes += Area.Value.GetAllocatedSize();
	}
	for (const FString& AgentName : Mesh.AgentNames)
	{
		Bytes += AgentName.GetAllocatedSize();
	}
	for (const TPair<uint64, FNavigationViewerSource>& Source : Mesh.ViewerSources)
	{
		Bytes += Source.Value.DisplayName.GetAllocatedSize();
	}
	for (const TPair<FString, FString>& Issue : Mesh.Issues)
	{
		Bytes += Issue.Key.GetAllocatedSize() + Issue.Value.GetAllocatedSize();
	}
	for (const TPair<FString, FNavigationActiveIssue>& Detail : Mesh.IssueDetails)
	{
		Bytes += Detail.Key.GetAllocatedSize() + Detail.Value.Message.GetAllocatedSize()
			+ Detail.Value.Rule.GetAllocatedSize() + Detail.Value.Fix.GetAllocatedSize()
			+ Detail.Value.Source.GetAllocatedSize() + Detail.Value.SourcePath.GetAllocatedSize();
	}
	for (const FNavigationDirtyRequest& Request : Mesh.DirtyRequests)
	{
		Bytes += Request.GetAllocatedSize();
	}
	for (const TPair<FString, FNavigationFoldedDirtySource>& Folded : Mesh.FoldedDirtySources)
	{
		Bytes += Folded.Key.GetAllocatedSize() + Folded.Value.SourcePath.GetAllocatedSize()
			+ Folded.Value.Totals.LastSourcePath.GetAllocatedSize()
			+ Folded.Value.InexactTotals.LastSourcePath.GetAllocatedSize()
			+ Folded.Value.TileTotals.GetAllocatedSize() + Folded.Value.InexactTileTotals.GetAllocatedSize();
		for (const TPair<FIntPoint, FNavigationDirtyTotals>& Entry : Folded.Value.TileTotals)
		{
			Bytes += Entry.Value.LastSourcePath.GetAllocatedSize();
		}
		for (const TPair<FIntPoint, FNavigationDirtyTotals>& Entry : Folded.Value.InexactTileTotals)
		{
			Bytes += Entry.Value.LastSourcePath.GetAllocatedSize();
		}
	}
	if (bIncludeTiles)
	{
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
		{
			Bytes += Tile.Value.RecentBuildMilliseconds.GetAllocatedSize();
		}
	}
	return Bytes;
}

int64 FNavigationStateModel::EstimateStateBytes(const FNavigationCursorState& State)
{
	int64 Bytes = static_cast<int64>(sizeof(FNavigationCursorState)) + State.Meshes.GetAllocatedSize();
	for (const TPair<uint64, FNavigationCursorMesh>& MeshPair : State.Meshes)
	{
		Bytes += EstimateMeshBytes(MeshPair.Value, true);
	}
	return Bytes;
}

FNavigationStateModel::FKeyframe FNavigationStateModel::CaptureKeyframe(
	const FNavigationCursorState& State, int32 NextEvent, const FKeyframe* BaseKeyframe,
	const TMap<uint64, TSet<FIntPoint>>& DirtyChunksByMesh, const TSet<uint64>& ResetMeshes) const
{
	FKeyframe Keyframe;
	Keyframe.NextEvent = NextEvent;
	Keyframe.Time = State.Time;
	Keyframe.LastUsed = ++const_cast<FNavigationStateModel*>(this)->KeyframeAccessCounter;
	Keyframe.Meshes.Reserve(State.Meshes.Num());

	int64 UniqueNewBytes = static_cast<int64>(sizeof(FKeyframe));
	for (const TPair<uint64, FNavigationCursorMesh>& MeshPair : State.Meshes)
	{
		const uint64 MeshId = MeshPair.Key;
		const FNavigationCursorMesh& SourceMesh = MeshPair.Value;
		FKeyframeMesh& TargetMesh = Keyframe.Meshes.Add(MeshId);

		// Copy metadata fields without duplicating SourceMesh.Tiles.
		TargetMesh.Metadata.bRemoved = SourceMesh.bRemoved;
		TargetMesh.Metadata.RemovedTime = SourceMesh.RemovedTime;
		TargetMesh.Metadata.AgentName = SourceMesh.AgentName;
		TargetMesh.Metadata.AgentRadius = SourceMesh.AgentRadius;
		TargetMesh.Metadata.AgentHeight = SourceMesh.AgentHeight;
		TargetMesh.Metadata.AgentStepHeight = SourceMesh.AgentStepHeight;
		TargetMesh.Metadata.NavDataClass = SourceMesh.NavDataClass;
		TargetMesh.Metadata.CellSize = SourceMesh.CellSize;
		TargetMesh.Metadata.CellHeight = SourceMesh.CellHeight;
		TargetMesh.Metadata.AreaClasses = SourceMesh.AreaClasses;
		TargetMesh.Metadata.AgentNames = SourceMesh.AgentNames;
		TargetMesh.Metadata.AgentIndex = SourceMesh.AgentIndex;
		TargetMesh.Metadata.AreaSupportedAgents = SourceMesh.AreaSupportedAgents;
		TargetMesh.Metadata.TileGrid = SourceMesh.TileGrid;
		TargetMesh.Metadata.ViewerWindows = SourceMesh.ViewerWindows;
		TargetMesh.Metadata.ViewerSources = SourceMesh.ViewerSources;
		TargetMesh.Metadata.Color = SourceMesh.Color;
		TargetMesh.Metadata.MinTileLayer = SourceMesh.MinTileLayer;
		TargetMesh.Metadata.MaxTileLayer = SourceMesh.MaxTileLayer;
		TargetMesh.Metadata.Issues = SourceMesh.Issues;
		TargetMesh.Metadata.IssueDetails = SourceMesh.IssueDetails;
		TargetMesh.Metadata.DirtyRequests = SourceMesh.DirtyRequests;
		TargetMesh.Metadata.ActiveDirtyRequestIndices = SourceMesh.ActiveDirtyRequestIndices;
		TargetMesh.Metadata.FoldedDirtySources = SourceMesh.FoldedDirtySources;
		TargetMesh.Metadata.Settings = SourceMesh.Settings;
		TargetMesh.Metadata.SettingDefaults = SourceMesh.SettingDefaults;
		TargetMesh.Metadata.SettingTimes = SourceMesh.SettingTimes;
		TargetMesh.Metadata.SlowBuilds = SourceMesh.SlowBuilds;

		const FKeyframeMesh* const BaseMesh = BaseKeyframe && !ResetMeshes.Contains(MeshId)
			? BaseKeyframe->Meshes.Find(MeshId) : nullptr;
		const TSet<FIntPoint>* const DirtyChunks = BaseMesh ? DirtyChunksByMesh.Find(MeshId) : nullptr;

		if (BaseMesh && (!DirtyChunks || DirtyChunks->IsEmpty()))
		{
			// No tile in this mesh changed since BaseKeyframe: share every chunk pointer.
			TargetMesh.TileChunks = BaseMesh->TileChunks;
		}
		else if (BaseMesh && DirtyChunks)
		{
			// Share unchanged chunks from BaseMesh; rebuild only chunks that had tile mutations.
			TargetMesh.TileChunks = BaseMesh->TileChunks;
			TMap<FIntPoint, TSharedPtr<FKeyframeTileChunk>> RebuiltChunks;
			RebuiltChunks.Reserve(DirtyChunks->Num());
			for (const FIntPoint& ChunkKey : *DirtyChunks)
			{
				TargetMesh.TileChunks.Remove(ChunkKey);
			}
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& TilePair : SourceMesh.Tiles)
			{
				const FIntPoint ChunkKey = GetTileChunkKey(TilePair.Key);
				if (!DirtyChunks->Contains(ChunkKey))
				{
					continue;
				}
				TSharedPtr<FKeyframeTileChunk>& Chunk = RebuiltChunks.FindOrAdd(ChunkKey);
				if (!Chunk)
				{
					Chunk = MakeShared<FKeyframeTileChunk>();
				}
				Chunk->Tiles.Add(TilePair.Key, TilePair.Value);
			}
			for (TPair<FIntPoint, TSharedPtr<FKeyframeTileChunk>>& ChunkPair : RebuiltChunks)
			{
				ChunkPair.Value->Tiles.Shrink();
				int64 ChunkBytes = static_cast<int64>(sizeof(FKeyframeTileChunk))
					+ ChunkPair.Value->Tiles.GetAllocatedSize();
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& TilePair : ChunkPair.Value->Tiles)
				{
					ChunkBytes += TilePair.Value.RecentBuildMilliseconds.GetAllocatedSize();
				}
				ChunkPair.Value->AllocatedBytes = ChunkBytes;
				UniqueNewBytes += ChunkBytes;
				TargetMesh.TileChunks.Add(ChunkPair.Key, ChunkPair.Value);
			}
		}
		else
		{
			// First keyframe for this mesh (or after a full reset): partition all tiles into 8x8 chunks.
			TMap<FIntPoint, TSharedPtr<FKeyframeTileChunk>> NewChunks;
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& TilePair : SourceMesh.Tiles)
			{
				const FIntPoint ChunkKey = GetTileChunkKey(TilePair.Key);
				TSharedPtr<FKeyframeTileChunk>& Chunk = NewChunks.FindOrAdd(ChunkKey);
				if (!Chunk)
				{
					Chunk = MakeShared<FKeyframeTileChunk>();
				}
				Chunk->Tiles.Add(TilePair.Key, TilePair.Value);
			}
			TargetMesh.TileChunks.Reserve(NewChunks.Num());
			for (TPair<FIntPoint, TSharedPtr<FKeyframeTileChunk>>& ChunkPair : NewChunks)
			{
				ChunkPair.Value->Tiles.Shrink();
				int64 ChunkBytes = static_cast<int64>(sizeof(FKeyframeTileChunk))
					+ ChunkPair.Value->Tiles.GetAllocatedSize();
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& TilePair : ChunkPair.Value->Tiles)
				{
					ChunkBytes += TilePair.Value.RecentBuildMilliseconds.GetAllocatedSize();
				}
				ChunkPair.Value->AllocatedBytes = ChunkBytes;
				UniqueNewBytes += ChunkBytes;
				TargetMesh.TileChunks.Add(ChunkPair.Key, ChunkPair.Value);
			}
		}

		UniqueNewBytes += EstimateMeshBytes(TargetMesh.Metadata, false) + TargetMesh.TileChunks.GetAllocatedSize();
	}
	UniqueNewBytes += Keyframe.Meshes.GetAllocatedSize();
	Keyframe.EstimatedBytes = UniqueNewBytes;
	return Keyframe;
}

void FNavigationStateModel::MaterializeKeyframe(const FKeyframe& Keyframe, FNavigationCursorState& OutState)
{
	OutState = FNavigationCursorState();
	OutState.Time = Keyframe.Time;
	OutState.Meshes.Reserve(Keyframe.Meshes.Num());
	for (const TPair<uint64, FKeyframeMesh>& MeshPair : Keyframe.Meshes)
	{
		FNavigationCursorMesh& OutMesh = OutState.Meshes.Add(MeshPair.Key, MeshPair.Value.Metadata);
		int32 TotalTiles = 0;
		for (const TPair<FIntPoint, TSharedPtr<const FKeyframeTileChunk>>& ChunkPair : MeshPair.Value.TileChunks)
		{
			if (ChunkPair.Value)
			{
				TotalTiles += ChunkPair.Value->Tiles.Num();
			}
		}
		OutMesh.Tiles.Reserve(TotalTiles);
		for (const TPair<FIntPoint, TSharedPtr<const FKeyframeTileChunk>>& ChunkPair : MeshPair.Value.TileChunks)
		{
			if (!ChunkPair.Value)
			{
				continue;
			}
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& TilePair : ChunkPair.Value->Tiles)
			{
				OutMesh.Tiles.Add(TilePair.Key, TilePair.Value);
			}
		}
	}
}

int64 FNavigationStateModel::RecalculateCachedKeyframeBytes() const
{
	int64 Bytes = Keyframes.GetAllocatedSize();
	TSet<const FKeyframeTileChunk*> CountedChunks;
	for (const FKeyframe& Keyframe : Keyframes)
	{
		Bytes += Keyframe.Meshes.GetAllocatedSize();
		for (const TPair<uint64, FKeyframeMesh>& MeshPair : Keyframe.Meshes)
		{
			Bytes += EstimateMeshBytes(MeshPair.Value.Metadata, false) + MeshPair.Value.TileChunks.GetAllocatedSize();
			for (const TPair<FIntPoint, TSharedPtr<const FKeyframeTileChunk>>& ChunkPair : MeshPair.Value.TileChunks)
			{
				if (!ChunkPair.Value)
				{
					continue;
				}
				bool bAlreadyCounted = false;
				CountedChunks.Add(ChunkPair.Value.Get(), &bAlreadyCounted);
				if (!bAlreadyCounted)
				{
					Bytes += ChunkPair.Value->AllocatedBytes;
				}
			}
		}
	}
	return Bytes;
}

void FNavigationStateModel::EvictKeyframesToBudget(int64 IncomingBytes)
{
	if (MaxKeyframeBytes <= 0)
	{
		return;
	}
	// When over budget, thin every other keyframe (preserving uniform timeline coverage) and double KeyframeSpacing,
	// falling back to LRU eviction if a single pair still exceeds the cap.
	while (Keyframes.Num() > 1 && CachedKeyframeBytes + IncomingBytes > MaxKeyframeBytes)
	{
		if (Keyframes.Num() >= 4)
		{
			for (int32 Index = Keyframes.Num() - 1; Index >= 0; --Index)
			{
				if ((Index & 1) != 0)
				{
					Keyframes.RemoveAt(Index);
				}
			}
			KeyframeSpacing *= 2.;
			CachedKeyframeBytes = RecalculateCachedKeyframeBytes();
			continue;
		}
		int32 VictimIndex = INDEX_NONE;
		uint64 OldestUse = MAX_uint64;
		for (int32 Index = 0; Index < Keyframes.Num(); ++Index)
		{
			if (Keyframes[Index].LastUsed < OldestUse)
			{
				OldestUse = Keyframes[Index].LastUsed;
				VictimIndex = Index;
			}
		}
		if (VictimIndex == INDEX_NONE)
		{
			break;
		}
		Keyframes.RemoveAt(VictimIndex);
		CachedKeyframeBytes = RecalculateCachedKeyframeBytes();
	}
}

void FNavigationStateModel::ReadAt(double Time, double KeyframeInterval,
	FNavigationCursorState& OutState, FNavigationStateReplayPosition* OutPosition)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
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
		CachedKeyframeBytes = 0;
	}

	LastReplayCount = 0;
	SortEvents();
	int32 EventIndex = 0;
	// Copy only the nearest keyframe; copying every candidate made each read cost milliseconds.
	int32 NearestKeyframeIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Keyframes.Num(); ++Index)
	{
		if (Keyframes[Index].Time <= Time
			&& Keyframes[Index].NextEvent > EventIndex)
		{
			NearestKeyframeIndex = Index;
			EventIndex = Keyframes[Index].NextEvent;
		}
	}

	const bool bStartedFromKeyframe = NearestKeyframeIndex != INDEX_NONE;
	if (bStartedFromKeyframe)
	{
		Keyframes[NearestKeyframeIndex].LastUsed = ++KeyframeAccessCounter;
		MaterializeKeyframe(Keyframes[NearestKeyframeIndex], OutState);
	}
	else
	{
		OutState = FNavigationCursorState();
	}

	int32 BaseKeyframeIndex = NearestKeyframeIndex;
	TMap<uint64, TSet<FIntPoint>> DirtyChunksByMesh;
	TSet<uint64> ResetMeshes;
	double LastKeyframeTime = EventIndex == 0 ? -DBL_MAX : OutState.Time;
	while (Events.IsValidIndex(EventIndex) && Events[EventIndex]->Time <= Time)
	{
		const FNavigationStateEvent& Event = *Events[EventIndex++];
		Apply(Event, OutState);
		OutState.Time = Event.Time;
		++LastReplayCount;
		if (Event.bReset || Event.Kind == ENavigationRecordKind::ViewerWindow)
		{
			ResetMeshes.Add(Event.NavDataId);
		}
		else if (Event.Kind == ENavigationRecordKind::Tiles || Event.Kind == ENavigationRecordKind::Dirty
			|| Event.Kind == ENavigationRecordKind::DirtyMarks)
		{
			if (Event.Kind == ENavigationRecordKind::Tiles)
			{
				DirtyChunksByMesh.FindOrAdd(Event.NavDataId).Add(GetTileChunkKey(Event.Tile));
			}
			else
			{
				const TArray<FIntPoint>& Marked = Event.GetMarkedTiles();
				if (!Marked.IsEmpty())
				{
					TSet<FIntPoint>& MeshDirty = DirtyChunksByMesh.FindOrAdd(Event.NavDataId);
					for (const FIntPoint& Column : Marked)
					{
						MeshDirty.Add(GetTileChunkKey({Column.X, Column.Y, 0}));
					}
				}
			}
		}
		// Cache only after all deltas at a timestamp, so an exact-time seek is complete.
		if ((!Events.IsValidIndex(EventIndex) || Events[EventIndex]->Time > Event.Time) //-V781
			&& Event.Time - LastKeyframeTime >= KeyframeSpacing)
		{
			const int32 InsertIndex = Algo::LowerBoundBy(Keyframes, EventIndex, &FKeyframe::NextEvent);
			const bool bHasKeyframeAtIndex = Keyframes.IsValidIndex(InsertIndex) && Keyframes[InsertIndex].NextEvent == EventIndex;
			if (!bHasKeyframeAtIndex)
			{
				const FKeyframe* const BaseKeyframe = Keyframes.IsValidIndex(BaseKeyframeIndex)
					? &Keyframes[BaseKeyframeIndex] : nullptr;
				FKeyframe Keyframe = CaptureKeyframe(OutState, EventIndex, BaseKeyframe, DirtyChunksByMesh, ResetMeshes);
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
				const int32 FinalInsertIndex = Algo::LowerBoundBy(Keyframes, EventIndex, &FKeyframe::NextEvent);
				Keyframes.Insert(MoveTemp(Keyframe), FinalInsertIndex);
				// Recalculate after insertion so chunks shared from a base keyframe that thinning removed are still counted once.
				CachedKeyframeBytes = RecalculateCachedKeyframeBytes();
				EvictKeyframesToBudget(0);
				const int32 CurrentIndex = Algo::LowerBoundBy(Keyframes, EventIndex, &FKeyframe::NextEvent);
				BaseKeyframeIndex = Keyframes.IsValidIndex(CurrentIndex) && Keyframes[CurrentIndex].NextEvent == EventIndex
					? CurrentIndex : INDEX_NONE;
				DirtyChunksByMesh.Reset();
				ResetMeshes.Reset();
				LastKeyframeTime = Event.Time;
			}
		}
	}

	ApplyValidSnapshotsAt(Time, OutState);
	OutState.Time = Time;
	++ReplayCounters.ReadAtCalls;
	ReplayCounters.ReadAtFromBase += bStartedFromKeyframe ? 0 : 1;
	ReplayCounters.ReadAtEventsReplayed += LastReplayCount;
	ReplayCounters.ReadAtLong += LastReplayCount > 2000 ? 1 : 0;
	if (OutPosition)
	{
		OutPosition->StructureRevision = StructureRevision;
		OutPosition->NextEvent = EventIndex;
		OutPosition->Time = Time;
	}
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
	if (!bNewReplay && ReplayPtr->NextEvent > 0 && Events[ReplayPtr->NextEvent - 1]->Time > End)
	{
		ReplayPtr = &ScratchReplay;
	}
	FDirtyRequestReplay& Replay = *ReplayPtr;
	if (Replay.StructureRevision != StructureRevision)
	{
		Replay = FDirtyRequestReplay();
		Replay.StructureRevision = StructureRevision;
		++DirtyReplayRebuildCount;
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
	while (Events.IsValidIndex(InOutReplay.NextEvent) && Events[InOutReplay.NextEvent]->Time <= End)
	{
		const FNavigationStateEvent& Event = *Events[InOutReplay.NextEvent++];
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
	for (const FNavigationStateEventRef& EventRef : Events)
	{
		const FNavigationStateEvent& Event = *EventRef;
		if (Event.Time > End)
		{
			break;
		}
		if (Event.Time >= Begin && Event.NavDataId == NavDataId && Event.Tile == Tile
			&& Event.Kind == ENavigationRecordKind::Tiles && !Event.bReset && !Event.GetPolygonsPtr()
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
	TOptional<double> Threshold;
	for (const FNavigationStateEventRef& EventRef : Events)
	{
		const FNavigationStateEvent& Event = *EventRef;
		if (Event.Time > End)
		{
			break;
		}

		if (Event.NavDataId != NavDataId)
		{
			continue;
		}

		// Follows the setting updates in Apply, so a bar is slow exactly when the cursor state counts it.
		if (const FNavigationStateEventRarePayload* const Rare = Event.RarePayload.Get())
		{
			if (Rare->Setting == UE::Navigation::Rewind::SlowBuildSetting)
			{
				Threshold = Rare->SettingValue;
			}
			if (const double* const Value = Rare->Settings.Find(UE::Navigation::Rewind::SlowBuildSetting))
			{
				Threshold = *Value;
			}
		}
		if (Event.Time >= Begin && Event.Kind == ENavigationRecordKind::Tiles && !Event.GetPolygonsPtr()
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
	return Event.Kind == ENavigationRecordKind::Tiles && !Event.GetPolygonsPtr() && Event.TileState == ENavigationTileState::Rebuilt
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
	ActiveDirtyRequestIndices.Reset();
	for (int32 Index = 0; Index < DirtyRequests.Num(); ++Index)
	{
		if (DirtyRequests[Index].CompletedTime < 0. || !DirtyRequests[Index].ProvisionalRebuiltTiles.IsEmpty())
		{
			ActiveDirtyRequestIndices.Add(Index);
		}
	}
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
