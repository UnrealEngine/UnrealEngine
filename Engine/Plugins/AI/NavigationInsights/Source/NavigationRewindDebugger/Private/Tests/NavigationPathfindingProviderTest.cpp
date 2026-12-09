// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTilesTrace.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationPathfindingViewModel.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "Serialization/MemoryWriter.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Navigation::Rewind::PathfindingTests
{
	static FPathfindingRecord MakeQuery(uint64 Id, uint64 Owner = 7)
	{
		FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = Owner;
		Query.NavDataId = 8;
		Query.WorldId = 77;
		Query.PathId = 12;
		Query.Revision = 1;
		Query.FilterId = 9;
		Query.RecordingTime = 1.;
		Query.DurationSeconds = 0.001;
		Query.Result = 3;
		Query.Start = FVector(0., 0., 0.);
		Query.End = FVector(100., 0., 0.);
		Query.Points = {{Query.Start, 101, 0, 1}, {Query.End, 102, uint64(1) << 40, 2}};
		Query.Diagnostics.Status = 1u << 30;
		Query.Diagnostics.Stage = ENavigationPathfindingStage::Complete;
		Query.Diagnostics.Extent = FVector(50., 60., 250.);
		return Query;
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingProviderTest,
	"System.Navigation.Insights.Pathfinding.Provider",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingProviderTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("WirePayload"), TEXT("LegacyWirePayload"), TEXT("MalformedPayload"), TEXT("OwnerIndex"),
		TEXT("OwnerAlias"), TEXT("Unowned"), TEXT("DirtyRelationships"), TEXT("DirtyLifetime"), TEXT("AsyncTiming"),
		TEXT("FilterValues"), TEXT("ReadModel"), TEXT("ReverseDirtyLookupWork"), TEXT("ForwardDirtyLookupWork"),
		TEXT("DirtyBeforePathfind")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingProviderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::PathfindingTests;
	if (Parameters == TEXT("LegacyWirePayload"))
	{
		FPathfindingRecord Original = MakeQuery(1);
		TArray<uint8> Bytes;
		EncodePathfindingRecord(Original, Bytes);

		// The prefix is shared. Replace its empty corridor count with the version 1 corridor fields.
		FMemoryWriter Writer(Bytes);
		Writer.Seek(Bytes.Num() - sizeof(int32));
		int32 Count = 2;
		uint64 FirstRef = 101;
		uint64 SecondRef = 102;
		uint8 FirstArea = 4;
		uint8 SecondArea = 63;
		double FirstCost = 1.5;
		double SecondCost = 2.5;
		Writer << Count << FirstRef << FirstArea << FirstCost << SecondRef << SecondArea << SecondCost;

		FPathfindingRecord Decoded;
		if (!TestTrue(TEXT("The decoder accepts a version 1 corridor"), DecodePathfindingRecord(Bytes, Decoded, LegacyPathfindingPayloadVersion)))
		{
			return false;
		}

		TestTrue(TEXT("Version 1 preserves corridor refs and areas"), Decoded.Diagnostics.Corridor == TArray<uint64>{FirstRef, SecondRef}
			&& Decoded.Diagnostics.CorridorAreas == TArray<uint8>{FirstArea, SecondArea});
		TestTrue(TEXT("Version 1 preserves corridor costs"), Decoded.Diagnostics.CorridorCosts == TArray<double>{FirstCost, SecondCost});
		TestTrue(TEXT("Version 1 supplies zero placeholders for missing flags"), Decoded.Diagnostics.CorridorFlags == TArray<uint16>{0, 0});
		TestFalse(TEXT("Version 1 has no captured flag evidence"), Decoded.Diagnostics.bHasCorridorFlags);
		TestFalse(TEXT("The version 1 corridor cannot be decoded as version 2"), DecodePathfindingRecord(Bytes, Decoded));
		TestFalse(TEXT("An unsupported version is rejected"), DecodePathfindingRecord(Bytes, Decoded, 0));

		// Round-trip: v1 record without flags -> pack -> encode -> decode preserves bHasCorridorFlags == false.
		FPathfindingRecord PackedLegacy = Decoded;
		PackPathfindingRecord(PackedLegacy);
		TestTrue(TEXT("Packed legacy corridor is stored packed"), PackedLegacy.Diagnostics.IsCorridorPacked());
		TArray<uint8> ReencodedBytes;
		EncodePathfindingRecord(PackedLegacy, ReencodedBytes);
		FPathfindingRecord ReencodedDecoded;
		if (TestTrue(TEXT("Re-encoded packed legacy record decodes"), DecodePathfindingRecord(ReencodedBytes, ReencodedDecoded)))
		{
			TestFalse(TEXT("Re-encoded packed legacy record keeps bHasCorridorFlags=false"), ReencodedDecoded.Diagnostics.bHasCorridorFlags);
			TestTrue(TEXT("Re-encoded packed legacy record preserves corridor refs and areas"),
				ReencodedDecoded.Diagnostics.Corridor == TArray<uint64>{FirstRef, SecondRef}
				&& ReencodedDecoded.Diagnostics.CorridorAreas == TArray<uint8>{FirstArea, SecondArea});
			TestTrue(TEXT("Re-encoded packed legacy record preserves corridor costs"),
				ReencodedDecoded.Diagnostics.CorridorCosts == TArray<double>{FirstCost, SecondCost});
		}
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("WirePayload") || Parameters == TEXT("MalformedPayload"))
	{
		FPathfindingRecord Original = MakeQuery(1);
		for (int32 Index = 0; Index < 3000; ++Index)
		{
			Original.Points.Add({FVector(Index, 0., 0.), static_cast<uint64>(Index), 0, 0});
		}

		Original.Diagnostics.Corridor = {101, 102};
		Original.Diagnostics.CorridorAreas = {4, 63};
		Original.Diagnostics.CorridorFlags = {1, 0x8000};
		Original.Diagnostics.CorridorCosts = {1.5, 2.5};
		TArray<uint8> Bytes;
		EncodePathfindingRecord(Original, Bytes);
		FPathfindingRecord Decoded;
		if (!TestTrue(TEXT("The real runtime encoder decodes successfully"), DecodePathfindingRecord(Bytes, Decoded)))
		{
			return false;
		}

		TestEqual(TEXT("The record retains every returned point without truncation"), Decoded.Points.Num(), Original.Points.Num());
		if (!Decoded.Points.IsValidIndex(1))
		{
			return false;
		}

		TestEqual(TEXT("Wide custom-link IDs survive the wire"), Decoded.Points[1].Link, Original.Points[1].Link);
		TestEqual(TEXT("Raw Detour status survives the wire"), Decoded.Diagnostics.Status, Original.Diagnostics.Status);
		TestEqual(TEXT("Actual pathfind extents survive the wire"), Decoded.Diagnostics.Extent, Original.Diagnostics.Extent);
		TestEqual(TEXT("The recorded world ID survives the wire"), Decoded.WorldId, Original.WorldId);
		TestTrue(TEXT("Corridor area, flags, and traversal costs survive the wire"),
			Decoded.Diagnostics.CorridorAreas == Original.Diagnostics.CorridorAreas
			&& Decoded.Diagnostics.CorridorFlags == Original.Diagnostics.CorridorFlags
			&& Decoded.Diagnostics.CorridorCosts == Original.Diagnostics.CorridorCosts);
		TestTrue(TEXT("Version 2 includes captured flags"), Decoded.Diagnostics.bHasCorridorFlags);
		if (Parameters == TEXT("MalformedPayload"))
		{
			Bytes.SetNum(Bytes.Num() - 1);
			TestFalse(TEXT("A truncated corridor is rejected"), DecodePathfindingRecord(Bytes, Decoded));
			Bytes.Reset();
			TestFalse(TEXT("An empty payload is rejected"), DecodePathfindingRecord(Bytes, Decoded));
			Original.DurationSeconds = -1.;
			EncodePathfindingRecord(Original, Bytes);
			TestFalse(TEXT("A negative measured duration is rejected"), DecodePathfindingRecord(Bytes, Decoded));
		}

		AddInfo(FString::Printf(TEXT("PathfindingPayload summary_fixed=%d point_bytes=44 corridor_bytes=19 payload=%d points=%d"),
			Bytes.Num() - Original.Points.Num() * 44 - Original.Diagnostics.Corridor.Num() * 19,
			Bytes.Num(), Original.Points.Num()));
		return !HasAnyErrors();
	}

	FNavigationTilesProvider Provider;
	if (Parameters == TEXT("DirtyBeforePathfind"))
	{
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.AppendPathfindingIdentity({8, 80, 90, 0, TEXT("NavMesh")});
			FNavigationStateEvent Dirty;
			Dirty.NavDataId = 80;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.Time = 1.;
			Dirty.SetBounds(FBox(FVector(40., -5., -5.), FVector(60., 5., 5.)));
			FNavigationStateEventDirtyPayload& DirtyPayload = Dirty.GetOrAddDirtyPayload();
			DirtyPayload.TileMarks = 1;
			DirtyPayload.MarkedTiles = {FIntPoint(1, 2)};
			Provider.Append(Dirty);

			FPathfindingRecord Query = MakeQuery(1);
			Query.RecordingTime = 2.;
			Provider.AppendPathfinding(MoveTemp(Query));

			FPathfindingInvalidation Invalidation;
			Invalidation.NavDataId = 8;
			Invalidation.PathId = 12;
			Invalidation.Revision = 1;
			Invalidation.RecordingTime = 3.;
			Invalidation.Tiles = {{FIntPoint(1, 2), true}};
			Provider.AppendPathfindingInvalidation(MoveTemp(Invalidation));
		}

		TraceServices::FProviderReadScopeLock Read(Provider);
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		const auto CheckInvalidation = [this, &Relationships]()
		{
			if (TestEqual(TEXT("Earlier dirty work contributes only invalidation evidence"), Relationships.Num(), 1))
			{
				TestEqual(TEXT("The earlier request is related to the later invalidation"), Relationships[0].Kind,
					ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate);
				TestEqual(TEXT("The matching invalidation follows the pathfind"), Relationships[0].InvalidationTime.Get(-1.), 3.);
			}
		};
		Provider.FindPathfindingDirtyRelationships(1, Relationships);
		CheckInvalidation();
		Provider.FindDirtyPathfindingRelationships(0, Relationships);
		CheckInvalidation();
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("DirtyLifetime"))
	{
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.AppendPathfindingIdentity({8, 80, 90, 0, TEXT("NavMesh")});
			Provider.AppendPathfinding(MakeQuery(1));
			FPathfindingInvalidation Invalidation;
			Invalidation.NavDataId = 8;
			Invalidation.PathId = 12;
			Invalidation.Revision = 1;
			Invalidation.RecordingTime = 2.;
			Invalidation.Tiles = {{FIntPoint(1, 2), true}};
			Provider.AppendPathfindingInvalidation(Invalidation);
			Invalidation.RecordingTime = 3.5;
			Invalidation.Tiles = {{FIntPoint(9, 9), true}};
			Provider.AppendPathfindingInvalidation(Invalidation);
			FNavigationStateEvent Dirty;
			Dirty.NavDataId = 80;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.SetBounds(FBox(FVector(10000.), FVector(10001.)));
			Dirty.Time = 1.5;
			Dirty.GetOrAddDirtyPayload().TileMarks = 1;
			Dirty.GetOrAddDirtyPayload().MarkedTiles = {FIntPoint(9, 9)};
			Provider.Append(Dirty);
			Dirty.DirtyPayload.Reset();
			Dirty.Time = 1.6;
			Provider.Append(Dirty);
			Dirty.Time = 1.7;
			Dirty.GetOrAddDirtyPayload().TileMarks = 1;
			Dirty.GetOrAddDirtyPayload().MarkedTiles = {FIntPoint(1, 2)};
			Provider.Append(Dirty);
		}

		TraceServices::FProviderReadScopeLock Read(Provider);
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		Provider.FindPathfindingDirtyRelationships(1, Relationships);
		TestEqual(TEXT("Only dirty work matching the first invalidation supplies causal evidence"), Relationships.Num(), 1);
		if (!Relationships.IsEmpty())
		{
			TestEqual(TEXT("The causal control retains its exact request"), Relationships[0].DirtyEventIndex, uint64(5));
		}

		Provider.FindDirtyPathfindingRelationships(3, Relationships);
		TestTrue(TEXT("Reverse lookup rejects a different tile's later invalidation"), Relationships.IsEmpty());
		Provider.FindDirtyPathfindingRelationships(4, Relationships);
		TestTrue(TEXT("An empty zero-work request supplies no omitted-tile evidence"), Relationships.IsEmpty());
		Provider.FindDirtyPathfindingRelationships(5, Relationships);
		TestEqual(TEXT("Reverse lookup retains the first-invalidation control"), Relationships.Num(), 1);

		return !HasAnyErrors();
	}
	if (Parameters == TEXT("ForwardDirtyLookupWork"))
	{
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.AppendPathfindingIdentity({8, 80, 90, 0, TEXT("NavMesh")});
			FPathfindingRecord Query = MakeQuery(1);
			Query.Points.Reset();
			for (int32 Point = 0; Point < 8192; ++Point)
			{
				Query.Points.Add({FVector(Point, 0., 0.), 0, 0, 0});
			}
			Provider.AppendPathfinding(MoveTemp(Query));
			FPathfindingRecord Next = MakeQuery(2);
			Next.Revision = 2;
			Next.RecordingTime = 3.;
			Provider.AppendPathfinding(MoveTemp(Next));
			FNavigationStateEvent Dirty;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.SetBounds(FBox(FVector(8000., 1000., -5.), FVector(8001., 1001., 5.)));
			for (int32 Index = 0; Index < 1024; ++Index)
			{
				Dirty.NavDataId = 80;
				Dirty.Time = 0.;
				Provider.Append(Dirty);
				Dirty.Time = 4.;
				Provider.Append(Dirty);
				Dirty.NavDataId = 90;
				Dirty.Time = 2.;
				Provider.Append(Dirty);
			}
			Dirty.NavDataId = 80;
			Dirty.Time = 2.;
			for (int32 Index = 0; Index < 128; ++Index)
			{
				Provider.Append(Dirty);
			}
			Dirty.SetBounds(FBox(FVector(8190., -1., -1.), FVector(8191., 1., 1.)));
			Provider.Append(Dirty);
		}
		TraceServices::FProviderReadScopeLock Read(Provider);
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		Provider.FindPathfindingDirtyRelationships(1, Relationships);
		TestEqual(TEXT("The indexed lookup retains the one geometric relationship"), Relationships.Num(), 1);
		TestTrue(TEXT("Forward lookup skips earlier times, other meshes, and later path revisions"),
			Provider.GetDirtyRelationshipEventVisits() <= uint64(130));
		TestTrue(TEXT("Long-path misses and a late-segment hit prune the segment hierarchy"),
			Provider.GetDirtyRelationshipSegmentVisits() < uint64(256));
		return !HasAnyErrors();
	}
	{
		TraceServices::FProviderEditScopeLock Edit(Provider);
		FNavigationStateEvent Dirty;
		Dirty.NavDataId = 80;
		Dirty.Time = 2.;
		Dirty.Kind = ENavigationRecordKind::Dirty;
		Dirty.SetBounds(FBox(FVector(40., -5., -5.), FVector(60., 5., 5.)));
		FNavigationStateEventDirtyPayload& DirtyPayload = Dirty.GetOrAddDirtyPayload();
		for (int32 Tile = 1; Tile <= FNavMeshDirtyStats::MaxMarkedTilesPerEvent; ++Tile)
		{
			DirtyPayload.MarkedTiles.Add(FIntPoint(Tile, 2));
		}
		DirtyPayload.TileMarks = FNavMeshDirtyStats::MaxMarkedTilesPerEvent + 1;
		Provider.Append(Dirty);
		Provider.AppendPathfinding(MakeQuery(1));
		FPathfindingRecord Unowned = MakeQuery(2, 0);
		Unowned.PathId = 13;
		Provider.AppendPathfinding(MoveTemp(Unowned));
		FPathfindingRecord UnrelatedOwner = MakeQuery(3, 17);
		UnrelatedOwner.PathId = 14;
		Provider.AppendPathfinding(MoveTemp(UnrelatedOwner));
		Provider.AppendPathfindingIdentity({7, 70, 90, 71, TEXT("Controller")});
		Provider.AppendPathfindingIdentity({8, 80, 90, 0, TEXT("NavMesh")});
		FPathfindingInvalidation Invalidation;
		Invalidation.NavDataId = 8;
		Invalidation.PathId = 12;
		Invalidation.Revision = 1;
		Invalidation.RecordingTime = 3.;
		Invalidation.Tiles = {{FIntPoint(1, 2), true}, {FIntPoint(3, 4), true}};
		if (Parameters == TEXT("DirtyRelationships"))
		{
			FPathfindingInvalidation Later = Invalidation;
			Later.RecordingTime = 5.;
			Provider.AppendPathfindingInvalidation(MoveTemp(Later));
		}
		Provider.AppendPathfindingInvalidation(MoveTemp(Invalidation));
		Dirty.DirtyPayload.Reset();
		Dirty.Time = 4.5;
		Dirty.GetOrAddDirtyPayload().MarkedTiles = {FIntPoint(1, 2)};
		Dirty.GetOrAddDirtyPayload().TileMarks = 1;
		Provider.Append(Dirty);
		FPathfindingRecord Repath = MakeQuery(4);
		Repath.Revision = 2;
		Repath.RecordingTime = 4.;
		Provider.AppendPathfinding(MoveTemp(Repath));
		UE::Navigation::FPathfindingFilterSnapshot Filter;
		Filter.MaxSearchNodes = 768;
		Filter.AreaCosts[4] = 2.5f;
		Filter.EnteringCosts[4] = 3.5f;
		Provider.AppendPathfindingFilter(9, MoveTemp(Filter));
		Provider.AppendPathfindingAsync({7, 8, 200, 0.2, 44, ENavigationPathfindingAsyncStage::Solve});
		Provider.AppendPathfindingAsync({7, 8, 100, 0.1, 44, ENavigationPathfindingAsyncStage::Queued});
		Provider.AppendPathfindingAsync({7, 8, 400, 0.4, 44, ENavigationPathfindingAsyncStage::Delivery});
		if (Parameters == TEXT("ReverseDirtyLookupWork"))
		{
			for (uint32 Revision = 1; Revision <= 256; ++Revision)
			{
				FPathfindingRecord Query = MakeQuery(99 + Revision);
				Query.PathId = 99;
				Query.Revision = Revision;
				Query.WorldId = Revision == 1 ? 0 : 77;
				Query.RecordingTime = Revision == 256 ? 2. : 1.;
				Provider.AppendPathfinding(MoveTemp(Query));
			}
		}
	}

	TraceServices::FProviderReadScopeLock Read(Provider);
	if (Parameters == TEXT("OwnerIndex") || Parameters == TEXT("OwnerAlias") || Parameters == TEXT("Unowned"))
	{
		TArray<uint64> Ids;
		const uint64 ObjectId = Parameters == TEXT("Unowned") ? 0 : Parameters == TEXT("OwnerAlias") ? 71 : 70;
		Provider.ReadPathfindingQueriesForObject(ObjectId, [&Ids](const FPathfindingRecord& Query)
		{
			Ids.Add(Query.Id);
		});
		TestTrue(TEXT("The requested owner index excludes unrelated pathfinds"),
			Ids == (ObjectId ? TArray<uint64>{1, 4} : TArray<uint64>{2}));
	}
	else if (Parameters == TEXT("ReverseDirtyLookupWork"))
	{
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		const uint64 Before = Provider.GetDirtyRelationshipQueryVisits();
		Provider.FindDirtyPathfindingRelationships(0, Relationships);
		TArray<FNavigationPathfindingDirtyRelationship> WorldlessForward;
		Provider.FindPathfindingDirtyRelationships(100, WorldlessForward);
		TestTrue(TEXT("A later revision with resolved world identity supersedes the worldless revision"),
			WorldlessForward.IsEmpty());
		TestTrue(TEXT("Reverse lookup visits pathfind history a bounded number of times"),
			Provider.GetDirtyRelationshipQueryVisits() - Before <= uint64(4 * 260));
		int32 LatestMatches = 0;
		for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
		{
			if (Relationship.QueryId >= 100)
			{
				++LatestMatches;
				TestEqual(TEXT("Only the latest revision at or before the Dirty request remains eligible"),
					Relationship.QueryId, uint64(355));
			}
		}

		TestEqual(TEXT("The latest eligible revision retains its geometric relationship"), LatestMatches, 1);
		TestEqual(TEXT("Reverse lookup retains both causal and overlap evidence"), Relationships.Num(), 5);
		for (const uint64 QueryId : {uint64(1), uint64(2), uint64(3), uint64(4), uint64(355)})
		{
			TArray<FNavigationPathfindingDirtyRelationship> Forward;
			Provider.FindPathfindingDirtyRelationships(QueryId, Forward);
			for (const FNavigationPathfindingDirtyRelationship& Relationship : Forward)
			{
				if (Relationship.DirtyEventIndex == 0)
				{
					TestTrue(TEXT("Forward and reverse lookups preserve identical relationship evidence"),
						Relationships.ContainsByPredicate([&Relationship](const FNavigationPathfindingDirtyRelationship& Reverse)
						{
							return Reverse.QueryId == Relationship.QueryId && Reverse.Kind == Relationship.Kind
								&& Reverse.InvalidationTime == Relationship.InvalidationTime;
						}));
				}
			}
		}
	}
	else if (Parameters == TEXT("DirtyRelationships"))
	{
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		Provider.FindPathfindingDirtyRelationships(1, Relationships);
		TestEqual(TEXT("The old path has one overlap and one confirmed tile invalidation"), Relationships.Num(), 2);
		if (Relationships.Num() == 2)
		{
			TestTrue(TEXT("Capped marked-tile evidence preserves the unknown omitted coordinates"), Relationships[0].bMarkedTilesCapped);
			TestTrue(TEXT("A capped list keeps an omitted tile as a candidate"), Relationships[0].CanIncludeTile(FIntPoint(9, 9)));
			TestEqual(TEXT("Overlap is a distinct relationship"), Relationships[0].Kind,
				ENavigationPathfindingDirtyRelationship::OverlappedDirtyRequest);
			TestEqual(TEXT("The tile update relationship requires an actual invalidation event"), Relationships[1].Kind,
				ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate);
			TestEqual(TEXT("Neither relationship links dirty work after the path became stale"), Relationships[1].DirtyEventIndex, uint64(0));
			TestEqual(TEXT("Out-of-order invalidations retain the earliest matching recording time"),
				Relationships[1].InvalidationTime.Get(-1.), 3.);
		}

		Provider.FindDirtyPathfindingRelationships(0, Relationships);
		int32 Confirmed = 0;
		for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
		{
			Confirmed += Relationship.Kind == ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate ? 1 : 0;
			if (Relationship.Kind == ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate)
			{
				TestEqual(TEXT("Reverse lookup also selects the earliest matching invalidation"),
					Relationship.InvalidationTime.Get(-1.), 3.);
			}
		}

		TestEqual(TEXT("The reverse Dirty lookup preserves one confirmed path invalidation"), Confirmed, 1);
		Provider.FindPathfindingDirtyRelationships(4, Relationships);
		TestEqual(TEXT("A later revision has only its later geometric overlap"), Relationships.Num(), 1);
		if (!Relationships.IsEmpty())
		{
			TestFalse(TEXT("A complete marked-tile list remains exact evidence"), Relationships[0].bMarkedTilesCapped);
			TestFalse(TEXT("A complete list excludes an unmarked tile"), Relationships[0].CanIncludeTile(FIntPoint(9, 9)));
		}
	}
	else if (Parameters == TEXT("AsyncTiming"))
	{
		uint64 Queue = 0;
		uint64 Solve = 0;
		uint64 Delivery = 0;
		uint64 Cursor = 0;
		Provider.ReadEvents(Cursor, [&Queue, &Solve, &Delivery](const FNavigationStateEventRef& RowRef)
		{
			const FNavigationStateEvent& Row = *RowRef;
			const FPathfindingAsyncEvent* const AsyncPtr = Row.GetPathfindingAsyncPtr();
			if (!AsyncPtr || AsyncPtr->AsyncId != 44)
			{
				return;
			}

			const FPathfindingAsyncEvent& Event = *AsyncPtr;
			switch (Event.Stage)
			{
				case ENavigationPathfindingAsyncStage::Queued:
					Queue = Event.Cycle;
					break;
				case ENavigationPathfindingAsyncStage::Solve:
					Solve = Event.Cycle;
					break;
					default:
					Delivery = Event.Cycle;
					break;
			}
		});
		TestEqual(TEXT("Cross-thread event arrival does not lose queue wait time"), Solve - Queue, uint64(100));
		TestEqual(TEXT("Delivery has its own captured cycle"), Delivery, uint64(400));

		// The queued and delivery events carry the game-thread owner id (7); a query solved on a worker carries a worker owner
		// id that names the same object and world under another identity id.
		FNavigationEventReadModel Model;
		Provider.CopyPathfindingMetadata(Model.PathfindingIdentities, Model.PathfindingFilters);
		Model.PathfindingIdentities.Add(27, {27, 70, 90, 0, TEXT("Controller")});
		Model.PathfindingIdentities.Add(37, {37, 70, 91, 0, TEXT("Controller in another world")});
		Model.PathfindingIdentities.Add(47, {47, 0, 90, 0, TEXT("Unresolved object")});
		Cursor = 0;
		Provider.ReadEvents(Cursor, [&Model](const FNavigationStateEventRef& Event)
		{
			Model.AppendNavigationEvent(Event);
		});
		const auto ReadTiming = [&Model](uint64 OwnerId)
		{
			FPathfindingRecord Query = MakeQuery(5, OwnerId);
			Query.AsyncId = 44;
			Query.RecordingTime = 0.2;

			return Model.ReadPathfindingAsyncTiming(Query, 1.);
		};
		FNavigationPathfindingAsyncTiming Timing = ReadTiming(7);
		TestTrue(TEXT("The game-thread owner id reads every stage"),
			Timing.Queued.IsSet() && Timing.Solve.IsSet() && Timing.Delivery.IsSet());
		Timing = ReadTiming(27);
		TestTrue(TEXT("A worker owner id of the same object and world reads every stage"),
			Timing.Queued.IsSet() && Timing.Solve.IsSet() && Timing.Delivery.IsSet());
		if (Timing.Queued.IsSet() && Timing.Solve.IsSet() && Timing.Delivery.IsSet())
		{
			TestEqual(TEXT("The queue time is read for the worker owner"), Timing.Queued.GetValue(), 0.1);
			TestEqual(TEXT("The solve time is read for the worker owner"), Timing.Solve.GetValue(), 0.2);
			TestEqual(TEXT("The delivery time is read for the worker owner"), Timing.Delivery.GetValue(), 0.4);
		}

		TestFalse(TEXT("The same object in another world is another owner"), ReadTiming(37).Queued.IsSet());
		TestFalse(TEXT("An identity without an object id matches nothing"), ReadTiming(47).Queued.IsSet());
		TestFalse(TEXT("An owner without an identity matches nothing"), ReadTiming(57).Queued.IsSet());
	}
	else if (Parameters == TEXT("FilterValues"))
	{
		TMap<uint64, FPathfindingIdentity> Identities;
		TMap<uint64, TSharedPtr<const FPathfindingFilterSnapshot, ESPMode::ThreadSafe>> Filters;
		Provider.CopyPathfindingMetadata(Identities, Filters);
		const TSharedPtr<const FPathfindingFilterSnapshot, ESPMode::ThreadSafe>* const Snapshot = Filters.Find(9);
		const FPathfindingFilterSnapshot* const Filter = Snapshot ? Snapshot->Get() : nullptr;
		TestNotNull(TEXT("The effective filter snapshot is available"), Filter);
		if (Filter)
		{
			TestEqual(TEXT("The snapshot retains the node budget"), Filter->MaxSearchNodes, uint32(768));
			TestEqual(TEXT("The snapshot retains the travel cost"), Filter->AreaCosts[4], 2.5f);
			TestEqual(TEXT("The snapshot retains the entering cost"), Filter->EnteringCosts[4], 3.5f);
		}
	}
	else if (Parameters == TEXT("ReadModel"))
	{
		FNavigationEventReadModel Model;
		Provider.CopyPathfindingMetadata(Model.PathfindingIdentities, Model.PathfindingFilters);
		uint64 Cursor = 0;
		Provider.ReadEvents(Cursor, [&Model](const FNavigationStateEventRef& Event)
		{
			Model.AppendNavigationEvent(Event);
		});
		TestEqual(TEXT("Pathfind results join the existing history model"), Model.PathfindingQueries.Num(), 4);
		TestEqual(TEXT("The same read model retains invalidations"), Model.PathfindingInvalidations.Num(), 1);
		int32 Aliased = 0;
		Model.ReadPathfindingQueriesForObject(71, [&Aliased](const FPathfindingRecord& Query)
		{
			++Aliased;
		});
		TestEqual(TEXT("The read model exposes object aliases to future tracks"), Aliased, 2);
		Model.Reset();
		TestTrue(TEXT("Changing recordings clears the pathfind and owner indexes"),
			Model.PathfindingQueries.IsEmpty() && Model.PathfindingQueriesByOwner.IsEmpty());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingDirtyContinuationsTest,
	"System.Navigation.Insights.Pathfinding.Provider.DirtyContinuations",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingDirtyContinuationsTest::RunTest(const FString&)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::PathfindingTests;
	for (const bool bContinuationFirst : {false, true})
	{
		FNavigationTilesProvider Provider;
		{
			TraceServices::FProviderEditScopeLock Edit(Provider);
			Provider.AppendPathfindingIdentity({8, 80, 77, 0, TEXT("NavMesh")});
			Provider.AppendPathfinding(MakeQuery(1));
			FNavigationStateEvent Dirty;
			Dirty.NavDataId = 80;
			Dirty.Time = 2.;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.SetBounds(FBox(FVector(-1.), FVector(200.)));
			FNavigationStateEventDirtyPayload& DirtyPayload = Dirty.GetOrAddDirtyPayload();
			DirtyPayload.DirtySequence = 42;
			DirtyPayload.TileMarks = 2;
			DirtyPayload.MarkedTiles = {FIntPoint(1, 2)};
			FNavigationStateEvent Continuation;
			Continuation.NavDataId = 80;
			Continuation.Time = 2.;
			Continuation.Kind = ENavigationRecordKind::DirtyMarks;
			Continuation.SetBounds(Dirty.GetBounds());
			FNavigationStateEventDirtyPayload& ContinuationPayload = Continuation.GetOrAddDirtyPayload();
			ContinuationPayload.DirtySequence = 42;
			ContinuationPayload.TileMarks = 2;
			ContinuationPayload.MarkedTiles = {FIntPoint(3, 4)};
			if (bContinuationFirst)
			{
				Provider.Append(Continuation);
				Provider.Append(Continuation);
			}

			Provider.Append(Dirty);
			if (!bContinuationFirst)
			{
				Provider.Append(Continuation);
				Provider.Append(Continuation);
			}
			FPathfindingInvalidation Invalidation;
			Invalidation.NavDataId = 8;
			Invalidation.PathId = 12;
			Invalidation.Revision = 1;
			Invalidation.RecordingTime = 3.;
			Invalidation.Tiles = {{FIntPoint(3, 4), true}};
			Provider.AppendPathfindingInvalidation(MoveTemp(Invalidation));
		}

		TraceServices::FProviderReadScopeLock Read(Provider);
		TArray<FNavigationPathfindingDirtyRelationship> Relationships;
		Provider.FindPathfindingDirtyRelationships(1, Relationships);
		TestEqual(TEXT("Continuation coordinates preserve both overlap and tile-update relationships"), Relationships.Num(), 2);
		int32 Overlaps = 0;
		int32 TileUpdates = 0;
		for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
		{
			Overlaps += Relationship.Kind == ENavigationPathfindingDirtyRelationship::OverlappedDirtyRequest;
			TileUpdates += Relationship.Kind == ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate;
			TestEqual(TEXT("Repeated continuations preserve exact unique marks"), Relationship.MarkedTiles.Num(), 2);
			TestFalse(TEXT("A completed continuation set is exact"), Relationship.bMarkedTilesCapped);
			TestTrue(TEXT("The invalidated continuation coordinate is retained"),
				Relationship.MarkedTiles.Contains(FIntPoint(3, 4)));
		}
		TestEqual(TEXT("The dirty request overlaps the recorded path once"), Overlaps, 1);
		TestEqual(TEXT("One invalidation confirms a tile update"), TileUpdates, 1);
	}

	return !HasAnyErrors();
}

#endif

