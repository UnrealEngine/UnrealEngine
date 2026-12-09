// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingDrawData.h"

#include "NavMesh/NavMeshPath.h"

#include "AI/Navigation/NavigationTypes.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationRewindRenderingComponent.h"

bool FNavigationPathfindingDrawData::HasSamePickGeometry(const FNavigationPathfindingDrawData& Other) const
{
	if (Query != Other.Query || Points.Num() != Other.Points.Num() || Lines.Num() != Other.Lines.Num()
		|| DashedLines.Num() != Other.DashedLines.Num() || Triangles.Num() != Other.Triangles.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FNavigationPathfindingDrawPoint& Left = Points[Index];
		const FNavigationPathfindingDrawPoint& Right = Other.Points[Index];
		if (Left.Position != Right.Position || Left.Target != Right.Target || Left.Roles != Right.Roles
			|| Left.Size != Right.Size || Left.Shape != Right.Shape || Left.StrokeWidth != Right.StrokeWidth
			|| Left.bMerged != Right.bMerged || IsMarkerVisible(Left) != Other.IsMarkerVisible(Right))
		{
			return false;
		}
	}
	const auto LinesMatch = [](const TArray<FNavigationPathfindingDrawLine>& Left, const TArray<FNavigationPathfindingDrawLine>& Right)
	{
		for (int32 Index = 0; Index < Left.Num(); ++Index)
		{
			if (Left[Index].Start != Right[Index].Start || Left[Index].End != Right[Index].End
				|| Left[Index].Target != Right[Index].Target || Left[Index].Thickness != Right[Index].Thickness
				|| Left[Index].GapSize != Right[Index].GapSize)
			{
				return false;
			}
		}
		return true;
	};
	if (!LinesMatch(Lines, Other.Lines) || !LinesMatch(DashedLines, Other.DashedLines))
	{
		return false;
	}
	for (int32 Index = 0; Index < Triangles.Num(); ++Index)
	{
		const FNavigationPathfindingDrawTriangle& Left = Triangles[Index];
		const FNavigationPathfindingDrawTriangle& Right = Other.Triangles[Index];
		if (Left.A != Right.A || Left.B != Right.B || Left.C != Right.C || Left.Target != Right.Target)
		{
			return false;
		}
	}
	return true;
}

bool FNavigationPathfindingDrawData::IsLinkTraversal(const FNavigationRecordedLink& Link,
	uint64 LinkId, const FVector& Start, const FVector& End, bool* OutForward)
{
	const auto IsAtEnd = [&Link](const FVector& Position, const FVector& Primary, const FVector& Secondary)
	{
		return Link.bSegment ? FVector::DistSquared(Position, FMath::ClosestPointOnSegment(Position, Primary, Secondary)) <= 1. :
			Position.Equals(Primary, 1.);
	};

	const bool bForward = IsAtEnd(Start, Link.Start, Link.SecondaryStart) && IsAtEnd(End, Link.End, Link.SecondaryEnd);
	const bool bReverse = Link.bBidirectional && IsAtEnd(Start, Link.End, Link.SecondaryEnd)
		&& IsAtEnd(End, Link.Start, Link.SecondaryStart);
	if (OutForward)
	{
		*OutForward = bForward;
	}
	return LinkId == Link.Id && (bForward || bReverse);
}

bool FNavigationPathfindingDrawData::IsLinkOnPath(
	const UE::Navigation::FPathfindingRecord& Query, const FNavigationRecordedLink& Link)
{
	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query.IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query.Points);
	for (int32 Index = 0; Index + 1 < QueryPoints.Num(); ++Index)
	{
		const UE::Navigation::FPathfindingPoint& Start = QueryPoints[Index];
		const FVector& End = QueryPoints[Index + 1].Location;
		if ((Start.Link || FNavMeshNodeFlags(Start.Flags).IsNavLink())
			&& IsLinkTraversal(Link, Start.Link, Start.Location, End))
		{
			return true;
		}
	}

	return false;
}

