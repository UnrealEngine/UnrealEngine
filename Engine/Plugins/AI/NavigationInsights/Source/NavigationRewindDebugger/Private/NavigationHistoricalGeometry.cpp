// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationHistoricalGeometry.h"

#include "NavMesh/NavMeshPath.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPathfindingViewModel.h"

#define LOCTEXT_NAMESPACE "NavigationHistoricalGeometry"

namespace UE::Navigation::Rewind
{
	FHistoricalItemMetadata ReadHistoricalItemMetadata(const FPathfindingRecord* Query,
		const FNavigationTilePolygons& Polygons, int32 PolygonIndex, int32 LinkIndex, int32 TraversalPointIndex)
	{
		FHistoricalItemMetadata Result;
		const FNavigationRecordedLink* const Link = Polygons.Links.IsValidIndex(LinkIndex) ? &Polygons.Links[LinkIndex] : nullptr;
		const bool bHasPolygon = Polygons.Areas.IsValidIndex(PolygonIndex);
		if (Query)
		{
			const FPathfindingRecordedDiagnostics& Diagnostics = Query->Diagnostics;
			int32 CorridorIndex = INDEX_NONE;
			if (Link)
			{
				TArray<FPathfindingPoint> UnpackedPoints;
				const TConstArrayView<FPathfindingPoint> PointsView = Query->IsPointsPacked()
					? (UnpackPathfindingPoints(*Query, UnpackedPoints), TConstArrayView<FPathfindingPoint>(UnpackedPoints))
					: TConstArrayView<FPathfindingPoint>(Query->Points);
				for (int32 Index = 0; Index + 1 < PointsView.Num(); ++Index)
				{
					const FPathfindingPoint& Point = PointsView[Index];
					if ((TraversalPointIndex == INDEX_NONE || TraversalPointIndex == Index)
						&& (Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink())
						&& FNavigationPathfindingDrawData::IsLinkTraversal(*Link, Point.Link,
							Point.Location, PointsView[Index + 1].Location))
					{
						const int32 MatchedIndex = FindPathfindingCorridorIndex(Diagnostics, Point.Polygon);
						if (Result.bInCorridor && CorridorIndex != MatchedIndex)
						{
							return Result;
						}
						Result.bInCorridor = true;
						CorridorIndex = MatchedIndex;
					}
				}
			}
			else if (bHasPolygon)
			{
				CorridorIndex = FindPathfindingCorridorIndex(Diagnostics, Polygons.PolyRefBase + PolygonIndex);
				Result.bInCorridor = CorridorIndex != INDEX_NONE;
			}

			if (Result.bInCorridor)
			{
				uint8 Area = 0;
				uint16 Flags = 0;
				const bool bHasAreas = Diagnostics.IsCorridorPacked()
					? (Diagnostics.PackedCorridorPresenceMask & 1) != 0
					: Diagnostics.CorridorAreas.IsValidIndex(CorridorIndex);
				const bool bHasFlags = Diagnostics.bHasCorridorFlags && (Diagnostics.IsCorridorPacked()
					? (Diagnostics.PackedCorridorPresenceMask & 2) != 0
					: Diagnostics.CorridorFlags.IsValidIndex(CorridorIndex));
				if (ReadPathfindingCorridorMetadata(Diagnostics, CorridorIndex,
					bHasAreas ? &Area : nullptr, bHasFlags ? &Flags : nullptr))
				{
					if (bHasAreas)
					{
						Result.Area = Area;
					}
					if (bHasFlags)
					{
						Result.Flags = Flags;
					}
				}
				return Result;
			}
		}

		if (Link)
		{
			Result.Area = Link->Area;
		}
		else if (bHasPolygon)
		{
			Result.Area = Polygons.Areas[PolygonIndex];
		}
		return Result;
	}

	TOptional<FIntPoint> GetTileCoordinate(const FNavigationCursorMesh& Mesh, const FVector& WorldLocation)
	{
		if (!Mesh.TileGrid.IsSet() || !Mesh.TileGrid->IsValid())
		{
			return TOptional<FIntPoint>();
		}

		// A tile column spans -Origin - (Index + 1) * TileSize to -Origin - Index * TileSize in world axes.
		const FNavigationRecordedTileGrid& Grid = Mesh.TileGrid.GetValue();
		return FIntPoint(FMath::FloorToInt((-Grid.RecastOrigin.X - WorldLocation.X) / Grid.TileSize),
			FMath::FloorToInt((-Grid.RecastOrigin.Z - WorldLocation.Y) / Grid.TileSize));
	}

