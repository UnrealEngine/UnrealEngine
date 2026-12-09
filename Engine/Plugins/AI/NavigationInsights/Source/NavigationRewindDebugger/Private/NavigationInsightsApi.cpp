// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsApi.h"

#include "Algo/Sort.h"
#include "HAL/PlatformMemory.h"
#include "NavMesh/NavigationTileDebug.h"
#include "NavigationEventReadModel.h"
#include "NavigationMeshActivity.h"
#include "NavigationPerfStats.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationRewindSettings.h"
#include "NavigationStateModel.h"

namespace UE::Navigation::Rewind::Api
{
	static_assert(static_cast<uint8>(ENavigationRecordedWorldRole::NonGame) == static_cast<uint8>(ENavigationInsightsWorldRole::NonGame));
	static_assert(static_cast<uint8>(ENavigationTileState::Idle) == static_cast<uint8>(ENavigationInsightsTileState::Idle));
	static_assert(static_cast<uint8>(ENavigationPathfindingStage::Complete) == static_cast<uint8>(ENavigationInsightsPathfindStage::Complete));

	namespace
	{
		INavigationInsightsHost* GHost = nullptr;

		/** Seconds of the "keep rebuilt tiles red for" setting; the drawing and the counts share it. */
		double GetRebuiltHold()
		{
			return GetDefault<UNavigationRewindSettings>()->RebuiltTileHold;
		}

		const FNavigationCursorMesh* FindMesh(const FNavigationCursorState& State, uint64 NavmeshId)
		{
			return State.Meshes.Find(NavmeshId);
		}

		/** Reads the state at Time and finds the navmesh in it; fails with an error when the recording has no state for it. */
		bool ReadMesh(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, FNavigationCursorState& OutState,
			const FNavigationCursorMesh*& OutMesh, uint64& OutId, FString& OutError)
		{
			if (!ResolveNavmeshId(Model, NavmeshId, OutId, OutError))
			{
				return false;
			}

			Model.StateModel.ReadAt(Time, GetDefault<UNavigationRewindSettings>()->KeyframeInterval, OutState);
			OutMesh = FindMesh(OutState, OutId);
			if (!OutMesh)
			{
				OutError = FString::Printf(TEXT("The recording holds no state for navmesh %lld at time %.3f"), NavmeshId, Time);
				return false;
			}

			return true;
		}

		FString GetAreaName(const FNavigationCursorMesh& Mesh, int32 AreaId)
		{
			const FString* const Name = AreaId >= 0 && AreaId <= MAX_uint8 ? Mesh.AreaClasses.Find(static_cast<uint8>(AreaId)) : nullptr;
			return Name ? *Name : FString();
		}

		FNavigationInsightsLink MakeLink(const FNavigationCursorMesh& Mesh, const FNavigationTileKey& Tile, int32 LinkIndex,
			const FNavigationRecordedLink& Link)
		{
			FNavigationInsightsLink Out;
			Out.Id = static_cast<int64>(Link.Id);
			Out.LinkIndex = LinkIndex;
			Out.TileX = Tile.X;
			Out.TileY = Tile.Y;
			Out.TileLayer = Tile.Layer;
			Out.Start = Link.Start;
			Out.End = Link.End;
			Out.bSegment = Link.bSegment;
			Out.SecondaryStart = Link.SecondaryStart;
			Out.SecondaryEnd = Link.SecondaryEnd;
			Out.AreaId = Link.Area;
			Out.AreaName = GetAreaName(Mesh, Link.Area);
			Out.bBidirectional = Link.bBidirectional;
			Out.bGenerated = Link.bGenerated;
			Out.bValidStart = Link.bValidStart;
			Out.bValidEnd = Link.bValidEnd;
			Out.OwnerPath = Link.OwnerPath;
			return Out;
		}

		FNavigationInsightsPolygon MakePolygon(const FNavigationCursorMesh& Mesh, uint64 NavmeshId, const FNavigationTileKey& Tile,
			const FNavigationTilePolygons& Polygons, int32 PolygonIndex, TConstArrayView<FVector> Corners)
		{
			FNavigationInsightsPolygon Out;
			Out.NavmeshId = static_cast<int64>(NavmeshId);
			Out.TileX = Tile.X;
			Out.TileY = Tile.Y;
			Out.TileLayer = Tile.Layer;
			Out.PolygonIndex = PolygonIndex;
			Out.PolygonId = static_cast<int64>(Polygons.PolyRefBase + PolygonIndex);
			Out.AreaId = Polygons.Areas.IsValidIndex(PolygonIndex) ? Polygons.Areas[PolygonIndex] : 0;
			Out.AreaName = GetAreaName(Mesh, Out.AreaId);
			Out.Flags = Polygons.Flags.IsValidIndex(PolygonIndex) ? Polygons.Flags[PolygonIndex] : 0;
			Out.Vertices = Corners;
			for (const FVector& Corner : Corners)
			{
				Out.Bounds += Corner;
			}

			Out.Center = Polygons.Centers.IsValidIndex(PolygonIndex) ? Polygons.Centers[PolygonIndex] :
				Out.Bounds.IsValid ? Out.Bounds.GetCenter() : FVector::ZeroVector;
			return Out;
		}

		/** The tile's polygons when they are current and visible at the state's time; otherwise null. */
		const FNavigationTilePolygons* FindTilePolygons(const FNavigationCursorMesh& Mesh, const FNavigationTileKey& Key)
		{
			const FNavigationCursorTile* const Tile = Mesh.Tiles.Find(Key);
			return Tile && Tile->HasCurrentPolygons() && Mesh.IsTileGeometryVisible(Key) ? Tile->Polygons.Get() : nullptr;
		}

		double OptionalToDouble(const TOptional<double>& Value)
		{
			return Value.Get(-1.);
		}