TSharedPtr<const FNavigationPathfindingDrawData> FNavigationPathfindingViewModel::GetDrawData(
	uint64 WorldId, double DrawZOffset)
{
	const FQueryPtr Query = FindQuery(SelectedQuery);
	if (!Query || (WorldId && ResolveWorld(*Query) != WorldId))
	{
		return nullptr;
	}

	if (!DrawData || DrawData->Query != SelectedQuery || DrawQuery != Query || DrawRevision != Model.PathfindingStructureRevision
		|| DrawStateRevision != Model.StateModel.GetRevisionAt(Query->RecordingTime) || DrawOffset != DrawZOffset)
	{
		DrawData = FNavigationPathfindingDrawData::Build(Model, SelectedQuery, DrawZOffset);
		DrawQuery = Query;
		DrawRevision = Model.PathfindingStructureRevision;
		DrawStateRevision = Model.StateModel.GetRevisionAt(Query->RecordingTime);
		DrawOffset = DrawZOffset;
	}

	return DrawData;
}

bool FNavigationPathfindingViewModel::CanPreviewHoveredQuery(uint64 WorldId) const
{
	const FQueryPtr Query = FindQuery(HoveredItem.Query);

	return Query && WorldId && HoveredItem.Query != SelectedQuery && ResolveWorld(*Query) == WorldId;
}

TSharedPtr<const FNavigationPathfindingDrawData> FNavigationPathfindingViewModel::GetPreviewDrawData(
	uint64 WorldId, double DrawZOffset)
{
	const FQueryPtr Query = FindQuery(HoveredItem.Query);
	if (!Query || HoveredItem.Query == SelectedQuery || (WorldId && ResolveWorld(*Query) != WorldId))
	{
		return nullptr;
	}

	if (!PreviewDrawData || PreviewDrawData->Query != HoveredItem.Query || PreviewDrawQuery != Query
		|| PreviewDrawRevision != Model.PathfindingStructureRevision
		|| PreviewDrawStateRevision != Model.StateModel.GetRevisionAt(Query->RecordingTime) || PreviewDrawOffset != DrawZOffset)
	{
		PreviewDrawData = FNavigationPathfindingDrawData::Build(Model, HoveredItem.Query, DrawZOffset);
		PreviewDrawQuery = Query;
		PreviewDrawRevision = Model.PathfindingStructureRevision;
		PreviewDrawStateRevision = Model.StateModel.GetRevisionAt(Query->RecordingTime);
		PreviewDrawOffset = DrawZOffset;
	}

	return PreviewDrawData;
}