	static bool ContainsPolygon(const FNavigationTilePolygons& Polygons, uint64 Ref)
	{
		return Ref >= Polygons.PolyRefBase && Ref - Polygons.PolyRefBase < static_cast<uint64>(Polygons.Areas.Num());
	}

	FText GetHistoricalGeometryReasonText(const FHistoricalGeometryResult& Result)
	{
		const FText Tile = Result.TileCoordinate.IsSet() ?
			FText::Format(LOCTEXT("TileCoordinates", "tile ({0}, {1})"),
				Result.TileCoordinate->X, Result.TileCoordinate->Y) :
			LOCTEXT("TileUnknown", "its tile");
		switch (Result.Reason)
		{
		case EHistoricalGeometryReason::NavmeshNotRecorded:
			return LOCTEXT("ReasonNoNavmesh", "The navmesh had no recorded state at this pathfind's time.");
		case EHistoricalGeometryReason::NavmeshRemoved:
			return LOCTEXT("ReasonRemoved", "The navmesh was removed at this pathfind's time.");
		case EHistoricalGeometryReason::OtherWorld:
			return LOCTEXT("ReasonOtherWorld", "The navmesh was recorded in another world.");
		case EHistoricalGeometryReason::AmbiguousLink:
			return LOCTEXT("ReasonAmbiguousLink", "More than one recorded link matches this one, so its shape is ambiguous.");
		case EHistoricalGeometryReason::TileNotRecorded:
			return FText::Format(LOCTEXT("ReasonNoTile", "No state of {0} was recorded at this pathfind's time."), Tile);
		case EHistoricalGeometryReason::TileOutsideWindow:
			return FText::Format(LOCTEXT("ReasonOutsideWindow",
				"The tile was outside every polygon recording window at this pathfind's time: {0}."), Tile);
		case EHistoricalGeometryReason::NoSnapshot:
			return FText::Format(LOCTEXT("ReasonNoSnapshot",
				"No polygon snapshot of {0} was recorded for this rebuild."), Tile);
		case EHistoricalGeometryReason::ItemNotInSnapshot:
			return FText::Format(LOCTEXT("ReasonNotInSnapshot",
				"The polygon snapshot of {0} does not contain this item."), Tile);
		default:
			break;
		}

		return FText::GetEmpty();
	}

	namespace
	{
		/** Finds the item in a visible tile of the state. */
		bool FindInState(const FNavigationCursorState& State, uint64 MeshId, const FNavigationPathfindingTarget& Selected,
			TFunctionRef<bool(const FNavigationRecordedLink&)> MatchesSelectedLink, FHistoricalGeometryResult& InOutResult)
		{
			const FNavigationCursorMesh* const Mesh = State.Meshes.Find(MeshId);
			if (!Mesh)
			{
				return false;
			}

			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
			{
				if (!Tile.Value.HasCurrentPolygons() || !Mesh->IsTileGeometryVisible(Tile.Key))
				{
					continue;
				}

				const FNavigationTilePolygons& Polygons = *Tile.Value.Polygons;
				int32 PolygonIndex = INDEX_NONE;
				int32 LinkIndex = INDEX_NONE;
				if (Selected.Kind == ENavigationPathfindingTargetKind::Polygon && ContainsPolygon(Polygons, Selected.ItemId))
				{
					PolygonIndex = static_cast<int32>(Selected.ItemId - Polygons.PolyRefBase);
				}
				else if (Selected.Kind == ENavigationPathfindingTargetKind::Link)
				{
					LinkIndex = Polygons.Links.IndexOfByPredicate(MatchesSelectedLink);
				}

				if (PolygonIndex != INDEX_NONE || LinkIndex != INDEX_NONE)
				{
					InOutResult.Reason = EHistoricalGeometryReason::Found;
					InOutResult.NavDataId = MeshId;
					InOutResult.Tile = Tile.Key;
					InOutResult.PolygonIndex = PolygonIndex;
					InOutResult.LinkIndex = LinkIndex;
					InOutResult.TileCoordinate = FIntPoint(Tile.Key.X, Tile.Key.Y);
					return true;
				}
			}

			return false;
		}