		FNavigationInsightsPathfindSummary MakeSummary(const FNavigationPathfindingViewModel& View, const UE::Navigation::FPathfindingRecord& Record)
		{
			FNavigationInsightsPathfindSummary Out;
			Out.Id = static_cast<int64>(Record.Id);
			Out.Time = Record.RecordingTime;
			Out.OwnerId = static_cast<int64>(Record.OwnerId);
			Out.OwnerName = View.GetOwnerLabel(Record.OwnerId, View.ResolveWorld(Record)).ToString();
			Out.NavmeshId = static_cast<int64>(View.ResolveNavmesh(Record));
			Out.WorldId = static_cast<int64>(View.ResolveWorld(Record));
			Out.Result = static_cast<ENavigationQueryResult::Type>(Record.Result);
			Out.ResultText = FNavigationPathfindingViewModel::GetResultText(Record).ToString();
			Out.bPartial = Record.bPartial;
			Out.Start = Record.Start;
			Out.End = Record.End;
			Out.Cost = Record.Cost;
			Out.Length = Record.Length;
			Out.DurationMilliseconds = Record.DurationSeconds * 1000.;
			Out.PointCount = Record.GetPointCount();
			Out.CorridorPolygonCount = Record.Diagnostics.GetCorridorCount();
			Out.Stage = static_cast<ENavigationInsightsPathfindStage>(static_cast<uint8>(Record.Diagnostics.Stage));
			return Out;
		}
	}

	INavigationInsightsHost* GetHost()
	{
		return GHost;
	}

	void SetHost(INavigationInsightsHost* Host)
	{
		GHost = Host;
	}

	int32 ClampCount(int32 MaxCount)
	{
		return FMath::Clamp(MaxCount, 1, NavigationInsightsLimits::MaxListCount);
	}

	bool ResolveNavmeshId(const FNavigationEventReadModel& Model, int64 NavmeshId, uint64& OutId, FString& OutError)
	{
		OutId = static_cast<uint64>(NavmeshId);
		if (!OutId)
		{
			OutId = Model.SelectedObjectId.GetMainId();
		}
		if (!OutId && Model.Meshes.Num() == 1)
		{
			OutId = Model.Meshes[0].ObjectId.GetMainId();
		}
		if (!OutId)
		{
			OutError = TEXT("No navmesh is selected; pass a NavmeshId from GetNavmeshes");
			return false;
		}
		if (!Model.HasMesh(::RewindDebugger::FObjectId(OutId)))
		{
			OutError = FString::Printf(TEXT("No recorded navmesh has id %lld"), static_cast<int64>(OutId));
			return false;
		}

		return true;
	}

	void BuildNavmeshes(FNavigationEventReadModel& Model, double Time, int32 MaxCount, TArray<FNavigationInsightsNavmesh>& OutNavmeshes)
	{
		OutNavmeshes.Reset();
		TArray<FNavigationMeshEntry> Entries;
		GatherMeshEntries(Model, false, Entries);
		FNavigationCursorState State;
		Model.StateModel.ReadAt(Time, GetDefault<UNavigationRewindSettings>()->KeyframeInterval, State);
		const TArray<uint64>& EligibleIds = Model.GetEligibleMeshIds();
		const int32 Limit = ClampCount(MaxCount);
		for (const FNavigationMeshEntry& Entry : Entries)
		{
			if (OutNavmeshes.Num() == Limit)
			{
				break;
			}

			const uint64 Id = Entry.ObjectId.GetMainId();
			FNavigationInsightsNavmesh& Out = OutNavmeshes.AddDefaulted_GetRef();
			Out.Id = static_cast<int64>(Id);
			Out.Name = Entry.Name;
			Out.WorldId = static_cast<int64>(Entry.WorldId);
			const FNavigationWorldCandidate* const World = Model.GetWorldMetadata().Find(Entry.WorldId);
			Out.WorldName = World ? World->Name : FString();
			Out.WorldRole = World ? static_cast<ENavigationInsightsWorldRole>(static_cast<uint8>(World->Role)) : ENavigationInsightsWorldRole::Unknown;
			Out.NetLabel = Entry.NetLabel;
			Out.PathfindCount = Entry.Activity.Pathfinds;
			Out.TilesRebuiltCount = Entry.Activity.TilesRebuilt;
			Out.HistoryFoldedBefore = -1.;
			Out.bIsInSelectedWorld = EligibleIds.Contains(Id);
			Out.bIsSelected = Model.SelectedObjectId.GetMainId() == Id;
			const FNavigationCursorMesh* const Mesh = FindMesh(State, Id);
			if (!Mesh)
			{
				continue;
			}

			Out.bExistsAtTime = true;
			Out.bRemoved = Mesh->bRemoved;
			Out.NavDataClass = Mesh->NavDataClass;
			Out.AgentName = Mesh->AgentName;
			Out.AgentRadius = Mesh->AgentRadius;
			Out.AgentHeight = Mesh->AgentHeight;
			Out.AgentStepHeight = Mesh->AgentStepHeight;
			Out.CellSize = Mesh->CellSize;
			Out.CellHeight = Mesh->CellHeight;
			Out.TileSize = Mesh->TileGrid.IsSet() && Mesh->TileGrid->IsValid() ? Mesh->TileGrid->TileSize : 0.;
			Out.TileCount = Mesh->Tiles.Num();
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
			{
				Out.PolygonTileCount += FindTilePolygons(*Mesh, Tile.Key) ? 1 : 0;
			}

			for (const TPair<uint8, FString>& Area : Mesh->AreaClasses)
			{
				Out.Areas.Add({Area.Key, Area.Value});
			}

			Algo::SortBy(Out.Areas, &FNavigationInsightsArea::AreaId);
		}
	}