TSharedRef<FNavigationPathfindingDrawData> FNavigationPathfindingDrawData::Build(
	FNavigationEventReadModel& Model, FNavigationPathfindingQueryKey Key, double DrawZOffset)
{
	TSharedRef<FNavigationPathfindingDrawData> Data = MakeShared<FNavigationPathfindingDrawData>();
	Data->Query = Key;
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(Key);
	if (!Query)
	{
		return Data;
	}

	using EKind = ENavigationPathfindingTargetKind;
	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query->IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(*Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query->Points);
	Data->PathPointCount = QueryPoints.Num();
	Data->GeometryTime = Query->RecordingTime;
	Data->Offset = FVector(0., 0., DrawZOffset != 0. ? DrawZOffset + Query->AgentRadius / 10. : 0.);
	FNavigationCursorState State;
	Model.StateModel.ReadAt(Query->RecordingTime, 1., State);
	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(View.ResolveNavmesh(*Query));
	if (Mesh)
	{
		Data->Offset = UNavigationRewindRenderingComponent::GetDrawOffset(*Mesh, DrawZOffset);
	}

	const FVector Offset = Data->Offset;
	const FColor Color(134, 185, 239);
	const auto AddPoint = [Data, Offset](const FVector& Position, FNavigationPathfindingTarget Target, double Size, FColor PointColor)
	{
		Data->Points.Add({Position + Offset, Target, Size, PointColor});
		Data->Bounds += Position + Offset;
	};
	const FColor EndColor = Query->bPartial ? FColor(242, 200, 121) :
		Query->Result == static_cast<uint8>(ENavigationQueryResult::Success) ? FColor::White : FColor(239, 158, 172);
	const bool bFailed = !Query->bPartial && Query->Result != static_cast<uint8>(ENavigationQueryResult::Success);
	AddPoint(Query->Start, {Key, EKind::RequestedStart}, 8., bFailed ? EndColor : FColor::White);
	Data->Points.Last().StrokeWidth = bFailed ? 4.f : 3.f;
	Data->Points.Last().Shape = bFailed ? ENavigationPathfindingMarkerShape::Cross : ENavigationPathfindingMarkerShape::Circle;
	AddPoint(Query->End, {Key, EKind::RequestedEnd}, 10., EndColor);
	Data->Points.Last().StrokeWidth = bFailed ? 4.f : 3.f;
	const bool bRejected = Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt;
	if (!bRejected && Query->Diagnostics.bHasStartProjection)
	{
		AddPoint(Query->Diagnostics.ProjectedStart, {Key, EKind::ProjectedStart}, 7., Color);
		Data->Points.Last().Shape = ENavigationPathfindingMarkerShape::Circle;
	}

	if (!bRejected && Query->Diagnostics.bHasEndProjection)
	{
		AddPoint(Query->Diagnostics.ProjectedEnd, {Key, EKind::ProjectedEnd}, 7., Color);
		Data->Points.Last().Shape = ENavigationPathfindingMarkerShape::Circle;
	}

	for (int32 Index = 0; !bRejected && Index < QueryPoints.Num(); ++Index)
	{
		const UE::Navigation::FPathfindingPoint& Point = QueryPoints[Index];
		const bool bPartialEnd = Query->bPartial && Index + 1 == QueryPoints.Num();
		const bool bReturnedEnd = Index + 1 == QueryPoints.Num();
		AddPoint(Point.Location, {Key, EKind::Point, Point.Polygon, Index}, bReturnedEnd ? 10. : 7.,
			bPartialEnd ? FColor(242, 200, 121) : FColor::White);
		Data->Points.Last().bPartialEnd = bPartialEnd;
		Data->Points.Last().Shape = bReturnedEnd ? ENavigationPathfindingMarkerShape::Diamond : ENavigationPathfindingMarkerShape::Circle;
	}
	if (Query->bPartial && !QueryPoints.IsEmpty()
		&& FVector::DistSquared(QueryPoints.Last().Location, Query->End) >
			FMath::Square(UE::Navigation::Rewind::PathfindingMarkerTolerance))
	{
		Data->DashedLines.Add({QueryPoints.Last().Location + Offset, Query->End + Offset,
			{Key, EKind::DestinationGap}, FColor(242, 200, 121), 3.f});
	}

	for (int32 MarkerIndex = 0; MarkerIndex < Data->Points.Num(); ++MarkerIndex)
	{
		FNavigationPathfindingDrawPoint& Marker = Data->Points[MarkerIndex];
		const bool bEndpoint = Marker.Target.Kind != EKind::Point || Marker.Target.Index == 0
			|| Marker.Target.Index == QueryPoints.Num() - 1;
		Marker.Roles.Add(Marker.Target);
		if (!bEndpoint)
		{
			continue;
		}

		for (int32 PreviousIndex = 0; PreviousIndex < MarkerIndex; ++PreviousIndex)
		{
			FNavigationPathfindingDrawPoint& Previous = Data->Points[PreviousIndex];
			const bool bPreviousEndpoint = Previous.Target.Kind != EKind::Point
				|| Previous.Target.Index == 0 || Previous.Target.Index == QueryPoints.Num() - 1;
			if (!Previous.bMerged && bPreviousEndpoint && FVector::DistSquared(Previous.Position, Marker.Position)
				<= FMath::Square(UE::Navigation::Rewind::PathfindingMarkerTolerance))
			{
				Previous.Roles.Add(Marker.Target);
				Previous.Size = FMath::Max(Previous.Size, Marker.Size);
				if (Marker.Shape == ENavigationPathfindingMarkerShape::Diamond)
				{
					Previous.Shape = Marker.Shape;
				}

				if (Marker.bPartialEnd)
				{
					Previous.bPartialEnd = true;
					Previous.Color = Marker.Color;
				}

				Marker.bMerged = true;
				break;
			}
		}
	}

	for (FNavigationPathfindingDrawPoint& Marker : Data->Points)
	{
		if (Marker.bMerged)
		{
			continue;
		}

		bool bRequestedStart = false;
		bool bRequestedEnd = false;
		bool bReturnedStart = false;
		bool bReturnedEnd = false;
		for (const FNavigationPathfindingTarget& Role : Marker.Roles)
		{
			bRequestedStart |= Role.Kind == EKind::RequestedStart;
			bRequestedEnd |= Role.Kind == EKind::RequestedEnd;
			bReturnedStart |= Role.Kind == EKind::Point && Role.Index == 0;
			bReturnedEnd |= Role.Kind == EKind::Point && Role.Index == QueryPoints.Num() - 1;
		}

		FText RoleName;
		if ((bRequestedStart || bReturnedStart) && (bRequestedEnd || bReturnedEnd))
		{
			RoleName = NSLOCTEXT("NavigationPathfinding", "StartEnd", "Start / End");
		}
		else if (bRequestedStart && bReturnedStart)
		{
			RoleName = NSLOCTEXT("NavigationPathfinding", "Start", "Start");
		}
		else if (bRequestedEnd && bReturnedEnd)
		{
			RoleName = NSLOCTEXT("NavigationPathfinding", "End", "End");
		}
		else if (bRequestedStart || bRequestedEnd || bReturnedStart || bReturnedEnd
			|| Marker.Target.Kind == EKind::ProjectedStart || Marker.Target.Kind == EKind::ProjectedEnd)
		{
			RoleName = UE::Navigation::Rewind::GetPathfindingItemTitle(Marker.Target, QueryPoints.Num());
		}

		if (!RoleName.IsEmpty())
		{
			Marker.Label = RoleName;
		}
	}

	if (bRejected)
	{
		return Data;
	}

	Model.BuildPathfindingSegments(Query->Id, Data->Segments);
	for (const FNavigationPathfindingSegment& Segment : Data->Segments)
	{
		Data->Lines.Add({Segment.Start + Offset, Segment.End + Offset,
			{Key, EKind::Segment, 0, Segment.Index}, Color, 3.f});
	}

	const auto AddExtent = [Data, Key, Offset](const FVector& Center, const FVector& Extent, EKind Kind)
	{
		if (Extent.IsNearlyZero() || Extent.GetMin() < 0.)
		{
			return;
		}

		const FBox Box(Center + Offset - Extent, Center + Offset + Extent);
		Data->Bounds += Box;
		++Data->ExtentBoxes;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Start((Corner & 1) ? Box.Max.X : Box.Min.X,
				(Corner & 2) ? Box.Max.Y : Box.Min.Y, (Corner & 4) ? Box.Max.Z : Box.Min.Z);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (!(Corner & (1 << Axis)))
				{
					FVector End = Start;
					End[Axis] = Box.Max[Axis];
					Data->DashedLines.Add({Start, End, {Key, Kind}, FColor(239, 158, 172), 2.f});
					Data->DashedLines.Last().GapSize = 4.f;
				}
			}
		}
	};
	if (Query->bStartNotNavigable || Query->Diagnostics.Stage == ENavigationPathfindingStage::StartProjection)
	{
		AddExtent(Query->Start, Query->Diagnostics.Extent, EKind::StartExtent);
	}

	if (Query->bEndNotNavigable || Query->Diagnostics.Stage == ENavigationPathfindingStage::EndProjection)
	{
		AddExtent(Query->End, Query->Diagnostics.Extent, EKind::EndExtent);
	}

	if (!Mesh || Mesh->bRemoved)
	{
		Data->MissingPolygons = Query->Diagnostics.GetCorridorCount();
		return Data;
	}

	struct FCorridorTriangle
	{
		const FNavigationTilePolygons* Polygons = nullptr;
		int32 PolygonIndex = INDEX_NONE;
		int32 TriangleIndex = INDEX_NONE;
	};
	UE::Navigation::FUnpackedPathfindingCorridor UnpackedCorridor;
	if (Query->Diagnostics.IsCorridorPacked())
	{
		UE::Navigation::UnpackPathfindingCorridor(Query->Diagnostics, UnpackedCorridor);
	}
	const TArray<uint64>& Corridor = Query->Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Query->Diagnostics.Corridor;
	const TSet<uint64> CorridorRefs(Corridor);
	TSet<uint64> RecordedLinkPolygons;
	TMap<uint64, TArray<FCorridorTriangle>> CorridorTriangles;
	for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
	{
		const FNavigationTilePolygons* const Polygons = Tile.Value.Polygons.Get();
		if (!Polygons || !Mesh->IsTileGeometryVisible(Tile.Key) || Tile.Value.PolygonTime < Tile.Value.LastRebuilt
			|| Tile.Value.State == ENavigationTileState::Removed)
		{
			continue;
		}

		for (const FNavigationRecordedLink& Link : Polygons->Links)
		{
			for (int32 PointIndex = 0; PointIndex + 1 < QueryPoints.Num(); ++PointIndex)
			{
				const UE::Navigation::FPathfindingPoint& Point = QueryPoints[PointIndex];
				if ((Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink()) && CorridorRefs.Contains(Point.Polygon)
					&& IsLinkTraversal(Link, Point.Link, Point.Location, QueryPoints[PointIndex + 1].Location))
				{
					RecordedLinkPolygons.Add(Point.Polygon);
				}
			}
		}

		for (int32 Index = 0; Index + 2 < Polygons->TriangleIndices.Num(); Index += 3)
		{
			if (!Polygons->TrianglePolygons.IsValidIndex(Index / 3))
			{
				continue;
			}

			const int32 PolygonIndex = Polygons->TrianglePolygons[Index / 3];
			const uint64 PolygonRef = Polygons->PolyRefBase + PolygonIndex;
			if (Polygons->Areas.IsValidIndex(PolygonIndex) && CorridorRefs.Contains(PolygonRef))
			{
				CorridorTriangles.FindOrAdd(PolygonRef).Add({Polygons, PolygonIndex, Index});
			}
		}
	}

	for (const uint64 PolygonRef : Corridor)
	{
		bool bFound = RecordedLinkPolygons.Contains(PolygonRef);
		const TArray<FCorridorTriangle>* const Triangles = CorridorTriangles.Find(PolygonRef);
		if (Triangles)
		{
			for (const FCorridorTriangle& Triangle : *Triangles)
			{
				const FNavigationTilePolygons& Polygons = *Triangle.Polygons;
				const int32 A = Polygons.TriangleIndices[Triangle.TriangleIndex];
				const int32 B = Polygons.TriangleIndices[Triangle.TriangleIndex + 1];
				const int32 C = Polygons.TriangleIndices[Triangle.TriangleIndex + 2];
				if (!Polygons.Vertices.IsValidIndex(A) || !Polygons.Vertices.IsValidIndex(B) || !Polygons.Vertices.IsValidIndex(C))
				{
					continue;
				}

				const FNavigationPathfindingTarget Target{Key, EKind::Polygon, PolygonRef, Triangle.PolygonIndex};
				const FVector PA = Polygons.Vertices[A] + Offset;
				const FVector PB = Polygons.Vertices[B] + Offset;
				const FVector PC = Polygons.Vertices[C] + Offset;
				Data->Triangles.Add({PA, PB, PC, Target});
				Data->Lines.Add({PA, PB, Target, Color, 1.5f});
				Data->Lines.Add({PB, PC, Target, Color, 1.5f});
				Data->Lines.Add({PC, PA, Target, Color, 1.5f});
				Data->Bounds += PA;
				Data->Bounds += PB;
				Data->Bounds += PC;
				bFound = true;
			}
		}

		Data->CorridorPolygons += bFound;
		Data->MissingPolygons += !bFound;
	}

	for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
	{
		const FNavigationTilePolygons* const Polygons = Tile.Value.Polygons.Get();
		if (!Polygons || !Mesh->IsTileGeometryVisible(Tile.Key) || Tile.Value.PolygonTime < Tile.Value.LastRebuilt
			|| Tile.Value.State == ENavigationTileState::Removed)
		{
			continue;
		}

		for (const FNavigationRecordedLink& Link : Polygons->Links)
		{
			const bool bOnPath = IsLinkOnPath(*Query, Link);
			if (!bOnPath)
			{
				continue;
			}

			FNavMeshSceneProxyData LinkData;
			LinkData.NavMeshDrawOffset = Offset;
			UNavigationRewindRenderingComponent::GatherLinkLines(*Mesh, Link, LinkData);
			FNavigationPathfindingTarget Target{Key, EKind::Link, Link.Id, Data->Links.Add(Link)};
			Target.SetLinkInstance(Link);
			if (Link.bSegment && LinkData.NavLinkLines.Num() >= 16)
			{
				for (int32 Segment = 0; Segment < 8; ++Segment)
				{
					const FDebugRenderSceneProxy::FDebugLine& Left = LinkData.NavLinkLines[Segment];
					const FDebugRenderSceneProxy::FDebugLine& Right = LinkData.NavLinkLines[Segment + 8];
					Data->Triangles.Add({Left.Start, Left.End, Right.Start, Target});
					Data->Triangles.Add({Right.Start, Left.End, Right.End, Target});
				}
			}
			for (const FDebugRenderSceneProxy::FDebugLine& Line : LinkData.NavLinkLines)
			{
				Data->Lines.Add({Line.Start, Line.End, Target, Color, 3.f});
				Data->Bounds += Line.Start;
				Data->Bounds += Line.End;
			}

			// A segment link spans a whole edge, so the path crosses it at points between the drawn arcs.
			// An arc through the path's own traversal points joins the link to the path.
			for (int32 PointIndex = 0; Link.bSegment && PointIndex + 1 < QueryPoints.Num(); ++PointIndex)
			{
				const UE::Navigation::FPathfindingPoint& TraversalStart = QueryPoints[PointIndex];
				const FVector& TraversalEnd = QueryPoints[PointIndex + 1].Location;
				if ((TraversalStart.Link || FNavMeshNodeFlags(TraversalStart.Flags).IsNavLink())
					&& IsLinkTraversal(Link, TraversalStart.Link, TraversalStart.Location, TraversalEnd))
				{
					TArray<FDebugRenderSceneProxy::FDebugLine> TraversalLines;
					UNavigationRewindRenderingComponent::GatherArc(TraversalStart.Location, TraversalEnd, Offset, TraversalLines);
					for (const FDebugRenderSceneProxy::FDebugLine& Line : TraversalLines)
					{
						Data->Lines.Add({Line.Start, Line.End, Target, Color, 3.f});
						Data->Bounds += Line.Start;
						Data->Bounds += Line.End;
					}
				}
			}
		}
	}

	return Data;
}