		/** Counts matching links in visible tiles. */
		int32 CountMatchingLinks(const FNavigationCursorMesh& Mesh,
			TFunctionRef<bool(const FNavigationRecordedLink&)> MatchesSelectedLink)
		{
			int32 MatchingLinks = 0;
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
			{
				if (Tile.Value.HasCurrentPolygons() && Mesh.IsTileGeometryVisible(Tile.Key))
				{
					for (const FNavigationRecordedLink& Link : Tile.Value.Polygons->Links)
					{
						MatchingLinks += MatchesSelectedLink(Link);
					}
				}
			}

			return MatchingLinks;
		}

		/** The path point that starts the selected link traversal: the one the target names, else the first with the link's ID. */
		int32 FindLinkPointIndex(TConstArrayView<UE::Navigation::FPathfindingPoint> Points, const FNavigationPathfindingTarget& Selected)
		{
			if (Points.IsValidIndex(Selected.TraversalPointIndex) && Points.IsValidIndex(Selected.TraversalPointIndex + 1))
			{
				return Selected.TraversalPointIndex;
			}

			for (int32 Index = 0; Index < Points.Num(); ++Index)
			{
				const UE::Navigation::FPathfindingPoint& Point = Points[Index];
				if (Point.Link == Selected.ItemId && (Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink()))
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}

		/** Where the recorded path says the item is, for naming the tile when no snapshot holds it. */
		TOptional<FVector> FindItemLocation(const UE::Navigation::FPathfindingRecord& Query,
			const FNavigationPathfindingTarget& Selected)
		{
			TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
			TConstArrayView<UE::Navigation::FPathfindingPoint> Points(Query.Points);
			if (Query.IsPointsPacked())
			{
				UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints);
				Points = UnpackedPoints;
			}
			if (Selected.Kind == ENavigationPathfindingTargetKind::Link)
			{
				const int32 Index = FindLinkPointIndex(Points, Selected);
				return Index != INDEX_NONE ? TOptional<FVector>(Points[Index].Location) : TOptional<FVector>();
			}

			for (const UE::Navigation::FPathfindingPoint& Candidate : Points)
			{
				if (Selected.Kind == ENavigationPathfindingTargetKind::Polygon && Candidate.Polygon == Selected.ItemId)
				{
					return TOptional<FVector>(Candidate.Location);
				}
			}
			return TOptional<FVector>();
		}

		/**
		 * Resolves the tile column that owns PolygonRef from recorded polygon snapshots or path tile drops
		 * before falling back to world location, which avoids misclassifying points on a tile border.
		 */
		TOptional<FIntPoint> FindPolygonTileCoordinate(const FNavigationEventReadModel& Model,
			const FNavigationCursorMesh& Mesh, uint64 NavDataId, uint64 PolygonRef)
		{
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Tiles)
			{
				if (Tile.Value.Polygons && ContainsPolygon(*Tile.Value.Polygons, PolygonRef))
				{
					return FIntPoint(Tile.Key.X, Tile.Key.Y);
				}
			}

			for (const TSharedPtr<const FNavigationPathTileDrop>& Drop : Model.PathTileDrops)
			{
				if (Drop && Drop->NavDataId == NavDataId && Drop->PolyRefMask != 0
					&& Drop->TileRefs.Contains(PolygonRef & ~Drop->PolyRefMask))
				{
					return Drop->Coordinate;
				}
			}

			for (const FNavigationStateEventRef& EventRef : Model.StateModel.GetEvents())
			{
				const FNavigationStateEvent& Event = *EventRef;
				if (const FNavigationTilePolygons* const TilePolygons = Event.GetPolygonsPtr();
					Event.Kind == ENavigationRecordKind::Tiles && Event.NavDataId == NavDataId
					&& TilePolygons && Event.TileState != ENavigationTileState::Removed
					&& ContainsPolygon(*TilePolygons, PolygonRef))
				{
					return FIntPoint(Event.Tile.X, Event.Tile.Y);
				}
			}