	bool BuildBuildProgress(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, FNavigationInsightsBuildProgress& OutProgress,
		FString& OutError)
	{
		OutProgress = {};
		FNavigationCursorState State;
		const FNavigationCursorMesh* Mesh = nullptr;
		uint64 Id = 0;
		if (!ReadMesh(Model, Time, NavmeshId, State, Mesh, Id, OutError))
		{
			return false;
		}

		const FNavigationCursorCounts Counts = Mesh->CountAt(Time, GetRebuiltHold());
		OutProgress.NavmeshId = static_cast<int64>(Id);
		OutProgress.Time = Time;
		OutProgress.DirtyTiles = Counts.Dirty;
		OutProgress.QueuedTiles = Counts.Queued;
		OutProgress.RunningTiles = Counts.Running;
		OutProgress.RecentlyRebuiltTiles = Counts.Rebuilt;
		OutProgress.PolygonTiles = Counts.Polygons;
		OutProgress.IssueCount = Counts.Issues;
		OutProgress.DirtyRequestCount = Mesh->DirtyRequests.Num();
		for (const FNavigationDirtyRequest& Request : Mesh->DirtyRequests)
		{
			OutProgress.UnfinishedDirtyRequestCount += Request.CompletedTime < 0. || Request.CompletedTime > Time ? 1 : 0;
		}

		OutProgress.SlowBuilds = Mesh->SlowBuilds;
		OutProgress.SlowBuildThresholdMilliseconds = OptionalToDouble(Mesh->GetSlowBuildThreshold());
		return true;
	}

	bool BuildTiles(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, ENavigationInsightsTileFilter Filter,
		bool bFilterByBounds, const FBox& Bounds, int32 MaxCount, FNavigationInsightsTileList& OutTiles, FString& OutError)
	{
		OutTiles = {};
		FNavigationCursorState State;
		const FNavigationCursorMesh* Mesh = nullptr;
		uint64 Id = 0;
		if (!ReadMesh(Model, Time, NavmeshId, State, Mesh, Id, OutError))
		{
			return false;
		}

		TArray<FNavigationTileKey> Keys;
		Mesh->Tiles.GetKeys(Keys);
		Algo::Sort(Keys, [](const FNavigationTileKey& Left, const FNavigationTileKey& Right)
		{
			return Left.X != Right.X ? Left.X < Right.X : Left.Y != Right.Y ? Left.Y < Right.Y : Left.Layer < Right.Layer;
		});
		const double Hold = GetRebuiltHold();
		const int32 Limit = ClampCount(MaxCount);
		for (const FNavigationTileKey& Key : Keys)
		{
			const FNavigationCursorTile& Tile = Mesh->Tiles[Key];
			const FNavigationTilePolygons* const Polygons = FindTilePolygons(*Mesh, Key);
			const bool bQueued = Tile.bQueued || Tile.State == ENavigationTileState::Queued;
			const bool bRunning = Tile.bRunning || Tile.State == ENavigationTileState::Running;
			bool bMatches = true;
			switch (Filter)
			{
			case ENavigationInsightsTileFilter::All:
				break;
			case ENavigationInsightsTileFilter::Waiting:
				bMatches = Tile.bDirty || bQueued || bRunning;
				break;
			case ENavigationInsightsTileFilter::Dirty:
				bMatches = Tile.bDirty;
				break;
			case ENavigationInsightsTileFilter::Queued:
				bMatches = bQueued;
				break;
			case ENavigationInsightsTileFilter::Running:
				bMatches = bRunning;
				break;
			case ENavigationInsightsTileFilter::RecentlyRebuilt:
				bMatches = Tile.LastRebuilt <= Time && Time - Tile.LastRebuilt < Hold;
				break;
			case ENavigationInsightsTileFilter::WithPolygons:
				bMatches = Polygons != nullptr;
				break;
			}

			if (bMatches && bFilterByBounds)
			{
				bMatches = Bounds.IsValid && Tile.Bounds.IsValid && Tile.Bounds.Min.X <= Bounds.Max.X && Tile.Bounds.Max.X >= Bounds.Min.X
					&& Tile.Bounds.Min.Y <= Bounds.Max.Y && Tile.Bounds.Max.Y >= Bounds.Min.Y;
			}

			if (!bMatches)
			{
				continue;
			}

			++OutTiles.TotalCount;
			if (OutTiles.Tiles.Num() == Limit)
			{
				OutTiles.bTruncated = true;
				continue;
			}

			FNavigationInsightsTile& Out = OutTiles.Tiles.AddDefaulted_GetRef();
			Out.NavmeshId = static_cast<int64>(Id);
			Out.X = Key.X;
			Out.Y = Key.Y;
			Out.Layer = Key.Layer;
			Out.State = static_cast<ENavigationInsightsTileState>(static_cast<uint8>(Tile.State));
			Out.bDirty = Tile.bDirty;
			Out.bQueued = bQueued;
			Out.bRunning = bRunning;
			Out.bQueuedByInvoker = Tile.bQueuedByInvoker;
			Out.Bounds = Tile.Bounds;
			Out.LastRebuiltTime = Tile.LastRebuilt == -DBL_MAX ? -1. : Tile.LastRebuilt;
			Out.DirtySinceTime = Tile.DirtySince == -DBL_MAX ? -1. : Tile.DirtySince;
			Out.LastWaitSeconds = Tile.LastWait;
			Out.LastBuildMilliseconds = Tile.BuildMilliseconds;
			Out.RebuildCount = Tile.Rebuilds;
			Out.MaxBuildMilliseconds = Tile.MaxBuildMilliseconds;
			Out.TotalBuildMilliseconds = Tile.TotalBuildMilliseconds;
			Out.bHasPolygons = Polygons != nullptr;
			Out.PolygonCount = Polygons ? Polygons->Areas.Num() : 0;
			Out.LinkCount = Polygons ? Polygons->Links.Num() : 0;
		}

		return true;
	}

