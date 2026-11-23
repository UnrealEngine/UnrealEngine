// Copyright Epic Games, Inc. All Rights Reserved.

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
				for (int32 Index = 0; Index + 1 < Query->Points.Num(); ++Index)
				{
					const FPathfindingPoint& Point = Query->Points[Index];
					if ((TraversalPointIndex == INDEX_NONE || TraversalPointIndex == Index)
						&& (Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink())
						&& FNavigationPathfindingDrawData::IsLinkTraversal(*Link, Point.Link,
							Point.Location, Query->Points[Index + 1].Location))
					{
						const int32 MatchedIndex = Diagnostics.Corridor.Find(Point.Polygon);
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
				CorridorIndex = Diagnostics.Corridor.Find(Polygons.PolyRefBase + PolygonIndex);
				Result.bInCorridor = CorridorIndex != INDEX_NONE;
			}

			if (Result.bInCorridor)
			{
				if (Diagnostics.CorridorAreas.IsValidIndex(CorridorIndex))
				{
					Result.Area = Diagnostics.CorridorAreas[CorridorIndex];
				}
				if (Diagnostics.bHasCorridorFlags && Diagnostics.CorridorFlags.IsValidIndex(CorridorIndex))
				{
					Result.Flags = Diagnostics.CorridorFlags[CorridorIndex];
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

	TOptional<double> FindLaterSnapshotTime(const FNavigationStateModel& StateModel, uint64 NavDataId,
		const FIntPoint& TileCoordinate, double Time, TOptional<uint64> PolygonRef)
	{
		const FNavigationStateEvent* Snapshot = nullptr;
		for (const FNavigationStateEvent& Event : StateModel.GetEvents())
		{
			if (Event.Kind == ENavigationRecordKind::Tiles && Event.NavDataId == NavDataId
				&& Event.Tile.X == TileCoordinate.X && Event.Tile.Y == TileCoordinate.Y
				&& Event.Time > Time && (!Snapshot || Event.Time < Snapshot->Time)
				&& Event.Polygons && Event.TileState != ENavigationTileState::Removed
				&& (!PolygonRef.IsSet() || ContainsPolygon(*Event.Polygons, PolygonRef.GetValue())))
			{
				Snapshot = &Event;
			}
		}

		if (!Snapshot)
		{
			return {};
		}

		// A rebuild or removal of the matched layer can change the shape before the snapshot.
		for (const FNavigationStateEvent& Event : StateModel.GetEvents())
		{
			if (Event.Kind == ENavigationRecordKind::Tiles && Event.NavDataId == NavDataId && Event.Tile == Snapshot->Tile
				&& Event.Time > Time && Event.Time <= Snapshot->Time && !Event.Polygons && !Event.bPolygonChannel
				&& (Event.TileState == ENavigationTileState::Rebuilt || Event.TileState == ENavigationTileState::Removed))
			{
				return {};
			}
		}

		return Snapshot->Time;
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
				"No polygon snapshot of {0} had been recorded yet at this pathfind's time."), Tile);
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
		bool FindInState(const FNavigationCursorState& State, uint64 MeshId, const FNavigationPathfindingTarget& Selected,
			const FNavigationRecordedLink* SelectedLink, FHistoricalGeometryResult& InOutResult)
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
					LinkIndex = Polygons.Links.IndexOfByPredicate(
						[&Selected, SelectedLink](const FNavigationRecordedLink& Link)
						{
							return Selected.MatchesLink(Link) && (!SelectedLink || Link == *SelectedLink);
						});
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

		/** Where the recorded path says the item is, for naming the tile when no snapshot holds it. */
		TOptional<FVector> FindItemLocation(const UE::Navigation::FPathfindingRecord& Query,
			const FNavigationPathfindingTarget& Selected)
		{
			for (const UE::Navigation::FPathfindingPoint& Point : Query.Points)
			{
				if ((Selected.Kind == ENavigationPathfindingTargetKind::Polygon && Point.Polygon == Selected.ItemId)
					|| (Selected.Kind == ENavigationPathfindingTargetKind::Link && Point.Link == Selected.ItemId
						&& (Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink())))
				{
					return Point.Location;
				}
			}

			return TOptional<FVector>();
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
		int32 MatchingLinks = 0;
		if (Selected.Kind == ENavigationPathfindingTargetKind::Link)
		{
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
			{
				if (Tile.Value.HasCurrentPolygons() && Mesh->IsTileGeometryVisible(Tile.Key))
				{
					for (const FNavigationRecordedLink& Link : Tile.Value.Polygons->Links)
					{
						MatchingLinks += Selected.MatchesLink(Link);
					}
				}
			}
		}

		if (MatchingLinks > 1 && !SelectedLink)
		{
			Result.Reason = EHistoricalGeometryReason::AmbiguousLink;
			return Result;
		}

		if (FindInState(Result.State, MeshId, Selected, SelectedLink, Result))
		{
			return Result;
		}

		const TOptional<FVector> Location = FindItemLocation(Query, Selected);
		if (Location.IsSet())
		{
			Result.TileCoordinate = GetTileCoordinate(*Mesh, Location.GetValue());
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
			if (Result.Reason != EHistoricalGeometryReason::ItemNotInSnapshot)
			{
				const TOptional<uint64> PolygonRef = Selected.Kind == ENavigationPathfindingTargetKind::Polygon
					? TOptional<uint64>(Selected.ItemId) : TOptional<uint64>();
				const TOptional<double> LaterTime = FindLaterSnapshotTime(Model.StateModel, MeshId,
					Result.TileCoordinate.GetValue(), Query.RecordingTime, PolygonRef);
				if (LaterTime.IsSet())
				{
					FHistoricalGeometryResult Later;
					Model.StateModel.ReadAt(LaterTime.GetValue(), 1., Later.State);
					if (FindInState(Later.State, MeshId, Selected, SelectedLink, Later))
					{
						Later.bLaterSnapshot = true;
						Later.SnapshotTime = LaterTime.GetValue();
						return Later;
					}
				}
			}
		}
		else
		{
			Result.Reason = bAnyTileInWindow ? EHistoricalGeometryReason::ItemNotInSnapshot : EHistoricalGeometryReason::NoSnapshot;
		}

		return Result;
	}
}

#undef LOCTEXT_NAMESPACE