			return TOptional<FIntPoint>();
		}
	}

	FHistoricalGeometryResult FindHistoricalGeometry(FNavigationEventReadModel& Model,
		const UE::Navigation::FPathfindingRecord& Query, const FNavigationPathfindingTarget& Selected)
	{
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		FHistoricalGeometryResult Result;
		Model.StateModel.ReadAt(Query.RecordingTime, 1., Result.State);
		const uint64 MeshId = View.ResolveNavmesh(Query);
		const FNavigationCursorMesh* const Mesh = Result.State.Meshes.Find(MeshId);
		const FNavigationRecordedMesh* const RecordedMesh = Model.Meshes.FindByPredicate(
			[MeshId](const FNavigationRecordedMesh& Candidate)
			{
				return Candidate.ObjectId == ::RewindDebugger::FObjectId(MeshId);
			});
		if (!Mesh || !RecordedMesh)
		{
			Result.Reason = EHistoricalGeometryReason::NavmeshNotRecorded;
			return Result;
		}

		if (Mesh->bRemoved)
		{
			Result.Reason = EHistoricalGeometryReason::NavmeshRemoved;
			return Result;
		}

		if (RecordedMesh->WorldId != View.ResolveWorld(Query))
		{
			Result.Reason = EHistoricalGeometryReason::OtherWorld;
			return Result;
		}

		const TSharedRef<FNavigationPathfindingDrawData> SelectedData =
			FNavigationPathfindingDrawData::Build(Model, Selected.Query, 0.);
		const FNavigationRecordedLink* const SelectedLink = Selected.Kind == ENavigationPathfindingTargetKind::Link
			&& SelectedData->Links.IsValidIndex(Selected.Index)
			&& Selected.MatchesLink(SelectedData->Links[Selected.Index]) ?
			&SelectedData->Links[Selected.Index] : nullptr;
		const bool bIsLink = Selected.Kind == ENavigationPathfindingTargetKind::Link;
		FVector TraversalStart;
		FVector TraversalEnd;
		const bool bHasTraversal = UE::Navigation::ReadPathfindingPointLocation(Query, Selected.TraversalPointIndex, TraversalStart)
			&& UE::Navigation::ReadPathfindingPointLocation(Query, Selected.TraversalPointIndex + 1, TraversalEnd);
		const auto MatchesSelectedLink = [&Selected, SelectedLink, TraversalStart, TraversalEnd, bHasTraversal](const FNavigationRecordedLink& Link)
		{
			if (!Selected.MatchesLink(Link))
			{
				return false;
			}
			if (SelectedLink)
			{
				return Link == *SelectedLink;
			}

			// A route traversal without matched link geometry still has its endpoints, which a same-ID link elsewhere does not share.
			return !bHasTraversal || FNavigationPathfindingDrawData::IsLinkTraversal(Link, Selected.ItemId,
				TraversalStart, TraversalEnd);
		};
		if (bIsLink && !SelectedLink && CountMatchingLinks(*Mesh, MatchesSelectedLink) > 1)
		{
			Result.Reason = EHistoricalGeometryReason::AmbiguousLink;
			return Result;
		}

		if (FindInState(Result.State, MeshId, Selected, MatchesSelectedLink, Result))
		{
			return Result;
		}

		if (Selected.Kind == ENavigationPathfindingTargetKind::Polygon && Selected.ItemId != 0)
		{
			Result.TileCoordinate = FindPolygonTileCoordinate(Model, *Mesh, MeshId, Selected.ItemId);
		}
		if (!Result.TileCoordinate.IsSet())
		{
			const TOptional<FVector> Location = FindItemLocation(Query, Selected);
			if (Location.IsSet())
			{
				Result.TileCoordinate = GetTileCoordinate(*Mesh, Location.GetValue());
			}
		}

		// Name the first condition that failed for the tile, from the outside in.
		bool bAnyTileInWindow = false;
		bool bTileRecorded = false;
		bool bTileInWindow = false;
		bool bTileHasSnapshot = false;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
		{
			const bool bInWindow = Mesh->IsTileGeometryVisible(Tile.Key);
			bAnyTileInWindow |= bInWindow && Tile.Value.HasCurrentPolygons();
			if (Result.TileCoordinate.IsSet() && Tile.Key.X == Result.TileCoordinate->X && Tile.Key.Y == Result.TileCoordinate->Y)
			{
				bTileRecorded = true;
				bTileInWindow |= bInWindow;
				bTileHasSnapshot |= bInWindow && Tile.Value.HasCurrentPolygons();
			}
		}

		if (Result.TileCoordinate.IsSet())
		{
			Result.Reason = !bTileRecorded ? EHistoricalGeometryReason::TileNotRecorded :
				!bTileInWindow ? EHistoricalGeometryReason::TileOutsideWindow :
				!bTileHasSnapshot ? EHistoricalGeometryReason::NoSnapshot : EHistoricalGeometryReason::ItemNotInSnapshot;
		}
		else
		{
			Result.Reason = bAnyTileInWindow ? EHistoricalGeometryReason::ItemNotInSnapshot : EHistoricalGeometryReason::NoSnapshot;
		}

		return Result;
	}
}

#undef LOCTEXT_NAMESPACE