bool FNavigationPathfindingDrawData::IsMarkerVisible(const FNavigationPathfindingDrawPoint& Point,
	const FNavigationPathfindingTarget* Selected) const
{
	if (Point.bMerged)
	{
		return false;
	}

	const bool bIntermediate = Point.Target.Kind == ENavigationPathfindingTargetKind::Point &&
		Point.Target.Index > 0 && Point.Target.Index < PathPointCount - 1;
	const bool bSelectedPoint = Selected && Selected->Query == Point.Target.Query
		&& Selected->Kind == Point.Target.Kind && Selected->Index == Point.Target.Index;

	return !bIntermediate || bSelectedPoint || (Selected && Point.Roles.Contains(*Selected));
}

FNavigationPathfindingHit FNavigationPathfindingDrawData::Pick(const FVector& Origin, const FVector& Direction,
	double Constant, double PerDistance, double SurfaceDepth, const FNavigationPathfindingPickView* View,
	const FNavigationPathfindingTarget* Selected) const
{
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationPathfindingHit Hit;
	int32 BestPriority = MAX_int32;
	const auto Priority = [](EKind Kind)
	{
		return Kind == EKind::Point || Kind == EKind::RequestedStart || Kind == EKind::RequestedEnd
			|| Kind == EKind::ProjectedStart || Kind == EKind::ProjectedEnd ? 0 :
			Kind == EKind::Link ? 1 : Kind == EKind::Segment ? 2 : Kind == EKind::Polygon ? 4 : 3;
	};
	const auto Consider = [&Hit, &BestPriority, SurfaceDepth, Priority](const FNavigationPathfindingTarget& Target, double Depth, double Pixels)
	{
		if (Depth < 0. || Depth > SurfaceDepth + 20. || Pixels > 7.)
		{
			return;
		}

		const int32 Rank = Priority(Target.Kind);
		++Hit.Candidates;
		const bool bNearer = !Hit.bHit || Depth < Hit.Distance - 20.;
		const bool bSameDepth = Hit.bHit && FMath::Abs(Depth - Hit.Distance) <= 20.;
		if (bNearer || (bSameDepth && (Pixels < Hit.Pixels - 0.5 || (FMath::Abs(Pixels - Hit.Pixels) <= 0.5 && Rank < BestPriority))))
		{
			if (Hit.bHit)
			{
				Hit.CompetingTarget = Hit.Target;
			}
			Hit.Target = Target;
			Hit.Distance = Depth;
			Hit.Pixels = Pixels;
			Hit.bHit = true;
			BestPriority = Rank;
		}
		else if (Target != Hit.Target)
		{
			Hit.CompetingTarget = Target;
		}
	};
	for (const FNavigationPathfindingDrawTriangle& Triangle : Triangles)
	{
		const FVector Edge1 = Triangle.B - Triangle.A;
		const FVector Edge2 = Triangle.C - Triangle.A;
		const FVector P = FVector::CrossProduct(Direction, Edge2);
		const double Determinant = FVector::DotProduct(Edge1, P);
		if (FMath::Abs(Determinant) < UE_DOUBLE_SMALL_NUMBER)
		{
			continue;
		}

		const double Inverse = 1. / Determinant;
		const FVector T = Origin - Triangle.A;
		const double U = FVector::DotProduct(T, P) * Inverse;
		const FVector Q = FVector::CrossProduct(T, Edge1);
		const double V = FVector::DotProduct(Direction, Q) * Inverse;
		if (U >= 0. && V >= 0. && U + V <= 1.)
		{
			const double Depth = FVector::DotProduct(Edge2, Q) * Inverse;
			const FVector4 Clip = View ? View->ViewProjection.TransformFVector4(FVector4(Origin + Direction * Depth, 1.)) : FVector4(0., 0., 0., 1.);
			if (Clip.W > 0. && Clip.Z <= Clip.W)
			{
				Consider(Triangle.Target, Depth, 7.);
			}
		}
	}

	const auto Project = [View](const FVector4& Clip)
	{
		return FVector2D(View->ViewRect.Min) + FVector2D(
			(0.5 + 0.5 * Clip.X / Clip.W) * View->ViewRect.Width(),
			(0.5 - 0.5 * Clip.Y / Clip.W) * View->ViewRect.Height());
	};
	const auto DistanceToSegment = [](const FVector2D& Point, const FVector2D& Start, const FVector2D& End, double& OutAlpha)
	{
		const FVector2D Delta = End - Start;
		OutAlpha = Delta.SizeSquared() > 1.e-12
			? FMath::Clamp(FVector2D::DotProduct(Point - Start, Delta) / Delta.SizeSquared(), 0., 1.) : 0.;
		return (Point - Start - Delta * OutAlpha).Size();
	};
	const auto PickLine = [&Consider, &Origin, &Direction, Constant, PerDistance, SurfaceDepth,
		View, &Project, &DistanceToSegment](const FNavigationPathfindingDrawLine& Line)
	{
		if (Line.Target.Kind == EKind::Polygon)
		{
			return;
		}

		FVector Start = Line.Start;
		FVector End = Line.End;
		const auto Clip = [&Start, &End](double StartDistance, double EndDistance)
		{
			return FNavigationRewindLabelHelper::ClipDashedLineDepth(Start, End, StartDistance, EndDistance);
		};
		if (!Clip(FVector::DotProduct(Start - Origin, Direction), FVector::DotProduct(End - Origin, Direction))
			|| !Clip(SurfaceDepth + 20. - FVector::DotProduct(Start - Origin, Direction),
				SurfaceDepth + 20. - FVector::DotProduct(End - Origin, Direction)))
		{
			return;
		}

		if (View)
		{
			FVector4 A = View->ViewProjection.TransformFVector4(FVector4(Start, 1.));
			FVector4 B = View->ViewProjection.TransformFVector4(FVector4(End, 1.));
			if (!Clip(A.W - A.Z, B.W - B.Z))
			{
				return;
			}

			A = View->ViewProjection.TransformFVector4(FVector4(Start, 1.));
			B = View->ViewProjection.TransformFVector4(FVector4(End, 1.));
			if (A.W <= 0. || B.W <= 0.)
			{
				return;
			}

			double Alpha = 0.;
			const double Pixels = DistanceToSegment(View->Pointer, Project(A), Project(B), Alpha);
			const double WorldAlpha = Alpha * A.W / ((1. - Alpha) * B.W + Alpha * A.W);
			Consider(Line.Target, FVector::DotProduct(FMath::Lerp(Start, End, WorldAlpha) - Origin, Direction), Pixels);
			return;
		}

		const FVector A = Start - Origin;
		const FVector Delta = End - Start;
		const double Depth = FVector::DotProduct(A, Direction);
		const double DepthDelta = FVector::DotProduct(Delta, Direction);
		const FVector Perpendicular = A - Direction * Depth;
		const FVector PerpendicularDelta = Delta - Direction * DepthDelta;
		const double Scale = FMath::Max(1.e-6, Constant + PerDistance * Depth);
		const double ScaleDelta = PerDistance * DepthDelta;
		const double Squared = Perpendicular.SizeSquared();
		const double Dot = FVector::DotProduct(Perpendicular, PerpendicularDelta);
		const double Denominator = Scale * PerpendicularDelta.SizeSquared() - ScaleDelta * Dot;
		const double Stationary = FMath::Abs(Denominator) > 1.e-12
			? FMath::Clamp((ScaleDelta * Squared - Scale * Dot) / Denominator, 0., 1.) : 0.;
		double BestPixels = DBL_MAX;
		double BestDepth = 0.;
		for (const double Alpha : {0., 1., Stationary})
		{
			const double Pixels = (Perpendicular + PerpendicularDelta * Alpha).Size()
				/ FMath::Max(1.e-6, Scale + ScaleDelta * Alpha);
			if (Pixels < BestPixels)
			{
				BestPixels = Pixels;
				BestDepth = Depth + DepthDelta * Alpha;
			}
		}

		Consider(Line.Target, BestDepth, BestPixels);
	};
	for (const FNavigationPathfindingDrawLine& Line : Lines)
	{
		PickLine(Line);
	}
	for (const FNavigationPathfindingDrawLine& Line : DashedLines)
	{
		PickLine(Line);
	}

	for (const FNavigationPathfindingDrawPoint& Point : Points)
	{
		if (!IsMarkerVisible(Point, Selected))
		{
			continue;
		}

		const double PointDepth = FVector::DotProduct(Point.Position - Origin, Direction);
		FVector2D MarkerOffset;
		if (View)
		{
			const FVector4 Clip = View->ViewProjection.TransformFVector4(FVector4(Point.Position, 1.));
			if (Clip.W <= 0. || Clip.W < Clip.Z)
			{
				continue;
			}

			MarkerOffset = View->Pointer - Project(Clip);
		}
		else
		{
			FVector Right;
			FVector Up;
			Direction.FindBestAxisVectors(Right, Up);
			const FVector Delta = Point.Position - Origin;
			MarkerOffset = FVector2D(FVector::DotProduct(Delta, Right), FVector::DotProduct(Delta, Up))
				/ FMath::Max(1.e-6, Constant + PerDistance * PointDepth);
		}

		double Pixels = 0.;
		double Alpha = 0.;
		if (Point.Shape == ENavigationPathfindingMarkerShape::Cross)
		{
			Pixels = FMath::Min(DistanceToSegment(MarkerOffset, FVector2D(-Point.Size), FVector2D(Point.Size), Alpha),
				DistanceToSegment(MarkerOffset, FVector2D(-Point.Size, Point.Size), FVector2D(Point.Size, -Point.Size), Alpha));
		}
		else
		{
			const int32 Sides = Point.Shape == ENavigationPathfindingMarkerShape::Diamond ? 4 : 32;
			Pixels = DBL_MAX;
			bool bInside = true;
			for (int32 Side = 0; Side < Sides; ++Side)
			{
				const double Angle = Side * 2. * UE_DOUBLE_PI / Sides;
				const double NextAngle = (Side + 1) * 2. * UE_DOUBLE_PI / Sides;
				const FVector2D A(FMath::Cos(Angle) * Point.Size, FMath::Sin(Angle) * Point.Size);
				const FVector2D B(FMath::Cos(NextAngle) * Point.Size, FMath::Sin(NextAngle) * Point.Size);
				bInside &= FVector2D::CrossProduct(B - A, MarkerOffset - A) >= 0.;
				Pixels = FMath::Min(Pixels, DistanceToSegment(MarkerOffset, A, B, Alpha));
			}

			Pixels = bInside ? 0. : Pixels;
		}

		Consider(Point.Target, PointDepth, Pixels);
		if (Pixels <= 7. && PointDepth >= 0. && PointDepth <= SurfaceDepth + 20. && Hit.Target == Point.Target)
		{
			for (const FNavigationPathfindingTarget& Role : Point.Roles)
			{
				if (Role != Point.Target)
				{
					Hit.CompetingTarget = Role;
					++Hit.Candidates;
				}
			}
		}
	}

	return Hit;
}
