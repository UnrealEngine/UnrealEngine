// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPerfStats.h"
#include "NavigationStateModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace UE::Navigation::Rewind::Tests
{
	static bool AppendPerfAndReplayRow(FAutomationTestBase& Test, FNavigationStateModel& Model, uint64 Mesh, double Time, const TCHAR* Row)
	{
		FNavigationStateEvent Event;
		if (!Test.TestTrue(TEXT("Fixture row decodes cleanly"), FNavigationStateModel::DecodeRow(Mesh, Time, Row, Event)))
		{
			return false;
		}
		Model.Append(MoveTemp(Event));
		return true;
	}

	static Perf::FTraceConnectionSample MakeConnectionSample(uint32 TraceId, uint64 BytesSent, bool bHasConnection = true)
	{
		Perf::FTraceConnectionSample Sample;
		Sample.bHasConnection = bHasConnection;
		Sample.SessionGuid[0] = 1;
		Sample.TraceGuid[0] = TraceId;
		Sample.BytesSent = BytesSent;
		return Sample;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPerfStatsReconnectTest,
	"System.Navigation.Insights.Rewind.PerfStats.ReconnectByteCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPerfStatsReconnectTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind;
	using namespace UE::Navigation::Rewind::Tests;

	// Reconnect resets TraceLog's BytesSent and assigns a new trace GUID.
	// Even when the new connection's counter grows past the old baseline before the window closes,
	// the window counts both pre-reconnect bytes and all new-connection bytes.
	Perf::FTraceBytesSentWindow Window;
	Window.Reset(MakeConnectionSample(1, 1000000));
	TestEqual(TEXT("Pre-reconnect growth adds to the window"),
		Window.Advance(MakeConnectionSample(1, 1250000)), static_cast<uint64>(250000));
	TestEqual(TEXT("Reconnect whose counter already exceeds the old baseline adds full new bytes"),
		Window.Advance(MakeConnectionSample(2, 1500000)), static_cast<uint64>(1750000));
	TestEqual(TEXT("Further growth on the new connection adds its delta"),
		Window.Advance(MakeConnectionSample(2, 1800000)), static_cast<uint64>(2050000));

	// Reconnect with zero pre-reconnect frames still reports the full new counter when it exceeds the baseline.
	Perf::FTraceBytesSentWindow ImmediateReconnectWindow;
	ImmediateReconnectWindow.Reset(MakeConnectionSample(10, 1000000));
	TestEqual(TEXT("Direct reconnect past the old baseline reports all bytes of the new connection"),
		ImmediateReconnectWindow.Advance(MakeConnectionSample(11, 1200000)), static_cast<uint64>(1200000));

	// Disconnect followed by reconnect preserves pre-disconnect bytes, including any final flush before disconnect,
	// and adds the new connection's bytes.
	Perf::FTraceBytesSentWindow DisconnectWindow;
	DisconnectWindow.Reset(MakeConnectionSample(20, 500000));
	TestEqual(TEXT("Bytes sent before disconnect are counted"),
		DisconnectWindow.Advance(MakeConnectionSample(20, 600000)), static_cast<uint64>(100000));
	TestEqual(TEXT("Final bytes flushed before disconnect are counted"),
		DisconnectWindow.Advance(MakeConnectionSample(0, 650000, false)), static_cast<uint64>(150000));
	TestEqual(TEXT("Continued disconnected samples add zero"),
		DisconnectWindow.Advance(MakeConnectionSample(0, 650000, false)), static_cast<uint64>(150000));
	TestEqual(TEXT("Reconnected stream adds its full sent bytes"),
		DisconnectWindow.Advance(MakeConnectionSample(21, 900000)), static_cast<uint64>(1050000));

	// Pending reconnect that still reports the prior connection's GUID and BytesSent does not double-count (BugHawk 969979).
	Perf::FTraceBytesSentWindow PendingReconnectWindow;
	PendingReconnectWindow.Reset(MakeConnectionSample(30, 500000));
	TestEqual(TEXT("Pre-disconnect growth counted once"),
		PendingReconnectWindow.Advance(MakeConnectionSample(30, 600000)), static_cast<uint64>(100000));
	TestEqual(TEXT("Disconnect preserves prior bytes"),
		PendingReconnectWindow.Advance(MakeConnectionSample(0, 600000, false)), static_cast<uint64>(100000));
	TestEqual(TEXT("Pending reconnect with same prior GUID does not re-add prior counter"),
		PendingReconnectWindow.Advance(MakeConnectionSample(30, 600000, true)), static_cast<uint64>(100000));
	TestEqual(TEXT("New GUID after pending reconnect adds new connection bytes"),
		PendingReconnectWindow.Advance(MakeConnectionSample(31, 50000, true)), static_cast<uint64>(150000));

	// Window reset while disconnected preserves prior connected identity so a pending reconnect does not recount (BugHawk 970970).
	PendingReconnectWindow.Reset(MakeConnectionSample(0, 600000, false));
	TestEqual(TEXT("Pending reconnect after disconnected Reset does not recount prior connection"),
		PendingReconnectWindow.Advance(MakeConnectionSample(31, 600000, true)), static_cast<uint64>(0));

	// A window first reset while disconnected has never seen the pending reconnect's GUID, but still must not recount its counter.
	Perf::FTraceBytesSentWindow DisconnectedStartWindow;
	DisconnectedStartWindow.Reset(MakeConnectionSample(0, 700000, false));
	TestEqual(TEXT("Pending reconnect with an unseen GUID after a disconnected start adds only new bytes"),
		DisconnectedStartWindow.Advance(MakeConnectionSample(40, 700000, true)), static_cast<uint64>(0));
	TestEqual(TEXT("Growth on that connection adds its delta"),
		DisconnectedStartWindow.Advance(MakeConnectionSample(40, 750000, true)), static_cast<uint64>(50000));
	TestEqual(TEXT("A later new connection adds its full counter"),
		DisconnectedStartWindow.Advance(MakeConnectionSample(41, 20000, true)), static_cast<uint64>(70000));

	// A new connection after a disconnected start counts all its bytes, even when its counter passed the retained one.
	Perf::FTraceBytesSentWindow NewAfterDisconnectedStartWindow;
	NewAfterDisconnectedStartWindow.Reset(MakeConnectionSample(0, 100000, false));
	TestEqual(TEXT("A new connection after a disconnected start adds its full counter"),
		NewAfterDisconnectedStartWindow.Advance(MakeConnectionSample(50, 150000, true)), static_cast<uint64>(150000));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLegacyRebuiltRunningTest,
	"System.Navigation.Insights.Rewind.StateModel.LegacyRebuiltThenRunning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLegacyRebuiltRunningTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;

	const TCHAR* const PlaneDirty =
		TEXT("Dirty: source=Plane tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4");
	const TCHAR* const LegacyRebuilt =
		TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=522");
	const TCHAR* const TileRunning =
		TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4");
	const TCHAR* const FollowUpRebuilt =
		TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=100");

	FNavigationStateModel Model;

	// Case 1: Old-format trace (no requeued field) where Rebuilt is followed by Running (Queued coalesced away).
	AppendPerfAndReplayRow(*this, Model, 1, 81.287, PlaneDirty);
	AppendPerfAndReplayRow(*this, Model, 1, 81.798, LegacyRebuilt);
	AppendPerfAndReplayRow(*this, Model, 1, 81.815, TileRunning);
	AppendPerfAndReplayRow(*this, Model, 1, 82.5, FollowUpRebuilt);

	TArray<FNavigationDirtyRequest> Requests;
	Model.GetDirtyRequests(1, 80., 82., Requests);
	if (TestEqual(TEXT("Legacy Rebuilt-then-Running fixture records one dirty request"), Requests.Num(), 1))
	{
		TestEqual(TEXT("Legacy Rebuilt without requeued followed by Running does not complete the request"),
			Requests[0].CompletedTime, -1.);
	}

	Model.GetDirtyRequests(1, 80., 83., Requests);
	if (TestEqual(TEXT("Legacy Rebuilt-then-Running fixture still records one dirty request at follow-up"), Requests.Num(), 1))
	{
		TestEqual(TEXT("Follow-up rebuild completes the legacy request after Running undid the early credit"),
			Requests[0].CompletedTime, 82.5);
	}

	// Case 2: Old-format trace (no requeued field) where Rebuilt is followed by idle (no Running/Queued).
	AppendPerfAndReplayRow(*this, Model, 2, 81.287, PlaneDirty);
	AppendPerfAndReplayRow(*this, Model, 2, 81.798, LegacyRebuilt);
	Model.GetDirtyRequests(2, 80., 82., Requests);
	if (TestEqual(TEXT("Legacy Rebuilt-then-idle fixture records one dirty request"), Requests.Num(), 1))
	{
		TestEqual(TEXT("Legacy Rebuilt without requeued followed by idle still completes the request"),
			Requests[0].CompletedTime, 81.798);
	}

	// Case 3: New-format trace with requeued=0 keeps its completion even if a later unrelated Running row arrives.
	AppendPerfAndReplayRow(*this, Model, 3, 81.287, PlaneDirty);
	AppendPerfAndReplayRow(*this, Model, 3, 81.798,
		TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=522 requeued=0"));
	AppendPerfAndReplayRow(*this, Model, 3, 81.815, TileRunning);
	Model.GetDirtyRequests(3, 80., 82., Requests);
	if (TestEqual(TEXT("New-format requeued=0 fixture records one dirty request"), Requests.Num(), 1))
	{
		TestEqual(TEXT("New-format Rebuilt with requeued=0 stays completed when a later Running row arrives"),
			Requests[0].CompletedTime, 81.798);
	}

	// Case 4: New-format trace with requeued=1 stays open until the follow-up rebuild.
	AppendPerfAndReplayRow(*this, Model, 4, 81.287, PlaneDirty);
	AppendPerfAndReplayRow(*this, Model, 4, 81.798,
		TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=522 requeued=1"));
	AppendPerfAndReplayRow(*this, Model, 4, 82.5,
		TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=100 requeued=0"));
	Model.GetDirtyRequests(4, 80., 82., Requests);
	if (TestEqual(TEXT("New-format requeued=1 fixture records one dirty request"), Requests.Num(), 1))
	{
		TestEqual(TEXT("New-format Rebuilt with requeued=1 keeps the request open"),
			Requests[0].CompletedTime, -1.);
	}

	Model.GetDirtyRequests(4, 80., 83., Requests);
	if (TestEqual(TEXT("New-format requeued=1 fixture records one dirty request at follow-up"), Requests.Num(), 1))
	{
		TestEqual(TEXT("New-format follow-up rebuild completes the requeued=1 request"),
			Requests[0].CompletedTime, 82.5);
	}

	// Case 5: Old-format multi-column request where column A gets a valid provisional credit, then an independent
	// later request queues column A and starts Running before column B finishes. The later Running belongs to the
	// later Queued row (LastQueued > RebuiltTime), so it must not revoke column A's provisional credit.
	AppendPerfAndReplayRow(*this, Model, 5, 81.287,
		TEXT("Dirty: source=TwoCols tile_marks=2 marked_tiles=0:0,1:0 min_x=0 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
	AppendPerfAndReplayRow(*this, Model, 5, 81.798, LegacyRebuilt);
	AppendPerfAndReplayRow(*this, Model, 5, 82.0,
		TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendPerfAndReplayRow(*this, Model, 5, 82.1, TileRunning);
	AppendPerfAndReplayRow(*this, Model, 5, 82.2,
		TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=100"));
	Model.GetDirtyRequests(5, 80., 83., Requests);
	if (TestEqual(TEXT("Legacy multi-column fixture records one dirty request"), Requests.Num(), 1))
	{
		TestEqual(TEXT("Later unrelated Queued+Running on column A does not revoke its provisional credit"),
			Requests[0].CompletedTime, 82.2);
	}

	// Case 6: Sequential completed requests are retired from ActiveDirtyRequestIndices so rebuild replay stays O(active).
	FNavigationStateModel SequentialModel;
	for (int32 Cycle = 0; Cycle < 200; ++Cycle)
	{
		const double T = 1. + Cycle * 2.;
		AppendPerfAndReplayRow(*this, SequentialModel, 6, T, PlaneDirty);
		AppendPerfAndReplayRow(*this, SequentialModel, 6, T + 0.5,
			TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=10 requeued=0"));
	}
	FNavigationCursorState SequentialState;
	SequentialModel.ReadAt(500., 1., SequentialState);
	if (const FNavigationCursorMesh* const SeqMesh = SequentialState.Meshes.Find(6);
		TestNotNull(TEXT("Sequential replay produces mesh 6"), SeqMesh))
	{
		TestEqual(TEXT("All sequential requests remain in history"), SeqMesh->DirtyRequests.Num(), 200);
		TestEqual(TEXT("Completed requests are retired from the active replay list"),
			SeqMesh->ActiveDirtyRequestIndices.Num(), 0);
	}

	// Case 7 (BugHawk 964994): RemoveAtSwap reordering of ActiveDirtyRequestIndices still picks the earliest
	// matching request's timestamp for Tile.DirtySince instead of the last element visited.
	{
		FNavigationStateModel OrderModel;
		// R0 marks col 2:0 (will complete and be removed via RemoveAtSwap, swapping R2 into slot 0).
		AppendPerfAndReplayRow(*this, OrderModel, 7, 1.0,
			TEXT("Dirty: source=Temp tile_marks=1 marked_tiles=2:0 min_x=20 min_y=0 min_z=3 max_x=30 max_y=10 max_z=4"));
		// R1 (earlier, t=2.0) overlaps col 0:0 (no marked_tiles, so tile is not marked dirty until queued).
		AppendPerfAndReplayRow(*this, OrderModel, 7, 2.0,
			TEXT("Dirty: source=Older tile_marks=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
		// R2 (later, t=5.0) also overlaps col 0:0; when R0 completes, RemoveAtSwap moves R2 before R1.
		AppendPerfAndReplayRow(*this, OrderModel, 7, 5.0,
			TEXT("Dirty: source=Newer tile_marks=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
		// Complete R0 so ActiveDirtyRequestIndices becomes [2, 1] (R2 at index 0, R1 at index 1).
		AppendPerfAndReplayRow(*this, OrderModel, 7, 6.0,
			TEXT("Tiles: x=2 y=0 layer=0 state=Rebuilt z_known=1 min_x=20 min_y=0 min_z=3 max_x=30 max_y=10 max_z=4 build_ms=10 requeued=0"));
		// Now queue col 0:0: MarkTileDirtyFromRequests scans ActiveDirtyRequestIndices and must pick t=2.0, not t=5.0.
		AppendPerfAndReplayRow(*this, OrderModel, 7, 7.0,
			TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
		FNavigationCursorState OrderState;
		OrderModel.ReadAt(8.0, 1., OrderState);
		const FNavigationCursorMesh* const OrderMesh = OrderState.Meshes.Find(7);
		const FNavigationCursorTile* const OrderTile = OrderMesh ? OrderMesh->Tiles.Find(FNavigationTileKey{0, 0, 0}) : nullptr;
		if (TestNotNull(TEXT("Reordered active request fixture has tile 0,0"), OrderTile))
		{
			TestEqual(TEXT("DirtySince uses earliest matching active request even after RemoveAtSwap reordering"),
				OrderTile->DirtySince, 2.0);
		}
	}

	// Case 8 (BugHawk 970064): Revoking provisional credit for column A after column B completed the request reopens it.
	{
		FNavigationStateModel MultiColModel;
		AppendPerfAndReplayRow(*this, MultiColModel, 8, 1.0,
			TEXT("Dirty: source=TwoCols tile_marks=2 marked_tiles=0:0,1:0 min_x=0 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
		AppendPerfAndReplayRow(*this, MultiColModel, 8, 2.0,
			TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=1500"));
		AppendPerfAndReplayRow(*this, MultiColModel, 8, 3.0,
			TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=100"));
		{
			TArray<FNavigationDirtyRequest> BeforeRevokeRequests;
			MultiColModel.GetDirtyRequests(8, 0., 5., BeforeRevokeRequests);
			if (TestEqual(TEXT("Multi-column fixture records one request before revocation"), BeforeRevokeRequests.Num(), 1))
			{
				TestEqual(TEXT("Column B rebuild completes the multi-column request before revocation"),
					BeforeRevokeRequests[0].CompletedTime, 3.0);
			}
		}
		AppendPerfAndReplayRow(*this, MultiColModel, 8, 4.0, TileRunning);
		TArray<FNavigationDirtyRequest> MultiColRequests;
		MultiColModel.GetDirtyRequests(8, 0., 5., MultiColRequests);
		if (TestEqual(TEXT("Multi-column revocation fixture records one dirty request"), MultiColRequests.Num(), 1))
		{
			TestEqual(TEXT("Revoking column A provisional credit clears CompletedTime even after column B rebuilt"),
				MultiColRequests[0].CompletedTime, -1.);
		}
	}

	return true;
}

#endif