	void GetPolygonCorners(const FNavigationTilePolygons& Polygons, TArray<TArray<FVector>>& OutCorners)
	{
		OutCorners.Reset();
		const int32 PolygonCount = Polygons.Areas.Num();
		// Each polygon owns a run of outline index pairs, a to b, b to c and so on back to a, so a run ends where a pair returns to its first corner.
		const int32 PairCount = Polygons.OutlineIndices.Num() / 2;
		int32 PairIndex = 0;
		bool bOutlineValid = true;
		while (PairIndex < PairCount && bOutlineValid)
		{
			const int32 First = Polygons.OutlineIndices[PairIndex * 2];
			TArray<FVector>& Corners = OutCorners.AddDefaulted_GetRef();
			bool bClosed = false;
			for (; PairIndex < PairCount && !bClosed; ++PairIndex)
			{
				const int32 Corner = Polygons.OutlineIndices[PairIndex * 2];
				bOutlineValid &= Polygons.Vertices.IsValidIndex(Corner);
				if (bOutlineValid)
				{
					Corners.Add(Polygons.Vertices[Corner]);
				}

				bClosed = Polygons.OutlineIndices[PairIndex * 2 + 1] == First;
			}

			bOutlineValid &= bClosed;
		}

		if (bOutlineValid && OutCorners.Num() == PolygonCount)
		{
			return;
		}

		// No usable outline: take the distinct vertices of each polygon's triangles, in first-use order.
		OutCorners.Reset();
		OutCorners.SetNum(PolygonCount);
		TArray<TArray<int32>> Used;
		Used.SetNum(PolygonCount);
		for (int32 Triangle = 0; Triangle < Polygons.TrianglePolygons.Num(); ++Triangle)
		{
			const int32 Polygon = Polygons.TrianglePolygons[Triangle];
			if (Polygon < 0 || Polygon >= PolygonCount)
			{
				continue;
			}

			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vertex = Polygons.TriangleIndices.IsValidIndex(Triangle * 3 + Corner) ? Polygons.TriangleIndices[Triangle * 3 + Corner] : INDEX_NONE;
				if (Polygons.Vertices.IsValidIndex(Vertex) && !Used[Polygon].Contains(Vertex))
				{
					Used[Polygon].Add(Vertex);
					OutCorners[Polygon].Add(Polygons.Vertices[Vertex]);
				}
			}
		}
	}

	bool BuildTilePolygons(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer,
		int32 MaxPolygons, FNavigationInsightsTilePolygons& OutPolygons, FString& OutError)
	{
		OutPolygons = {};
		FNavigationCursorState State;
		const FNavigationCursorMesh* Mesh = nullptr;
		uint64 Id = 0;
		if (!ReadMesh(Model, Time, NavmeshId, State, Mesh, Id, OutError))
		{
			return false;
		}

		const FNavigationTileKey Key{TileX, TileY, TileLayer};
		const FNavigationTilePolygons* const Polygons = FindTilePolygons(*Mesh, Key);
		if (!Polygons)
		{
			OutError = FString::Printf(TEXT("Tile (%d,%d,%d) holds no recorded polygons at time %.3f"), TileX, TileY, TileLayer, Time);
			return false;
		}

		OutPolygons.NavmeshId = static_cast<int64>(Id);
		OutPolygons.TileX = TileX;
		OutPolygons.TileY = TileY;
		OutPolygons.TileLayer = TileLayer;
		OutPolygons.PolygonIdBase = static_cast<int64>(Polygons->PolyRefBase);
		OutPolygons.TotalPolygons = Polygons->Areas.Num();
		TArray<TArray<FVector>> Corners;
		GetPolygonCorners(*Polygons, Corners);
		const int32 Count = FMath::Min(OutPolygons.TotalPolygons, ClampCount(MaxPolygons));
		OutPolygons.bTruncated = Count < OutPolygons.TotalPolygons;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			OutPolygons.Polygons.Add(MakePolygon(*Mesh, Id, Key, *Polygons, Index, Corners[Index]));
		}

		for (int32 Index = 0; Index < Polygons->Links.Num(); ++Index)
		{
			OutPolygons.Links.Add(MakeLink(*Mesh, Key, Index, Polygons->Links[Index]));
		}

		return true;
	}

	bool BuildPolygonAt(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, const FVector& Location,
		FNavigationInsightsPolygon& OutPolygon, FString& OutError)
	{
		OutPolygon = {};
		FNavigationCursorState State;
		const FNavigationCursorMesh* Mesh = nullptr;
		uint64 Id = 0;
		if (!ReadMesh(Model, Time, NavmeshId, State, Mesh, Id, OutError))
		{
			return false;
		}

		const TOptional<FNavigationConnection> Found = Mesh->FindPolygonAt(Location);
		const FNavigationTilePolygons* const Polygons = Found ? FindTilePolygons(*Mesh, Found->Tile) : nullptr;
		if (!Polygons || !Polygons->Areas.IsValidIndex(Found->PolygonIndex))
		{
			OutError = FString::Printf(TEXT("No recorded polygon at (%.1f, %.1f, %.1f) at time %.3f"), Location.X, Location.Y, Location.Z, Time);
			return false;
		}

		TArray<TArray<FVector>> Corners;
		GetPolygonCorners(*Polygons, Corners);
		OutPolygon = MakePolygon(*Mesh, Id, Found->Tile, *Polygons, Found->PolygonIndex, Corners[Found->PolygonIndex]);
		return true;
	}

	bool BuildDirtyRequests(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, bool bUnfinishedOnly, int32 MaxCount,
		FNavigationInsightsDirtyRequestList& OutRequests, FString& OutError)
	{
		OutRequests = {};
		FNavigationCursorState State;
		const FNavigationCursorMesh* Mesh = nullptr;
		uint64 Id = 0;
		if (!ReadMesh(Model, Time, NavmeshId, State, Mesh, Id, OutError))
		{
			return false;
		}

		const int32 Limit = ClampCount(MaxCount);
		for (const FNavigationDirtyRequest& Request : Mesh->DirtyRequests)
		{
			const bool bCompleted = Request.CompletedTime >= 0. && Request.CompletedTime <= Time;
			if (Request.Time > Time || (bUnfinishedOnly && bCompleted))
			{
				continue;
			}

			++OutRequests.TotalCount;
			if (OutRequests.Requests.Num() == Limit)
			{
				OutRequests.bTruncated = true;
				continue;
			}

			FNavigationInsightsDirtyRequest& Out = OutRequests.Requests.AddDefaulted_GetRef();
			Out.Sequence = static_cast<int64>(Request.Sequence);
			Out.Time = Request.Time;
			Out.CompletedTime = Request.CompletedTime;
			Out.bCompleted = bCompleted;
			Out.Source = Request.Source;
			Out.SourcePath = Request.SourcePath;
			Out.Bounds = Request.Bounds;
			Out.DirtyFlags = static_cast<int32>(Request.Flags);
			Out.bSpawnedAtRuntime = Request.bSpawnedAtRuntime;
			Out.MarkedTileCount = Request.TileMarks;
			Out.ExpectedRebuiltTiles = Request.GetExpectedRebuiltTiles();
			Out.RebuiltTiles = Request.RebuiltTiles.Num();
			Out.WaitingTiles = Mesh->CountWaitingTiles(Request);
		}

		return true;
	}

	bool BuildIssues(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, int32 MaxCount, FNavigationInsightsIssueList& OutIssues,
		FString& OutError)
	{
		OutIssues = {};
		FNavigationCursorState State;
		const FNavigationCursorMesh* Mesh = nullptr;
		uint64 Id = 0;
		if (!ReadMesh(Model, Time, NavmeshId, State, Mesh, Id, OutError))
		{
			return false;
		}

		TArray<const TPair<FString, FNavigationActiveIssue>*> Issues;
		for (const TPair<FString, FNavigationActiveIssue>& Issue : Mesh->IssueDetails)
		{
			if (Issue.Value.Time <= Time)
			{
				Issues.Add(&Issue);
			}
		}

		Algo::Sort(Issues, [](const TPair<FString, FNavigationActiveIssue>* Left, const TPair<FString, FNavigationActiveIssue>* Right)
		{
			return Left->Value.Time != Right->Value.Time ? Left->Value.Time < Right->Value.Time : Left->Key < Right->Key;
		});
		const int32 Limit = ClampCount(MaxCount);
		OutIssues.TotalCount = Issues.Num();
		OutIssues.bTruncated = Issues.Num() > Limit;
		for (const TPair<FString, FNavigationActiveIssue>* Issue : Issues)
		{
			if (OutIssues.Issues.Num() == Limit)
			{
				break;
			}

			FNavigationInsightsIssue& Out = OutIssues.Issues.AddDefaulted_GetRef();
			Out.Key = Issue->Key;
			Out.Time = Issue->Value.Time;
			Out.Rule = Issue->Value.Rule;
			Out.Title = FNavigationStateModel::GetIssueTitle(Issue->Value.Rule);
			Out.Message = Issue->Value.Message;
			Out.Fix = Issue->Value.Fix;
			Out.Source = Issue->Value.Source;
			Out.SourcePath = Issue->Value.SourcePath;
			Out.bHasTile = Issue->Value.Tile.IsSet();
			Out.TileX = Issue->Value.Tile.IsSet() ? Issue->Value.Tile->X : 0;
			Out.TileY = Issue->Value.Tile.IsSet() ? Issue->Value.Tile->Y : 0;
			Out.bSpawnedAtRuntime = Issue->Value.bSpawnedAtRuntime;
		}

		return true;
	}

	bool BuildPathfinds(FNavigationEventReadModel& Model, int64 NavmeshId, int64 WorldId, double BeginTime, double EndTime,
		ENavigationInsightsPathfindFilter Filter, int32 StartIndex, int32 MaxCount, FNavigationInsightsPathfindList& OutPathfinds,
		FString& OutError)
	{
		OutPathfinds = {};
		if (!FMath::IsFinite(BeginTime) || !FMath::IsFinite(EndTime))
		{
			OutError = TEXT("Pathfind time bounds must be finite");
			return false;
		}

		if (NavmeshId && !Model.HasMesh(::RewindDebugger::FObjectId(static_cast<uint64>(NavmeshId))))
		{
			OutError = FString::Printf(TEXT("No recorded navmesh has id %lld"), NavmeshId);
			return false;
		}

		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		FNavigationPathfindingScope Scope;
		Scope.WorldId = static_cast<uint64>(WorldId);
		Scope.NavmeshObjectId = static_cast<uint64>(NavmeshId);
		Scope.Begin = BeginTime < 0. ? -DBL_MAX : BeginTime;
		Scope.End = EndTime < 0. ? DBL_MAX : EndTime;
		Scope.Result = static_cast<ENavigationPathfindingResultFilter>(static_cast<uint8>(Filter));
		TArray<FNavigationPathfindingViewModel::FQueryPtr> Queries;
		View.ReadQueries(Scope, Queries);
		OutPathfinds.TotalCount = Queries.Num();
		const int32 First = FMath::Max(StartIndex, 0);
		const int32 Limit = ClampCount(MaxCount);
		for (int32 Index = First; Index < Queries.Num(); ++Index)
		{
			if (OutPathfinds.Pathfinds.Num() == Limit)
			{
				OutPathfinds.bTruncated = true;
				break;
			}

			OutPathfinds.Pathfinds.Add(MakeSummary(View, *Queries[Index]));
		}

		return true;
	}

	bool BuildPathfindDetails(FNavigationEventReadModel& Model, int64 PathfindId, int32 MaxPoints, int32 MaxCorridor,
		FNavigationInsightsPathfindDetails& OutDetails, FString& OutError)
	{
		OutDetails = {};
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.MakeKey(static_cast<uint64>(PathfindId)));
		if (!Query)
		{
			OutError = FString::Printf(TEXT("No recorded pathfind has id %lld"), PathfindId);
			return false;
		}

		const UE::Navigation::FPathfindingRecord& Record = *Query;
		const UE::Navigation::FPathfindingRecordedDiagnostics& Diagnostics = Record.Diagnostics;
		OutDetails.Summary = MakeSummary(View, Record);
		OutDetails.AgentRadius = Record.AgentRadius;
		OutDetails.AgentHeight = Record.AgentHeight;
		OutDetails.CostLimit = Record.CostLimit;
		OutDetails.bAllowPartial = Record.bAllowPartial;
		OutDetails.bRequireNavigableEnd = Record.bRequireNavigableEnd;
		OutDetails.bStartNotNavigable = Record.bStartNotNavigable;
		OutDetails.bEndNotNavigable = Record.bEndNotNavigable;
		OutDetails.Purpose = Record.Purpose;
		OutDetails.PathId = static_cast<int64>(Record.PathId);
		OutDetails.Revision = static_cast<int32>(Record.Revision);
		OutDetails.RepathReason = Record.RepathReason;
		OutDetails.AsyncId = static_cast<int32>(Record.AsyncId);
		OutDetails.RejectionReason = static_cast<int32>(Record.RejectionReason);
		OutDetails.CallerResultLabel = Record.GetCallerResultLabel();
		const bool bFailed = Record.Result != static_cast<uint8>(ENavigationQueryResult::Success);
		OutDetails.FailureText = bFailed || Record.bPartial || Record.Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt ?
			FNavigationPathfindingViewModel::GetFailureText(Record).ToString() : FString();

		const TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe> Filter = Model.PathfindingFilters.FindRef(Record.FilterId);
		OutDetails.Filter.FilterId = static_cast<int64>(Record.FilterId);
		if (Filter)
		{
			OutDetails.Filter.bRecorded = true;
			OutDetails.Filter.IncludeFlags = Filter->IncludeFlags;
			OutDetails.Filter.ExcludeFlags = Filter->ExcludeFlags;
			OutDetails.Filter.MaxSearchNodes = static_cast<int32>(Filter->MaxSearchNodes);
			OutDetails.Filter.bIsVirtualFilter = Filter->bIsVirtualFilter;
			OutDetails.Filter.AreaCosts = TArray<float>(Filter->AreaCosts, UE_ARRAY_COUNT(Filter->AreaCosts));
			OutDetails.Filter.EnteringCosts = TArray<float>(Filter->EnteringCosts, UE_ARRAY_COUNT(Filter->EnteringCosts));
		}

		const int32 PointLimit = ClampCount(MaxPoints);
		TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
		const TConstArrayView<UE::Navigation::FPathfindingPoint> Points = Record.IsPointsPacked()
			? (UE::Navigation::UnpackPathfindingPoints(Record, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
			: TConstArrayView<UE::Navigation::FPathfindingPoint>(Record.Points);
		for (const UE::Navigation::FPathfindingPoint& Point : Points)
		{
			if (OutDetails.Points.Num() == PointLimit)
			{
				OutDetails.bTruncated = true;
				break;
			}

			FNavigationInsightsPathPoint& Out = OutDetails.Points.AddDefaulted_GetRef();
			Out.Location = Point.Location;
			Out.PolygonId = static_cast<int64>(Point.Polygon);
			Out.LinkId = static_cast<int64>(Point.Link);
			Out.Flags = static_cast<int32>(Point.Flags);
		}

		// Area names come from the navmesh as it was when the pathfind ran.
		FNavigationCursorState State;
		const uint64 MeshId = View.ResolveNavmesh(Record);
		if (MeshId && Diagnostics.HasCorridor())
		{
			Model.StateModel.ReadAt(Record.RecordingTime, GetDefault<UNavigationRewindSettings>()->KeyframeInterval, State);
		}

		const FNavigationCursorMesh* const Mesh = MeshId ? FindMesh(State, MeshId) : nullptr;
		UE::Navigation::FUnpackedPathfindingCorridor UnpackedCorridor;
		if (Diagnostics.IsCorridorPacked())
		{
			UE::Navigation::UnpackPathfindingCorridor(Diagnostics, UnpackedCorridor);
		}
		const TArray<uint64>& Corridor = Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Diagnostics.Corridor;
		const TArray<uint8>& CorridorAreas = Diagnostics.IsCorridorPacked() ? UnpackedCorridor.CorridorAreas : Diagnostics.CorridorAreas;
		const TArray<uint16>& CorridorFlags = Diagnostics.IsCorridorPacked() ? UnpackedCorridor.CorridorFlags : Diagnostics.CorridorFlags;
		const TArray<double>& CorridorCosts = Diagnostics.IsCorridorPacked() ? UnpackedCorridor.CorridorCosts : Diagnostics.CorridorCosts;
		const bool bHasCosts = CorridorCosts.Num() == Corridor.Num();
		const int32 CorridorLimit = ClampCount(MaxCorridor);
		for (int32 Index = 0; Index < Corridor.Num(); ++Index)
		{
			if (OutDetails.Corridor.Num() == CorridorLimit)
			{
				OutDetails.bTruncated = true;
				break;
			}

			FNavigationInsightsCorridorPolygon& Out = OutDetails.Corridor.AddDefaulted_GetRef();
			Out.Index = Index;
			Out.PolygonId = static_cast<int64>(Corridor[Index]);
			Out.AreaId = CorridorAreas.IsValidIndex(Index) ? CorridorAreas[Index] : -1;
			Out.Flags = Diagnostics.bHasCorridorFlags && CorridorFlags.IsValidIndex(Index) ? CorridorFlags[Index] : -1;
			Out.AreaName = Mesh ? GetAreaName(*Mesh, Out.AreaId) : FString();
			Out.Cost = bHasCosts ? CorridorCosts[Index] : -1.;
		}

		OutDetails.Stage = OutDetails.Summary.Stage;
		OutDetails.BackendStatus = static_cast<int32>(Diagnostics.Status);
		OutDetails.NodePoolCount = Diagnostics.NodePoolCount;
		OutDetails.QueryNodes = Diagnostics.QueryNodes;
		OutDetails.bOutOfNodes = Diagnostics.bOutOfNodes;
		OutDetails.QueryExtent = Diagnostics.Extent;
		OutDetails.bHasStartProjection = Diagnostics.bHasStartProjection;
		OutDetails.ProjectedStart = Diagnostics.ProjectedStart;
		OutDetails.StartPolygonId = static_cast<int64>(Diagnostics.StartPoly);
		OutDetails.bHasEndProjection = Diagnostics.bHasEndProjection;
		OutDetails.ProjectedEnd = Diagnostics.ProjectedEnd;
		OutDetails.EndPolygonId = static_cast<int64>(Diagnostics.EndPoly);
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadQueryIssues(Record.Id, DBL_MAX, Issues);
		for (const FNavigationPathfindingIssue& Issue : Issues)
		{
			OutDetails.Issues.Add(FString::Printf(TEXT("%s: %s"), *View.GetIssueTitle(Issue).ToString(), *Issue.Reason));
		}

		return true;
	}

	bool BuildItemExplanation(FNavigationEventReadModel& Model, int64 PathfindId, int64 ItemId, bool bIsLink,
		FNavigationInsightsItemExplanation& OutExplanation, FString& OutError)
	{
		OutExplanation = {};
		FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
		if (!View.FindQuery(View.MakeKey(static_cast<uint64>(PathfindId))))
		{
			OutError = FString::Printf(TEXT("No recorded pathfind has id %lld"), PathfindId);
			return false;
		}

		const FNavigationPathfindingItemExplanation Explanation = Model.ExplainPathfindingItem(static_cast<uint64>(PathfindId),
			static_cast<uint64>(ItemId), bIsLink ? ENavigationPathfindingItemKind::Link : ENavigationPathfindingItemKind::Polygon);
		OutExplanation.bPathfindFound = Explanation.bQueryFound;
		OutExplanation.bIsInCorridor = Explanation.bInCorridor;
		OutExplanation.bIsCorridorMembershipKnown = Explanation.bCorridorMembershipKnown;
		OutExplanation.CorridorIndex = Explanation.CorridorIndex;
		OutExplanation.AreaId = Explanation.Area.IsSet() ? static_cast<int32>(Explanation.Area.GetValue()) : -1;
		OutExplanation.AreaCost = Explanation.AreaCost.Get(-1.f);
		OutExplanation.EnteringCost = Explanation.EnteringCost.Get(-1.f);
		OutExplanation.ExcludedByFilter = Explanation.ExcludedByFilter.IsSet() ? (Explanation.ExcludedByFilter.GetValue() ? 1 : 0) : -1;
		OutExplanation.EnteredThroughLink = Explanation.EnteredThroughLink.IsSet() ? (Explanation.EnteredThroughLink.GetValue() ? 1 : 0) : -1;
		OutExplanation.Reason = Explanation.Reason;
		return true;
	}

	void BuildPathTileCoverage(FNavigationEventReadModel& Model, int32 MaxPathfinds, TArray<FNavigationInsightsPathTileCoverage>& OutCoverage)
	{
		OutCoverage.Reset();
		for (const FNavigationEventReadModel::FPathTileCoverage& Coverage : Model.GetPathTileCoverage(ClampCount(MaxPathfinds)))
		{
			FNavigationInsightsPathTileCoverage& Out = OutCoverage.AddDefaulted_GetRef();
			Out.PathfindId = static_cast<int64>(Coverage.QueryId);
			Out.Time = Coverage.RecordingTime;
			Out.CorridorPolygons = Coverage.CorridorPolygons;
			Out.CoveredPolygons = Coverage.CoveredPolygons;
			Out.CoveredTiles = Coverage.CoveredTiles;
			Out.DroppedPolygons = Coverage.DroppedPolygons;
			Out.MaxWaitSeconds = Coverage.MaxWaitSeconds;
			Out.Summary = UE::Navigation::Rewind::GetPathTileCoverageText(Coverage.CorridorPolygons, Coverage.CoveredPolygons,
				Coverage.DroppedPolygons, Coverage.MaxWaitSeconds).ToString();
		}
	}

	void BuildMemoryStats(FNavigationEventReadModel& Model, double Time, FNavigationInsightsMemoryStats& OutStats)
	{
		OutStats = {};
		const FNavigationStateMemoryStats Stats = Model.StateModel.GetMemoryStats();
		OutStats.EventCount = Stats.EventCount;
		OutStats.EventStructBytes = Stats.EventStructBytes;
		OutStats.EventHeapBytes = Stats.EventHeapBytes;
		OutStats.MessageBytes = Stats.MessageBytes;
		OutStats.PolygonPayloadCount = Stats.PolygonPayloadCount;
		OutStats.PolygonPayloadBytes = Stats.PolygonPayloadBytes;
		// The read model indexes every pathfind record the provider stores and shares it; the state model events do not carry them.
		OutStats.PathfindRecordCount = Model.PathfindingQueries.Num();
		for (const TPair<uint64, TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& Query : Model.PathfindingQueries)
		{
			if (Query.Value)
			{
				OutStats.PathfindRecordBytes += FNavigationStateMemoryStats::GetPathfindingRecordBytes(*Query.Value);
			}
		}
		OutStats.KeyframeCount = Stats.KeyframeCount;
		OutStats.KeyframeTileCount = Stats.KeyframeTileCount;
		OutStats.KeyframeBytes = Stats.KeyframeBytes;
		OutStats.ProcessMemoryMB = FPlatformMemory::GetStats().UsedPhysical / 1048576.;
		uint64 Snapshots = 0;
		double KBPerSecond = 0.;
		Model.GetPolygonStatsAt(Time, 0, Snapshots, KBPerSecond);
		OutStats.PolygonTilesReceived = static_cast<int64>(Model.PolygonTilesReceived);
		OutStats.PolygonBytesReceived = static_cast<int64>(Model.PolygonBytesReceived);
		OutStats.PolygonKBPerSecond = KBPerSecond;
		OutStats.DroppedRows = static_cast<int64>(Model.DroppedRows);
		const FNavigationStateModel::FReplayCounters& Counters = Model.StateModel.GetReplayCounters();
		OutStats.OutOfOrderAppends = Counters.OutOfOrderAppends;
		OutStats.Sorts = Counters.Sorts;
		OutStats.ReadCalls = Counters.ReadAtCalls;
		OutStats.ReadEventsReplayed = Counters.ReadAtEventsReplayed;
		OutStats.ReadsFromBase = Counters.ReadAtFromBase;
		OutStats.LongReads = Counters.ReadAtLong;
		OutStats.DirtyReplayRebuilds = Model.StateModel.GetDirtyReplayRebuildCount();
		OutStats.DirtyReplayEvents = Model.StateModel.GetDirtyReplayEventsApplied();
		const FNavigationPathTileStats Tiles = GetNavigationPathTileStats();
		OutStats.PathTileRequests = Tiles.Requests;
		OutStats.PathTileRequestTiles = Tiles.RequestTiles;
		OutStats.PathTilesMerged = Tiles.TilesMerged;
		OutStats.PathTileRequestsDroppedQueue = Tiles.RequestsDroppedQueue;
		OutStats.PathTilesDroppedRebuilt = Tiles.TilesDroppedRebuilt;
		OutStats.PathTilesDroppedPending = Tiles.TilesDroppedPending;
		OutStats.PathTilesDroppedWaiting = Tiles.TilesDroppedWaiting;
		OutStats.PathTilePendingPeak = Tiles.PendingPeak;
		OutStats.PathTileBuilds = Tiles.Builds;
		OutStats.PathTileBuildsWithBytes = Tiles.BuildsWithBytes;
		OutStats.PathTileBuildBytes = Tiles.BuildBytes;
		OutStats.PathTileMaxBuildBytes = Tiles.MaxBuildBytes;
		OutStats.PathTileBlockedByBudget = Tiles.BlockedByBudget;
		OutStats.PathTileBlockedByRate = Tiles.BlockedByRate;
		OutStats.PathTileBlockedByWindow = Tiles.BlockedByWindow;
	}

	void BuildPerfStats(FNavigationInsightsPerfStats& OutStats)
	{
		OutStats = {};
		const Perf::FWindowSnapshot Window = Perf::GetWindowSnapshot();
		OutStats.bPerfLogEnabled = Perf::IsEnabled();
		OutStats.WindowSeconds = Window.Seconds;
		OutStats.WindowFrames = static_cast<int64>(Window.Frames);
		OutStats.TraceBytesSent = static_cast<int64>(Window.TraceBytesSent);
		OutStats.TraceBytesEmitted = static_cast<int64>(Window.TraceBytesEmitted);
		OutStats.TraceMemoryMB = Window.TraceMemoryMB;
		OutStats.ProcessMemoryMB = FPlatformMemory::GetStats().UsedPhysical / 1048576.;
		for (const Perf::FSlotSnapshot& Slot : Window.Slots)
		{
			FNavigationInsightsPerfSlot& Out = OutStats.Slots.AddDefaulted_GetRef();
			Out.Name = Slot.Name;
			Out.Calls = static_cast<int64>(Slot.Calls);
			Out.TotalMilliseconds = Slot.TotalMilliseconds;
			Out.AverageMilliseconds = Slot.Calls ? Slot.TotalMilliseconds / Slot.Calls : 0.;
			Out.MaxMilliseconds = Slot.MaxMilliseconds;
		}
	}

	void BuildSelection(const FNavigationEventReadModel& Model, FNavigationInsightsSelection& OutSelection)
	{
		OutSelection = {};
		OutSelection.NavmeshId = static_cast<int64>(Model.SelectedObjectId.GetMainId());
		OutSelection.WorldId = static_cast<int64>(Model.SelectedWorldId);
		OutSelection.PathfindId = static_cast<int64>(Model.SelectedPathfindingQueryId);
		if (!Model.bHoverPinned)
		{
			return;
		}

		if (Model.HoveredLink.NavDataId)
		{
			OutSelection.ItemKind = ENavigationInsightsSelectionKind::Link;
			OutSelection.ItemNavmeshId = static_cast<int64>(Model.HoveredLink.NavDataId);
			OutSelection.TileX = Model.HoveredLink.Tile.X;
			OutSelection.TileY = Model.HoveredLink.Tile.Y;
			OutSelection.TileLayer = Model.HoveredLink.Tile.Layer;
			OutSelection.LinkIndex = Model.HoveredLink.LinkIndex;
		}
		else if (Model.HoveredPolygon.NavDataId)
		{
			OutSelection.ItemKind = Model.HoveredPolygon.PolygonIndex == INDEX_NONE ?
				ENavigationInsightsSelectionKind::Tile : ENavigationInsightsSelectionKind::Polygon;
			OutSelection.ItemNavmeshId = static_cast<int64>(Model.HoveredPolygon.NavDataId);
			OutSelection.TileX = Model.HoveredPolygon.Tile.X;
			OutSelection.TileY = Model.HoveredPolygon.Tile.Y;
			OutSelection.TileLayer = Model.HoveredPolygon.Tile.Layer;
			OutSelection.PolygonIndex = Model.HoveredPolygon.PolygonIndex;
		}
	}

	void BuildRecordingCounts(const FNavigationEventReadModel& Model, FNavigationInsightsRecordingStatus& OutStatus)
	{
		OutStatus.NavmeshCount = Model.Meshes.Num();
		OutStatus.PathfindCount = Model.PathfindingQueries.Num();
		OutStatus.EventCount = Model.StateModel.GetEvents().Num();
		OutStatus.HistoryFoldedBefore = -1.;
		uint64 ProviderEventCount = 0;
		TOptional<double> EarliestEventTime;
		Model.ReadProviderEventStats(ProviderEventCount, EarliestEventTime);
		if (!EarliestEventTime.IsSet())
		{
			// Without a provider, such as in tests that feed the read model directly, the read model's own events count.
			EarliestEventTime = Model.GetEarliestEventTime();
		}
		OutStatus.ProviderEventCount = static_cast<int64>(ProviderEventCount);
		OutStatus.EarliestEventTime = EarliestEventTime.Get(-1.);
		OutStatus.ReadModelMemoryBytes = Model.GetAllocatedSize();
		OutStatus.ProviderMemoryBytes = Model.GetProviderAllocatedSize();
	}
}
