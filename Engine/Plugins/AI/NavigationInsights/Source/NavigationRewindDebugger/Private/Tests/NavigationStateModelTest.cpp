// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationStateModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Count.h"
#include "Common/ProviderLock.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "NavAreas/NavArea_Default.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "NavigationTilesTrace.h"
#include "NavigationEventReadModel.h"
#include "NavigationInsightsApi.h"
#include "RewindDebuggerTrack.h"
#include "NavMesh/NavigationTileDebug.h"
#include "SNavigationDetails.h"
#include "SNavigationViewportOverlay.h"
#include "Templates/Function.h"
#include "UObject/UObjectGlobals.h"
#include "Trace/Analysis.h"
#include "Trace/DataStream.h"
#include "Trace/OutDataStream.h"
#include "Trace/TraceWriter.h"
#include "TraceServices/AnalyzerFactories.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Navigation::Rewind::Tests
{
	class FMemoryTrace final : public UE::Trace::IInDataStream, public UE::Trace::IOutDataStream
	{
	public:
		virtual int32 Write(void* Data, uint32 Size) override
		{
			Bytes.Append(static_cast<const uint8*>(Data), static_cast<int32>(Size));
			return static_cast<int32>(Size);
		}

		virtual int32 Read(void* Data, uint32 Size) override
		{
			const int32 Count = static_cast<int32>(FMath::Min(Size, uint32(Bytes.Num() - Offset)));
			if (Count > 0)
			{
				FMemory::Memcpy(Data, Bytes.GetData() + Offset, Count);
				Offset += Count;
			}

			return Count;
		}

		virtual void Close() override
		{
		}
	private:
		TArray<uint8> Bytes;
		int32 Offset = 0;
	};

	static void AppendRow(FNavigationStateModel& Model, uint64 Mesh, double Time, const TCHAR* Row)
	{
		FNavigationStateEvent Event;
		if (FNavigationStateModel::DecodeRow(Mesh, Time, Row, Event))
		{
			Model.Append(MoveTemp(Event));
		}
	}

	static void AppendRow(FNavigationStateModel& Model, uint64 Mesh, double Time, const FString& Row)
	{
		AppendRow(Model, Mesh, Time, *Row);
	}

	/** One sloped quad split into four detail triangles around a detail vertex; its last edge connects to a neighbor. */
	struct FQuadSnapshot
	{
		const uint16 Vertices[12] = {0, 0, 0, 65535, 0, 0, 65535, 65535, 65535, 0, 65535, 65535};
		const uint8 Counts[1] = {4};
		const uint16 Indices[4] = {0, 1, 2, 3};
		const uint8 Areas[1] = {5};
		const uint16 DetailVertices[3] = {19661, 39321, 39321};
		const uint8 DetailVertexCounts[1] = {1};
		const uint8 DetailTriangleCounts[1] = {4};
		const uint8 DetailTriangles[16] = {0, 1, 4, 2, 1, 2, 4, 2, 2, 3, 4, 2, 3, 0, 4, 1};

		FNavigationTileSnapshotPolygons Get() const
		{
			FNavigationTileSnapshotPolygons Snapshot;
			Snapshot.Vertices = Vertices;
			Snapshot.Counts = Counts;
			Snapshot.Indices = Indices;
			Snapshot.Areas = Areas;
			Snapshot.DetailVertices = DetailVertices;
			Snapshot.DetailVertexCounts = DetailVertexCounts;
			Snapshot.DetailTriangleCounts = DetailTriangleCounts;
			Snapshot.DetailTriangles = DetailTriangles;
			return Snapshot;
		}
	};

	static TSharedPtr<const FNavigationTilePolygons> MakePolygons(uint64 Hash)
	{
		return FNavigationTilesAnalyzer::DecodePolygons(FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)),
			Hash, FQuadSnapshot().Get());
	}

	static FBox GetLineBounds(const TArray<FDebugRenderSceneProxy::FDebugLine>& Lines)
	{
		FBox Bounds(ForceInit);
		for (const FDebugRenderSceneProxy::FDebugLine& Line : Lines)
		{
			Bounds += Line.Start;
			Bounds += Line.End;
		}

		return Bounds;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCursorReplayTest,
	"System.Navigation.Insights.Rewind.State.CursorAndLateEvents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCursorReplayTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Wall tile_marks=1 marked_tiles=2:3 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=2 y=3 layer=0 state=Running z_known=0"));
	AppendRow(Model, 1, 4., TEXT("Tiles: x=2 y=3 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	FNavigationCursorState State;
	Model.ReadAt(3.5, 1., State);
	TestEqual(TEXT("Earlier dirty request persists between events"), State.Meshes[1].CountAt(3.5, 2.).Dirty, 1);
	TestEqual(TEXT("Running state persists past its event frame"), State.Meshes[1].CountAt(3.5, 2.).Running, 1);
	TestFalse(TEXT("Unknown current Z clears an older fallback box"),
		State.Meshes[1].Tiles[FNavigationTileKey{2, 3, 0}].Bounds.IsValid != 0);
	Model.ReadAt(5.5, 1., State);
	TestEqual(TEXT("Rebuild clears dirty state"), State.Meshes[1].CountAt(5.5, 2.).Dirty, 0);
	TestEqual(TEXT("Hold uses cursor time"), State.Meshes[1].CountAt(5.5, 2.).Rebuilt, 1);
	Model.ReadAt(6.1, 1., State);
	TestEqual(TEXT("Hold expires without a new event"), State.Meshes[1].CountAt(6.1, 2.).Rebuilt, 0);
	Model.ReadAt(3.5, 1., State);
	TestTrue(TEXT("Backward seek uses a keyframe"), Model.GetLastReplayCount() < 3);
	AppendRow(Model, 1, 2.5, TEXT("Issue: id=7 active=1 message=\"Late issue\""));
	Model.ReadAt(3.5, 1., State);
	TestEqual(TEXT("Late event invalidates later cached states"), State.Meshes[1].Issues.Num(), 1);
	Model.ReadAt(1.5, 1., State);
	TestEqual(TEXT("Negative time control excludes dirty event"), State.Meshes[1].CountAt(1.5, 2.).Dirty, 0);
	TestEqual(TEXT("Future issue excluded after backward seek"), State.Meshes[1].Issues.Num(), 0);
	for (int32 Layer = 0; Layer < 3; ++Layer)
	{
		AppendRow(Model, 1, 7., *FString::Printf(TEXT("Tiles: x=5 y=5 layer=%d state=Running z_known=0"), Layer));
	}
	Model.ReadAt(7.5, 1., State);
	TestEqual(TEXT("The layers of one tile column count as one tile"), State.Meshes[1].CountAt(7.5, 2.).Running, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewportStateCacheTest,
	"System.Navigation.Insights.Rewind.State.ViewportCache",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationViewportStateCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	FNavigationViewportStateCache Cache;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Queued z_known=0"));
	const FNavigationCursorState& First = Cache.ReadAt(Model, 1, 1.5, 1.);
	TestEqual(TEXT("First read includes the queued tile"), First.Meshes[1].Tiles.Num(), 1);
	const int32 Replayed = Model.GetLastReplayCount();
	TestTrue(TEXT("Initial read replays retained history"), Replayed > 0);
	Cache.ReadAt(Model, 1, 1.5, 1.);
	TestEqual(TEXT("Paused read avoids even a keyframe copy"), Model.GetLastReplayCount(), Replayed);
	AppendRow(Model, 1, 1.25, TEXT("Issue: id=7 active=1 message=\"Late issue\""));
	const FNavigationCursorState& Late = Cache.ReadAt(Model, 1, 1.5, 1.);
	TestEqual(TEXT("Late event refreshes an unchanged cursor"), Late.Meshes[1].Issues.Num(), 1);
	const FNavigationCursorState& Earlier = Cache.ReadAt(Model, 1, 1.1, 1.);
	TestEqual(TEXT("Seeking excludes future issues"), Earlier.Meshes[1].Issues.Num(), 0);
	Model.FoldBefore(1.4);
	TestTrue(TEXT("Folding invalidates the cached cursor"), Cache.ReadAt(Model, 1, 1.1, 1.).bFolded);
	Model.Reset();
	TestTrue(TEXT("Reset releases the retained mesh state"), Cache.ReadAt(Model, 1, 1.1, 1.).Meshes.IsEmpty());
	AppendRow(Model, 1, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Queued z_known=0"));
	Cache.ReadAt(Model, 1, 1.5, 1.);
	FNavigationCursorState Scratch;
	Model.ReadAt(0.5, 1., Scratch);
	Cache.ReadAt(Model, 2, 1.5, 1.);
	TestEqual(TEXT("New session forces a fresh state read"), Model.GetLastReplayCount(), 1);
	Model.ReadAt(0.5, 1., Scratch);
	Cache.ReadAt(Model, 2, 1.5, 2.);
	TestEqual(TEXT("Keyframe interval changes refresh the cache"), Model.GetLastReplayCount(), 1);
	FNavigationStateModel Other;
	TestTrue(TEXT("Changing models cannot reuse another mesh state"),
		Cache.ReadAt(Other, 2, 1.5, 2.).Meshes.IsEmpty());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewportStateCacheAdvanceTest,
	"System.Navigation.Insights.Rewind.State.ViewportCacheAdvance",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationViewportStateCacheAdvanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	FNavigationViewportStateCache Cache;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Queued z_known=0"));
	AppendRow(Model, 1, 3., TEXT("Issue: id=7 active=1 message=\"Later issue\""));
	Cache.ReadAt(Model, 1, 1.5, 1.);
	FNavigationCursorState Scratch;
	const auto ResetReplayCount = [&Model, &Scratch]()
	{
		Model.ReadAt(0.5, 1., Scratch);
	};

	ResetReplayCount();
	const FNavigationCursorState& Advanced = Cache.ReadAt(Model, 1, 2.5, 1.);
	TestEqual(TEXT("Advancing the cursor reuses the replayed state"), Model.GetLastReplayCount(), 0);
	TestEqual(TEXT("The advanced state carries the new cursor time"), Advanced.Time, 2.5);
	TestEqual(TEXT("The advanced state keeps the tile"), Advanced.Meshes[1].Tiles.Num(), 1);
	TestEqual(TEXT("Events after the cursor stay hidden"), Advanced.Meshes[1].Issues.Num(), 0);

	const FNavigationCursorState& Crossed = Cache.ReadAt(Model, 1, 3.5, 1.);
	TestTrue(TEXT("Crossing an event replays the state"), Model.GetLastReplayCount() > 0);
	TestEqual(TEXT("The crossed event is visible"), Crossed.Meshes[1].Issues.Num(), 1);
	TestEqual(TEXT("The crossed state carries the new cursor time"), Crossed.Time, 3.5);
	const FNavigationCursorState& Back = Cache.ReadAt(Model, 1, 2.5, 1.);
	TestEqual(TEXT("Moving back over an event hides it"), Back.Meshes[1].Issues.Num(), 0);

	Cache.ReadAt(Model, 1, 3.5, 1.);
	AppendRow(Model, 1, 3.25, TEXT("Issue: id=8 active=1 message=\"Live issue\""));
	ResetReplayCount();
	TestEqual(TEXT("An ordered append is applied to the advanced state"),
		Cache.ReadAt(Model, 1, 3.6, 1.).Meshes[1].Issues.Num(), 2);
	TestEqual(TEXT("An ordered append replays only the new event"), Model.GetLastReplayCount(), 1);

	AppendRow(Model, 1, 2., TEXT("Issue: id=9 active=1 message=\"Late issue\""));
	ResetReplayCount();
	TestEqual(TEXT("A late event inside the span is replayed"), Cache.ReadAt(Model, 1, 3.7, 1.).Meshes[1].Issues.Num(), 3);
	TestTrue(TEXT("The late event forced a full replay"), Model.GetLastReplayCount() > 1);

	Cache.ReadAt(Model, 1, 3.7, 1.);
	const uint64 SettledRevision = Model.GetRevisionAt(2.);
	const uint64 OpenRevision = Model.GetRevisionAt(6.);
	AppendRow(Model, 1, 5., TEXT("Issue: id=10 active=1 message=\"Newest issue\""));
	TestEqual(TEXT("An append after a time keeps the earlier state revision"), Model.GetRevisionAt(2.), SettledRevision);
	TestNotEqual(TEXT("An append before a time changes the later state revision"), Model.GetRevisionAt(6.), OpenRevision);
	AppendRow(Model, 1, 2.5, TEXT("Issue: id=11 active=1 message=\"Late issue\""));
	TestNotEqual(TEXT("A late append changes the earlier state revision"), Model.GetRevisionAt(2.), SettledRevision);

	Model.FoldBefore(3.);
	TestTrue(TEXT("Folded times stay folded after advancing"), Cache.ReadAt(Model, 1, 1., 1.).bFolded);
	TestTrue(TEXT("Folded times stay folded across a quiet span"), Cache.ReadAt(Model, 1, 1.2, 1.).bFolded);
	Model.Reset();
	TestTrue(TEXT("Reset drops the advanced state"), Cache.ReadAt(Model, 1, 3.8, 1.).Meshes.IsEmpty());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewportPickCacheTest,
	"System.Navigation.Insights.Rewind.State.ViewportPickCache",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationViewportPickCacheTest::RunTest(const FString& Parameters)
{
	FNavigationViewportPickCache Cache;
	FNavigationViewportPickCache::FKey Key;
	TestNull(TEXT("An empty cache cannot return a pick"), Cache.Find(Key));
	FNavigationViewportPickCache::FResult Result;
	Result.Hit.NavDataId = 17;
	Result.PathfindingHit.Target.Query.QueryId = 23;
	Cache.Store(Key, MoveTemp(Result));
	const FNavigationViewportPickCache::FResult* const Cached = Cache.Find(Key);
	TestNotNull(TEXT("Stationary projected view reuses the stored pick"), Cached);
	if (!Cached)
	{
		return false;
	}

	TestEqual(TEXT("Navmesh pick survives cache reuse"), Cached->Hit.NavDataId, uint64(17));
	TestEqual(TEXT("Pathfind pick survives cache reuse"), Cached->PathfindingHit.Target.Query.QueryId, uint64(23));
	const auto RejectChanged = [this, &Cache, &Key](const TCHAR* Label,
		TFunctionRef<void(FNavigationViewportPickCache::FKey&)> Change)
	{
		FNavigationViewportPickCache::FKey Changed = Key;
		Change(Changed);
		TestNull(Label, Cache.Find(Changed));
	};
	RejectChanged(TEXT("Session change invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.Generation;
	});
	RejectChanged(TEXT("Late geometry invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.StateRevision;
	});
	RejectChanged(TEXT("Late pathfind invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.PathfindingRevision;
	});
	RejectChanged(TEXT("Selected path item invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.SelectionRevision;
	});
	RejectChanged(TEXT("Mesh eligibility invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.EligibleMeshesRevision;
	});
	RejectChanged(TEXT("World change invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.WorldId;
	});
	RejectChanged(TEXT("Navmesh selection invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.NavDataId;
	});
	RejectChanged(TEXT("Query selection invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		++Changed.QueryId;
	});
	RejectChanged(TEXT("Scrubbing invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Time = 1.;
	});
	RejectChanged(TEXT("Camera translation invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Origin.X = 1.;
	});
	RejectChanged(TEXT("Camera rotation invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Direction.Y = 1.;
	});
	RejectChanged(TEXT("Projection change invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.ViewProjection.M[0][0] = 2.;
	});
	RejectChanged(TEXT("Viewport resize invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.ViewRect.Max.X = 100;
	});
	RejectChanged(TEXT("Pointer motion invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Pointer.X = 1.;
	});
	RejectChanged(TEXT("Orthographic pixel scale invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.PixelConstant = 1.;
	});
	RejectChanged(TEXT("Perspective pixel scale invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.PixelPerDistance = 1.;
	});
	RejectChanged(TEXT("Visibility change invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Opacity = 1.;
	});
	RejectChanged(TEXT("Draw offset invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.ZOffset = 1.;
	});
	RejectChanged(TEXT("Rebuild window invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Hold = 1.;
	});
	RejectChanged(TEXT("Overlay selection invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.Overlays = 1;
	});
	RejectChanged(TEXT("Selected-mesh filter invalidates"), [](FNavigationViewportPickCache::FKey& Changed)
	{
		Changed.bSelectedOnly = true;
	});

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventTrimTest,
	"System.Navigation.Insights.Rewind.State.EventHistoryStaysBounded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventTrimTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Trimmed;
	FNavigationStateModel Full;
	const auto AppendBoth = [&Trimmed, &Full](double Time, const FString& Row)
	{
		AppendRow(Trimmed, 1, Time, *Row);
		AppendRow(Full, 1, Time, *Row);
	};
	int32 MaxEvents = 0;
	for (int32 Step = 0; Step < 40; ++Step)
	{
		const double Time = 1. + Step * 0.5;
		const TCHAR* const States[] = {TEXT("Queued z_known=0"), TEXT("Running z_known=0"),
			TEXT("Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4")};
		AppendBoth(Time, FString::Printf(TEXT("Tiles: x=2 y=3 layer=0 state=%s"), States[Step % 3]));
		AppendBoth(Time, FString::Printf(TEXT("Dirty: source=Wall%d min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"), Step));
		// Keeps two seconds, like the read model's shared cut moving forward.
		Trimmed.FoldBefore(Time - 2.);
		MaxEvents = FMath::Max(MaxEvents, Trimmed.GetEvents().Num());
	}

	TestTrue(TEXT("The kept span bounds the event count"), MaxEvents <= 10);
	TestEqual(TEXT("The untrimmed model keeps every event"), Full.GetEvents().Num(), 80);
	TestTrue(TEXT("Trimming records where the kept history starts"), Trimmed.GetTrimmedBefore() > 1.);
	TestEqual(TEXT("An untrimmed model has no trim time"), Full.GetTrimmedBefore(), -DBL_MAX);
	const double TrimmedBefore = Trimmed.GetTrimmedBefore();
	for (const double Time : {TrimmedBefore, TrimmedBefore + 0.25, 19.75, 25.})
	{
		FNavigationCursorState TrimmedState;
		FNavigationCursorState FullState;
		Trimmed.ReadAt(Time, 1., TrimmedState);
		Full.ReadAt(Time, 1., FullState);
		const FNavigationCursorTile* const TrimmedTile = TrimmedState.Meshes.FindOrAdd(1).Tiles.Find({2, 3, 0});
		const FNavigationCursorTile* const FullTile = FullState.Meshes.FindOrAdd(1).Tiles.Find({2, 3, 0});
		if (!TrimmedTile || !FullTile)
		{
			AddError(FString::Printf(TEXT("The tile is missing at %.2f in a model"), Time));
			return false;
		}

		TestTrue(FString::Printf(TEXT("Tile state matches the full history at %.2f"), Time), TrimmedTile->State == FullTile->State);
		TestEqual(FString::Printf(TEXT("Rebuild time matches the full history at %.2f"), Time), TrimmedTile->LastRebuilt, FullTile->LastRebuilt);
		int32 TrimmedRequests = 0;
		for (const FNavigationDirtySourceSummary& Source : TrimmedState.Meshes[1].GetDirtySources())
		{
			TrimmedRequests += Source.Totals.Requests;
		}
		int32 FullRequests = 0;
		for (const FNavigationDirtySourceSummary& Source : FullState.Meshes[1].GetDirtySources())
		{
			FullRequests += Source.Totals.Requests;
		}
		TestEqual(FString::Printf(TEXT("Dirty request totals match the full history at %.2f"), Time),
			TrimmedRequests, FullRequests);
		TestEqual(FString::Printf(TEXT("Dirty tiles match the full history at %.2f"), Time),
			TrimmedState.Meshes[1].CountAt(Time, 2.).Dirty, FullState.Meshes[1].CountAt(Time, 2.).Dirty);
	}

	const int32 KeptEvents = Trimmed.GetEvents().Num();
	AppendRow(Trimmed, 1, TrimmedBefore - 1., TEXT("Issue: id=7 active=1 message=\"Late issue\""));
	TestEqual(TEXT("A late event inside the trimmed span is dropped"), Trimmed.GetEvents().Num(), KeptEvents);
	FNavigationCursorState State;
	Trimmed.ReadAt(TrimmedBefore - 2., 1., State);
	TestTrue(TEXT("Seeking before the fold returns a folded state"), State.bFolded);
	TestTrue(TEXT("A folded state shows no data from the fold time"), State.Meshes.IsEmpty());
	TestEqual(TEXT("A folded state keeps the cursor time"), State.Time, TrimmedBefore - 2.);
	Trimmed.ReadAt(TrimmedBefore, 1., State);
	TestFalse(TEXT("Seeking at the fold time reads the folded state"), State.bFolded);
	TestTrue(TEXT("The state at the fold time has the navmesh"), State.Meshes.Contains(1));
	TestEqual(TEXT("The notice names the fold time"), FNavigationStateModel::FormatFoldedHistory(12.5),
		FString(TEXT("History before 12.50 s was folded to save memory")));
	FNavigationStateModel Issues;
	AppendRow(Issues, 1, 1., TEXT("Issue: id=1 active=1 message=Persistent"));
	AppendRow(Issues, 1, 2., TEXT("Issue: id=2 active=1 message=Temporary"));
	AppendRow(Issues, 1, 5., TEXT("Frame: pending=1 running=0 completed=0 build_ms=0"));
	AppendRow(Issues, 1, 8., TEXT("Issue: id=2 active=0"));
	Issues.ReadAt(6., 1., State);
	Issues.FoldBefore(3.);
	for (const double Time : {3., 6.})
	{
		Issues.ReadAt(Time, 1., State);
		TestEqual(TEXT("Folding preserves active issues in base and cached states"), State.Meshes.FindChecked(1).Issues.Num(), 2);
		TestEqual(TEXT("Folding preserves active issue details"), State.Meshes.FindChecked(1).IssueDetails.Num(), 2);
	}

	Issues.ReadAt(9., 1., State);
	TestTrue(TEXT("An explicit clear removes only its own issue after folding"),
		State.Meshes.FindChecked(1).Issues.Contains(TEXT("1")) && !State.Meshes.FindChecked(1).Issues.Contains(TEXT("2")));
	TestEqual(TEXT("The remaining active issue keeps its original time"), State.Meshes.FindChecked(1).IssueDetails.FindChecked(TEXT("1")).Time, 1.);
	Trimmed.Reset();
	TestEqual(TEXT("Reset clears the trim time"), Trimmed.GetTrimmedBefore(), -DBL_MAX);

	for (int32 Step = 0; Step < 20; ++Step)
	{
		AppendRow(Trimmed, 1, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Queued z_known=0"));
	}
	Trimmed.FoldBefore(1.);
	TestEqual(TEXT("A cut at a timestamp keeps every event at it"), Trimmed.GetEvents().Num(), 20);
	AppendRow(Trimmed, 1, 2., TEXT("Tiles: x=2 y=3 layer=0 state=Running z_known=0"));
	Trimmed.FoldBefore(2.);
	TestEqual(TEXT("A later cut folds the earlier group"), Trimmed.GetEvents().Num(), 1);
	TestEqual(TEXT("The fold ends at the cut"), Trimmed.GetTrimmedBefore(), 2.);

	Trimmed.Reset();
	FNavigationStateEvent Snapshot;
	Snapshot.Kind = ENavigationRecordKind::Tiles;
	Snapshot.NavDataId = 1;
	Snapshot.Tile = {2, 3, 0};
	Snapshot.Polygons = MakePolygons(1);
	for (int32 Step = 0; Step < 9; ++Step)
	{
		Snapshot.Time = 1. + Step;
		Trimmed.Append(Snapshot);
	}
	Trimmed.FoldBefore(6.5);
	TestEqual(TEXT("Folded polygon snapshots stay counted"),
		Trimmed.GetFoldedPolygonSnapshots().FindRef(1) + Trimmed.GetEvents().Num(), uint64(9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSlowBuildFoldTest,
	"System.Navigation.Insights.Rewind.State.SlowBuildsSurviveFolding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSlowBuildFoldTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Trimmed;
	FNavigationStateModel Full;
	const auto AppendBoth = [&Trimmed, &Full](double Time, const FString& Row)
	{
		AppendRow(Trimmed, 1, Time, *Row);
		AppendRow(Full, 1, Time, *Row);
	};
	AppendBoth(1., TEXT("Info: agent=TestAgent slow_tile_build_ms=10"));
	for (int32 Step = 0; Step < 20; ++Step)
	{
		AppendBoth(2. + Step, FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=Rebuilt z_known=0 build_ms=%d"),
			Step % 4, Step % 2 == 0 ? 4 : 16));
	}
	Trimmed.FoldBefore(12.5);

	const double TrimmedBefore = Trimmed.GetTrimmedBefore();
	if (!TestTrue(TEXT("The fold passed slow builds"), TrimmedBefore > 10.))
	{
		return false;
	}

	for (const double Time : {TrimmedBefore, TrimmedBefore + 2.5, 21.})
	{
		FNavigationCursorState TrimmedState;
		FNavigationCursorState FullState;
		Trimmed.ReadAt(Time, 1., TrimmedState);
		Full.ReadAt(Time, 1., FullState);
		const FNavigationCursorMesh& TrimmedMesh = TrimmedState.Meshes.FindOrAdd(1);
		const FNavigationCursorMesh& FullMesh = FullState.Meshes.FindOrAdd(1);
		TestEqual(FString::Printf(TEXT("The slow build count matches the full history at %.2f"), Time),
			TrimmedMesh.SlowBuilds, FullMesh.SlowBuilds);
		TestEqual(FString::Printf(TEXT("The slow build threshold survives the fold at %.2f"), Time),
			TrimmedMesh.GetSlowBuildThreshold().Get(-1.), 10.);
	}

	FNavigationCursorState State;
	Full.ReadAt(21., 1., State);
	TestEqual(TEXT("Every second build is slow"), State.Meshes.FindOrAdd(1).SlowBuilds, 10);

	TArray<FNavigationBuildBar> TrimmedBars;
	TArray<FNavigationBuildBar> FullBars;
	Trimmed.GetBuildBars(1, 0., 21., TrimmedBars);
	Full.GetBuildBars(1, 0., 21., FullBars);
	const auto GetSlowTimes = [](const TArray<FNavigationBuildBar>& Bars)
	{
		TArray<double> Times;
		for (const FNavigationBuildBar& Bar : Bars)
		{
			if (Bar.bSlow)
			{
				Times.Add(Bar.Time);
			}
		}

		return Times;
	};
	TArray<double> ExpectedSlowTimes;
	for (const double Time : GetSlowTimes(FullBars))
	{
		if (Time >= TrimmedBefore)
		{
			ExpectedSlowTimes.Add(Time);
		}
	}
	TestEqual(TEXT("The timeline drops bars older than the cut and keeps the slow flags after it"),
		GetSlowTimes(TrimmedBars), ExpectedSlowTimes);
	TestEqual(TEXT("The full history has a bar per build"), FullBars.Num(), 20);
	TArray<FNavigationBuildBar> RangeBars;
	Trimmed.GetBuildBars(1, 5., 9., RangeBars);
	TestTrue(TEXT("Bars older than the cut are gone"), RangeBars.IsEmpty());
	AppendBoth(22., TEXT("Tiles: x=7 y=8 layer=0 state=Rebuilt z_known=0 build_ms=-1"));
	AppendBoth(23., TEXT("Tiles: x=7 y=8 layer=0 state=Rebuilt z_known=0 build_ms=0"));
	AppendBoth(24., TEXT("Tiles: x=7 y=8 layer=0 state=Rebuilt z_known=0 build_ms=5"));
	Full.GetBuildBars(1, 22., 24., RangeBars);
	TestEqual(TEXT("Build bars exclude unknown durations but retain zero and positive measurements"), RangeBars.Num(), 2);
	if (RangeBars.Num() == 2)
	{
		TestEqual(TEXT("A measured zero-duration build remains on the timeline"), RangeBars[0].BuildMilliseconds, 0.);
		TestEqual(TEXT("A measured positive-duration build remains on the timeline"), RangeBars[1].BuildMilliseconds, 5.);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCursorLifecycleTest,
	"System.Navigation.Insights.Rewind.State.LifecycleIssuesAndSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCursorLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	FNavigationStateEvent BaselinePolygon;
	BaselinePolygon.Time = 1.;
	BaselinePolygon.NavDataId = 1;
	BaselinePolygon.Kind = ENavigationRecordKind::Tiles;
	BaselinePolygon.Tile = {2, 3, 0};
	BaselinePolygon.Polygons = MakePolygons(1);
	BaselinePolygon.Bounds = BaselinePolygon.Polygons->Bounds;
	Model.Append(MoveTemp(BaselinePolygon));
	AppendRow(Model, 1, 1., TEXT("Baseline: state=Begin"));
	AppendRow(Model, 1, 1., TEXT("Info: color=12,34,56,255 ai.debug.nav.Recording.MetricsRate=7 extra=ignored"));
	AppendRow(Model, 1, 1., TEXT("Issue: id=9 active=1 message=\"A source with spaces\""));
	AppendRow(Model, 1, 1., TEXT("Baseline: state=End"));
	FNavigationStateEvent BaselineWindow;
	BaselineWindow.Time = 1.;
	BaselineWindow.NavDataId = 1;
	BaselineWindow.Kind = ENavigationRecordKind::ViewerWindow;
	BaselineWindow.ViewerId = 1;
	BaselineWindow.Tile = {2, 3, 0};
	BaselineWindow.WindowMax = BaselineWindow.Tile;
	Model.Append(MoveTemp(BaselineWindow));
	AppendRow(Model, 2, 1., TEXT("Issue: id=9 active=1 message=OtherMesh"));
	AppendRow(Model, 1, 2., TEXT("Issue: id=9 active=0 message=Cleared"));
	AppendRow(Model, 1, 2., TEXT("Info: ai.debug.nav.Recording.MetricsRate=9 nav.issue.Example=12"));
	AppendRow(Model, 1, 2.5, TEXT("Info: nav.issue.Example=14"));
	AppendRow(Model, 1, 3., TEXT("Lifecycle: state=Removed name=RemovedMesh"));
	FNavigationCursorState State;
	Model.ReadAt(1., 1., State);
	TestEqual(TEXT("Baseline end does not erase baseline data"), State.Meshes[1].Issues.Num(), 1);
	TestEqual(TEXT("Same-tick polygons survive cross-channel baseline arrival"),
		State.Meshes[1].CountAt(1., 2.).Polygons, 1);
	FNavigationStateEvent MovedWindow;
	MovedWindow.Time = 1.25;
	MovedWindow.NavDataId = 1;
	MovedWindow.Kind = ENavigationRecordKind::ViewerWindow;
	MovedWindow.ViewerId = 1;
	MovedWindow.Tile = {20, 30, 0};
	MovedWindow.WindowMax = MovedWindow.Tile;
	Model.Append(MovedWindow);
	MovedWindow.Time = 1.5;
	MovedWindow.Tile = {2, 3, 0};
	MovedWindow.WindowMax = MovedWindow.Tile;
	Model.Append(MovedWindow);
	Model.ReadAt(1.5, 1., State);
	TestEqual(TEXT("A re-entered viewer window cannot display an unobserved stale tile capture"),
		State.Meshes[1].CountAt(1.5, 2.).Polygons, 0);
	TestEqual(TEXT("Info preserves recorded navmesh color"), State.Meshes[1].Color, FColor(12, 34, 56));
	TestEqual(TEXT("Info supplies remote settings"), State.Meshes[1].Settings[FName("ai.debug.nav.Recording.MetricsRate")], 7.);
	Model.ReadAt(2., 1., State);
	TestTrue(TEXT("Issue clear removes the active issue"), State.Meshes[1].Issues.IsEmpty());
	TestEqual(TEXT("Issue identity is scoped to its navmesh"), State.Meshes[2].Issues.Num(), 1);
	Model.ReadAt(3., 1., State);
	TestTrue(TEXT("Removed identity survives in cursor registry"), State.Meshes[1].bRemoved);
	TestEqual(TEXT("Settings retain the latest value"),
		State.Meshes[1].Settings[FName("ai.debug.nav.Recording.MetricsRate")], 9.);
	TestEqual(TEXT("Settings preserve their first reported reset default"),
		State.Meshes[1].SettingDefaults[FName("ai.debug.nav.Recording.MetricsRate")], 7.);
	TestEqual(TEXT("Unknown numeric cvars supply issue rules"),
		State.Meshes[1].SettingDefaults[FName("nav.issue.Example")], 12.);
	Model.Reset();
	Model.ReadAt(3., 1., State);
	TestTrue(TEXT("Session reset drops cached identities"), State.Meshes.IsEmpty());

	FNavigationStateModel ResetSpans;
	AppendRow(ResetSpans, 1, 1., TEXT("Dirty: source=Door tile_marks=1 min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1"));
	AppendRow(ResetSpans, 1, 3., TEXT("Lifecycle: state=Removed name=RemovedMesh"));
	TArray<FNavigationDirtyRequest> Requests;
	ResetSpans.GetDirtyRequests(1, 1., 4., Requests);
	TestEqual(TEXT("A lifecycle reset retains its earlier dirty span"), Requests.Num(), 1);
	if (Requests.Num() == 1)
	{
		TestEqual(TEXT("A lifecycle reset closes the unfinished dirty span"), Requests[0].CompletedTime, 3.);
	}

	ResetSpans.GetDirtyRequests(1, 3.5, 4., Requests);
	TestTrue(TEXT("A range after reset excludes the earlier dirty span"), Requests.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyRequestReplayTest,
	"System.Navigation.Insights.Rewind.State.DirtyRequestsContinueWithAppends",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyRequestReplayTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const auto DirtyRow = [](const TCHAR* Source)
	{
		return FString::Printf(
			TEXT("Dirty: source=%s tile_marks=1 min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1"), Source);
	};
	const auto Times = [](const TArray<FNavigationDirtyRequest>& Requests)
	{
		TArray<double> Result;
		for (const FNavigationDirtyRequest& Request : Requests)
		{
			Result.Add(Request.Time);
			Result.Add(Request.CompletedTime);
		}

		return Result;
	};

	FNavigationStateModel Live;
	AppendRow(Live, 1, 1., DirtyRow(TEXT("A")));
	AppendRow(Live, 1, 2., DirtyRow(TEXT("B")));
	TArray<FNavigationDirtyRequest> LiveRequests;
	Live.GetDirtyRequests(1, 0., 2., LiveRequests);
	TestEqual(TEXT("The first read sees both requests"), LiveRequests.Num(), 2);

	AppendRow(Live, 1, 3., TEXT("Lifecycle: state=Removed name=Gone"));
	AppendRow(Live, 1, 4., DirtyRow(TEXT("C")));
	AppendRow(Live, 2, 4.5, DirtyRow(TEXT("Other")));
	AppendRow(Live, 1, 5., DirtyRow(TEXT("D")));
	Live.GetDirtyRequests(1, 0., 4., LiveRequests);
	TestEqual(TEXT("A later read applies only the appended events up to End"), LiveRequests.Num(), 3);
	Live.GetDirtyRequests(1, 0., 1.5, LiveRequests);
	TestEqual(TEXT("A read before the cached position replays a scratch copy"), LiveRequests.Num(), 1);

	const TArray<double> RangeAtFour = [&Live, &Times]()
	{
		TArray<FNavigationDirtyRequest> Requests;
		Live.GetDirtyRequests(1, 0., 4., Requests);

		return Times(Requests);
	}();
	AppendRow(Live, 1, 6., TEXT("Lifecycle: state=Present name=Back"));
	AppendRow(Live, 1, 7., DirtyRow(TEXT("E")));
	TArray<FNavigationDirtyRequest> LiveFull;
	Live.GetDirtyRequests(1, 0., 8., LiveFull);
	TArray<FNavigationDirtyRequest> LiveRepeated;
	Live.GetDirtyRequests(1, 0., 8., LiveRepeated);

	FNavigationStateModel Reference;
	AppendRow(Reference, 1, 1., DirtyRow(TEXT("A")));
	AppendRow(Reference, 1, 2., DirtyRow(TEXT("B")));
	AppendRow(Reference, 1, 3., TEXT("Lifecycle: state=Removed name=Gone"));
	AppendRow(Reference, 1, 4., DirtyRow(TEXT("C")));
	AppendRow(Reference, 2, 4.5, DirtyRow(TEXT("Other")));
	AppendRow(Reference, 1, 5., DirtyRow(TEXT("D")));
	TArray<FNavigationDirtyRequest> ReferenceAtFour;
	Reference.GetDirtyRequests(1, 0., 4., ReferenceAtFour);
	TestTrue(TEXT("Continued reads match a fresh replay at the earlier End"), RangeAtFour == Times(ReferenceAtFour));
	AppendRow(Reference, 1, 6., TEXT("Lifecycle: state=Present name=Back"));
	AppendRow(Reference, 1, 7., DirtyRow(TEXT("E")));
	TArray<FNavigationDirtyRequest> ReferenceFull;
	Reference.GetDirtyRequests(1, 0., 8., ReferenceFull);
	TestTrue(TEXT("Continued reads match a fresh replay at the later End"), Times(LiveFull) == Times(ReferenceFull));
	TestTrue(TEXT("A repeated read returns the same requests"), Times(LiveRepeated) == Times(LiveFull));

	AppendRow(Live, 1, 7.5, DirtyRow(TEXT("Late")));
	AppendRow(Live, 1, 7.25, DirtyRow(TEXT("Delayed")));
	TArray<FNavigationDirtyRequest> AfterDelayed;
	Live.GetDirtyRequests(1, 0., 8., AfterDelayed);
	TestEqual(TEXT("A delayed event reorders the history and the next read includes it"),
		AfterDelayed.Num(), LiveFull.Num() + 2);

	FNavigationCursorState CursorState;
	Live.ReadAt(8., 1., CursorState);
	const FNavigationCursorMesh* const CursorMesh = CursorState.Meshes.Find(1);
	if (TestNotNull(TEXT("The cursor holds the navmesh"), CursorMesh))
	{
		const TArray<FNavigationDirtySourceSummary> WithScans = CursorMesh->GetDirtySources();
		const TArray<FNavigationDirtySourceSummary> WithoutScans =
			CursorMesh->GetDirtySources(nullptr, FBox(ForceInit), DBL_MAX, -DBL_MAX, false);
		TestEqual(TEXT("Skipping the newest request scans keeps every source"), WithoutScans.Num(), WithScans.Num());
		for (int32 Index = 0; Index < FMath::Min(WithScans.Num(), WithoutScans.Num()); ++Index)
		{
			TestEqual(TEXT("Skipping the scans keeps the source order"), WithoutScans[Index].Source, WithScans[Index].Source);
			TestEqual(TEXT("Skipping the scans keeps the request counts"),
				WithoutScans[Index].Totals.Requests, WithScans[Index].Totals.Requests);
			TestEqual(TEXT("Skipping the scans leaves the waiting tile count unset"),
				WithoutScans[Index].Totals.LastWaitingTiles, -1);
		}
	}

	Live.FoldBefore(2.5);
	Live.GetDirtyRequests(1, 0., 8., AfterDelayed);
	TestTrue(TEXT("A fold keeps the requests of the retained events"), AfterDelayed.Num() >= 5);

	Live.Reset();
	Live.GetDirtyRequests(1, 0., 8., AfterDelayed);
	TestTrue(TEXT("A session reset drops the cached replay"), AfterDelayed.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFoldKeepsReplayCachesTest,
	"System.Navigation.Insights.Rewind.State.FoldKeepsReplayCaches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFoldKeepsReplayCachesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	constexpr double EndTime = 200.;
	const auto AppendHistory = [](FNavigationStateModel& Model, double Begin, double End)
	{
		for (int32 Second = FMath::CeilToInt(Begin); Second <= FMath::FloorToInt(End); ++Second)
		{
			for (uint64 Mesh = 1; Mesh <= 2; ++Mesh)
			{
				AppendRow(Model, Mesh, Second, FString::Printf(
					TEXT("Dirty: source=S%d tile_marks=1 min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1"),
					Second % 7));
			}
			if (Second == 60)
			{
				AppendRow(Model, 1, Second + 0.5, TEXT("Lifecycle: state=Removed name=Gone"));
			}
			if (Second == 70)
			{
				AppendRow(Model, 1, Second + 0.5, TEXT("Lifecycle: state=Present name=Back"));
			}
		}
	};
	const auto Describe = [](FNavigationStateModel& Model, uint64 Mesh, double End)
	{
		TArray<FString> Result;
		TArray<FNavigationDirtyRequest> Requests;
		Model.GetDirtyRequests(Mesh, 0., End, Requests);
		for (const FNavigationDirtyRequest& Request : Requests)
		{
			Result.Add(FString::Printf(TEXT("%s@%.2f-%.2f"), *Request.Source, Request.Time, Request.CompletedTime));
		}

		FNavigationCursorState State;
		Model.ReadAt(End, 1., State);
		if (const FNavigationCursorMesh* const CursorMesh = State.Meshes.Find(Mesh))
		{
			for (const FNavigationDirtySourceSummary& Source : CursorMesh->GetDirtySources())
			{
				Result.Add(FString::Printf(TEXT("%s:%d"), *Source.Source, int32(Source.Totals.Requests)));
			}
		}

		return Result;
	};

	for (const bool bPerMesh : {false, true})
	{
		const TCHAR* const Label = bPerMesh ? TEXT("Per-navmesh fold") : TEXT("Global fold");
		const auto Fold = [bPerMesh](FNavigationStateModel& Model)
		{
			if (bPerMesh)
			{
				// Mesh 1 loses history up to 120 while mesh 2 keeps all of it.
				Model.FoldBefore(TMap<uint64, double>{{1, 120.}});
			}
			else
			{
				Model.FoldBefore(120.);
			}
		};

		FNavigationStateModel Live;
		AppendHistory(Live, 1., EndTime);
		FNavigationCursorState Warm;
		Live.ReadAt(EndTime, 1., Warm);
		Describe(Live, 1, EndTime);
		Describe(Live, 2, EndTime);
		const int32 KeyframesBefore = Live.GetKeyframeCount();
		TestTrue(*FString::Printf(TEXT("%s: the warm read cached keyframes"), Label), KeyframesBefore > 0);

		Fold(Live);
		AppendHistory(Live, EndTime + 1., EndTime + 2.);
		const int32 RebuildsBefore = Live.GetDirtyReplayRebuildCount();
		const int64 AppliedBefore = Live.GetDirtyReplayEventsApplied();
		const TArray<FString> LiveMesh1 = Describe(Live, 1, EndTime + 2.);
		const int32 LiveReplayed = Live.GetLastReplayCount();
		const TArray<FString> LiveMesh2 = Describe(Live, 2, EndTime + 2.);
		TestEqual(*FString::Printf(TEXT("%s: no dirty request replay starts again"), Label),
			Live.GetDirtyReplayRebuildCount(), RebuildsBefore);
		TestTrue(*FString::Printf(TEXT("%s: only the appended events replay"), Label),
			Live.GetDirtyReplayEventsApplied() - AppliedBefore <= 8);
		TestTrue(*FString::Printf(TEXT("%s: the fold keeps keyframes"), Label), Live.GetKeyframeCount() > 0);

		FNavigationStateModel Fresh;
		AppendHistory(Fresh, 1., EndTime);
		Fold(Fresh);
		AppendHistory(Fresh, EndTime + 1., EndTime + 2.);
		const TArray<FString> FreshMesh1 = Describe(Fresh, 1, EndTime + 2.);
		const int32 FreshReplayed = Fresh.GetLastReplayCount();
		TestTrue(*FString::Printf(TEXT("%s: mesh 1 matches a fresh replay"), Label),
			LiveMesh1 == FreshMesh1 && !LiveMesh1.IsEmpty());
		TestTrue(*FString::Printf(TEXT("%s: mesh 2 matches a fresh replay"), Label),
			LiveMesh2 == Describe(Fresh, 2, EndTime + 2.) && !LiveMesh2.IsEmpty());
		TestTrue(*FString::Printf(TEXT("%s: a read continues from a kept keyframe"), Label),
			LiveReplayed < FreshReplayed);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewerWindowScanTest,
	"System.Navigation.Insights.Rewind.State.ViewerWindowMatchesFullScan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationViewerWindowScanTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	struct FReferenceTile
	{
		bool bWasInWindow = false;
		bool bPolygons = true;
	};
	using FWindows = TMap<uint64, TPair<FNavigationTileKey, FNavigationTileKey>>;
	const auto InWindows = [](const FWindows& Windows, const FNavigationTileKey& Tile)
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

	FNavigationStateModel Model;
	TMap<FNavigationTileKey, FReferenceTile> Reference;
	constexpr int32 GridSize = 14;
	for (int32 Layer = 0; Layer < 3; ++Layer)
	{
		for (int32 Y = 0; Y < GridSize; ++Y)
		{
			for (int32 X = 0; X < GridSize; ++X)
			{
				FNavigationStateEvent Tile;
				Tile.Time = 1.;
				Tile.NavDataId = 1;
				Tile.Kind = ENavigationRecordKind::Tiles;
				Tile.Tile = {X, Y, Layer};
				Tile.Polygons = MakePolygons(1);
				Tile.Bounds = Tile.Polygons->Bounds;
				Model.Append(MoveTemp(Tile));
				Reference.Add(Tile.Tile);
			}
		}
	}

	FRandomStream Random(17);
	FWindows Windows;
	for (int32 Step = 0; Step < 60; ++Step)
	{
		FNavigationStateEvent Window;
		Window.Time = 2. + Step;
		Window.NavDataId = 1;
		Window.Kind = ENavigationRecordKind::ViewerWindow;
		Window.ViewerId = 1 + Random.RandRange(0, 1);
		// Mostly small windows, which probe their tiles, and now and then one wider than the mesh, which scans it.
		const int32 Size = Step % 9 == 8 ? 40 : Random.RandRange(1, 4);
		Window.Tile = {Random.RandRange(-3, GridSize), Random.RandRange(-3, GridSize), 0};
		Window.WindowMax = {Window.Tile.X + Size - 1, Window.Tile.Y + Size - 1, 0};
		Window.bRemoved = Step % 7 == 6;
		Model.Append(Window);

		TArray<FNavigationTileKey> Hidden;
		for (TPair<FNavigationTileKey, FReferenceTile>& Tile : Reference)
		{
			Tile.Value.bWasInWindow |= InWindows(Windows, Tile.Key);
			if (Tile.Value.bWasInWindow && !InWindows(Windows, Tile.Key))
			{
				Hidden.Add(Tile.Key);
			}
		}
		if (Window.bRemoved)
		{
			Windows.Remove(Window.ViewerId);
		}
		else
		{
			Windows.Add(Window.ViewerId, {Window.Tile, Window.WindowMax});
		}
		for (const FNavigationTileKey& Key : Hidden)
		{
			if (InWindows(Windows, Key))
			{
				Reference[Key].bPolygons = false;
			}
		}
		for (TPair<FNavigationTileKey, FReferenceTile>& Tile : Reference)
		{
			Tile.Value.bWasInWindow |= InWindows(Windows, Tile.Key);
		}

		FNavigationCursorState State;
		Model.ReadAt(Window.Time, 1., State);
		const FNavigationCursorMesh& Mesh = State.Meshes[1];
		int32 Mismatches = 0;
		for (const TPair<FNavigationTileKey, FReferenceTile>& Tile : Reference)
		{
			const FNavigationCursorTile* const Actual = Mesh.Tiles.Find(Tile.Key);
			Mismatches += !Actual || Actual->Polygons.IsValid() != Tile.Value.bPolygons
				|| Actual->bWasInViewerWindow != Tile.Value.bWasInWindow;
		}
		TestEqual(*FString::Printf(TEXT("Window step %d leaves the same tile captures as a scan of every tile"), Step), Mismatches, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonsDecodeTest,
	"System.Navigation.Insights.Rewind.Polygons.CompactPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonsDecodeTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<const FNavigationTilePolygons> Polygons =
		UE::Navigation::Rewind::Tests::MakePolygons(42);
	TestTrue(TEXT("Synthetic compact tile is decoded"), Polygons.IsValid());
	if (!Polygons)
	{
		return false;
	}

	TestEqual(TEXT("Quantized endpoint restores the fitted Z"), Polygons->Vertices[2], FVector(10., 10., 4.));
	TestEqual(TEXT("Detail vertices follow the polygon corners"), Polygons->Vertices.Num(), 5);
	TestTrue(TEXT("Detail vertices use the corner quantization"),
		Polygons->Vertices[4].Equals(FVector(3., 6., 3.6), 0.001));
	TestEqual(TEXT("The detail mesh supplies the filled triangles"), Polygons->TriangleIndices,
		TArray<int32>({0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4}));
	TestEqual(TEXT("Every detail triangle belongs to its polygon"), Polygons->TrianglePolygons, TArray<int32>({0, 0, 0, 0}));
	TestEqual(TEXT("Polygon outlines stay available"), Polygons->OutlineIndices.Num(), 8);
	TestEqual(TEXT("Boundary detail edges keep their vertex pairs"), Polygons->BoundaryEdgeIndices,
		TArray<int32>({0, 1, 1, 2, 2, 3}));
	TestEqual(TEXT("Connected detail edges keep their vertex pairs"), Polygons->ConnectedEdgeIndices, TArray<int32>({3, 0}));
	TestEqual(TEXT("Area identity survives decoding"), Polygons->Areas[0], uint8(5));
	TestEqual(TEXT("Content revision is retained"), Polygons->ContentHash, uint64(42));

	UE::Navigation::Rewind::Tests::FQuadSnapshot Quad;
	FNavigationTileSnapshotPolygons Snapshot = Quad.Get();
	Snapshot.Vertices = TConstArrayView<uint16>(static_cast<const uint16*>(nullptr), Snapshot.Vertices.Num());
	TestFalse(TEXT("A counted vertex array with no typed data is rejected"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	Snapshot = Quad.Get();
	Snapshot.Counts = TConstArrayView<uint8>(static_cast<const uint8*>(nullptr), Snapshot.Counts.Num());
	TestFalse(TEXT("A counted polygon array with no typed data is rejected"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	Snapshot = Quad.Get();
	const uint16 InvalidIndices[] = {0, 1, 2, 8};
	Snapshot.Indices = InvalidIndices;
	TestFalse(TEXT("Malformed index cannot reach the renderer"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	const uint16 ShortIndices[] = {0, 1, 2};
	Snapshot.Indices = ShortIndices;
	TestFalse(TEXT("Truncated polygon is rejected"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	Snapshot = Quad.Get();
	const uint8 InvalidCorner[] = {0, 1, 5, 2, 1, 2, 4, 2, 2, 3, 4, 2, 3, 0, 4, 1};
	Snapshot.DetailTriangles = InvalidCorner;
	TestFalse(TEXT("A detail corner past the polygon's detail vertices is rejected"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	const uint8 InvalidEdgeKind[] = {0, 1, 4, 3, 1, 2, 4, 2, 2, 3, 4, 2, 3, 0, 4, 1};
	Snapshot.DetailTriangles = InvalidEdgeKind;
	TestFalse(TEXT("An unknown edge kind is rejected"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	Snapshot = Quad.Get();
	const uint8 MissingTriangle[] = {3};
	Snapshot.DetailTriangleCounts = MissingTriangle;
	TestFalse(TEXT("Detail triangle counts must cover the triangle array"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	Snapshot = Quad.Get();
	Snapshot.DetailVertices = TConstArrayView<uint16>();
	TestFalse(TEXT("Detail vertex counts must cover the detail vertex array"),
		FNavigationTilesAnalyzer::DecodePolygons(Polygons->Bounds, 1, Snapshot).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonsHistoryTest,
	"System.Navigation.Insights.Rewind.Polygons.RevisionsAndRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonsHistoryTest::RunTest(const FString& Parameters)
{
	FNavigationTilesProvider Provider;
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::Tiles;
	Event.NavDataId = 1;
	Event.Tile = {2, 3, 0};
	Event.Time = 1.;
	Event.Polygons = UE::Navigation::Rewind::Tests::MakePolygons(11);
	Event.Bounds = Event.Polygons->Bounds;
	{
		TraceServices::FProviderEditScopeLock Edit(Provider);
		Provider.Append(Event);
		Event.Time = 3.;
		Event.Polygons = UE::Navigation::Rewind::Tests::MakePolygons(22);
		Provider.Append(Event);
		Event.Time = 4.;
		Event.Polygons.Reset();
		Event.TileState = ENavigationTileState::Removed;
		Event.bPolygonChannel = true;
		Provider.Append(Event);
	}

	FNavigationStateModel Model;
	{
		TraceServices::FProviderReadScopeLock Read(Provider);
		uint64 Cursor = 0;
		Provider.ReadEvents(Cursor, [&Model](const FNavigationStateEvent& Delta)
		{
			Model.Append(Delta);
		});
		TestEqual(TEXT("Only snapshots count as received tiles"), Provider.GetTilesReceived(), uint64(2));
		Provider.ReadEvents(Cursor, [this](const FNavigationStateEvent& Delta)
		{
			AddError(TEXT("Consumed provider data was delivered again"));
		});
	}

	FNavigationCursorState State;
	Model.ReadAt(2., 1., State);
	TestEqual(TEXT("Cursor selects earlier polygon revision"), State.Meshes[1].Tiles[Event.Tile].Polygons->ContentHash, uint64(11));
	Model.ReadAt(3., 1., State);
	TestEqual(TEXT("Cursor selects replacement polygon revision"), State.Meshes[1].Tiles[Event.Tile].Polygons->ContentHash, uint64(22));
	Model.ReadAt(4., 1., State);
	TestTrue(TEXT("Tile removal removes recorded geometry"), State.Meshes[1].Tiles.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTileChannelRemovalTest,
	"System.Navigation.Insights.Rewind.State.ChannelScopedTileRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTileChannelRemovalTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const FNavigationTileKey TileKey{2, 3, 0};
	FNavigationStateModel Model;
	FNavigationStateEvent Snapshot;
	Snapshot.Time = 2.;
	Snapshot.NavDataId = 1;
	Snapshot.Kind = ENavigationRecordKind::Tiles;
	Snapshot.Tile = TileKey;
	Snapshot.Polygons = MakePolygons(7);
	Snapshot.Bounds = Snapshot.Polygons->Bounds;
	Model.Append(Snapshot);
	AppendRow(Model, 1, 2., TEXT("Tiles: x=2 y=3 layer=0 state=Removed z_known=0"));
	AppendRow(Model, 1, 2., TEXT("Tiles: x=2 y=3 layer=0 state=Rebuilt z_known=0"));
	FNavigationCursorState State;
	Model.ReadAt(2., 1., State);
	const FNavigationCursorTile* Tile = State.Meshes[1].Tiles.Find(TileKey);
	if (TestNotNull(TEXT("A same-time state removal keeps the snapshot tile"), Tile))
	{
		TestTrue(TEXT("Polygons survive a same-time state removal"),
			Tile->Polygons.IsValid() && Tile->Polygons->ContentHash == 7);
		TestEqual(TEXT("The same-time rebuild sets LastRebuilt"), Tile->LastRebuilt, 2.);
	}

	FNavigationStateEvent PolygonRemoval = Snapshot;
	PolygonRemoval.Time = 3.;
	PolygonRemoval.Polygons.Reset();
	PolygonRemoval.TileState = ENavigationTileState::Removed;
	PolygonRemoval.bPolygonChannel = true;
	Model.Append(MoveTemp(PolygonRemoval));
	Model.ReadAt(3., 1., State);
	Tile = State.Meshes[1].Tiles.Find(TileKey);
	if (TestNotNull(TEXT("A polygon-channel removal keeps a tile with state"), Tile))
	{
		TestFalse(TEXT("A polygon-channel removal clears the polygons"), Tile->Polygons.IsValid());
		TestTrue(TEXT("A polygon-channel removal keeps the state fields"),
			Tile->bHasState && Tile->LastRebuilt == 2.);
	}

	AppendRow(Model, 1, 4., TEXT("Tiles: x=2 y=3 layer=0 state=Removed z_known=0"));
	Model.ReadAt(4., 1., State);
	TestFalse(TEXT("The tile goes away once both channels are empty"), State.Meshes[1].Tiles.Contains(TileKey));

	FNavigationStateModel Cancelled;
	Snapshot.Time = 1.;
	Cancelled.Append(Snapshot);
	AppendRow(Cancelled, 1, 2., TEXT("Tiles: x=2 y=3 layer=0 state=Rebuilt z_known=0"));
	AppendRow(Cancelled, 1, 2.5, TEXT("Tiles: x=2 y=3 layer=0 state=Queued z_known=0"));
	Cancelled.ReadAt(2.5, 1., State);
	TestFalse(TEXT("The rebuild makes the older snapshot obsolete"), State.Meshes[1].Tiles[TileKey].HasCurrentPolygons());
	TestEqual(TEXT("Polygon counts exclude obsolete snapshots"), State.Meshes[1].CountAt(2.5, 1.).Polygons, 0);
	AppendRow(Cancelled, 1, 3., TEXT("Tiles: x=2 y=3 layer=0 state=Removed z_known=0"));
	Cancelled.ReadAt(3., 1., State);
	TestEqual(TEXT("Cancelling queued state retains the rebuild time"), State.Meshes[1].Tiles[TileKey].LastRebuilt, 2.);
	TestFalse(TEXT("Cancelling queued state cannot revive obsolete polygons"), State.Meshes[1].Tiles[TileKey].HasCurrentPolygons());
	Snapshot.Time = 4.;
	Cancelled.Append(Snapshot);
	AppendRow(Cancelled, 1, 5., TEXT("Tiles: x=2 y=3 layer=0 state=Removed z_known=0"));
	Cancelled.ReadAt(5., 1., State);
	TestTrue(TEXT("State removal preserves a newer current snapshot"), State.Meshes[1].Tiles[TileKey].HasCurrentPolygons());
	State.Meshes[1].ViewerWindows.Add(99, {TileKey, TileKey});
	TestEqual(TEXT("Polygon counts include current visible snapshots"), State.Meshes[1].CountAt(5., 1.).Polygons, 1);
	State.Meshes[1].ViewerWindows[99] = {{100, 100, 0}, {100, 100, 0}};
	TestEqual(TEXT("Polygon counts exclude snapshots outside viewer windows"), State.Meshes[1].CountAt(5., 1.).Polygons, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCursorRenderingTest,
	"System.Navigation.Insights.Rewind.State.RecordedGeometryAndFittedBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCursorRenderingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 31;
	Settings->OverlayOpacity = 0.25;
	Settings->bDrawOnlySelectedNavmesh = true;
	Settings->RebuiltTileHold = 2.;
	Settings->DrawZOffset = 10.;
	FNavigationCursorState State;
	State.Time = 4.;
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(1);
	FNavigationCursorTile& Tile = Mesh.Tiles.FindOrAdd({2, 3, 0});
	Tile.State = ENavigationTileState::Queued;
	Tile.Bounds = FBox(FVector(0., 0., 3.), FVector(10., 10., 4.));
	const TArray<uint64> WorldMeshes = {1};
	const FNavMeshSceneProxyData& Data = Component->GetProxyData();
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("A waiting tile without polygons draws the 12 edges of its bounds"), Data.AuxLines.Num(), 12);
	TestTrue(TEXT("A tile without polygons is never a solid box"), Data.MeshBuilders.IsEmpty());
	const FBox QueuedBox = GetLineBounds(Data.AuxLines);
	TestEqual(TEXT("Fallback height is fitted to recorded data"), QueuedBox.GetSize().Z, 1.);
	TestEqual(TEXT("Overlays share the engine draw offset"), QueuedBox.Min.Z, 13.);
	TestTrue(TEXT("Waiting tile outline is orange"), Data.AuxLines.ContainsByPredicate(
		[](const FDebugRenderSceneProxy::FDebugLine& Line) { return Line.Color == FColor(255, 160, 32); }));
	Tile.bDirty = true;
	Tile.State = ENavigationTileState::Running;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestTrue(TEXT("Rebuilding tile outline is blue and dashed"), !Data.AuxLines.IsEmpty() && !Data.AuxLines.ContainsByPredicate(
		[](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Color != FColor(64, 160, 255) || FVector::Distance(Line.Start, Line.End) > 6.;
		}));
	Tile.State = ENavigationTileState::Rebuilt;
	Tile.LastRebuilt = 4.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("A rebuilt tile without polygons is an outline too"), Data.AuxLines.Num(), 12);
	TestTrue(TEXT("A rebuilt tile without polygons has no fill"), Data.MeshBuilders.IsEmpty());

	Mesh.AreaClasses.Add(5, UNavArea_Default::StaticClass()->GetPathName());
	Tile.Polygons = MakePolygons(1);
	Tile.PolygonTime = Tile.LastRebuilt;
	// Polygons only draw inside a viewer window; its yellow box is not part of what these checks count.
	Mesh.ViewerWindows.Add(7, {FNavigationTileKey{2, 3, 0}, FNavigationTileKey{2, 3, 0}});
	const auto CountOverlayLines = [&Data]() -> int32
	{
		return static_cast<int32>(Algo::CountIf(Data.AuxLines, [](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Color != FColor::Yellow;
		}));
	};
	Component->SetState(State, 1, WorldMeshes, *Settings);
	if (Data.MeshBuilders.Num() != 2)
	{
		AddError(FString::Printf(TEXT("Expected the area fill and the rebuilt tint, got %d meshes"), Data.MeshBuilders.Num()));
		return false;
	}

	TestEqual(TEXT("Polygons use the area class draw color"), Data.MeshBuilders[0].ClusterColor,
		GetDefault<UNavArea_Default>()->DrawColor);
	TestEqual(TEXT("The fill is offset like the editor navmesh"), Data.MeshBuilders[0].Vertices[0].Position.Z,
		static_cast<float>(Tile.Polygons->Vertices[0].Z + 10.));
	TestEqual(TEXT("Recently rebuilt polygons receive a red tint over the fill"), Data.MeshBuilders[1].ClusterColor,
		FColor(255, 0, 0, 64));
	TestEqual(TEXT("Boundary edges come from the recorded detail edges"), Data.NavMeshEdgeLines.Num(),
		Tile.Polygons->BoundaryEdgeIndices.Num() / 2);
	TestTrue(TEXT("Recorded tiles have boundary edges"), !Data.NavMeshEdgeLines.IsEmpty());
	TestEqual(TEXT("The navmesh itself has no overlay lines"), CountOverlayLines(), 0);

	FNavigationTilePolygons DefaultArea = *Tile.Polygons;
	DefaultArea.Areas[0] = RECAST_DEFAULT_AREA;
	Tile.Polygons = MakeShared<const FNavigationTilePolygons>(MoveTemp(DefaultArea));
	Mesh.Color = FColor(12, 34, 56, 255);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("The default area uses the recorded navmesh color"), Data.MeshBuilders[0].ClusterColor, FColor(12, 34, 56, 255));
	Mesh.Color = FColor(0, 0, 0, 0);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("A navmesh without a color falls back like the engine"), Data.MeshBuilders[0].ClusterColor, FColor(140, 255, 0, 164));
	Mesh.AgentRadius = 50.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("The draw offset adds a tenth of the agent radius"), Data.NavMeshDrawOffset.Z, 15.);
	Mesh.AgentRadius = 0.;

	Tile.State = ENavigationTileState::Running;
	Tile.LastRebuilt = 0.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("A tile being built draws only as the engine's built mesh"), Data.MeshBuilders.Num(), 1);
	TestTrue(TEXT("The built mesh uses the engine's rebuilding color"), Data.MeshBuilders.Num() == 1
		&& Data.MeshBuilders[0].ClusterColor == FColor(255, 0, 0, 64));
	TestEqual(TEXT("A rebuilding tile with polygons draws its outline"), CountOverlayLines(), Tile.Polygons->OutlineIndices.Num() / 2);

	Tile.State = ENavigationTileState::Rebuilt;
	Tile.LastRebuilt = 4.;
	Settings->Overlays &= ~16;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestEqual(TEXT("Polygon visibility is independent of state overlays"), Data.MeshBuilders.Num(), 1);
	TestTrue(TEXT("Hidden polygons draw no edges"), Data.NavMeshEdgeLines.IsEmpty());
	TestEqual(TEXT("Fallback proxy opacity matches recorded polygon opacity"), Component->GetDrawAlpha(), uint8(64));
	State.Time = 5.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestTrue(TEXT("Rebuilt tint keeps full strength halfway through the hold"), Data.MeshBuilders.Num() == 1
		&& Data.MeshBuilders[0].ClusterColor.A == 64);
	State.Time = 6.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestTrue(TEXT("Rebuilt tint disappears at once when the hold ends"), Data.MeshBuilders.IsEmpty());
	State.Time = 5.;
	Settings->OverlayOpacity = 0.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestTrue(TEXT("Zero opacity hides every fill"), Data.MeshBuilders.IsEmpty());
	TestEqual(TEXT("Zero opacity hides outlines"), CountOverlayLines(), 0);
	Settings->OverlayOpacity = 0.25;
	Settings->Overlays = 31;

	Mesh.DirtyRequests.AddDefaulted();
	Mesh.DirtyRequests[0].Time = 4.5;
	Mesh.DirtyRequests[0].Source = TEXT("Wall");
	Mesh.DirtyRequests[0].Bounds = FBox(FVector(100., 100., 0.), FVector(200., 200., 50.));
	Tile.LastRebuilt = 0.;
	Component->SetState(State, 1, WorldMeshes, *Settings);
	FColor SourceColor = FNavigationStateModel::GetSourceColor(TEXT("Wall"));
	SourceColor.A = 255;
	TestEqual(TEXT("A dirty box draws 12 edges"), CountOverlayLines(), 12);
	// The viewer window added above draws its own "Navmesh recording" label; only the dirty box label counts here.
	TArray<FDebugRenderSceneProxy::FText3d> DirtyLabels;
	for (const FDebugRenderSceneProxy::FText3d& Label : Component->GetLabels())
	{
		if (Label.Text.Contains(TEXT("dirtied")))
		{
			DirtyLabels.Add(Label);
		}
	}
	TestEqual(TEXT("A dirty box has one label"), DirtyLabels.Num(), 1);
	TestTrue(TEXT("The label keeps the source color"), DirtyLabels.Num() == 1
		&& DirtyLabels[0].Color == FLinearColor(SourceColor).ToFColor(true));
	TestTrue(TEXT("Engine labels stay empty"), Data.DebugLabels.IsEmpty());
	Mesh.DirtyRequests.Reset();

	Tile.Polygons.Reset();
	Tile.Bounds = FBox(ForceInit);
	Component->SetState(State, 1, WorldMeshes, *Settings);
	TestTrue(TEXT("Unknown height draws nothing"), Data.MeshBuilders.IsEmpty() && Data.AuxLines.IsEmpty());
	Mesh.ViewerWindows.Reset();
	Tile.Bounds = FBox(FVector(1000., 2000., 30.), FVector(1100., 2100., 40.));
	Settings->Overlays = 0;
	Component->SetState(State, 1, WorldMeshes, *Settings, FString(), FNavigationLinkKey(),
		FNavigationPolygonKey{1, {2, 3, 0}, INDEX_NONE}, true);
	TestEqual(TEXT("A pinned tile draws without other overlays"), Data.AuxLines.Num(), 12);
	TestEqual(TEXT("A pinned tile contributes its offset bounds"), Data.Bounds,
		Tile.Bounds.ShiftBy(FVector(0., 0., Settings->DrawZOffset)));
	Tile.Polygons = MakePolygons(1);
	Mesh.ViewerWindows.Add(7, {FNavigationTileKey{2, 3, 0}, FNavigationTileKey{2, 3, 0}});
	const FBox PolygonBounds = Mesh.GetPolygonBounds({2, 3, 0}, 0);
	Component->SetState(State, 1, WorldMeshes, *Settings, FString(), FNavigationLinkKey(),
		FNavigationPolygonKey{1, {2, 3, 0}, 0}, true);
	TestTrue(TEXT("A pinned polygon draws without other overlays"), !Data.MeshBuilders.IsEmpty() && !Data.AuxLines.IsEmpty());
	TestEqual(TEXT("A pinned polygon bounds its outline and raised fill"), Data.Bounds,
		FBox(PolygonBounds.Min + FVector(0., 0., Settings->DrawZOffset),
			PolygonBounds.Max + FVector(0., 0., Settings->DrawZOffset + 2.)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCursorLinkTest,
	"System.Navigation.Insights.Rewind.State.LinksDrawAndHitLikeTheEngine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCursorLinkTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 31;
	Settings->DrawZOffset = 10.;
	FNavigationCursorState State;
	State.Time = 4.;
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(1);
	FNavigationCursorTile& Tile = Mesh.Tiles.FindOrAdd({2, 3, 0});
	FNavigationTilePolygons Polygons = *MakePolygons(1);
	FNavigationRecordedLink& Link = Polygons.Links.AddDefaulted_GetRef();
	// Floats 40 cm above the polygon, so the polygon is in front of the link start from below.
	Link.Start = FVector(5., 5., 43.);
	Link.End = FVector(305., 5., 43.);
	Link.Area = 5;
	Link.bBidirectional = true;
	Link.bValidStart = true;
	Link.bValidEnd = true;
	Tile.Polygons = MakeShared<const FNavigationTilePolygons>(Polygons);
	Tile.Bounds = Tile.Polygons->Bounds;
	// Links only draw and hit inside a viewer window; its yellow box is not part of the highlight checks.
	Mesh.ViewerWindows.Add(7, {FNavigationTileKey{2, 3, 0}, FNavigationTileKey{2, 3, 0}});
	const TArray<uint64> WorldMeshes = {1};
	const FNavMeshSceneProxyData& Data = Component->GetProxyData();
	const auto GetHighlightLines = [&Data]()
	{
		return Data.AuxLines.FilterByPredicate([](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Color != FColor::Yellow;
		});
	};
	Component->SetState(State, 1, WorldMeshes, *Settings);
	FNavMeshSceneProxyData Expected;
	Expected.NavMeshDrawOffset = FVector(0., 0., 10.);
	UNavigationRewindRenderingComponent::GatherLinkLines(Mesh, Tile.Polygons->Links[0], Expected);
	TestTrue(TEXT("A link draws an arc with arrowheads"), Data.NavLinkLines.Num() > 4);
	TestEqual(TEXT("Hit testing gathers the same lines the proxy draws"), Data.NavLinkLines.Num(), Expected.NavLinkLines.Num());
	TestTrue(TEXT("The arc rises above its ends"), GetLineBounds(Data.NavLinkLines).Max.Z > 53. + 50.);
	TestTrue(TEXT("Links take the area color"), Data.NavLinkLines.Num() > 0 && Data.NavLinkLines[0].Color != FColor::White);
	TestTrue(TEXT("No highlight without a hovered link"), GetHighlightLines().IsEmpty());

	const FNavigationLinkKey Hovered{1, {2, 3, 0}, 0};
	Component->SetState(State, 1, WorldMeshes, *Settings, FString(), Hovered);
	const TArray<FDebugRenderSceneProxy::FDebugLine> HighlightLines = GetHighlightLines();
	TestEqual(TEXT("The hovered link is redrawn as an overlay"), HighlightLines.Num(), Data.NavLinkLines.Num());
	TestTrue(TEXT("The highlight is thicker and white"), !HighlightLines.IsEmpty() && !HighlightLines.ContainsByPredicate(
		[&Data](const FDebugRenderSceneProxy::FDebugLine& Line)
		{
			return Line.Color != FColor::White || Line.Thickness <= Data.NavLinkLines[0].Thickness;
		}));

	FNavigationHoverPixelScale PixelScale;
	PixelScale.Constant = 1.;
	const TArray<uint64> Meshes = {1};
	const FVector ArcPoint = FMath::Lerp(Expected.NavLinkLines[1].Start, Expected.NavLinkLines[1].End, 0.5);
	const FNavigationHoverHit ArcHit = SNavigationViewportOverlay::HitTest(State, Meshes,
		ArcPoint + FVector(0., 5., 1000.), FVector(0., 0., -1.), 10., 31, 2., PixelScale);
	TestEqual(TEXT("A ray 5 px from the drawn arc hits the link"), ArcHit.LinkIndex, 0);
	const FNavigationHoverHit MissHit = SNavigationViewportOverlay::HitTest(State, Meshes,
		ArcPoint + FVector(0., 9., 1000.), FVector(0., 0., -1.), 10., 31, 2., PixelScale);
	TestEqual(TEXT("A ray 9 px from the arc misses it"), MissHit.LinkIndex, INDEX_NONE);
	const FVector StraightPoint = FMath::Lerp(Link.Start, Link.End, 0.5) + FVector(0., 0., 10.);
	TestEqual(TEXT("The straight start-to-end segment is not hit"), SNavigationViewportOverlay::HitTest(State, Meshes,
		StraightPoint + FVector(0., -1000., 0.), FVector(0., 1., 0.), 10., 31, 2., PixelScale).LinkIndex, INDEX_NONE);
	PixelScale.Constant = 0.;
	PixelScale.PerDistance = 0.001;
	TestEqual(TEXT("Tolerance grows with distance"), SNavigationViewportOverlay::HitTest(State, Meshes,
		ArcPoint + FVector(0., 50., 10000.), FVector(0., 0., -1.), 10., 31, 2., PixelScale).LinkIndex, 0);
	PixelScale.Constant = 1.;
	PixelScale.PerDistance = 0.;

	const FNavigationHoverHit Above = SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 1000.), FVector(0., 0., -1.), 10., 31, 2., PixelScale);
	TestEqual(TEXT("A link in front of the polygon wins"), Above.LinkIndex, 0);
	const FNavigationHoverHit Below = SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., -1000.), FVector(0., 0., 1.), 10., 31, 2., PixelScale);
	TestTrue(TEXT("A link more than 20 cm behind the polygon loses"), Below.LinkIndex == INDEX_NONE && Below.PolygonIndex == 0);
	Polygons.Links[0].Start.Z = 18.;
	Tile.Polygons = MakeShared<const FNavigationTilePolygons>(Polygons);
	const FNavigationHoverHit Near = SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., -1000.), FVector(0., 0., 1.), 10., 31, 2., PixelScale);
	TestEqual(TEXT("A link less than 20 cm behind the polygon wins"), Near.LinkIndex, 0);
	FNavigationRecordedLink FrontLink = Polygons.Links[0];
	FrontLink.Start = FVector(8., 5., -30.);
	FrontLink.End = FVector(308., 5., -30.);
	Polygons.Links[0].Start.Z = 43.;
	Polygons.Links.Add(FrontLink);
	Tile.Polygons = MakeShared<const FNavigationTilePolygons>(Polygons);
	const FNavigationHoverHit Front = SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., -1000.), FVector(0., 0., 1.), 10., 31, 2., PixelScale);
	TestEqual(TEXT("A link in front of the polygon beats a link nearer on screen behind it"), Front.LinkIndex, 1);
	Tile.LastRebuilt = 4.;
	TestEqual(TEXT("A stale polygon snapshot cannot supply a link hit"), SNavigationViewportOverlay::HitTest(State, Meshes,
		ArcPoint + FVector(0., 5., 1000.), FVector(0., 0., -1.), 10., 16, 2., PixelScale).LinkIndex, INDEX_NONE);
	Tile.PolygonTime = 4.;
	TestEqual(TEXT("A replacement snapshot restores its link hit"), SNavigationViewportOverlay::HitTest(State, Meshes,
		ArcPoint + FVector(0., 5., 1000.), FVector(0., 0., -1.), 10., 16, 2., PixelScale).LinkIndex, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonsAnalyzerTest,
	"System.Navigation.Insights.Rewind.Polygons.SyntheticTraceAnalyzer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonsAnalyzerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Trace;
	UE::Navigation::Rewind::Tests::FMemoryTrace Stream;
	FTraceWriter Writer(Stream);
	Writer.Begin();
	const uint32 SnapshotId = Writer.DeclareEvent(ANSITEXTVIEW("NavigationTiles"),
		ANSITEXTVIEW("TileSnapshot"), ETraceWriterEventFlags::ImportantNoSync)
		.Field(ANSITEXTVIEW("PayloadVersion"), ETraceWriterFieldType::Uint8)
		.Field(ANSITEXTVIEW("RecordingTime"), ETraceWriterFieldType::Float64)
		.Field(ANSITEXTVIEW("NavDataId"), ETraceWriterFieldType::Uint64)
		.Field(ANSITEXTVIEW("TileX"), ETraceWriterFieldType::Int32)
		.Field(ANSITEXTVIEW("TileY"), ETraceWriterFieldType::Int32)
		.Field(ANSITEXTVIEW("Layer"), ETraceWriterFieldType::Int32)
		.Field(ANSITEXTVIEW("ContentHash"), ETraceWriterFieldType::Uint64)
		.Field(ANSITEXTVIEW("BoundsMin"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("BoundsMax"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("Vertices"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PolyVertCounts"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PolyIndices"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PolyAreas"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PolyRefBase"), ETraceWriterFieldType::Uint64)
		.Field(ANSITEXTVIEW("PolyFlags"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("DetailVertices"), ETraceWriterFieldType::Uint16 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PolyDetailVertCounts"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PolyDetailTriCounts"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("DetailTriangles"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkIds"), ETraceWriterFieldType::Uint64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkStarts"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkEnds"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkAreas"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkFlags"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkOwners"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkSecondaryStarts"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("LinkSecondaryEnds"), ETraceWriterFieldType::Float64 | ETraceWriterFieldType::ArrayFlag)
		.Field(ANSITEXTVIEW("PathPinned"), ETraceWriterFieldType::Bool)
		.End();
	Writer.SetCurrentThreadImportants();
	constexpr double LargeOrigin = 1073741824.;
	const double Min[] = {LargeOrigin, LargeOrigin, LargeOrigin + 3.};
	const double Max[] = {LargeOrigin + 10., LargeOrigin + 10., LargeOrigin + 4.};
	const uint16 Vertices[] = {0, 0, 0, 65535, 0, 0, 65535, 65535, 65535};
	const uint8 Counts[] = {3};
	const uint16 Indices[] = {0, 1, 2};
	const uint8 Areas[] = {5};
	const uint16 Flags[] = {17};
	const uint8 NoDetailVertices[] = {0};
	const uint8 TriangleCounts[] = {1};
	// Edge 0 is on the navmesh boundary and edge 1 connects to a neighbor.
	const uint8 Triangles[] = {0, 1, 2, 2 | (1 << 2)};
	const uint64 LinkIds[] = {123};
	const double LinkStarts[] = {LargeOrigin + 1., LargeOrigin + 2., LargeOrigin + 3.};
	const double LinkEnds[] = {LargeOrigin + 4., LargeOrigin + 5., LargeOrigin + 6.};
	const uint8 LinkFlags[] = {static_cast<uint8>(UE::Navigation::ENavigationTileLinkFlags::Bidirectional
		| UE::Navigation::ENavigationTileLinkFlags::Generated | UE::Navigation::ENavigationTileLinkFlags::ValidStart)};
	const ANSICHAR Owner[] = "/Game/Map.Map:PersistentLevel.Link";
	for (uint8 Version : {uint8(0), uint8(1), uint8(2)})
	{
		Writer.WriteEvent(SnapshotId)
			.Field(0, Version).Field(1, 100. + Version).Field(2, uint64(91))
			.Field(3, int32(2)).Field(4, int32(3)).Field(5, int32(0)).Field(6, uint64(42))
			.Field(7, MakeArrayView(Min)).Field(8, MakeArrayView(Max))
			.Field(9, MakeArrayView(Vertices)).Field(10, MakeArrayView(Counts))
			.Field(11, MakeArrayView(Indices)).Field(12, MakeArrayView(Areas))
			.Field(13, uint64(4096)).Field(14, MakeArrayView(Flags))
			.Field(15, TConstArrayView<uint16>()).Field(16, MakeArrayView(NoDetailVertices))
			.Field(17, MakeArrayView(TriangleCounts)).Field(18, MakeArrayView(Triangles))
			.Field(19, MakeArrayView(LinkIds)).Field(20, MakeArrayView(LinkStarts)).Field(21, MakeArrayView(LinkEnds))
			.Field(22, MakeArrayView(Areas)).Field(23, MakeArrayView(LinkFlags))
			.Field(24, MakeArrayView(reinterpret_cast<const uint8*>(Owner), UE_ARRAY_COUNT(Owner)))
			.Field(25, MakeArrayView(LinkStarts)).Field(26, MakeArrayView(LinkEnds)).Field(27, false).End();
	}

	Writer.End();
	FNavigationTilesProvider Provider;
	FNavigationTilesAnalyzer Analyzer(Provider);
	FAnalysisContext Context;
	Context.AddAnalyzer(Analyzer);
	Context.Process(Stream).Wait();
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("Routed trace decodes the current version"), Provider.GetTilesReceived(), uint64(1));
	TestEqual(TEXT("Other wire versions are rejected"), Provider.GetRejectedPayloads(), uint64(2));
	uint64 Cursor = 0;
	Provider.ReadEvents(Cursor, [this, LargeOrigin](const FNavigationStateEvent& Event)
	{
		TestEqual(TEXT("Original recording time places the snapshot"), Event.Time, 101.);
		TestEqual(TEXT("LWC bounds preserve a ten-unit tile width"), Event.Polygons->Bounds.Max.X - Event.Polygons->Bounds.Min.X, 10.);
		TestTrue(TEXT("LWC decoding preserves sub-float link positions"), Event.Polygons->Links[0].Start.Equals(FVector(LargeOrigin + 1., LargeOrigin + 2., LargeOrigin + 3.), 1.e-9));
		TestEqual(TEXT("Synthetic trace preserves mesh identity"), Event.NavDataId, uint64(91));
		TestEqual(TEXT("Synthetic trace reaches the detail decoder"), Event.Polygons->TriangleIndices.Num(), 3);
		TestEqual(TEXT("Boundary edge decodes"), Event.Polygons->BoundaryEdgeIndices, TArray<int32>({0, 1}));
		TestEqual(TEXT("Connected edge decodes"), Event.Polygons->ConnectedEdgeIndices, TArray<int32>({1, 2}));
		TestEqual(TEXT("Polygon refs are retained"), Event.Polygons->PolyRefBase, uint64(4096));
		TestEqual(TEXT("Raw flags are retained"), Event.Polygons->Flags[0], uint16(17));
		const FNavigationRecordedLink& Link = Event.Polygons->Links[0];
		TestEqual(TEXT("Link owner paths are retained"), Link.OwnerPath, FString(TEXT("/Game/Map.Map:PersistentLevel.Link")));
		TestTrue(TEXT("Link flags decode direction and generation"), Link.bBidirectional && Link.bGenerated);
		TestTrue(TEXT("Link flags decode valid ends"), Link.bValidStart && !Link.bValidEnd);
	});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileDropAnalyzerTest,
	"System.Navigation.Insights.Rewind.Polygons.SyntheticPathTileDrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileDropAnalyzerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Trace;
	UE::Navigation::Rewind::Tests::FMemoryTrace Stream;
	FTraceWriter Writer(Stream);
	Writer.Begin();
	const uint32 DropId = Writer.DeclareEvent(ANSITEXTVIEW("NavigationTiles"),
		ANSITEXTVIEW("PathTileDropped"), ETraceWriterEventFlags::ImportantNoSync)
		.Field(ANSITEXTVIEW("PayloadVersion"), ETraceWriterFieldType::Uint8)
		.Field(ANSITEXTVIEW("RecordingTime"), ETraceWriterFieldType::Float64)
		.Field(ANSITEXTVIEW("NavDataId"), ETraceWriterFieldType::Uint64)
		.Field(ANSITEXTVIEW("TileX"), ETraceWriterFieldType::Int32)
		.Field(ANSITEXTVIEW("TileY"), ETraceWriterFieldType::Int32)
		.Field(ANSITEXTVIEW("FirstRequestTime"), ETraceWriterFieldType::Float64)
		.Field(ANSITEXTVIEW("LastRequestTime"), ETraceWriterFieldType::Float64)
		.Field(ANSITEXTVIEW("MaxWaitSeconds"), ETraceWriterFieldType::Float64)
		.Field(ANSITEXTVIEW("PolyRefMask"), ETraceWriterFieldType::Uint64)
		.Field(ANSITEXTVIEW("TileRefs"), ETraceWriterFieldType::Uint64 | ETraceWriterFieldType::ArrayFlag)
		.End();
	Writer.SetCurrentThreadImportants();
	const uint64 TileRefs[] = {4096, 8192};
	// The current version decodes; another version and a drop without tile refs are rejected.
	for (const uint8 Version : {uint8(1), uint8(2)})
	{
		Writer.WriteEvent(DropId)
			.Field(0, Version).Field(1, 40.).Field(2, uint64(91)).Field(3, int32(2)).Field(4, int32(3))
			.Field(5, 9.).Field(6, 10.).Field(7, 30.).Field(8, uint64(0xFFF)).Field(9, MakeArrayView(TileRefs)).End();
	}

	Writer.WriteEvent(DropId)
		.Field(0, uint8(1)).Field(1, 41.).Field(2, uint64(91)).Field(3, int32(2)).Field(4, int32(3))
		.Field(5, 9.).Field(6, 10.).Field(7, 30.).Field(8, uint64(0xFFF)).Field(9, TConstArrayView<uint64>()).End();
	Writer.End();
	FNavigationTilesProvider Provider;
	FNavigationTilesAnalyzer Analyzer(Provider);
	FAnalysisContext Context;
	Context.AddAnalyzer(Analyzer);
	Context.Process(Stream).Wait();
	TraceServices::FProviderReadScopeLock Read(Provider);
	TestEqual(TEXT("Other versions and empty drops are rejected"), Provider.GetRejectedPayloads(), uint64(2));
	int32 Drops = 0;
	uint64 Cursor = 0;
	Provider.ReadEvents(Cursor, [this, &Drops](const FNavigationStateEvent& Event)
	{
		++Drops;
		TestTrue(TEXT("A drop decodes with its own kind"), Event.Kind == ENavigationRecordKind::PathTileDropped);
		if (!TestTrue(TEXT("A drop carries its payload"), Event.PathTileDrop.IsValid()))
		{
			return;
		}

		const FNavigationPathTileDrop& Drop = *Event.PathTileDrop;
		TestEqual(TEXT("The drop time places the event"), Event.Time, 40.);
		TestEqual(TEXT("The drop keeps its navmesh"), Drop.NavDataId, uint64(91));
		TestTrue(TEXT("The drop keeps its tile coordinate"), Drop.Coordinate == FIntPoint(2, 3));
		TestEqual(TEXT("The first request time decodes"), Drop.FirstRequestTime, 9.);
		TestEqual(TEXT("The last request time decodes"), Drop.LastRequestTime, 10.);
		TestEqual(TEXT("The wait limit decodes"), Drop.MaxWaitSeconds, 30.);
		TestEqual(TEXT("The polygon mask decodes"), Drop.PolyRefMask, uint64(0xFFF));
		TestEqual(TEXT("The tile refs decode"), Drop.TileRefs, TArray<uint64>({4096, 8192}));
	});
	TestEqual(TEXT("One drop reaches the provider"), Drops, 1);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCreatorStateTest,
	"System.Navigation.Insights.Rewind.State.SourcesMetadataAndWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCreatorStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Info: agent=TestAgent agent_radius=42 agent_height=192 areas=\"5:/Script/NavigationSystem.NavArea_Default:2,6:/Script/NavigationSystem.NavArea_Obstacle:2147483647\" agents=\"0:Small,1:Large\" agent_index=0 slow_tile_build_ms=12"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Door source_path=\"/Game/Map.Map:PersistentLevel.Door\" flags=5 tile_marks=2 spawned=1 marked_tiles=\"0:0,1:0\" min_x=1 min_y=1 min_z=3 max_x=19 max_y=9 max_z=4"));
	AppendRow(Model, 1, 2.1, TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 2.2, TEXT("Tiles: x=1 y=0 layer=0 state=Queued z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=14"));
	AppendRow(Model, 1, 4., TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=7"));
	AppendRow(Model, 1, 3.5, TEXT("Issue: id=1 active=1 rule=FrequentDirty source=Door source_path=\"/Game/Map.Map:PersistentLevel.Door\" message=\"Repeated dirtying\" fix=\"Use a nav modifier\""));
	FNavigationStateEvent Window;
	Window.Kind = ENavigationRecordKind::ViewerWindow;
	Window.NavDataId = 1;
	Window.ViewerId = 8;
	Window.Time = 2.5;
	Window.Tile = {-4, -4, 0};
	Window.WindowMax = {4, 4, 0};
	Model.Append(Window);
	Window.Time = 5.;
	Window.bRemoved = true;
	Model.Append(Window);
	FNavigationCursorState State;
	Model.ReadAt(3.75, 1., State);
	const FNavigationCursorMesh& Before = State.Meshes.FindChecked(1);
	TestEqual(TEXT("Source identity survives row decoding"), Before.DirtyRequests[0].SourcePath,
		FString(TEXT("/Game/Map.Map:PersistentLevel.Door")));
	TestEqual(TEXT("Dirty bar stays open until all marked columns rebuild"), Before.DirtyRequests[0].CompletedTime, -1.);
	TestEqual(TEXT("Agent radius comes from the recording"), Before.AgentRadius, 42.);
	TestEqual(TEXT("Recorded area ids resolve through the recorded table"), Before.AreaClasses[5],
		FString(TEXT("/Script/NavigationSystem.NavArea_Default")));
	const FNavigationDirtyRequest& Door = Before.DirtyRequests[0];
	TestEqual(TEXT("Dirty flags decode"), Door.Flags, ENavigationDirtyFlag::Geometry | ENavigationDirtyFlag::UseAgentHeight);
	TestTrue(TEXT("Spawned-at-runtime flag decodes"), Door.bSpawnedAtRuntime);
	TestEqual(TEXT("Requested bounds decode"), Door.Bounds,
		FBox(FVector(1., 1., 3.), FVector(19., 9., 4.)));
	TestEqual(TEXT("Marked tiles decode"), Door.GetMarkedTiles(), TArray<FIntPoint>({FIntPoint(0, 0), FIntPoint(1, 0)}));
	TestEqual(TEXT("Supported agents decode by index"), Before.AgentNames, TArray<FString>({TEXT("Small"), TEXT("Large")}));
	TestEqual(TEXT("This navmesh's agent index decodes"), Before.AgentIndex, 0);
	TestEqual(TEXT("Area agent bits decode independently of this navmesh's agent"), Before.AreaSupportedAgents.FindChecked(5), uint32(2));
	TestEqual(TEXT("An area for every recorded agent retains both bits"), Before.AreaSupportedAgents.FindChecked(6), uint32(2147483647));
	TestEqual(TEXT("Slow threshold is the server-reported value"), Before.Settings[FName("slow_tile_build_ms")], 12.);
	TestEqual(TEXT("Issue fixes remain attached to the active issue"), Before.IssueDetails[TEXT("1")].Fix,
		FString(TEXT("Use a nav modifier")));
	TestEqual(TEXT("Viewer window is active at the cursor"), Before.ViewerWindows.Num(), 1);
	Model.ReadAt(4.5, 1., State);
	TestEqual(TEXT("Dirty bar ends when the last marked tile rebuilds"), State.Meshes[1].DirtyRequests[0].CompletedTime, 4.);
	Model.ReadAt(5.1, 1., State);
	TestTrue(TEXT("Viewer removal clears the window"), State.Meshes[1].ViewerWindows.IsEmpty());
	Model.ReadAt(1.5, 1., State);
	TestTrue(TEXT("Future sources are absent when scrubbing backward"), State.Meshes[1].DirtyRequests.IsEmpty());
	TestTrue(TEXT("Future windows are absent when scrubbing backward"), State.Meshes[1].ViewerWindows.IsEmpty());

	// The request's bounds cover both tiles, but the recorded marks name only the first one.
	AppendRow(Model, 2, 6., TEXT("Dirty: source=Crate tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
	AppendRow(Model, 2, 6.1, TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 invoker=0"));
	AppendRow(Model, 2, 6.1, TEXT("Tiles: x=1 y=0 layer=0 state=Queued z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 invoker=1"));
	AppendRow(Model, 2, 7., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=3"));
	Model.ReadAt(6.5, 1., State);
	const FNavigationCursorMesh& Exact = State.Meshes.FindChecked(2);
	TestTrue(TEXT("A marked tile is dirty"), Exact.Tiles[FNavigationTileKey{0, 0, 0}].bDirty);
	TestFalse(TEXT("An unmarked tile inside the bounds is not dirty"), Exact.Tiles[FNavigationTileKey{1, 0, 0}].bDirty);
	TestFalse(TEXT("A tile a request marked is not labeled as invoker work"), Exact.Tiles[FNavigationTileKey{0, 0, 0}].bQueuedByInvoker);
	TestTrue(TEXT("A tile queued without a request is labeled as invoker work"), Exact.Tiles[FNavigationTileKey{1, 0, 0}].bQueuedByInvoker);
	AppendRow(Model, 2, 7.1, TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=3"));
	Model.ReadAt(7.5, 1., State);
	TestEqual(TEXT("The request completes when its only marked tile rebuilds"),
		State.Meshes[2].DirtyRequests[0].CompletedTime, 7.);
	TestFalse(TEXT("The invoker label ends with the queued state"),
		State.Meshes[2].Tiles[FNavigationTileKey{1, 0, 0}].bQueuedByInvoker);

	// The recorder writes no Queued row for the request that marks a tile already waiting in the queue.
	AppendRow(Model, 3, 8., TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 invoker=1"));
	AppendRow(Model, 3, 8.5, TEXT("Dirty: source=Crate tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 3, 9., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=3"));
	Model.ReadAt(9.5, 1., State);
	TestEqual(TEXT("A request on an already queued tile completes when that tile rebuilds"),
		State.Meshes[3].DirtyRequests[0].CompletedTime, 9.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyRequestBuildOrderTest,
	"System.Navigation.Insights.Rewind.State.DirtyRequestWaitsForFollowupBuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyRequestBuildOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=0 y=0 layer=0 state=Running"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Door tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 2.1, TEXT("Tiles: x=0 y=0 layer=0 state=Queued"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt build_ms=2000"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Queued"));
	AppendRow(Model, 1, 3.5, TEXT("Tiles: x=0 y=0 layer=0 state=Running"));
	AppendRow(Model, 1, 5., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt build_ms=1500"));
	FNavigationCursorState State;
	Model.ReadAt(3.25, 1., State);
	if (!TestEqual(TEXT("The fixture records one dirty request"), State.Meshes[1].DirtyRequests.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("A build started before the request cannot complete its follow-up work"),
		State.Meshes[1].DirtyRequests[0].CompletedTime, -1.);
	TestTrue(TEXT("The request remains open while its follow-up build runs"),
		State.Meshes[1].DirtyRequests[0].RebuiltTiles.IsEmpty());
	const FNavigationTileKey TileKey{0, 0, 0};
	TestEqual(TEXT("The request retains its original wait start after the first completion"), State.Meshes[1].Tiles[TileKey].DirtySince, 2.);
	TestEqual(TEXT("The earlier build did not fulfill the new request's wait"), State.Meshes[1].Tiles[TileKey].LastWait, -1.);
	Model.ReadAt(5.25, 1., State);
	TestEqual(TEXT("The build started after the request completes it"),
		State.Meshes[1].DirtyRequests[0].CompletedTime, 5.);
	TestEqual(TEXT("The follow-up build reports the request's full wait"), State.Meshes[1].Tiles[TileKey].LastWait, 3.);
	Model.ReadAt(3.25, 1., State);
	TestEqual(TEXT("Scrubbing back restores the incomplete request"),
		State.Meshes[1].DirtyRequests[0].CompletedTime, -1.);

	AppendRow(Model, 2, 1., TEXT("Tiles: x=0 y=0 layer=0 state=Running"));
	AppendRow(Model, 2, 2., TEXT("Dirty: source=Door tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 2, 2.1, TEXT("Tiles: x=0 y=0 layer=0 state=Queued"));
	AppendRow(Model, 2, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt build_ms=-1"));
	Model.ReadAt(3.25, 1., State);
	if (!TestEqual(TEXT("The unknown-start fixture records one dirty request"), State.Meshes[2].DirtyRequests.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("An unknown baseline build start cannot prove completion of a newer request"),
		State.Meshes[2].DirtyRequests[0].CompletedTime, -1.);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyRequestSameFrameTest,
	"System.Navigation.Insights.Rewind.State.DirtyRequestCompletesInItsOwnFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyRequestSameFrameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	// World time stays constant within a frame: the request, its Queued row and the synchronous rebuild share one time.
	AppendRow(Model, 1, 3., TEXT("Dirty: source=Wall tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=4"));

	// The request arrives while an earlier build runs; the producer writes Queued right after Rebuilt because it still waits.
	AppendRow(Model, 2, 2., TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 2, 3., TEXT("Dirty: source=Wall tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 2, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=4"));
	AppendRow(Model, 2, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 2, 3.5, TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 2, 4., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=4"));

	FNavigationCursorState State;
	Model.ReadAt(3.25, 1., State);
	const FNavigationTileKey TileKey{0, 0, 0};
	if (!TestEqual(TEXT("The synchronous fixture records one dirty request"), State.Meshes[1].DirtyRequests.Num(), 1)
		|| !TestEqual(TEXT("The running fixture records one dirty request"), State.Meshes[2].DirtyRequests.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("A rebuild in the request's own frame with no Queued row after it completes the request"),
		State.Meshes[1].DirtyRequests[0].CompletedTime, 3.);
	TestFalse(TEXT("The completed tile is no longer dirty"), State.Meshes[1].Tiles[TileKey].bDirty);
	TestEqual(TEXT("A Queued row after the same-frame rebuild keeps the request open"),
		State.Meshes[2].DirtyRequests[0].CompletedTime, -1.);
	TestTrue(TEXT("The reopened request has no rebuilt column"), State.Meshes[2].DirtyRequests[0].RebuiltTiles.IsEmpty());
	TestTrue(TEXT("The still-waiting tile stays dirty"), State.Meshes[2].Tiles[TileKey].bDirty);

	Model.ReadAt(4.25, 1., State);
	TestEqual(TEXT("The follow-up build completes the reopened request"), State.Meshes[2].DirtyRequests[0].CompletedTime, 4.);
	TestFalse(TEXT("The follow-up build clears the dirty tile"), State.Meshes[2].Tiles[TileKey].bDirty);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInexactDirtyTest,
	"System.Navigation.Insights.Rewind.State.InexactRequestDirtiesQueuedTilesOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInexactDirtyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=-1"));
	AppendRow(Model, 1, 1., TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=-1"));
	AppendRow(Model, 1, 1., TEXT("Tiles: x=2 y=0 layer=0 state=Rebuilt z_known=1 min_x=20 min_y=0 min_z=3 max_x=30 max_y=10 max_z=4 build_ms=-1"));
	// A navmesh rebuild marks more tiles than the recorded list holds, so the request has no tile list.
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Rebuild tile_marks=70 min_x=0 min_y=0 min_z=3 max_x=30 max_y=10 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 4., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=5"));
	AppendRow(Model, 1, 4., TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=5"));
	AppendRow(Model, 1, 5., TEXT("Dirty: source=Door tile_marks=1 marked_tiles=1:0 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
	AppendRow(Model, 1, 6., TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=5"));

	FNavigationCursorState State;
	Model.ReadAt(2.5, 1., State);
	TestEqual(TEXT("A request without a tile list dirties no tile by overlap alone"), State.Meshes[1].CountAt(2.5, 2.).Dirty, 0);
	Model.ReadAt(3.5, 1., State);
	TestEqual(TEXT("A queued tile under the request is dirty"), State.Meshes[1].CountAt(3.5, 2.).Dirty, 1);
	Model.ReadAt(4.5, 1., State);
	const FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(1);
	TestEqual(TEXT("Tiles the rebuild never builds do not stay dirty"), Mesh.CountAt(4.5, 2.).Dirty, 0);
	TestEqual(TEXT("A queued tile waits from the request"), Mesh.Tiles[FNavigationTileKey{0, 0, 0}].LastWait, 2.);
	TestEqual(TEXT("A rebuild without a queued row still waits from the request"), Mesh.Tiles[FNavigationTileKey{1, 0, 0}].LastWait, 2.);
	Model.ReadAt(6.5, 1., State);
	TestEqual(TEXT("A rebuild without a queued row completes its request"), State.Meshes[1].DirtyRequests.Last().CompletedTime, 6.);
	FString CappedMarks;
	for (int32 Column = 0; Column < FNavMeshDirtyStats::MaxMarkedTilesPerEvent; ++Column)
	{
		if (Column != 0)
		{
			CappedMarks += TEXT(",");
		}
		CappedMarks += FString::Printf(TEXT("%d:0"), Column);
	}
	AppendRow(Model, 2, 1., *FString::Printf(TEXT("Dirty: source=Capped tile_marks=%d marked_tiles=%s min_x=0 min_y=0 min_z=3 max_x=10000 max_y=10 max_z=4"),
		FNavMeshDirtyStats::MaxMarkedTilesPerEvent, *CappedMarks));
	for (int32 Column = 1; Column <= FNavMeshDirtyStats::MaxMarkedTilesPerEvent; ++Column)
	{
		AppendRow(Model, 2, 2., *FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=Rebuilt z_known=1 min_x=%d min_y=0 min_z=3 max_x=%d max_y=10 max_z=4 build_ms=5"),
			Column, Column * 10, Column * 10 + 10));
	}
	Model.ReadAt(2.5, 1., State);
	TestEqual(TEXT("Approximate overlapping rebuilds cannot complete a capped request"), State.Meshes[2].DirtyRequests[0].CompletedTime, -1.);
	AppendRow(Model, 3, 1., TEXT("DirtyMarks: sequence=1 tile_marks=70 marked_tiles=64:0,65:0,66:0,67:0,68:0,69:0"));
	AppendRow(Model, 3, 1., *FString::Printf(
		TEXT("Dirty: sequence=1 source=Full tile_marks=70 marked_tiles=%s min_x=0 min_y=0 min_z=3 max_x=10000 max_y=10 max_z=4"),
		*CappedMarks));
	AppendRow(Model, 4, 1., *FString::Printf(
		TEXT("Dirty: sequence=2 source=Missing tile_marks=70 marked_tiles=%s min_x=0 min_y=0 min_z=3 max_x=10000 max_y=10 max_z=4"),
		*CappedMarks));
	for (int32 Column = 0; Column < 69; ++Column)
	{
		const FString Row = FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=Rebuilt build_ms=5"), Column);
		AppendRow(Model, 3, 2., *Row);
		AppendRow(Model, 4, 2., *Row);
	}

	Model.ReadAt(2.5, 1., State);
	TestEqual(TEXT("All bounded chunks form one logical dirty request"), State.Meshes[3].DirtyRequests.Num(), 1);
	TestTrue(TEXT("Exact continuations recover every marked column"), State.Meshes[3].DirtyRequests[0].HasAllMarkedTiles());
	TestEqual(TEXT("The final exact column remains pending"), State.Meshes[3].DirtyRequests[0].CompletedTime, -1.);
	AppendRow(Model, 3, 3., TEXT("Tiles: x=69 y=0 layer=0 state=Rebuilt build_ms=5"));
	AppendRow(Model, 4, 3., TEXT("Tiles: x=69 y=0 layer=0 state=Rebuilt build_ms=5"));
	Model.ReadAt(3.5, 1., State);
	TestEqual(TEXT("An exact request beyond the row cap completes"), State.Meshes[3].DirtyRequests[0].CompletedTime, 3.);
	TestEqual(TEXT("Missing continuations cannot fabricate completion"), State.Meshes[4].DirtyRequests[0].CompletedTime, -1.);
	FNavigationEventReadModel ReadModel;
	FNavigationStateEvent Initial;
	Initial.NavDataId = 5;
	Initial.Time = 1.;
	Initial.Message = TEXT("Dirty: sequence=1 source=Door tile_marks=2 marked_tiles=0:0");
	ReadModel.AppendNavigationEvent(Initial);
	const uint64 InitialRevision = ReadModel.DirtyRelationshipRevision;
	Initial.Message = TEXT("DirtyMarks: sequence=1 tile_marks=2 marked_tiles=1:0");
	ReadModel.AppendNavigationEvent(Initial);
	TestEqual(TEXT("Continuation ingestion invalidates previously cached dirty relationships"),
		ReadModel.DirtyRelationshipRevision, InitialRevision + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationHoverGeometryTest,
	"System.Navigation.Insights.Rewind.Polygons.HoverAndLinkValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationHoverGeometryTest::RunTest(const FString& Parameters)
{
	FNavigationCursorState State;
	State.Time = 4.;
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(1);
	// Polygons are only hit-tested for tiles inside a viewer window.
	Mesh.ViewerWindows.Add(7, {FNavigationTileKey{2, 3, 0}, FNavigationTileKey{2, 3, 0}});
	FNavigationCursorTile& Tile = Mesh.Tiles.FindOrAdd({2, 3, 0});
	Tile.Polygons = UE::Navigation::Rewind::Tests::MakePolygons(1);
	Tile.Bounds = Tile.Polygons->Bounds;
	const TArray<uint64> Meshes = {1};
	const FNavigationHoverPixelScale PixelScale{};
	const FNavigationHoverHit Hit = SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 31, 2., PixelScale);
	TestEqual(TEXT("Viewport ray hits the recorded polygon"), Hit.NavDataId, uint64(1));
	TestEqual(TEXT("Detail triangles map back to their polygon"), Hit.PolygonIndex, 0);
	TestEqual(TEXT("Unrecorded space has no hit"), SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(500., 500., 100.), FVector(0., 0., -1.), 10., 31, 2., PixelScale).NavDataId, uint64(0));
	TestEqual(TEXT("Hidden polygons have no hit"), SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 0, 2., PixelScale).NavDataId, uint64(0));
	Tile.LastRebuilt = 3.;
	TestEqual(TEXT("A stale snapshot cannot be picked as a visible polygon"), SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 16, 2., PixelScale).NavDataId, uint64(0));
	const FNavigationHoverHit StaleBounds = SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 8, 2., PixelScale);
	TestTrue(TEXT("A stale snapshot retains only its visible rebuilt bounds"), StaleBounds.NavDataId == 1 && StaleBounds.PolygonIndex == INDEX_NONE);
	Tile.PolygonTime = 3.;
	TestEqual(TEXT("A replacement snapshot restores polygon picking"), SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 16, 2., PixelScale).PolygonIndex, 0);
	Tile.State = ENavigationTileState::Removed;
	TestEqual(TEXT("Removed tiles cannot expose retained polygon hits"), SNavigationViewportOverlay::HitTest(State, Meshes,
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 16, 2., PixelScale).NavDataId, uint64(0));
	Tile.State = ENavigationTileState::Rebuilt;
	const TSharedPtr<const FNavigationTilePolygons> RecordedPolygons = Tile.Polygons;
	const auto PickRebuiltTile = [&State, &Meshes, &PixelScale](double Hold)
	{
		return SNavigationViewportOverlay::HitTest(State, Meshes,
			FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 8, Hold, PixelScale).NavDataId;
	};
	for (int32 GeometryIndex = 0; GeometryIndex < 2; ++GeometryIndex)
	{
		Tile.Polygons = GeometryIndex == 0 ? RecordedPolygons : nullptr;
		Tile.LastRebuilt = 5.;
		TestEqual(TEXT("Future rebuilds do not make polygons or bounds pickable"), PickRebuiltTile(2.), uint64(0));
		TestEqual(TEXT("Zero hold cannot pick future rebuilds"), PickRebuiltTile(0.), uint64(0));
		Tile.LastRebuilt = 4.;
		TestEqual(TEXT("A rebuild at the cursor makes polygons or bounds pickable"), PickRebuiltTile(2.), uint64(1));
		TestEqual(TEXT("Zero hold disables picking at the rebuild time"), PickRebuiltTile(0.), uint64(0));
		Tile.LastRebuilt = 2.;
		TestEqual(TEXT("The exclusive hold boundary is not pickable"), PickRebuiltTile(2.), uint64(0));
	}

	FNavigationTilePolygons Polygons;
	const uint64 Ids[] = {1};
	const double Starts[] = {0.f, 0.f, 0.f};
	const double Ends[] = {1.f, 1.f, 1.f};
	const uint8 Areas[] = {5};
	const uint8 LinkFlags[] = {static_cast<uint8>(UE::Navigation::ENavigationTileLinkFlags::ValidEnd)};
	const uint8 EmptyString[] = {0};
	const uint8 Unterminated[] = {'A'};
	TestFalse(TEXT("A counted link endpoint with no typed data rejects the payload"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, TConstArrayView<double>(static_cast<const double*>(nullptr), 3), Ends, Areas, LinkFlags, EmptyString));
	TestFalse(TEXT("A counted packed string with no data rejects the payload"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, Starts, Ends, Areas, LinkFlags, TConstArrayView<uint8>(static_cast<const uint8*>(nullptr), 1)));
	TestFalse(TEXT("Unterminated packed strings reject the payload"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, Starts, Ends, Areas, LinkFlags, Unterminated));
	if (!TestTrue(TEXT("A lone NUL represents an empty owner"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, Starts, Ends, Areas, LinkFlags, EmptyString))
		|| !TestEqual(TEXT("The payload contains one link"), Polygons.Links.Num(), 1))
	{
		return false;
	}

	TestTrue(TEXT("Empty owner is retained without guessing"), Polygons.Links[0].OwnerPath.IsEmpty());
	TestTrue(TEXT("A one-way placed link keeps only its valid end"), !Polygons.Links[0].bBidirectional
		&& !Polygons.Links[0].bGenerated && !Polygons.Links[0].bValidStart && Polygons.Links[0].bValidEnd);
	const uint8 SegmentFlags[] = {static_cast<uint8>(UE::Navigation::ENavigationTileLinkFlags::Segment)};
	const double SecondaryStarts[] = {0.f, 10.f, 0.f};
	const double SecondaryEnds[] = {1.f, 11.f, 1.f};
	TestFalse(TEXT("A segment requires both secondary endpoints"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, Starts, Ends, Areas, SegmentFlags, EmptyString));
	if (TestTrue(TEXT("A segment decodes both endpoint pairs"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, Starts, Ends, Areas, SegmentFlags, EmptyString, SecondaryStarts, SecondaryEnds)))
	{
		TestTrue(TEXT("Segment width survives decoding"), Polygons.Links[0].bSegment
			&& Polygons.Links[0].SecondaryStart.Equals(FVector(0., 10., 0.))
			&& Polygons.Links[0].SecondaryEnd.Equals(FVector(1., 11., 1.)));
	}
	const uint8 UnknownFlags[] = {1 << 5};
	TestFalse(TEXT("Unknown link flags reject the payload"), FNavigationTilesAnalyzer::DecodeLinks(
		Polygons, Ids, Starts, Ends, Areas, UnknownFlags, EmptyString));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordedWorldGeometryTest,
	"System.Navigation.Insights.Rewind.State.RecordedWorldGeometryIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordedWorldGeometryTest::RunTest(const FString& Parameters)
{
	FNavigationEventReadModel Model;
	Model.SetWorldMetadata({1, TEXT("Native"), ENavigationRecordedWorldRole::Client});
	Model.SetWorldMetadata({2, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.SetWorldMetadata({3, TEXT("Client"), ENavigationRecordedWorldRole::Client});
	for (int32 MeshIndex = 0; MeshIndex < 2; ++MeshIndex)
	{
		const uint64 NavDataId = 701 + MeshIndex;
		Model.AddMesh({RewindDebugger::FObjectId(NavDataId), uint64(2 + MeshIndex), TEXT("RecordedMesh")});
		const TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>(
			*UE::Navigation::Rewind::Tests::MakePolygons(NavDataId));
		const FVector Offset(100. * MeshIndex, 0., 0.);
		Polygons->Bounds = Polygons->Bounds.ShiftBy(Offset);
		Polygons->FittedBounds = Polygons->FittedBounds.ShiftBy(Offset);
		Polygons->PayloadBytes = 1024 * (MeshIndex + 1);
		for (FVector& Vertex : Polygons->Vertices)
		{
			Vertex += Offset;
		}

		for (FVector& Center : Polygons->Centers)
		{
			Center += Offset;
		}

		FNavigationStateEvent Event;
		Event.NavDataId = NavDataId;
		Event.Time = 2.5;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.Bounds = Polygons->Bounds;
		Event.Polygons = Polygons;
		Model.AppendNavigationEvent(Event);
		Event.Kind = ENavigationRecordKind::ViewerWindow;
		Event.Polygons.Reset();
		Event.ViewerId = NavDataId + 100;
		Model.AppendNavigationEvent(Event);
	}

	const FNavigationNativeWorldObservation Native{1, ENavigationRecordedWorldRole::Client, true};
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	FNavigationCursorState State;
	Model.StateModel.ReadAt(3., 1., State);
	UNavigationRewindRenderingComponent* const Component = NewObject<UNavigationRewindRenderingComponent>();
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	Settings->OverlayOpacity = 0.25;
	Settings->bDrawOnlySelectedNavmesh = false;
	const FNavMeshSceneProxyData& Data = Component->GetProxyData();
	// Mesh 701 lies at X 0 to 10 and mesh 702 at X 100 to 110.
	const auto GetDrawnX = [&Data]()
	{
		return Data.MeshBuilders.Num() == 1 && !Data.MeshBuilders[0].Vertices.IsEmpty()
			? static_cast<double>(Data.MeshBuilders[0].Vertices[0].Position.X) : -1.;
	};
	Component->SetState(State, 0, Model.GetEligibleMeshIds(), *Settings);
	TestEqual(TEXT("Server fallback draws one world's polygons"), Data.MeshBuilders.Num(), 1);
	TestEqual(TEXT("Server fallback draws one world's viewer window"), Component->GetViewerWindowCount(), 1);
	TestTrue(TEXT("Drawn geometry comes from the server"), GetDrawnX() >= 0. && GetDrawnX() <= 10.);

	const FNavigationHoverPixelScale PixelScale{};
	const FNavigationHoverHit ServerHit = SNavigationViewportOverlay::HitTest(State, Model.GetEligibleMeshIds(),
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 16, 2., PixelScale);
	const FNavigationHoverHit ForeignHit = SNavigationViewportOverlay::HitTest(State, Model.GetEligibleMeshIds(),
		FVector(105., 5., 100.), FVector(0., 0., -1.), 10., 16, 2., PixelScale);
	TestEqual(TEXT("Hover sees the same server mesh"), ServerHit.NavDataId, uint64(701));
	TestEqual(TEXT("Hover rejects disjoint foreign geometry"), ForeignHit.NavDataId, uint64(0));
	uint64 Snapshots = 0;
	double KBPerSecond = 0.;
	Model.GetPolygonStatsAt(3., 0, Snapshots, KBPerSecond);
	TestEqual(TEXT("Polygon count uses the committed world"), Snapshots, uint64(1));
	TestEqual(TEXT("Polygon rate excludes the foreign payload"), KBPerSecond, 1.);
	Model.GetPolygonStatsAt(3.5, 0, Snapshots, KBPerSecond);
	TestEqual(TEXT("Polygon rate includes the exact one-second boundary"), KBPerSecond, 1.);
	Model.GetPolygonStatsAt(3.5001, 0, Snapshots, KBPerSecond);
	TestEqual(TEXT("Polygon rate excludes payloads older than one second"), KBPerSecond, 0.);
	TestEqual(TEXT("Old polygon payloads still count toward total snapshots"), Snapshots, uint64(1));
	Model.GetPolygonStatsAt(2.4999, 0, Snapshots, KBPerSecond);
	TestEqual(TEXT("Polygon rate excludes future payloads"), KBPerSecond, 0.);
	TestEqual(TEXT("Future polygon payloads do not count as snapshots"), Snapshots, uint64(0));
	Model.StateModel.FoldBefore(2.75);
	Model.GetPolygonStatsAt(3., 0, Snapshots, KBPerSecond);
	TestEqual(TEXT("Folded snapshots remain in the cumulative count"), Snapshots, uint64(1));
	TestEqual(TEXT("Folded bandwidth inside the last second is explicitly unavailable"), KBPerSecond, -1.);
	Model.GetPolygonStatsAt(4., 0, Snapshots, KBPerSecond);
	TestEqual(TEXT("Bandwidth is exact again outside the folded window"), KBPerSecond, 0.);
	Model.CommitWorldSelection(Model.GetSessionGeneration(), {3, ENavigationRecordedWorldRole::Client, true});
	Component->SetState(State, 0, Model.GetEligibleMeshIds(), *Settings);
	TestEqual(TEXT("Native world data replaces the fallback list"), Model.GetWorldSelection().WorldId, uint64(3));
	TestTrue(TEXT("Native world draws the other disjoint polygon"), GetDrawnX() >= 100. && GetDrawnX() <= 110.);

	TestEqual(TEXT("Hover now rejects the old fallback"), SNavigationViewportOverlay::HitTest(State, Model.GetEligibleMeshIds(),
		FVector(5., 5., 100.), FVector(0., 0., -1.), 10., 16, 2., PixelScale).NavDataId, uint64(0));
	Settings->Overlays = 0;
	Component->SetState(State, 0, Model.GetEligibleMeshIds(), *Settings);
	TestTrue(TEXT("Polygon off control still removes recorded geometry"), Data.MeshBuilders.IsEmpty());
	TestEqual(TEXT("Polygon off control still removes viewer windows"), Component->GetViewerWindowCount(), 0);
	Settings->Overlays = 16;
	Component->SetState(State, 0, Model.GetEligibleMeshIds(), *Settings);
	TestEqual(TEXT("Polygon on restores only the committed world"), Data.MeshBuilders.Num(), 1);
	const uint64 PreviousGeneration = Model.GetSessionGeneration();
	Model.Reset();
	TestFalse(TEXT("Old generation cannot commit after reset"), Model.CommitWorldSelection(PreviousGeneration, Native));
	Component->SetState(State, 0, Model.GetEligibleMeshIds(), *Settings);
	TestTrue(TEXT("The old cursor cannot draw without current eligible IDs"), Data.MeshBuilders.IsEmpty());
	TestEqual(TEXT("The old cursor cannot draw cached viewer windows"), Component->GetViewerWindowCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyRequestBoundTest,
	"System.Navigation.Insights.Rewind.State.DirtyRequestsStayBounded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyRequestBoundTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Bounded;
	FNavigationStateModel Full;
	const auto AppendBoth = [&Bounded, &Full](double Time, const FString& Row)
	{
		AppendRow(Bounded, 1, Time, *Row);
		AppendRow(Full, 1, Time, *Row);
	};
	for (int32 Column = 0; Column < 4; ++Column)
	{
		AppendBoth(0.5, FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=Rebuilt z_known=1 min_x=%d min_y=0 min_z=3 max_x=%d max_y=10 max_z=4"),
			Column, Column * 10, Column * 10 + 10));
	}

	for (int32 Step = 0; Step < 40; ++Step)
	{
		const double Time = 1. + Step * 0.5;
		const int32 Column = Step % 4;
		// Every fifth request has no exact tile list, so it matches tiles by the overlap of its bounds.
		AppendBoth(Time, Step % 5 == 4 ?
			FString::Printf(TEXT("Dirty: source=Wall%d tile_marks=4 min_x=0 min_y=0 min_z=3 max_x=40 max_y=10 max_z=4"), Step % 3) :
			FString::Printf(TEXT("Dirty: source=Wall%d tile_marks=1 marked_tiles=%d:0 min_x=%d min_y=0 min_z=3 max_x=%d max_y=10 max_z=4"),
				Step % 3, Column, Column * 10 + Step % 3, Column * 10 + 9));
		for (int32 RebuiltColumn = 0; RebuiltColumn < 4; ++RebuiltColumn)
		{
			AppendBoth(Time + 0.1, FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=Rebuilt z_known=1 build_ms=0 min_x=%d min_y=0 min_z=3 max_x=%d max_y=10 max_z=4"),
				RebuiltColumn, RebuiltColumn * 10, RebuiltColumn * 10 + 10));
		}
	}

	// One shared cut folds the dirty requests of a busy navmesh at the same time as every other store.
	Bounded.FoldBefore(15.);
	FNavigationCursorState CutState;
	Bounded.ReadAt(25., 1., CutState);
	int32 RetainedUnfinishedBeforeCut = 0;
	for (const FNavigationDirtyRequest& Request : CutState.Meshes.FindOrAdd(1).DirtyRequests)
	{
		if (Request.Time < 15.)
		{
			TestTrue(TEXT("Only unfinished requests before the cut stay unfolded"), Request.CompletedTime < 0.);
			++RetainedUnfinishedBeforeCut;
		}
	}
	TestEqual(TEXT("All five inexact requests before the cut preserve their unfinished spans"), RetainedUnfinishedBeforeCut, 5);
	for (const double Time : {15., 18.25, 25.})
	{
		FNavigationCursorState BoundedState;
		FNavigationCursorState FullState;
		Bounded.ReadAt(Time, 1., BoundedState);
		Full.ReadAt(Time, 1., FullState);
		const FNavigationCursorMesh& BoundedMesh = BoundedState.Meshes.FindOrAdd(1);
		const FNavigationCursorMesh& FullMesh = FullState.Meshes.FindOrAdd(1);
		TestFalse(FString::Printf(TEXT("Old requests are folded at %.2f"), Time), BoundedMesh.FoldedDirtySources.IsEmpty());
		const TArray<FNavigationDirtySourceSummary> BoundedSources = BoundedMesh.GetDirtySources();
		const TArray<FNavigationDirtySourceSummary> FullSources = FullMesh.GetDirtySources();
		if (!TestEqual(FString::Printf(TEXT("Source count matches at %.2f"), Time), BoundedSources.Num(), FullSources.Num()))
		{
			return false;
		}

		for (int32 Index = 0; Index < FullSources.Num(); ++Index)
		{
			const FNavigationDirtySourceSummary& Expected = FullSources[Index];
			const FNavigationDirtySourceSummary& Actual = BoundedSources[Index];
			const FString Label = FString::Printf(TEXT("%s at %.2f"), *Expected.Source, Time);
			TestEqual(TEXT("Sources keep the newest-first order: ") + Label, Actual.Source, Expected.Source);
			TestEqual(TEXT("Request totals match: ") + Label, Actual.Totals.Requests, Expected.Totals.Requests);
			TestEqual(TEXT("Newest time matches: ") + Label, Actual.Totals.LastTime, Expected.Totals.LastTime);
			TestEqual(TEXT("Newest bounds match: ") + Label, Actual.Totals.LastBounds, Expected.Totals.LastBounds);
			TestEqual(TEXT("Tile counts match: ") + Label, Actual.Tiles, Expected.Tiles);
		}

		for (int32 Column = 0; Column < 4; ++Column)
		{
			const FNavigationTileKey Tile{Column, 0, 0};
			const FBox TileBounds = FullMesh.Tiles.FindChecked(Tile).Bounds;
			const TArray<FNavigationDirtySourceSummary> BoundedTileSources = BoundedMesh.GetDirtySources(&Tile, TileBounds);
			const TArray<FNavigationDirtySourceSummary> FullTileSources = FullMesh.GetDirtySources(&Tile, TileBounds);
			if (!TestEqual(FString::Printf(TEXT("Tile %d source count matches at %.2f"), Column, Time),
				BoundedTileSources.Num(), FullTileSources.Num()))
			{
				return false;
			}

			for (int32 Index = 0; Index < FullTileSources.Num(); ++Index)
			{
				TestEqual(FString::Printf(TEXT("Tile %d requests of %s match at %.2f"), Column, *FullTileSources[Index].Source, Time),
					BoundedTileSources[Index].Totals.Requests, FullTileSources[Index].Totals.Requests);
				TestEqual(FString::Printf(TEXT("Tile %d newest time of %s matches at %.2f"), Column, *FullTileSources[Index].Source, Time),
					BoundedTileSources[Index].Totals.LastTime, FullTileSources[Index].Totals.LastTime);
			}
		}
	}

	FNavigationStateModel Cold;
	FNavigationStateModel Warm;
	for (FNavigationStateModel* Delayed : {&Cold, &Warm})
	{
		AppendRow(*Delayed, 1, 0.5, TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
		AppendRow(*Delayed, 1, 1., TEXT("Dirty: source=Delayed tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
		AppendRow(*Delayed, 1, 70., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 build_ms=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	}
	FNavigationCursorState DelayedState;
	Warm.ReadAt(70., 1., DelayedState);
	for (FNavigationStateModel* Delayed : {&Cold, &Warm})
	{
		Delayed->FoldBefore(60.);
		Delayed->ReadAt(60., 1., DelayedState);
		const TArray<FNavigationDirtySourceSummary> Pending = DelayedState.Meshes[1].GetDirtySources();
		if (TestEqual(TEXT("A pending source survives the history cut"), Pending.Num(), 1))
		{
			TestEqual(TEXT("The history cut does not expose a future completion"), Pending[0].Totals.LastCompletedTime, -1.);
		}
		Delayed->ReadAt(80., 1., DelayedState);
		const TArray<FNavigationDirtySourceSummary> Completed = DelayedState.Meshes[1].GetDirtySources();
		if (TestEqual(TEXT("Cold and warm replay retain the delayed source"), Completed.Num(), 1))
		{
			TestEqual(TEXT("A completion after the cut reaches the retained request"), Completed[0].Totals.LastCompletedTime, 70.);
			TestEqual(TEXT("The delayed request is counted once"), Completed[0].Totals.Requests, 1);
		}
		Delayed->FoldBefore(75.);
		Delayed->ReadAt(80., 1., DelayedState);
		TestTrue(TEXT("A completed old request can subsequently fold"), DelayedState.Meshes[1].DirtyRequests.IsEmpty());
		const TArray<FNavigationDirtySourceSummary> Folded = DelayedState.Meshes[1].GetDirtySources();
		if (TestEqual(TEXT("Folding retains the completed source"), Folded.Num(), 1))
		{
			TestEqual(TEXT("Folded completion keeps its time"), Folded[0].Totals.LastCompletedTime, 70.);
			TestEqual(TEXT("Folding does not double count"), Folded[0].Totals.Requests, 1);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationKeyframeThinningTest,
	"System.Navigation.Insights.Rewind.State.KeyframesThinAcrossHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationKeyframeThinningTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	for (int32 Step = 1; Step <= 600; ++Step)
	{
		AppendRow(Model, 1, Step, TEXT("Dirty: source=Wall"));
	}

	FNavigationCursorState State;
	int32 MaxKeyframes = 0;
	for (int32 Step = 1; Step <= 600; ++Step)
	{
		Model.ReadAt(Step, 1., State);
		MaxKeyframes = FMath::Max(MaxKeyframes, Model.GetKeyframeCount());
	}

	TestTrue(TEXT("Full keyframe slots never exceed 128"), MaxKeyframes <= 128);
	TestTrue(TEXT("Thinning keeps keyframes spread over the history"), Model.GetKeyframeCount() >= 64);
	Model.ReadAt(300., 1., State);
	TestTrue(TEXT("A seek back replays from a thinned keyframe"), Model.GetLastReplayCount() < 300);
	const int32 BeforeCut = Model.GetKeyframeCount();
	Model.FoldBefore(500.);
	TestTrue(TEXT("The cut drops keyframes older than it"), Model.GetKeyframeCount() < BeforeCut);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFocusTargetTest,
	"System.Navigation.Insights.Rewind.State.FocusTargetsAndTileHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFocusTargetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=-1"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Door tile_marks=1 marked_tiles=0:0 min_x=1 min_y=1 min_z=3 max_x=9 max_y=9 max_z=4"));
	AppendRow(Model, 1, 2.5, TEXT("Dirty: source=Crate tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=5 max_y=5 max_z=4"));
	AppendRow(Model, 1, 3., TEXT("Dirty: source=Door tile_marks=1 marked_tiles=0:0 min_x=2 min_y=2 min_z=3 max_x=8 max_y=8 max_z=4"));
	AppendRow(Model, 1, 4., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=14"));
	AppendRow(Model, 1, 5., TEXT("Dirty: source=Crate tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=5 max_y=5 max_z=4"));
	AppendRow(Model, 1, 6., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=6"));
	AppendRow(Model, 1, 2.6, TEXT("Issue: id=1 active=1 rule=SlowTile tile_x=0 tile_y=0 message=\"Tile update waited\""));
	AppendRow(Model, 1, 2.7, TEXT("Issue: id=2 active=1 rule=PersistentSource source=Door message=\"Door keeps dirtying\""));
	AppendRow(Model, 1, 2.8, TEXT("Issue: id=3 active=1 rule=GrowingQueue message=\"Queue grows\""));

	FNavigationCursorState State;
	Model.ReadAt(3.5, 1., State);
	const FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(1);
	const TArray<FNavigationDirtySourceSummary> Sources = Mesh.GetDirtySources();
	if (!TestEqual(TEXT("Both sources are listed"), Sources.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("The newest source comes first"), Sources[0].Source, FString(TEXT("Door")));
	TestEqual(TEXT("Focus goes to the source's newest request"), Sources[0].Totals.LastTime, 3.);
	TestEqual(TEXT("Focus fits the marked tile to the requested bounds"), Sources[0].Totals.LastBounds,
		FBox(FVector(2., 2., 3.), FVector(8., 8., 4.)));
	TestEqual(TEXT("A grouped source counts every request"), Sources[0].Totals.Requests, 2);
	TestEqual(TEXT("An issue tile decodes"), Mesh.IssueDetails.FindChecked(TEXT("1")).Tile, TOptional<FIntPoint>(FIntPoint(0, 0)));
	TestFalse(TEXT("An issue without a tile has none"), Mesh.IssueDetails.FindChecked(TEXT("2")).Tile.IsSet());
	TestEqual(TEXT("A tile issue focuses its tile column"), Mesh.GetIssueBounds(Mesh.IssueDetails.FindChecked(TEXT("1"))),
		FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)));
	TestEqual(TEXT("A source issue focuses the source's newest request before the issue"),
		Mesh.GetIssueBounds(Mesh.IssueDetails.FindChecked(TEXT("2"))), FBox(FVector(1., 1., 3.), FVector(9., 9., 4.)));
	TestFalse(TEXT("An issue without tile or source focuses only its time"),
		Mesh.GetIssueBounds(Mesh.IssueDetails.FindChecked(TEXT("3"))).IsValid != 0);
	TestEqual(TEXT("Recorded rules get plain titles"), FNavigationStateModel::GetIssueTitle(TEXT("SlowTile")), FString(TEXT("Slow tile update")));
	TestEqual(TEXT("Unknown rules keep their name"), FNavigationStateModel::GetIssueTitle(TEXT("NewRule")), FString(TEXT("NewRule")));
	const FNavigationTileKey TileKey{0, 0, 0};
	TestEqual(TEXT("The tile filter keeps only sources that marked the tile"),
		Mesh.GetDirtySources(&TileKey, FBox(FVector(0., 0., 3.), FVector(10., 10., 4.))).Num(), 2);

	Model.ReadAt(6.5, 1., State);
	const FNavigationCursorTile& Tile = State.Meshes.FindChecked(1).Tiles.FindChecked(TileKey);
	TestEqual(TEXT("Only measured rebuilds count"), Tile.Rebuilds, 2);
	TestEqual(TEXT("Build time totals add up"), Tile.TotalBuildMilliseconds, 20.);
	TestEqual(TEXT("The slowest build is kept"), Tile.MaxBuildMilliseconds, 14.);
	TestEqual(TEXT("Recent builds are oldest first"), Tile.RecentBuildMilliseconds, TArray<double>({14., 6.}));
	TestEqual(TEXT("The wait runs from the first dirty mark to the rebuild"), Tile.LastWait, 1.);
	Model.ReadAt(4.5, 1., State);
	TestEqual(TEXT("The first wait starts at the oldest pending mark"), State.Meshes.FindChecked(1).Tiles.FindChecked(TileKey).LastWait, 2.);
	FNavigationCursorMesh FocusMesh;
	FNavigationDirtyRequest Pending;
	Pending.Source = TEXT("Door");
	Pending.Time = 1.;
	Pending.Bounds = FBox(FVector(0.), FVector(10.));
	FocusMesh.DirtyRequests.Add(Pending);
	FNavigationFoldedDirtySource& Folded = FocusMesh.FoldedDirtySources.FindOrAdd(Pending.Source);
	Folded.Totals.LastTime = 2.;
	Folded.Totals.LastBounds = FBox(FVector(20.), FVector(30.));
	FNavigationActiveIssue Issue;
	Issue.Source = Pending.Source;
	Issue.Time = 4.;
	TestEqual(TEXT("A newer folded request wins over an older unfinished request"),
		FocusMesh.GetIssueBounds(Issue), Folded.Totals.LastBounds);
	Issue.Time = 1.5;
	TestEqual(TEXT("Issue focus excludes a folded request after the issue"),
		FocusMesh.GetIssueBounds(Issue), Pending.Bounds);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventFocusTest,
	"System.Navigation.Insights.Rewind.Details.EventRowFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventFocusTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const TCHAR* const TileRow = TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=5");
	const TCHAR* const DirtyRow = TEXT("Dirty: source=Door tile_marks=1 marked_tiles=0:0 min_x=2 min_y=2 min_z=3 max_x=8 max_y=8 max_z=4");
	const TCHAR* const IssueRow = TEXT("Issue: id=1 active=1 rule=SlowTile tile_x=0 tile_y=0 message=\"Tile update waited\"");
	const TCHAR* const SourceIssueRow = TEXT("Issue: id=2 active=1 rule=PersistentSource source=Door message=\"Door keeps dirtying\"");
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TileRow);
	AppendRow(Model, 1, 2., DirtyRow);
	AppendRow(Model, 1, 2.5, IssueRow);
	AppendRow(Model, 1, 2.6, SourceIssueRow);
	FNavigationCursorState State;
	Model.ReadAt(3., 1., State);

	const auto MakeRow = [](ENavigationRecordKind Kind, double Time, const TCHAR* Message)
	{
		FNavigationEventRow Row;
		Row.ObjectId = RewindDebugger::FObjectId(1);
		Row.RecordingTime = Time;
		Row.Message = Message;
		Row.Kind = Kind;
		return Row;
	};
	const FNavigationTileKey TileKey{0, 0, 0};
	const FBox TileBounds = State.Meshes.FindChecked(1).GetTileFocusBounds(FIntPoint(0, 0));

	const FNavigationEventFocus Tile = SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Tiles, 1., TileRow), State);
	TestTrue(TEXT("A tile row pins its tile"), Tile.bTile && Tile.Tile == TileKey && Tile.NavDataId == 1);
	TestEqual(TEXT("A tile row moves the camera to the tile"), Tile.Bounds, TileBounds);

	const FNavigationEventFocus Dirty = SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Dirty, 2., DirtyRow), State);
	TestTrue(TEXT("A dirty row pins its first marked tile"), Dirty.bTile && Dirty.Tile == TileKey);
	TestEqual(TEXT("A dirty row moves the camera to the request's focus bounds"), Dirty.Bounds,
		State.Meshes.FindChecked(1).GetRequestFocusBounds(State.Meshes.FindChecked(1).DirtyRequests[0]));
	FNavigationCursorState SameTimeState = State;
	FNavigationDirtyRequest OtherRequest = SameTimeState.Meshes.FindChecked(1).DirtyRequests[0];
	OtherRequest.Bounds = FBox(FVector(1000., 1000., 3.), FVector(1100., 1100., 4.));
	OtherRequest.SetMarkedTiles({FIntPoint(100, 100)});
	SameTimeState.Meshes.FindChecked(1).DirtyRequests.Add(OtherRequest);
	TestEqual(TEXT("A same-source request at the same timestamp cannot replace the clicked request's focus"),
		SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Dirty, 2., DirtyRow), SameTimeState).Bounds, Dirty.Bounds);
	FNavigationDirtyRequest& Continued = SameTimeState.Meshes.FindChecked(1).DirtyRequests[0];
	Continued.Sequence = 42;
	Continued.AppendMarkedTiles({FIntPoint(1, 0)});
	const FString ContinuedRow = TEXT("Dirty: sequence=42 source=Door tile_marks=2 marked_tiles=0:0 min_x=2 min_y=2 min_z=3 max_x=8 max_y=8 max_z=4");
	TestEqual(TEXT("Request identity survives coordinates added by a continuation"),
		SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Dirty, 2., *ContinuedRow), SameTimeState).Bounds,
		SameTimeState.Meshes.FindChecked(1).GetRequestFocusBounds(Continued));
	SameTimeState.Meshes.FindChecked(1).Tiles.Remove(TileKey);
	const FNavigationTileKey ContinuedTile{1, 0, 0};
	SameTimeState.Meshes.FindChecked(1).Tiles.Add(ContinuedTile);
	const FNavigationEventFocus ContinuedFocus = SNavigationDetails::GetEventFocus(
		MakeRow(ENavigationRecordKind::Dirty, 2., *ContinuedRow), SameTimeState);
	TestTrue(TEXT("A retained continuation pins a tile absent from the clicked row"),
		ContinuedFocus.bTile && ContinuedFocus.Tile == ContinuedTile);

	const FNavigationEventFocus Issue = SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Issue, 2.5, IssueRow), State);
	TestTrue(TEXT("An issue row pins the issue's tile"), Issue.bTile && Issue.Tile == TileKey);
	TestEqual(TEXT("An issue row moves the camera to the tile"), Issue.Bounds, TileBounds);

	const FNavigationEventFocus SourceIssue = SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Issue, 2.6, SourceIssueRow), State);
	TestFalse(TEXT("An issue row without a tile pins nothing"), SourceIssue.bTile);
	TestEqual(TEXT("An issue row without a tile focuses its source request"), SourceIssue.Bounds, Dirty.Bounds);
	const TCHAR* const MissingTileIssueRow = TEXT("Issue: id=3 active=1 rule=SlowTile source=Door tile_x=9 tile_y=9");
	const FNavigationEventFocus MissingTileIssue = SNavigationDetails::GetEventFocus(
		MakeRow(ENavigationRecordKind::Issue, 2.7, MissingTileIssueRow), State);
	TestFalse(TEXT("An issue row with a missing tile pins nothing"), MissingTileIssue.bTile);
	TestEqual(TEXT("An issue row with a missing tile focuses its source request"), MissingTileIssue.Bounds, Dirty.Bounds);
	AppendRow(Model, 1, 2.8, TEXT("Dirty: source=Door tile_marks=0 min_x=20 min_y=20 min_z=3 max_x=28 max_y=28 max_z=4"));
	Model.ReadAt(3., 1., State);
	TestEqual(TEXT("Issue focus ignores requests newer than the issue"),
		SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Issue, 2.6, SourceIssueRow), State).Bounds,
		Dirty.Bounds);
	const TCHAR* const UnknownSourceIssueRow = TEXT("Issue: id=4 active=1 rule=PersistentSource source=Unknown");
	TestFalse(TEXT("An issue without a tile or source request leaves the camera unchanged"),
		SNavigationDetails::GetEventFocus(
			MakeRow(ENavigationRecordKind::Issue, 2.9, UnknownSourceIssueRow), State).Bounds.IsValid != 0);

	TestFalse(TEXT("A divider row pins nothing"),
		SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Baseline, 1., TEXT("Baseline: state=Begin")), State).bTile);
	FNavigationCursorState Early;
	Model.ReadAt(0.5, 1., Early);
	TestFalse(TEXT("A row of a mesh not yet recorded pins nothing"),
		SNavigationDetails::GetEventFocus(MakeRow(ENavigationRecordKind::Tiles, 1., TileRow), Early).bTile);

	FNavigationPinRequest Request;
	FNavigationEventReadModel ReadModel;
	ReadModel.RequestPin(1, TileKey);
	Request = ReadModel.PinRequest;
	TestEqual(TEXT("A pin request gets a new id"), Request.Id, uint64(1));
	TestTrue(TEXT("The request names the tile"), Request.NavDataId == 1 && Request.Tile == TileKey);
	ReadModel.RequestPin(1, TileKey);
	TestEqual(TEXT("Every request gets a newer id"), ReadModel.PinRequest.Id, uint64(2));
	FNavigationCursorMesh& MissingLayer = State.Meshes.FindChecked(1);
	FNavigationCursorTile OtherLayer = MissingLayer.Tiles.FindChecked(TileKey);
	MissingLayer.Tiles.Remove(TileKey);
	MissingLayer.Tiles.Add({0, 0, 1}, MoveTemp(OtherLayer));
	for (const ENavigationRecordKind Kind : {ENavigationRecordKind::Tiles, ENavigationRecordKind::Polygons})
	{
		FNavigationEventRow MissingRow = MakeRow(Kind, 1., Kind == ENavigationRecordKind::Tiles ? TileRow : TEXT(""));
		MissingRow.Tile = TileKey;
		const FNavigationEventFocus Missing = SNavigationDetails::GetEventFocus(MissingRow, State);
		TestFalse(TEXT("A missing exact layer never pins another layer in the column"), Missing.bTile);
		TestTrue(TEXT("A missing exact layer keeps the named tile"), Missing.Tile == TileKey);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFocusBoundsTest,
	"System.Navigation.Insights.Rewind.State.FocusBoundsFitPolygons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFocusBoundsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const auto AppendTile = [](FNavigationStateModel& Model, const FNavigationTileKey& Key, const FBox& Bounds, const FBox& Fitted)
	{
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.NavDataId = 1;
		Event.Tile = Key;
		Event.Time = 1.;
		Event.Bounds = Bounds;
		if (Fitted.IsValid)
		{
			FNavigationTilePolygons Polygons;
			Polygons.FittedBounds = Fitted;
			Event.Polygons = MakeShared<const FNavigationTilePolygons>(MoveTemp(Polygons));
		}
		Model.Append(MoveTemp(Event));
	};

	// Recorded tile bounds span the whole navigation height, while the polygons lie between 3 and 4.
	FNavigationStateModel Model;
	AppendTile(Model, {0, 0, 0}, FBox(FVector(0., 0., -1000.), FVector(10., 10., 1000.)), FBox(FVector(1., 1., 3.), FVector(9., 9., 4.)));
	AppendTile(Model, {1, 0, 0}, FBox(FVector(10., 0., -1000.), FVector(20., 10., 1000.)), FBox(ForceInit));
	AppendTile(Model, {8, 0, MAX_int32}, FBox(FVector(80., 0., 3.), FVector(90., 10., 4.)), FBox(ForceInit));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Wall tile_marks=1 marked_tiles=0:0 min_x=-500 min_y=-500 min_z=-500 max_x=500 max_y=500 max_z=500"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Capped tile_marks=40 min_x=-500 min_y=-500 min_z=-500 max_x=500 max_y=500 max_z=500"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Outside tile_marks=1 marked_tiles=0:0 min_x=100 min_y=100 min_z=-500 max_x=200 max_y=200 max_z=500"));
	FNavigationCursorState State;
	Model.ReadAt(3., 1., State);
	const FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(1);
	TestEqual(TEXT("A tile with polygons focuses the tile at the polygon height"), Mesh.GetTileFocusBounds(FIntPoint(0, 0)),
		FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)));
	TestEqual(TEXT("A tile without polygons uses the navmesh polygon height"), Mesh.GetTileFocusBounds(FIntPoint(1, 0)),
		FBox(FVector(10., 0., 3.), FVector(20., 10., 4.)));
	TestFalse(TEXT("An unrecorded tile has nothing to focus"), Mesh.GetTileFocusBounds(FIntPoint(5, 5)).IsValid != 0);
	TestTrue(TEXT("Sparse maximum layer focus visits recorded entries without scanning layer numbers"),
		Mesh.GetTileFocusBounds(FIntPoint(8, 0)).IsValid != 0);
	FNavigationCursorMesh WaitingMesh;
	WaitingMesh.Tiles.FindOrAdd({8, 0, MAX_int32}).State = ENavigationTileState::Queued;
	FNavigationDirtyRequest WaitingRequest;
	WaitingRequest.TileMarks = 1;
	WaitingRequest.SetMarkedTiles({FIntPoint(8, 0)});
	TestEqual(TEXT("Sparse maximum layer waiting counts columns without overflow"), WaitingMesh.CountWaitingTiles(WaitingRequest), 1);

	const TArray<FNavigationDirtySourceSummary> Sources = Mesh.GetDirtySources();
	const auto FindBounds = [&Sources](const TCHAR* Name)
	{
		const FNavigationDirtySourceSummary* const Source = Sources.FindByPredicate([Name](const FNavigationDirtySourceSummary& Summary)
		{
			return Summary.Source == Name;
		});
		return Source ? Source->Totals.LastBounds : FBox(ForceInit);
	};
	TestEqual(TEXT("A large request is clamped to the tiles it marked"), FindBounds(TEXT("Wall")),
		FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)));
	TestEqual(TEXT("A request without its tile list focuses the recorded tile nearest its center"), FindBounds(TEXT("Capped")),
		FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)));
	TestEqual(TEXT("A request beside its marked tiles focuses the tiles"), FindBounds(TEXT("Outside")),
		FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)));
	AppendRow(Model, 1, 2.5, TEXT("Dirty: source=Rebuild tile_marks=2 marked_tiles=\"0:0,1:0\" min_x=12 min_y=-500 min_z=-500 max_x=20 max_y=500 max_z=500"));
	Model.ReadAt(3., 1., State);
	const TArray<FNavigationDirtySourceSummary> Wide = State.Meshes.FindChecked(1).GetDirtySources();
	const FNavigationDirtySourceSummary* const Rebuild = Wide.FindByPredicate([](const FNavigationDirtySourceSummary& Summary)
	{
		return Summary.Source == TEXT("Rebuild");
	});
	TestTrue(TEXT("A request over several tiles focuses one tile, the one nearest its center"),
		Rebuild && Rebuild->Totals.LastBounds == FBox(FVector(12., 0., 3.), FVector(20., 10., 4.)));

	AppendRow(Model, 1, 4., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=30 max_x=10 max_y=10 max_z=40 build_ms=-1"));
	Model.ReadAt(5., 1., State);
	const FNavigationCursorMesh& RebuiltMesh = State.Meshes.FindChecked(1);
	TestEqual(TEXT("A rebuilt tile rejects an older polygon height for focus"),
		RebuiltMesh.GetTileFocusBounds(FIntPoint(0, 0)), FBox(FVector(0., 0., 30.), FVector(10., 10., 40.)));
	TestEqual(TEXT("Navmesh-wide focus excludes polygon heights older than a rebuild"),
		RebuiltMesh.GetTileFocusBounds(FIntPoint(1, 0)), FBox(FVector(10., 0., -1000.), FVector(20., 10., 1000.)));

	// Without polygons, the recorded tile height is the last fallback; the recorded grid places the tile in XY.
	FNavigationStateModel Grid;
	AppendRow(Grid, 1, 0.5, TEXT("Info: recast_origin_x=0 recast_origin_y=0 recast_origin_z=0 tile_size=100"));
	AppendTile(Grid, {0, 0, 0}, FBox(FVector(-120., -120., -50.), FVector(10., 10., 50.)), FBox(ForceInit));
	Grid.ReadAt(3., 1., State);
	TestEqual(TEXT("The grid gives the tile XY and the recorded bounds its height"),
		State.Meshes.FindChecked(1).GetTileFocusBounds(FIntPoint(0, 0)), FBox(FVector(-100., -100., -50.), FVector(0., 0., 50.)));
	FNavigationStateModel Layerless;
	const FBox LayerlessBounds(FVector(200., 300., 10.), FVector(250., 350., 20.));
	AppendRow(Layerless, 1, 1., TEXT("Tiles: x=2 y=3 layer=-1 state=Running z_known=1 min_x=200 min_y=300 min_z=10 max_x=250 max_y=350 max_z=20"));
	Layerless.ReadAt(3., 1., State);
	TestEqual(TEXT("A layerless tile focuses its recorded bounds without polygons"),
		State.Meshes.FindChecked(1).GetTileFocusBounds(FIntPoint(2, 3)), LayerlessBounds);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCursorFilterTest,
	"System.Navigation.Insights.Rewind.State.CursorFiltersAndRequestProgress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCursorFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	TestEqual(TEXT("A past time reads as an age"), FNavigationStateModel::FormatTimeFromCursor(10., 7.5), FString(TEXT("2.5 s ago")));
	TestEqual(TEXT("A time after the cursor reads as a wait, with no double minus"),
		FNavigationStateModel::FormatTimeFromCursor(10., 35.19), FString(TEXT("in 25.2 s")));
	TestEqual(TEXT("A time that rounds to the cursor uses the shared age style"), FNavigationStateModel::FormatTimeFromCursor(10., 10.004),
		FString(TEXT("0.0 s ago")));
	TestEqual(TEXT("A time at the cursor uses the shared age style"),
		FNavigationStateModel::FormatTimeFromCursor(10., 10.), FString(TEXT("0.0 s ago")));

	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=-1"));
	AppendRow(Model, 1, 1., TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=-1"));
	AppendRow(Model, 1, 2., TEXT("Dirty: source=Wall tile_marks=2 marked_tiles=\"0:0,1:0\" min_x=0 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
	AppendRow(Model, 1, 2.1, TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 2.1, TEXT("Tiles: x=1 y=0 layer=0 state=Queued z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4"));
	AppendRow(Model, 1, 2.5, TEXT("Issue: id=1 active=1 rule=SlowTile tile_x=0 tile_y=0 message=\"Tile update waited\""));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=1 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4 build_ms=5"));
	AppendRow(Model, 1, 4., TEXT("Tiles: x=1 y=0 layer=0 state=Rebuilt z_known=1 min_x=10 min_y=0 min_z=3 max_x=20 max_y=10 max_z=4 build_ms=5"));
	AppendRow(Model, 1, 5., TEXT("Dirty: source=Door tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	AppendRow(Model, 1, 6., TEXT("Issue: id=2 active=1 rule=GrowingQueue message=\"Queue grows\""));

	FNavigationCursorState State;
	Model.ReadAt(3.5, 1., State);
	TArray<FNavigationDirtySourceSummary> Sources = State.Meshes.FindChecked(1).GetDirtySources();
	if (TestEqual(TEXT("One source dirtied before the cursor"), Sources.Num(), 1))
	{
		TestEqual(TEXT("The request marked two tiles"), Sources[0].Totals.LastTiles, 2);
		TestEqual(TEXT("One tile still waits, so one of two is rebuilt"), Sources[0].Totals.LastWaitingTiles, 1);
	}
	Model.ReadAt(4.5, 1., State);
	Sources = State.Meshes.FindChecked(1).GetDirtySources();
	if (TestEqual(TEXT("The source is still listed after its rebuild"), Sources.Num(), 1))
	{
		TestEqual(TEXT("No tile waits, so the request is rebuilt"), Sources[0].Totals.LastWaitingTiles, 0);
	}

	Model.ReadAt(6.5, 1., State);
	const FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(1);
	TestEqual(TEXT("Every request up to the cursor counts"), Mesh.GetDirtySources().Num(), 2);
	Sources = Mesh.GetDirtySources(nullptr, FBox(ForceInit), 4.5);
	if (TestEqual(TEXT("Requests after the time limit are left out"), Sources.Num(), 1))
	{
		TestEqual(TEXT("The source from before the limit stays"), Sources[0].Source, FString(TEXT("Wall")));
	}
	TestEqual(TEXT("Only issues raised by the time count"), Mesh.CountAt(3., 2.).Issues, 1);
	TestEqual(TEXT("Every raised issue counts at the cursor"), Mesh.CountAt(6.5, 2.).Issues, 2);

	AppendRow(Model, 2, 7., TEXT("Tiles: x=0 y=0 layer=-1 state=Queued z_known=0 min_x=0 min_y=0 min_z=0 max_x=10 max_y=10 max_z=0"));
	AppendRow(Model, 2, 7.1, TEXT("Dirty: source=Crate tile_marks=1 marked_tiles=0:0 min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"));
	Model.ReadAt(7.5, 1., State);
	Sources = State.Meshes.FindChecked(2).GetDirtySources();
	if (TestEqual(TEXT("The crate request is listed"), Sources.Num(), 1))
	{
		TestEqual(TEXT("A tile queued before it has a layer still waits"), Sources[0].Totals.LastWaitingTiles, 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDetailsRowIdentityTest,
	"System.Navigation.Insights.Rewind.Details.RowsKeepIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDetailsRowIdentityTest::RunTest(const FString& Parameters)
{
	const auto MakeSource = [](const TCHAR* Name, int32 Requests, double LastTime)
	{
		FNavigationDirtySourceSummary Source;
		Source.Source = Name;
		Source.SourcePath = FString(TEXT("/Game/Map.Map:PersistentLevel.")) + Name;
		Source.Totals.Requests = Requests;
		Source.Totals.LastTime = LastTime;
		return Source;
	};
	TArray<TSharedPtr<FNavigationDirtySourceSummary>> Rows;
	TMap<FString, FNavigationDirtySourceSummary> Sources;
	Sources.Add(TEXT("Door"), MakeSource(TEXT("Door"), 1, 1.));
	Sources.Add(TEXT("Crate"), MakeSource(TEXT("Crate"), 1, 2.));
	SNavigationDetails::UpdateSourceRows(Rows, MoveTemp(Sources));
	if (!TestEqual(TEXT("Each source gets a row"), Rows.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("Rows are newest first"), Rows[0]->Source, FString(TEXT("Crate")));
	const TSharedPtr<FNavigationDirtySourceSummary> DoorRow = Rows[1];

	Sources.Reset();
	Sources.Add(TEXT("Door"), MakeSource(TEXT("Door"), 2, 3.));
	Sources.Add(TEXT("Crate"), MakeSource(TEXT("Crate"), 1, 2.));
	SNavigationDetails::UpdateSourceRows(Rows, MoveTemp(Sources));
	TestTrue(TEXT("A source keeps its row across revisions"), Rows.Num() == 2 && Rows[0] == DoorRow);
	TestEqual(TEXT("The kept row shows the new totals"), DoorRow->Totals.Requests, 2);

	Sources.Reset();
	FNavigationDirtySourceSummary Moved = MakeSource(TEXT("Door"), 3, 4.);
	Moved.SourcePath = TEXT("/Game/Map.Map:PersistentLevel.OtherDoor");
	Sources.Add(TEXT("Door"), MoveTemp(Moved));
	SNavigationDetails::UpdateSourceRows(Rows, MoveTemp(Sources));
	TestTrue(TEXT("A source whose path changed gets a new row"), Rows.Num() == 1 && Rows[0] != DoorRow);

	const auto MakeRows = []()
	{
		const auto MakeRow = [](double Time, const TCHAR* Message)
		{
			TSharedPtr<FNavigationEventRow> Row = MakeShared<FNavigationEventRow>();
			Row->RecordingTime = Time;
			Row->Message = Message;
			Row->Kind = FNavigationStateModel::GetKind(Message);
			return Row;
		};
		return TArray<TSharedPtr<FNavigationEventRow>>({MakeRow(5., TEXT("Baseline: state=Begin")),
			MakeRow(6., TEXT("Dirty: source=Door min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1"))});
	};
	TArray<TSharedPtr<FNavigationEventRow>> Dividers;
	TArray<TSharedPtr<FNavigationEventRow>> Events = MakeRows();
	SNavigationDetails::AddDividers(Events, 3., 0);
	SNavigationDetails::KeepDividers(Events, Dividers);
	TestEqual(TEXT("The recording start and the folded marker are kept"), Dividers.Num(), 2);
	const TArray<TSharedPtr<FNavigationEventRow>> First = Events;
	Events = MakeRows();
	SNavigationDetails::AddDividers(Events, 3., 0);
	SNavigationDetails::KeepDividers(Events, Dividers);
	TestTrue(TEXT("Dividers keep their rows across refreshes"), Events.Num() == 3 && First.Num() == 3
		&& Events[1] == First[1] && Events[2] == First[2]);
	Events = MakeRows();
	SNavigationDetails::AddDividers(Events, 3., 0);
	for (const TSharedPtr<FNavigationEventRow>& Event : Events)
	{
		Event->SessionGeneration = 2;
	}
	SNavigationDetails::KeepDividers(Events, Dividers);
	TestTrue(TEXT("Equal dividers from a new session keep the current generation"),
		Events[1] != First[1] && Events[1]->SessionGeneration == 2 && Events[2]->SessionGeneration == 2);
	Dividers.Reset();
	Dividers.Add(First[1]);
	Dividers.Add(First[2]);
	Events = MakeRows();
	SNavigationDetails::AddDividers(Events, 4., 0);
	SNavigationDetails::KeepDividers(Events, Dividers);
	TestTrue(TEXT("A moved folded marker gets a new row"), Events.Num() == 3 && Events[2] != First[2] && Events[1] == First[1]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCardLayoutTest,
	"System.Navigation.Insights.Rewind.Overlay.CardListsAndCrosshair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCardLayoutTest::RunTest(const FString& Parameters)
{
	const FIntPoint Size(1920, 1080);
	const FIntPoint Mouse(100, 200);
	const FNavigationHoverPointer Crosshair = SNavigationViewportOverlay::GetHoverPointer(true, false, Size, Mouse);
	TestTrue(TEXT("A captured, hidden cursor uses the crosshair"), Crosshair.bCrosshair);
	TestEqual(TEXT("The crosshair is the viewport center"), Crosshair.Position, FVector2D(960., 540.));
	const FNavigationHoverPointer Visible = SNavigationViewportOverlay::GetHoverPointer(true, true, Size, Mouse);
	TestFalse(TEXT("A visible cursor keeps mouse hover"), Visible.bCrosshair);
	TestEqual(TEXT("A visible cursor hovers at the mouse"), Visible.Position, FVector2D(100., 200.));
	TestFalse(TEXT("Without capture the mouse is used"), SNavigationViewportOverlay::GetHoverPointer(false, false, Size, Mouse).bCrosshair);
	TestTrue(TEXT("A stationary press remains a pin click"),
		SNavigationViewportOverlay::IsPinClick(FVector2D(100., 200.), FVector2D(100., 200.)));
	TestTrue(TEXT("Four screen pixels remain a pin click"),
		SNavigationViewportOverlay::IsPinClick(FVector2D(100., 200.), FVector2D(104., 200.)));
	TestFalse(TEXT("Movement beyond four screen pixels is a drag"),
		SNavigationViewportOverlay::IsPinClick(FVector2D(100., 200.), FVector2D(104.01, 200.)));
	TestFalse(TEXT("Diagonal movement uses distance rather than per-axis limits"),
		SNavigationViewportOverlay::IsPinClick(FVector2D(100., 200.), FVector2D(103., 203.)));

	class FSelectionTrack final : public RewindDebugger::FRewindDebuggerTrack
	{
	public:
		FSelectionTrack(uint64 InObjectId, FName InName) : ObjectId(InObjectId), Name(InName)
		{
		}

	private:
		virtual uint64 GetObjectIdInternal() const override
		{
			return ObjectId;
		}
		virtual FName GetNameInternal() const override
		{
			return Name;
		}
		uint64 ObjectId;
		FName Name;
	};
	FNavigationEventReadModel SelectionModel;
	SelectionModel.AddMesh({RewindDebugger::FObjectId(1), 10, TEXT("Navmesh")});
	SelectionModel.SelectedObjectId = RewindDebugger::FObjectId(1);
	for (const FName Name : {FName("Navigation"), FName("DirtySources"), FName("Door"), FName()})
	{
		const FSelectionTrack Track(1, Name);
		TestTrue(TEXT("Navigation, child and object tracks use their owning recorded navmesh"),
			SelectionModel.IsNavigationTrackSelected(&Track));
	}
	const FSelectionTrack PlayerTrack(2, FName("Navigation"));
	TestFalse(TEXT("Selecting a player hides navigation despite the remembered navmesh"),
		SelectionModel.IsNavigationTrackSelected(&PlayerTrack));
	TestFalse(TEXT("Clearing the track selection hides navigation"), SelectionModel.IsNavigationTrackSelected(nullptr));
	const FSelectionTrack OldMeshTrack(1, FName("Navigation"));
	SelectionModel.Reset();
	TestFalse(TEXT("A track from a reset model cannot show navigation"), SelectionModel.IsNavigationTrackSelected(&OldMeshTrack));

	using ECardTab = SNavigationViewportOverlay::ECardTab;
	TestTrue(TEXT("A link card shows Link and Connections"), SNavigationViewportOverlay::GetCardTabs(true, false)
		== TArray<ECardTab>({ECardTab::Link, ECardTab::Connections}));
	TestTrue(TEXT("A polygon card shows Polygon, Connections, Tile, Dirty and Issues"),
		SNavigationViewportOverlay::GetCardTabs(false, true)
		== TArray<ECardTab>({ECardTab::Polygon, ECardTab::Connections, ECardTab::Tile, ECardTab::Dirty, ECardTab::Issues}));
	TestTrue(TEXT("A tile card starts with Tile"), SNavigationViewportOverlay::GetCardTabs(false, false)
		== TArray<ECardTab>({ECardTab::Tile, ECardTab::Dirty, ECardTab::Issues}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationConnectionsTest,
	"System.Navigation.Insights.Rewind.State.ConnectionsAndStalePolygons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationConnectionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const auto MakeTile = [](const FBox& Bounds, TArray<FNavigationRecordedLink> Links)
	{
		TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>(
			*FNavigationTilesAnalyzer::DecodePolygons(Bounds, 1, FQuadSnapshot().Get()));
		Polygons->Links = MoveTemp(Links);
		Polygons->ConnectedEdgeIndices.Append(Polygons->BoundaryEdgeIndices);
		Polygons->BoundaryEdgeIndices.Reset();
		FNavigationCursorTile Tile;
		Tile.bHasState = true;
		Tile.Bounds = Bounds;
		Tile.Polygons = Polygons;
		return Tile;
	};
	FNavigationRecordedLink Link;
	Link.Id = 9;
	Link.bValidStart = true;
	Link.bValidEnd = true;
	Link.Start = FVector(5., 5., 3.5);
	Link.End = FVector(15., 5., 3.5);
	FNavigationCursorState State;
	FNavigationCursorMesh& Mesh = State.Meshes.FindOrAdd(1);
	const FNavigationTileKey TileA{0, 0, 0};
	const FNavigationTileKey TileB{-1, 0, 0};
	const FNavigationTileKey TileFar{5, 5, 0};
	Mesh.Tiles.Add(TileA, MakeTile(FBox(FVector(0., 0., 3.), FVector(10., 10., 4.)), {Link}));
	Mesh.Tiles.Add(TileB, MakeTile(FBox(FVector(10., 0., 3.), FVector(20., 10., 4.)), {}));
	Mesh.Tiles.Add(TileFar, MakeTile(FBox(FVector(50., 50., 3.), FVector(60., 60., 4.)), {}));
	Mesh.TileGrid = FNavigationRecordedTileGrid{FVector(-10., 0., -10.), 10.};
	Mesh.ViewerWindows.Add(7, {TileB, TileA});

	const TArray<FNavigationConnection> FromA = Mesh.GetPolygonConnections(TileA, 0);
	const FNavigationConnection* const OutLink = FromA.FindByPredicate([](const FNavigationConnection& Connection)
	{
		return Connection.LinkIndex != INDEX_NONE;
	});
	if (TestNotNull(TEXT("The link starting on the polygon is listed"), OutLink))
	{
		TestFalse(TEXT("A link that starts on the polygon is outgoing"), OutLink->bIncoming);
	}
	const FNavigationConnection* const Neighbor = FromA.FindByPredicate([&TileB](const FNavigationConnection& Connection)
	{
		return Connection.PolygonIndex != INDEX_NONE && Connection.Tile == TileB;
	});
	if (TestNotNull(TEXT("The polygon across the tile border is a neighbor"), Neighbor))
	{
		TestTrue(TEXT("The shared edge has a length"), Neighbor->SharedEdgeLength > 0.);
	}
	const TArray<FNavigationConnection> FromB = Mesh.GetPolygonConnections(TileB, 0);
	const FNavigationConnection* const InLink = FromB.FindByPredicate([](const FNavigationConnection& Connection)
	{
		return Connection.LinkIndex != INDEX_NONE;
	});
	if (TestNotNull(TEXT("The link ending on the polygon is listed"), InLink))
	{
		TestTrue(TEXT("A link that ends on the polygon is incoming"), InLink->bIncoming);
	}
	TestEqual(TEXT("A link connects its two end polygons"), Mesh.GetLinkConnections(Link).Num(), 2);
	Mesh.AgentStepHeight = 35.f;
	Mesh.Tiles[TileB] = MakeTile(FBox(FVector(10., 0., 23.), FVector(20., 10., 24.)), {});
	const auto HasNeighbor = [&TileB](const FNavigationConnection& Connection)
	{
		return Connection.PolygonIndex != INDEX_NONE && Connection.Tile == TileB;
	};
	TSharedRef<FNavigationTilePolygons> Disconnected = MakeShared<FNavigationTilePolygons>(*Mesh.Tiles[TileB].Polygons);
	Disconnected->BoundaryEdgeIndices = Disconnected->ConnectedEdgeIndices;
	Disconnected->ConnectedEdgeIndices.Reset();
	const TSharedPtr<const FNavigationTilePolygons> Connected = Mesh.Tiles[TileB].Polygons;
	Mesh.Tiles[TileB].Polygons = Disconnected;
	TestFalse(TEXT("Coincident boundary edges do not imply recorded connectivity"),
		Mesh.GetPolygonConnections(TileA, 0).ContainsByPredicate(HasNeighbor));
	Mesh.Tiles[TileB].Polygons = Connected;
	TestTrue(TEXT("An overlapping portal within walkable climb remains connected"),
		Mesh.GetPolygonConnections(TileA, 0).ContainsByPredicate(HasNeighbor));
	Mesh.Tiles[TileB] = MakeTile(FBox(FVector(10., 0., 53.), FVector(20., 10., 54.)), {});
	TestFalse(TEXT("A portal above walkable climb is rejected"),
		Mesh.GetPolygonConnections(TileA, 0).ContainsByPredicate(HasNeighbor));
	TestTrue(TEXT("An unrelated higher layer leaves the missing border connection visible"),
		Mesh.GetPolygonConnections(TileA, 0).ContainsByPredicate([&TileB](const FNavigationConnection& Connection)
		{
			return Connection.Tile == TileB && Connection.PolygonIndex == INDEX_NONE
				&& Connection.LinkIndex == INDEX_NONE;
		}));
	Mesh.Tiles[TileB] = MakeTile(FBox(FVector(10., 0., 3.), FVector(20., 10., 4.)), {});
	Mesh.AgentStepHeight = 0.f;
	FNavigationRecordedLink InvalidEnd = Link;
	InvalidEnd.bValidEnd = false;
	TestEqual(TEXT("An invalid endpoint cannot connect by proximity"), Mesh.GetLinkConnections(InvalidEnd).Num(), 1);
	TSharedRef<FNavigationTilePolygons> InvalidGeometry = MakeShared<FNavigationTilePolygons>(*Mesh.Tiles[TileA].Polygons);
	InvalidGeometry->Links[0].bValidEnd = false;
	Mesh.Tiles[TileA].Polygons = InvalidGeometry;
	TestFalse(TEXT("A polygon cannot list an invalid incoming endpoint"),
		Mesh.GetPolygonConnections(TileB, 0).ContainsByPredicate([](const FNavigationConnection& Connection)
		{
			return Connection.LinkIndex != INDEX_NONE;
		}));
	InvalidGeometry->Links[0].bValidEnd = true;
	Mesh.Tiles[TileB].LastRebuilt = 2.;
	TestFalse(TEXT("A rebuilt neighbor's older snapshot cannot supply a shared-edge connection"),
		Mesh.GetPolygonConnections(TileA, 0).ContainsByPredicate([&TileB](const FNavigationConnection& Connection)
		{
			return Connection.Tile == TileB && Connection.PolygonIndex != INDEX_NONE;
		}));
	TestFalse(TEXT("Point lookup rejects geometry older than its rebuild"),
		Mesh.FindPolygonAt(Link.End).IsSet());
	TestEqual(TEXT("A stale endpoint cannot supply a link connection"), Mesh.GetLinkConnections(Link).Num(), 1);
	Mesh.Tiles[TileB].PolygonTime = 2.;
	TestEqual(TEXT("A matching snapshot restores the link endpoint"), Mesh.GetLinkConnections(Link).Num(), 2);
	Mesh.Tiles[TileA].LastRebuilt = 2.;
	TestTrue(TEXT("A source snapshot older than its rebuild has no connections"),
		Mesh.GetPolygonConnections(TileA, 0).IsEmpty());
	TestFalse(TEXT("A stale source cannot contribute its recorded link to another polygon"),
		Mesh.GetPolygonConnections(TileB, 0).ContainsByPredicate([](const FNavigationConnection& Connection)
		{
			return Connection.LinkIndex != INDEX_NONE;
		}));
	Mesh.Tiles[TileA].PolygonTime = 2.;

	TestTrue(TEXT("A tile inside a viewer window has polygons"), Mesh.IsTileInViewerWindow(TileA));
	TestFalse(TEXT("A tile outside every viewer window has stale polygons"), Mesh.IsTileInViewerWindow(TileFar));
	TestTrue(TEXT("Stale polygons have no connections"), Mesh.GetPolygonConnections(TileFar, 0).IsEmpty());
	TestFalse(TEXT("Stale polygons are not found by point"), Mesh.FindPolygonAt(FVector(55., 55., 3.5)).IsSet());
	FNavigationCursorMesh SlopedMesh;
	TSharedRef<FNavigationTilePolygons> Sloped = MakeShared<FNavigationTilePolygons>();
	Sloped->Vertices = {FVector(0., 0., 0.), FVector(1000., 0., 1000.), FVector(0., 1000., 0.)};
	Sloped->Areas = {5};
	Sloped->TriangleIndices = {0, 1, 2};
	Sloped->TrianglePolygons = {0};
	SlopedMesh.Tiles.FindOrAdd(TileA).Polygons = Sloped;
	SlopedMesh.ViewerWindows.Add(7, {TileA, TileA});
	TestTrue(TEXT("A sloped polygon accepts a point on its surface"),
		SlopedMesh.IsPointOnPolygon(TileA, 0, FVector(100., 100., 100.)));
	TestTrue(TEXT("The existing height tolerance accepts a point 49 cm above the surface"),
		SlopedMesh.IsPointOnPolygon(TileA, 0, FVector(100., 100., 149.)));
	TestFalse(TEXT("The height tolerance remains strictly less than 50 cm"),
		SlopedMesh.IsPointOnPolygon(TileA, 0, FVector(100., 100., 150.)));
	TestFalse(TEXT("A triangle's full height range does not associate an elevated endpoint"),
		SlopedMesh.IsPointOnPolygon(TileA, 0, FVector(100., 100., 900.)));
	TestFalse(TEXT("Endpoint lookup rejects a point far from the interpolated surface"),
		SlopedMesh.FindPolygonAt(FVector(100., 100., 900.)).IsSet());
	Sloped->TriangleIndices = {2, 1, 0};
	TestTrue(TEXT("Surface height works for either triangle winding"),
		SlopedMesh.FindPolygonAt(FVector(100., 100., 100.)).IsSet());
	Sloped->Vertices[2] = FVector(500., 0., 500.);
	TestFalse(TEXT("A degenerate XY triangle has no polygon surface"),
		SlopedMesh.IsPointOnPolygon(TileA, 0, FVector(100., 0., 100.)));

	const FNavigationTileKey UpperKey{0, 0, 1};
	FNavigationRecordedLink StackedLink = Link;
	StackedLink.Start = FVector(5., 5., 40.);
	StackedLink.bValidEnd = false;
	for (const bool bUpperFirst : {false, true})
	{
		FNavigationCursorMesh Stacked;
		FNavigationCursorTile Lower = MakeTile(FBox(FVector(0., 0., -20.), FVector(10., 10., -20.)), {});
		FNavigationCursorTile Upper = MakeTile(FBox(FVector(0., 0., 40.), FVector(10., 10., 40.)), {StackedLink});
		if (bUpperFirst)
		{
			Stacked.Tiles.Add(UpperKey, MoveTemp(Upper));
			Stacked.Tiles.Add(TileA, MoveTemp(Lower));
		}
		else
		{
			Stacked.Tiles.Add(TileA, MoveTemp(Lower));
			Stacked.Tiles.Add(UpperKey, MoveTemp(Upper));
		}
		Stacked.ViewerWindows.Add(7, {TileA, UpperKey});
		const TOptional<FNavigationConnection> Closest = Stacked.FindPolygonAt(StackedLink.Start);
		TestTrue(TEXT("Stacked surfaces select the closest floor in either insertion order"), Closest.IsSet() && Closest->Tile == UpperKey);
		const TArray<FNavigationConnection> Endpoints = Stacked.GetLinkConnections(StackedLink);
		TestTrue(TEXT("Link lookup selects the upper floor"), Endpoints.Num() == 1 && Endpoints[0].Tile == UpperKey);
		const auto IsLink = [](const FNavigationConnection& Connection)
		{
			return Connection.LinkIndex != INDEX_NONE;
		};
		TestFalse(TEXT("A floor beyond the recorded surface tolerance does not list the link"),
			Stacked.GetPolygonConnections(TileA, 0).ContainsByPredicate(IsLink));
		TestTrue(TEXT("The upper floor lists its link"), Stacked.GetPolygonConnections(UpperKey, 0).ContainsByPredicate(IsLink));
		Stacked.Tiles[TileA] = MakeTile(FBox(FVector(0., 0., 39.5), FVector(10., 10., 39.5)), {});
		TestFalse(TEXT("A selected nearby polygon cannot claim the closer floor's link endpoint"),
			Stacked.GetPolygonConnections(TileA, 0).ContainsByPredicate(IsLink));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventDisplayTextTest,
	"System.Navigation.Insights.Rewind.Details.EventDisplayText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventDisplayTextTest::RunTest(const FString& Parameters)
{
	FNavigationEventRow Row;
	Row.ObjectId = RewindDebugger::FObjectId(1);
	Row.Message = TEXT("Dirty: source=Wall tile_marks=4");
	const FString DirtyText = SNavigationDetails::GetEventDisplayText(Row);
	TestEqual(TEXT("The visible dirty message describes the marked tiles"), DirtyText, FString(TEXT("Dirtied 4 tiles")));
	TestTrue(TEXT("Searching for the visible word Dirtied can match the shared display text"), DirtyText.Contains(TEXT("dirtied")));
	TestFalse(TEXT("The raw dirty record does not contain the visible word"), Row.Message.Contains(TEXT("dirtied")));
	Row.Message = TEXT("Tiles: x=2 y=3 layer=1 state=Queued");
	TestEqual(TEXT("The queued display message is searchable"), SNavigationDetails::GetEventDisplayText(Row),
		FString(TEXT("Tile (2, 3), layer 1 waiting to rebuild")));
	Row.Message = TEXT("Unrecognized event");
	TestEqual(TEXT("Unknown messages keep their raw text"), SNavigationDetails::GetEventDisplayText(Row), Row.Message);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventDividerTest,
	"System.Navigation.Insights.Rewind.Details.BaselineAndFoldedDividers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventDividerTest::RunTest(const FString& Parameters)
{
	const auto MakeRow = [](double Time, const TCHAR* Message)
	{
		TSharedPtr<FNavigationEventRow> Row = MakeShared<FNavigationEventRow>();
		Row->RecordingTime = Time;
		Row->Message = Message;
		Row->Kind = FNavigationStateModel::GetKind(Message);
		Row->SessionGeneration = 3;
		return Row;
	};
	TArray<TSharedPtr<FNavigationEventRow>> Rows = {MakeRow(10., TEXT("Baseline: state=End")), MakeRow(10., TEXT("Baseline: state=Begin")),
		MakeRow(6., TEXT("Dirty: source=Door min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1")),
		MakeRow(5., TEXT("Baseline: state=Begin")), MakeRow(5., TEXT("Baseline: state=End truncated=0 dropped=0 omitted=500")),
		MakeRow(5., TEXT("Baseline: state=Begin")), MakeRow(5., TEXT("Baseline: state=End truncated=0 dropped=0 omitted=1")),
		MakeRow(4., TEXT("Dirty: source=Crate min_x=0 min_y=0 min_z=0 max_x=1 max_y=1 max_z=1"))};
	TArray<TSharedPtr<FNavigationEventRow>> Untrimmed = Rows;
	SNavigationDetails::AddDividers(Rows, 3., 3);
	if (!TestEqual(TEXT("Each recording start becomes one divider, plus the folded marker"), Rows.Num(), 5))
	{
		return false;
	}

	TestEqual(TEXT("The newest start comes first"), Rows[0]->Message, FString(TEXT("Recording started at 10.00 s (navmesh snapshot taken)")));
	TestTrue(TEXT("Events keep their place between dividers"), Rows[1]->Kind == ENavigationRecordKind::Dirty && Rows[1]->RecordingTime == 6.);
	TestEqual(TEXT("Several navmeshes starting together share one divider, which sums what their snapshots skipped"), Rows[2]->Message,
		FString(TEXT("Recording started at 5.00 s (navmesh snapshot taken; it skipped 501 dirty areas and tiles to stay small)")));
	TestTrue(TEXT("Older events follow the divider"), Rows[3]->Kind == ENavigationRecordKind::Dirty && Rows[3]->RecordingTime == 4.);
	TestEqual(TEXT("The folded marker comes last"), Rows[4]->Message, FString(TEXT("History before 3.00 s was folded to save memory")));
	TestEqual(TEXT("The folded marker belongs to the shown session"), Rows[4]->SessionGeneration, uint64(3));
	TArray<TSharedPtr<FNavigationEventRow>> EmptyRows;
	SNavigationDetails::AddDividers(EmptyRows, 3., 3);
	if (TestEqual(TEXT("Filtered-empty history still has its folded marker"), EmptyRows.Num(), 1))
	{
		TestEqual(TEXT("The empty-list marker belongs to the shown session"), EmptyRows[0]->SessionGeneration, uint64(3));
	}
	SNavigationDetails::AddDividers(Untrimmed, -DBL_MAX, 3);
	TestEqual(TEXT("Without folded history there is no marker"), Untrimmed.Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewerMetadataRoundTripTest,
	"System.Navigation.Insights.Rewind.Polygons.ViewerMetadataRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationViewerMetadataRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::Trace;
	using namespace UE::Navigation;
	UE::Navigation::Rewind::Tests::FMemoryTrace Stream;
	UE::Navigation::Rewind::Tests::FMemoryTrace LegacyStream;
	const ANSICHAR* Names[] = {"Test player", "Your editor camera", "Rendered view 0", "Legacy viewer"};
	const ENavigationViewerKind Kinds[] = {ENavigationViewerKind::Player, ENavigationViewerKind::EditorCamera,
		ENavigationViewerKind::RenderedView, ENavigationViewerKind::Player};
	enum class EMetadataLayout : uint8
	{
		Current,
		Legacy
	};
	const auto Write = [&Names, &Kinds](UE::Navigation::Rewind::Tests::FMemoryTrace& Output, EMetadataLayout Layout)
	{
		const bool bHasKind = Layout == EMetadataLayout::Current;
		FTraceWriter Writer(Output);
		Writer.Begin();
		FTraceWriterEventDeclarationBuilder& Declaration = Writer.DeclareEvent(ANSITEXTVIEW("NavigationTiles"),
			ANSITEXTVIEW("ViewerMetadata"), ETraceWriterEventFlags::ImportantNoSync);
		Declaration.Field(ANSITEXTVIEW("RecordingTime"), ETraceWriterFieldType::Float64)
			.Field(ANSITEXTVIEW("NavDataId"), ETraceWriterFieldType::Uint64)
			.Field(ANSITEXTVIEW("ViewerId"), ETraceWriterFieldType::Uint64)
			.Field(ANSITEXTVIEW("DisplayName"), ETraceWriterFieldType::Uint8 | ETraceWriterFieldType::ArrayFlag)
			.Field(ANSITEXTVIEW("PayloadVersion"), ETraceWriterFieldType::Uint8);
		if (bHasKind)
		{
			Declaration.Field(ANSITEXTVIEW("Kind"), ETraceWriterFieldType::Uint8);
		}
		const uint32 Id = Declaration.End();
		Writer.SetCurrentThreadImportants();
		const int32 FirstViewer = bHasKind ? 0 : 3;
		const int32 EndViewer = bHasKind ? 3 : UE_ARRAY_COUNT(Names);
		for (int32 Viewer = FirstViewer; Viewer < EndViewer; ++Viewer)
		{
			FTraceWriterEventBuilder& Event = Writer.WriteEvent(Id);
			Event.Field(0, 1.).Field(1, uint64(91)).Field(2, uint64(Viewer + 1))
				.Field(3, MakeArrayView(reinterpret_cast<const uint8*>(Names[Viewer]), FCStringAnsi::Strlen(Names[Viewer])))
				.Field(4, NavigationTileDebugPayloadVersion);
			if (bHasKind)
			{
				Event.Field(5, static_cast<uint8>(Kinds[Viewer]));
			}
			Event.End();
		}
		Writer.End();
	};
	Write(Stream, EMetadataLayout::Current);
	Write(LegacyStream, EMetadataLayout::Legacy);
	FNavigationTilesProvider Provider;
	FNavigationTilesAnalyzer Analyzer(Provider);
	FAnalysisContext Context;
	Context.AddAnalyzer(Analyzer);
	Context.Process(Stream).Wait();
	FNavigationTilesAnalyzer LegacyAnalyzer(Provider);
	FAnalysisContext LegacyContext;
	LegacyContext.AddAnalyzer(LegacyAnalyzer);
	LegacyContext.Process(LegacyStream).Wait();

	FNavigationStateModel Model;
	{
		TraceServices::FProviderReadScopeLock Read(Provider);
		uint64 Cursor = 0;
		Provider.ReadEvents(Cursor, [this, &Model, &Names, &Kinds](const FNavigationStateEvent& Event)
		{
			TestTrue(TEXT("Metadata reaches the provider with its own event kind"), Event.Kind == ENavigationRecordKind::ViewerMetadata);
			TestEqual(TEXT("Metadata preserves recording time"), Event.Time, 1.);
			TestTrue(TEXT("The recorded viewer identifies a test source"),
				Event.ViewerId >= 1 && Event.ViewerId <= UE_ARRAY_COUNT(Names));
			if (Event.ViewerId < 1 || Event.ViewerId > UE_ARRAY_COUNT(Names))
			{
				return;
			}

			TestEqual(TEXT("Source names survive the analyzer"), Event.ViewerSource.DisplayName, FString(Names[Event.ViewerId - 1]));
			TestEqual(TEXT("Viewer kind survives the analyzer and defaults to player in legacy traces"),
				Event.ViewerSource.Kind, Kinds[Event.ViewerId - 1]);
			Model.Append(Event);
		});
		TestEqual(TEXT("Current and legacy viewer sources reach the provider"), Cursor, uint64(UE_ARRAY_COUNT(Names)));
		TestEqual(TEXT("Both metadata layouts are accepted"), Provider.GetRejectedPayloads(), uint64(0));
	}
	for (uint64 Viewer = 1; Viewer <= UE_ARRAY_COUNT(Names); ++Viewer)
	{
		FNavigationStateEvent Window;
		Window.Kind = ENavigationRecordKind::ViewerWindow;
		Window.NavDataId = 91;
		Window.Time = 1.;
		Window.ViewerId = Viewer;
		Model.Append(Window);
	}
	FNavigationCursorState State;
	Model.ReadAt(1., 1., State);
	FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(91);
	TSharedRef<FNavigationTilePolygons> Polygons = MakeShared<FNavigationTilePolygons>();
	Polygons->Bounds = FBox(FVector::ZeroVector, FVector(100., 100., 10.));
	Polygons->FittedBounds = Polygons->Bounds;
	Mesh.Tiles.FindOrAdd({0, 0, 0}).Polygons = Polygons;
	UNavigationRewindSettings* const Settings = NewObject<UNavigationRewindSettings>();
	Settings->Overlays = 16;
	UNavigationRewindRenderingComponent* const Rendering = NewObject<UNavigationRewindRenderingComponent>();
	Rendering->SetState(State, 91, {91}, *Settings);
	const auto HasLabel = [Rendering](const TCHAR* Text)
	{
		return Rendering->GetLabels().ContainsByPredicate([Text](const FDebugRenderSceneProxy::FText3d& Label)
		{
			return Label.Text == Text;
		});
	};
	TestTrue(TEXT("The first player is numbered"), HasLabel(TEXT("Navmesh recording: player 1")));
	TestTrue(TEXT("The legacy viewer is the second player"), HasLabel(TEXT("Navmesh recording: player 2")));
	TestFalse(TEXT("Other viewer kinds do not increase the player count"), HasLabel(TEXT("Navmesh recording: player 3")));
	TestTrue(TEXT("A single drawn editor camera is unnumbered"), HasLabel(TEXT("Navmesh recording: editor camera")));
	TestTrue(TEXT("Rendered views have their own numbering"), HasLabel(TEXT("Navmesh recording: rendered view 1")));

	const TPair<FNavigationTileKey, FNavigationTileKey> SecondEditorWindow = Mesh.ViewerWindows.FindChecked(2);
	Mesh.ViewerWindows.Add(5, SecondEditorWindow);
	Mesh.ViewerSources.Add(5, {TEXT("Second editor camera"), ENavigationViewerKind::EditorCamera});
	Rendering->SetState(State, 91, {91}, *Settings);
	TestTrue(TEXT("With two drawn editor cameras the first gets a number"), HasLabel(TEXT("Navmesh recording: editor camera 1")));
	TestTrue(TEXT("The second drawn editor camera gets its own number"), HasLabel(TEXT("Navmesh recording: editor camera 2")));
	TestFalse(TEXT("Multiple drawn editor cameras omit the unnumbered label"), HasLabel(TEXT("Navmesh recording: editor camera")));
	// Labels come from the viewer kind and number only, so no recorded display name may appear in them.
	for (const ANSICHAR* Name : Names)
	{
		const FString RecordedName(Name);
		TestFalse(TEXT("Drawing labels never show a recorded viewer name"), Rendering->GetLabels().ContainsByPredicate(
			[&RecordedName](const FDebugRenderSceneProxy::FText3d& Label)
			{
				return Label.Text.Contains(RecordedName, ESearchCase::CaseSensitive);
			}));
	}
	FNavigationStateEvent Removed;
	Removed.Kind = ENavigationRecordKind::ViewerWindow;
	Removed.NavDataId = 91;
	Removed.ViewerId = 1;
	Removed.Time = 2.;
	Removed.bRemoved = true;
	Model.Append(Removed);
	Model.ReadAt(2., 1., State);
	TestFalse(TEXT("Removing a viewer removes its source label"), State.Meshes.FindChecked(91).ViewerSources.Contains(1));
	Model.ReadAt(0.5, 1., State);
	TestTrue(TEXT("Scrubbing before capture has no future viewer metadata"), State.Meshes.IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordingHistoryStatusTest,
	"System.Navigation.Insights.Rewind.PythonApi.RecordingHistoryStatus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingHistoryStatusTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::Api;
	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("NavigationRecordingHistoryStatus"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);

	constexpr uint64 FoldedMeshId = 91;
	constexpr uint64 RetainedMeshId = 92;
	constexpr double Cut = 30.;
	FNavigationEventReadModel Model;
	Model.SetSession(Session);
	Model.AddMesh({RewindDebugger::FObjectId(FoldedMeshId), 1, TEXT("FoldedMesh")});
	Model.AddMesh({RewindDebugger::FObjectId(RetainedMeshId), 2, TEXT("RetainedMesh")});
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfindingIdentity({11, FoldedMeshId, 1, 0, TEXT("FoldedMesh"), EPathfindingOwnerKind::NavigationData});
		Provider->AppendPathfindingIdentity({12, RetainedMeshId, 2, 0, TEXT("RetainedMesh"), EPathfindingOwnerKind::NavigationData});
		FPathfindingRecord Query;
		Query.Id = 1;
		Query.NavDataId = 11;
		Query.WorldId = 1;
		Query.RecordingTime = 1.;
		Provider->AppendPathfinding(MoveTemp(Query));
	}
	Model.Refresh(Session, Model.GetSessionGeneration());

	FNavigationInsightsRecordingStatus Status;
	BuildRecordingCounts(Model, Status);
	TestEqual(TEXT("Before any folds the recording has no history cut"), Status.HistoryFoldedBefore, -1.);
	TestTrue(TEXT("An appended pathfind uses read model memory"), Status.ReadModelMemoryBytes > 0);
	TestTrue(TEXT("An appended pathfind uses provider memory"), Status.ProviderMemoryBytes > 0);
	const int64 InitialProviderBytes = Status.ProviderMemoryBytes;

	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		FPathfindingAsyncEvent Async;
		Async.NavDataId = 11;
		Async.RecordingTime = 20.;
		for (int32 Index = 0; Index <= FNavigationEventReadModel::HistorySafetyEventLimit; ++Index)
		{
			Provider->AppendPathfindingAsync(Async);
		}
		FPathfindingRecord Query;
		Query.Id = 2;
		Query.NavDataId = 12;
		Query.WorldId = 2;
		Query.RecordingTime = Cut;
		Provider->AppendPathfinding(MoveTemp(Query));
	}
	Model.Refresh(Session, Model.GetSessionGeneration());
	Model.SelectedWorldId = 2;
	BuildRecordingCounts(Model, Status);
	TestFalse(TEXT("The oldest pathfind is folded from the read model"), Model.PathfindingQueries.Contains(1));
	TestTrue(TEXT("The other navmesh retains its pathfind"), Model.PathfindingQueries.Contains(2));
	TestEqual(TEXT("The global status includes the latest cut outside the selected world"), Status.HistoryFoldedBefore, Cut);
	TestTrue(TEXT("The provider still holds the whole session after folding"), Status.ProviderMemoryBytes > InitialProviderBytes);

	TArray<FNavigationInsightsNavmesh> Navmeshes;
	BuildNavmeshes(Model, Cut, 10, Navmeshes);
	const FNavigationInsightsNavmesh* const Folded = Navmeshes.FindByPredicate([](const FNavigationInsightsNavmesh& Mesh)
	{
		return Mesh.Id == FoldedMeshId;
	});
	const FNavigationInsightsNavmesh* const Retained = Navmeshes.FindByPredicate([](const FNavigationInsightsNavmesh& Mesh)
	{
		return Mesh.Id == RetainedMeshId;
	});
	if (TestNotNull(TEXT("The folded navmesh is listed"), Folded))
	{
		TestEqual(TEXT("The affected navmesh reports its own cut"), Folded->HistoryFoldedBefore, Cut);
	}
	if (TestNotNull(TEXT("The retained navmesh is listed"), Retained))
	{
		TestEqual(TEXT("The unaffected navmesh has no cut"), Retained->HistoryFoldedBefore, -1.);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDetailsRegressionTest,
	"System.Navigation.Insights.Rewind.State.DetailsRequestLifetimeAndLateOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDetailsRegressionTest::RunTest(const FString& Parameters)
{
	FNavigationDirtyRequest Request;
	Request.Time = 1.;
	Request.CompletedTime = 2.;
	Request.TileMarks = 1;
	Request.SetMarkedTiles({FIntPoint(0, 0)});
	FNavigationEventRow Row;
	Row.Tile = {0, 0, 0};
	Row.Bounds = FBox(FVector::ZeroVector, FVector(10.));
	Row.RecordingTime = 2.;
	TestTrue(TEXT("The completing rebuild belongs to its dirty request"), SNavigationDetails::IsRequestRelatedToEvent(Request, Row));
	Row.RecordingTime = 11.;
	TestFalse(TEXT("A later rebuild of the same tile belongs to another request"), SNavigationDetails::IsRequestRelatedToEvent(Request, Row));
	Request.CompletedTime = -1.;
	TestTrue(TEXT("An outstanding request still includes later work"), SNavigationDetails::IsRequestRelatedToEvent(Request, Row));
	TestTrue(TEXT("A live cursor defers a refresh inside the interval"),
		SNavigationDetails::CanDeferLiveRefresh(true, false, 10.2, 10., 0.5));
	TestFalse(TEXT("A live cursor refreshes once the interval passes"),
		SNavigationDetails::CanDeferLiveRefresh(true, false, 10.5, 10., 0.5));
	TestFalse(TEXT("A paused or scrubbing cursor never defers"),
		SNavigationDetails::CanDeferLiveRefresh(false, false, 10.2, 10., 0.5));
	TestFalse(TEXT("A selection change refreshes at once while live"),
		SNavigationDetails::CanDeferLiveRefresh(true, true, 10.2, 10., 0.5));
	TestFalse(TEXT("A zero interval refreshes on every change"),
		SNavigationDetails::CanDeferLiveRefresh(true, false, 10.2, 10., 0.));
	TestFalse(TEXT("The first live refresh is never deferred"),
		SNavigationDetails::CanDeferLiveRefresh(true, false, 10.2, -DBL_MAX, 0.5));
	TestTrue(TEXT("Live appended pathfinds defer an index rebuild inside the interval"),
		FNavigationPathfindingViewModel::CanDeferLiveIndex(true, 10.2, 10., 1.));
	TestFalse(TEXT("A structure or selection change rebuilds the index at once"),
		FNavigationPathfindingViewModel::CanDeferLiveIndex(false, 10.2, 10., 1.));
	TestFalse(TEXT("The index catches up once the interval passes"),
		FNavigationPathfindingViewModel::CanDeferLiveIndex(true, 11., 10., 1.));
	TestFalse(TEXT("A zero interval rebuilds the index on every change"),
		FNavigationPathfindingViewModel::CanDeferLiveIndex(true, 10.2, 10., 0.));
	const TSharedRef<FNavigationEventReadModel> Model = MakeShared<FNavigationEventReadModel>();
	for (uint64 Id = 1; Id <= 6; ++Id)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Id;
		Query.OwnerId = 7;
		Query.DurationSeconds = 1.;
		Query.WorldId = 77;
		Query.RecordingTime = static_cast<double>(Id) / 10.;
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Pathfind;
		Event.Time = Query.RecordingTime;
		Event.Pathfinding = MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query);
		Model->AppendNavigationEvent(Event);
	}

	const TSharedRef<SNavigationDetails> Details = SNew(SNavigationDetails).Model(Model);
	Details->CursorState.Time = 1.;
	Details->RefreshIssuesAndSources();
	TestEqual(TEXT("An unresolved Details world does not combine pathfinding cards"), Details->IssueCount, 0);
	Details->WorldId = 77;
	Details->RefreshIssuesAndSources();
	TestTrue(TEXT("The late-owner fixture shows recorded pathfinding issues"), Details->IssueCount > 0);
	const int32 Builds = Details->IssueBuilds;
	UE::Navigation::FPathfindingIdentity Identity;
	Identity.Id = 7;
	Identity.Name = TEXT("ResolvedOwner");
	Model->PathfindingIdentities.Add(7, Identity);
	Details->RefreshIssuesAndSources();
	TestEqual(TEXT("Late owner identity rebuilds the displayed issue heading"), Details->IssueBuilds, Builds + 1);
	Details->RefreshIssuesAndSources();
	TestEqual(TEXT("Unchanged identity keeps issue widgets"), Details->IssueBuilds, Builds + 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationUnfinishedDirtyBoundTest,
	"System.Navigation.Insights.Rewind.State.UnfinishedDirtyBound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationUnfinishedDirtyBoundTest::RunTest(const FString& Parameters)
{
	FNavigationCursorMesh Mesh;
	for (int32 RequestIndex = 0; RequestIndex < 5000; ++RequestIndex)
	{
		FNavigationDirtyRequest& Request = Mesh.DirtyRequests.AddDefaulted_GetRef();
		Request.Time = RequestIndex * 0.001;
		Request.Source = RequestIndex == 0 ? TEXT("LostSource") : TEXT("BusySource");
		Request.Bounds = FBox(FVector::ZeroVector, FVector(10., 10., 10.));
		Request.TileMarks = 1;
		Request.SetMarkedTiles({FIntPoint::ZeroValue});
	}
	Mesh.FoldDirtyRequestsBefore(6.);
	TestTrue(TEXT("Old unfinished requests remain bounded"), Mesh.DirtyRequests.Num() <= 4096);
	const FNavigationFoldedDirtySource* const Lost = Mesh.FoldedDirtySources.Find(TEXT("LostSource"));
	if (!TestNotNull(TEXT("The removed unfinished request keeps its cumulative source"), Lost))
	{
		return false;
	}

	TestEqual(TEXT("The lost source retains its request count"), Lost->Totals.Requests, 1);
	TestFalse(TEXT("Completion progress is unknown for forced-folded unfinished requests"), Lost->Totals.bLastProgressRetained);
	int32 Total = 0;
	for (const FNavigationDirtySourceSummary& Source : Mesh.GetDirtySources())
	{
		Total += Source.Totals.Requests;
	}
	TestEqual(TEXT("Bounded retention keeps all cumulative dirty requests"), Total, 5000);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationConcurrentTileWorkTest,
	"System.Navigation.Insights.Rewind.State.ConcurrentTileWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationConcurrentTileWorkTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 1., TEXT("Tiles: x=0 y=0 layer=0 state=Queued"));
	AppendRow(Model, 1, 2., TEXT("Tiles: x=0 y=0 layer=0 state=Running"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=0 y=0 layer=0 state=Queued"));
	FNavigationCursorState State;
	Model.ReadAt(3., 1., State);
	const FNavigationCursorTile& Concurrent = State.Meshes.FindOrAdd(1).Tiles.FindOrAdd({0, 0, 0});
	TestTrue(TEXT("A requeued running tile is queued"), Concurrent.bQueued);
	TestTrue(TEXT("A requeued running tile is still running"), Concurrent.bRunning);
	AppendRow(Model, 1, 4., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt"));
	Model.ReadAt(4., 1., State);
	const FNavigationCursorTile& Rebuilt = State.Meshes.FindOrAdd(1).Tiles.FindOrAdd({0, 0, 0});
	TestTrue(TEXT("Completing the running build preserves its queued successor"), Rebuilt.bQueued);
	TestFalse(TEXT("Completing the running build clears running"), Rebuilt.bRunning);
	AppendRow(Model, 1, 5., TEXT("Tiles: x=0 y=0 layer=0 state=Running"));
	AppendRow(Model, 1, 6., TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt"));
	Model.ReadAt(6., 1., State);
	const FNavigationCursorTile& Complete = State.Meshes.FindOrAdd(1).Tiles.FindOrAdd({0, 0, 0});
	TestFalse(TEXT("The successor completion has no queued work"), Complete.bQueued);
	TestFalse(TEXT("The successor completion has no running work"), Complete.bRunning);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPartialDirtyRequestTest,
	"System.Navigation.Insights.Rewind.State.PartiallyRebuiltRequestStaysClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPartialDirtyRequestTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationStateModel Model;
	AppendRow(Model, 1, 0., TEXT("Tiles: x=1 y=1 layer=0 state=Queued z_known=0"));
	AppendRow(Model, 1, 0., TEXT("Tiles: x=2 y=2 layer=0 state=Queued z_known=0"));
	FNavigationStateEvent Dirty;
	Dirty.Kind = ENavigationRecordKind::Dirty;
	Dirty.NavDataId = 1;
	Dirty.Time = 1.;
	Dirty.Source = TEXT("Wall");
	Dirty.TileMarks = 2;
	Dirty.MarkedTiles = {{1, 1}, {2, 2}};
	Dirty.Bounds = FBox(FVector::ZeroVector, FVector(3000., 3000., 100.));
	Model.Append(MoveTemp(Dirty));
	AppendRow(Model, 1, 2., TEXT("Tiles: x=1 y=1 layer=0 state=Rebuilt z_known=0 build_ms=1"));
	AppendRow(Model, 1, 3., TEXT("Tiles: x=1 y=1 layer=1 state=Queued z_known=0"));
	FNavigationCursorState State;
	Model.ReadAt(3.5, 1., State);
	const FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(1);
	TestEqual(TEXT("The typed dirty event is retained"), Mesh.DirtyRequests.Num(), 1);
	TestFalse(TEXT("A rebuilt column's later layer does not inherit an unfinished sibling's dirty request"),
		Mesh.Tiles.FindChecked({1, 1, 1}).bDirty);
	TestTrue(TEXT("The other marked column remains dirty until it rebuilds"), Mesh.Tiles.FindChecked({2, 2, 0}).bDirty);
	TestEqual(TEXT("Later work in a rebuilt column does not count as waiting for the retained request"),
		Mesh.CountWaitingTiles(Mesh.DirtyRequests[0]), 1);
	FNavigationDirtyRequest Completed = Mesh.DirtyRequests[0];
	Completed.CompletedTime = 3.;
	TestEqual(TEXT("A completed request cannot claim any later waiting work"), Mesh.CountWaitingTiles(Completed), 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDisjointInexactSourcesTest,
	"System.Navigation.Insights.Rewind.State.DisjointInexactSources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDisjointInexactSourcesTest::RunTest(const FString& Parameters)
{
	FNavigationCursorMesh Mesh;
	for (int32 Column = 0; Column < 3; ++Column)
	{
		Mesh.Tiles.FindOrAdd({Column, 0, 0}).Bounds =
			FBox(FVector(Column * 20., 0., 0.), FVector(Column * 20. + 10., 10., 10.));
	}

	for (int32 Column : {0, 2})
	{
		FNavigationDirtyRequest& Request = Mesh.DirtyRequests.AddDefaulted_GetRef();
		Request.Source = TEXT("Wall");
		Request.Time = 1.;
		Request.CompletedTime = 2.;
		Request.TileMarks = 1;
		Request.Bounds = Mesh.Tiles.FindChecked({Column, 0, 0}).Bounds;
	}

	Mesh.FoldDirtyRequestsBefore(3.);
	const FNavigationTileKey Gap{1, 0, 0};
	const FNavigationTileKey First{0, 0, 0};
	TestTrue(TEXT("Folding separate inexact bounds does not attribute the gap to their source"),
		Mesh.GetDirtySources(&Gap, Mesh.Tiles.FindChecked(Gap).Bounds).IsEmpty());
	const TArray<FNavigationDirtySourceSummary> FirstSources =
		Mesh.GetDirtySources(&First, Mesh.Tiles.FindChecked(First).Bounds);
	TestEqual(TEXT("The matching recorded column retains its source"), FirstSources.Num(), 1);
	if (!FirstSources.IsEmpty())
	{
		TestEqual(TEXT("The matching column receives only its own request"), FirstSources[0].Totals.Requests, 1);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFoldedSourceIdentityTest,
	"System.Navigation.Insights.Rewind.State.FoldedSourceIdentityPerTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFoldedSourceIdentityTest::RunTest(const FString& Parameters)
{
	FNavigationCursorMesh Mesh;
	FNavigationDirtyRequest Request;
	Request.Source = TEXT("Wall");
	Request.SourcePath = TEXT("/World/FirstWall");
	Request.bSpawnedAtRuntime = true;
	Request.Time = 1.;
	Request.CompletedTime = 2.;
	Request.TileMarks = 1;
	Request.SetMarkedTiles({{1, 1}});
	Mesh.DirtyRequests.Add(Request);
	Request.SourcePath = TEXT("/World/SecondWall");
	Request.bSpawnedAtRuntime = false;
	Request.Time = 3.;
	Request.CompletedTime = 4.;
	Request.SetMarkedTiles({{2, 2}});
	Mesh.DirtyRequests.Add(Request);
	Mesh.FoldDirtyRequestsBefore(5.);
	const FNavigationTileKey FirstTile{1, 1, 0};
	const TArray<FNavigationDirtySourceSummary> First = Mesh.GetDirtySources(&FirstTile, FBox(ForceInit));
	const TArray<FNavigationDirtySourceSummary> All = Mesh.GetDirtySources();
	if (!TestEqual(TEXT("The filtered source remains available after folding"), First.Num(), 1)
		|| !TestEqual(TEXT("The unfiltered source remains available after folding"), All.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The first tile retains its own source path"), First[0].SourcePath, FString(TEXT("/World/FirstWall")));
	TestTrue(TEXT("The first tile retains its own runtime-spawned state"), First[0].bSpawnedAtRuntime);
	TestEqual(TEXT("The global summary retains the newest source path"), All[0].SourcePath, FString(TEXT("/World/SecondWall")));
	TestFalse(TEXT("The global summary retains the newest placed state"), All[0].bSpawnedAtRuntime);
	return !HasAnyErrors();
}

namespace UE::Navigation::Rewind::Tests
{
	static constexpr double FoldTileSize = 100.;
	static constexpr int32 FoldLayers = 2;

	static FBox GetFoldTileBounds(int32 X, int32 Y, int32 Layer)
	{
		return FBox(FVector(X * FoldTileSize, Y * FoldTileSize, Layer * 50.),
			FVector((X + 1) * FoldTileSize, (Y + 1) * FoldTileSize, Layer * 50. + 20.));
	}

	static void AppendFoldTile(FNavigationStateModel& Model, double Time, const FNavigationTileKey& Tile,
		ENavigationTileState State, double BuildMilliseconds)
	{
		FNavigationStateEvent Event;
		Event.Kind = ENavigationRecordKind::Tiles;
		Event.NavDataId = 1;
		Event.Time = Time;
		Event.Tile = Tile;
		Event.TileState = State;
		Event.Bounds = GetFoldTileBounds(Tile.X, Tile.Y, Tile.Layer);
		Event.BuildMilliseconds = BuildMilliseconds;
		Model.Append(MoveTemp(Event));
	}

	/**
	 * Play start on a Columns x Columns grid with two layers: a navmesh-wide rebuild whose marked columns arrive in
	 * continuation rows, then one door request per second, each rebuilt a second later.
	 */
	static void AppendFoldHistory(FNavigationStateModel& Model, int32 Columns, int32 Doors)
	{
		for (int32 Y = 0; Y < Columns; ++Y)
		{
			for (int32 X = 0; X < Columns; ++X)
			{
				for (int32 Layer = 0; Layer < FoldLayers; ++Layer)
				{
					AppendFoldTile(Model, 1., {X, Y, Layer}, ENavigationTileState::Rebuilt, -1.);
				}
			}
		}

		TArray<FIntPoint> Marked;
		for (int32 Y = 0; Y < Columns; ++Y)
		{
			for (int32 X = 0; X < Columns; ++X)
			{
				Marked.Add(FIntPoint(X, Y));
			}
		}
		FNavigationStateEvent Rebuild;
		Rebuild.Kind = ENavigationRecordKind::Dirty;
		Rebuild.NavDataId = 1;
		Rebuild.Time = 2.;
		Rebuild.DirtySequence = 1;
		Rebuild.Source = TEXT("Rebuild");
		Rebuild.TileMarks = Marked.Num();
		Rebuild.Bounds = FBox(FVector::ZeroVector, FVector(Columns * FoldTileSize, Columns * FoldTileSize, 100.));
		Rebuild.MarkedTiles.Append(Marked.GetData(), FMath::Min(Marked.Num(), FNavMeshDirtyStats::MaxMarkedTilesPerEvent));
		Model.Append(MoveTemp(Rebuild));
		for (int32 First = FNavMeshDirtyStats::MaxMarkedTilesPerEvent; First < Marked.Num(); First += FNavMeshDirtyStats::MaxMarkedTilesPerEvent)
		{
			FNavigationStateEvent Marks;
			Marks.Kind = ENavigationRecordKind::DirtyMarks;
			Marks.NavDataId = 1;
			Marks.Time = 2.;
			Marks.DirtySequence = 1;
			Marks.TileMarks = Marked.Num();
			Marks.MarkedTiles.Append(Marked.GetData() + First, FMath::Min(Marked.Num() - First, FNavMeshDirtyStats::MaxMarkedTilesPerEvent));
			Model.Append(MoveTemp(Marks));
		}
		for (int32 Y = 0; Y < Columns; ++Y)
		{
			for (int32 X = 0; X < Columns; ++X)
			{
				for (int32 Layer = 0; Layer < FoldLayers; ++Layer)
				{
					AppendFoldTile(Model, 3., {X, Y, Layer}, ENavigationTileState::Rebuilt, 5.);
				}
			}
		}

		for (int32 Door = 0; Door < Doors; ++Door)
		{
			const FIntPoint Column(Door * 7 % Columns, Door * 3 % Columns);
			const double Time = 4. + Door;
			FNavigationStateEvent Dirty;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.NavDataId = 1;
			Dirty.Time = Time;
			Dirty.DirtySequence = 2 + Door;
			Dirty.Source = FString::Printf(TEXT("Door%d"), Door % 5);
			Dirty.SourcePath = FString::Printf(TEXT("/World/Door%d"), Door);
			Dirty.TileMarks = 1;
			Dirty.MarkedTiles = {Column};
			Dirty.Bounds = GetFoldTileBounds(Column.X, Column.Y, 0).ExpandBy(-10.);
			Model.Append(MoveTemp(Dirty));
			AppendFoldTile(Model, Time + 0.5, {Column.X, Column.Y, 0}, ENavigationTileState::Queued, -1.);
			for (int32 Layer = 0; Layer < FoldLayers; ++Layer)
			{
				AppendFoldTile(Model, Time + 1., {Column.X, Column.Y, Layer}, ENavigationTileState::Rebuilt, 5.);
			}
		}
	}

	static FString DescribeFoldBox(const FBox& Box)
	{
		return Box.IsValid ? FString::Printf(TEXT("(%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)"),
			Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z) : FString(TEXT("none"));
	}

	static FString DescribeFoldTotals(const FNavigationDirtyTotals& Totals)
	{
		return FString::Printf(TEXT("n=%d t=%.3f c=%.3f b=%s f=%d tiles=%d wait=%d kept=%d path=%s rt=%d"), Totals.Requests,
			Totals.LastTime, Totals.LastCompletedTime, *DescribeFoldBox(Totals.LastBounds), static_cast<int32>(Totals.LastFlags),
			Totals.LastTiles, Totals.LastWaitingTiles, Totals.bLastProgressRetained ? 1 : 0, *Totals.LastSourcePath,
			Totals.bLastSourceSpawnedAtRuntime ? 1 : 0);
	}

	static void DescribeFoldColumns(const TMap<FIntPoint, FNavigationDirtyTotals>& Columns, const TCHAR* Label, FString& Out)
	{
		TArray<FIntPoint> Keys;
		Columns.GetKeys(Keys);
		Keys.Sort([](const FIntPoint& A, const FIntPoint& B)
		{
			return A.Y != B.Y ? A.Y < B.Y : A.X < B.X;
		});
		for (const FIntPoint& Key : Keys)
		{
			Out += FString::Printf(TEXT("%s%d,%d %s\n"), Label, Key.X, Key.Y, *DescribeFoldTotals(Columns.FindChecked(Key)));
		}
	}

	/** Every field a fold writes or keeps: the folded sources, the requests left and the tile states, in a fixed order. */
	static FString DescribeFoldedMesh(const FNavigationCursorMesh& Mesh)
	{
		FString Out;
		TArray<FString> Sources;
		Mesh.FoldedDirtySources.GetKeys(Sources);
		Sources.Sort();
		for (const FString& Source : Sources)
		{
			const FNavigationFoldedDirtySource& Folded = Mesh.FoldedDirtySources.FindChecked(Source);
			Out += FString::Printf(TEXT("S %s path=%s rt=%d inexact=%d %s\n"), *Source, *Folded.SourcePath,
				Folded.bSpawnedAtRuntime ? 1 : 0, Folded.InexactTiles, *DescribeFoldTotals(Folded.Totals));
			DescribeFoldColumns(Folded.TileTotals, TEXT("T "), Out);
			Out += FString::Printf(TEXT("I %s\n"), *DescribeFoldTotals(Folded.InexactTotals));
			DescribeFoldColumns(Folded.InexactTileTotals, TEXT("IT "), Out);
		}
		for (const FNavigationDirtyRequest& Request : Mesh.DirtyRequests)
		{
			Out += FString::Printf(TEXT("R %s %.3f %.3f %d/%d\n"), *Request.Source, Request.Time, Request.CompletedTime,
				Request.GetMarkedTiles().Num(), Request.TileMarks);
		}
		TArray<FNavigationTileKey> Tiles;
		Mesh.Tiles.GetKeys(Tiles);
		Tiles.Sort([](const FNavigationTileKey& A, const FNavigationTileKey& B)
		{
			return A.Y != B.Y ? A.Y < B.Y : A.X != B.X ? A.X < B.X : A.Layer < B.Layer;
		});
		for (const FNavigationTileKey& Key : Tiles)
		{
			const FNavigationCursorTile& Tile = Mesh.Tiles.FindChecked(Key);
			Out += FString::Printf(TEXT("%d,%d,%d s=%d d=%d q=%d since=%.3f queued=%.3f rebuilt=%.3f wait=%.3f\n"), Key.X, Key.Y,
				Key.Layer, static_cast<int32>(Tile.State), Tile.bDirty ? 1 : 0, Tile.bQueued ? 1 : 0,
				Tile.DirtySince == -DBL_MAX ? -1. : Tile.DirtySince, Tile.LastQueued, Tile.LastRebuilt, Tile.LastWait);
		}

		return Out;
	}

	/** Folds AppendFoldHistory after a warm read, so the base state, the kept keyframes and a cached replay all fold. */
	static FString FoldHistory(FNavigationStateModel& Model, int32 Columns, int32 Doors, double Cut,
		FNavigationStateWorkCounters* OutFoldWork = nullptr)
	{
		AppendFoldHistory(Model, Columns, Doors);
		const double End = 5. + Doors;
		FNavigationCursorState Warm;
		Model.ReadAt(End, 1., Warm);
		TArray<FNavigationDirtyRequest> Requests;
		Model.GetDirtyRequests(1, 0., End, Requests);
		FNavigationStateModel::GetWorkCounters() = FNavigationStateWorkCounters();
		Model.FoldBefore(TMap<uint64, double>{{1, Cut}});
		if (OutFoldWork)
		{
			*OutFoldWork = FNavigationStateModel::GetWorkCounters();
		}

		FString Out;
		for (const double Time : {Cut + 0.25, (Cut + End) / 2., End})
		{
			FNavigationCursorState State;
			Model.ReadAt(Time, 1., State);
			Out += FString::Printf(TEXT("At %.3f\n"), Time);
			if (const FNavigationCursorMesh* const Mesh = State.Meshes.Find(1))
			{
				Out += DescribeFoldedMesh(*Mesh);
			}
		}
		Model.GetDirtyRequests(1, 0., End, Requests);
		for (const FNavigationDirtyRequest& Request : Requests)
		{
			Out += FString::Printf(TEXT("Replay %s %.3f %.3f\n"), *Request.Source, Request.Time, Request.CompletedTime);
		}

		return Out;
	}

	/** Requests folded straight out of a mesh: exact, inexact, without recorded tiles, with and without a tile grid. */
	static FString FoldMesh(bool bTileGrid)
	{
		FNavigationCursorMesh Mesh;
		for (int32 Y = 0; Y < 6; ++Y)
		{
			for (int32 X = 0; X < 6; ++X)
			{
				for (int32 Layer = 0; Layer < FoldLayers; ++Layer)
				{
					FNavigationCursorTile& Tile = Mesh.Tiles.FindOrAdd({X, Y, Layer});
					Tile.Bounds = GetFoldTileBounds(X, Y, Layer);
					if ((X + Y + Layer) % 3 == 0)
					{
						Tile.Polygons = MakePolygons(X * 100 + Y * 10 + Layer);
						Tile.PolygonTime = 1.;
					}
				}
			}
		}
		Mesh.MaxTileLayer = FoldLayers - 1;
		if (bTileGrid)
		{
			Mesh.TileGrid = FNavigationRecordedTileGrid{FVector(-50., 0., -20.), FoldTileSize};
		}

		const auto AddRequest = [&Mesh](const TCHAR* Source, double Time, int32 TileMarks, TArray<FIntPoint> Marked, const FBox& Bounds)
		{
			FNavigationDirtyRequest& Request = Mesh.DirtyRequests.AddDefaulted_GetRef();
			Request.Source = Source;
			Request.SourcePath = FString::Printf(TEXT("/World/%s%.0f"), Source, Time);
			Request.Time = Time;
			Request.CompletedTime = Time + 0.5;
			Request.TileMarks = TileMarks;
			Request.SetMarkedTiles(MoveTemp(Marked));
			Request.Bounds = Bounds;
		};
		TArray<FIntPoint> All;
		for (int32 Y = 0; Y < 6; ++Y)
		{
			for (int32 X = 0; X < 6; ++X)
			{
				All.Add(FIntPoint(X, Y));
			}
		}
		AddRequest(TEXT("Rebuild"), 1., All.Num(), All, FBox(FVector::ZeroVector, FVector(600., 600., 100.)));
		AddRequest(TEXT("Door"), 2., 1, {FIntPoint(2, 3)}, GetFoldTileBounds(2, 3, 0).ExpandBy(-10.));
		AddRequest(TEXT("Door"), 3., 2, {FIntPoint(4, 4), FIntPoint(5, 4)}, FBox(FVector(410., 410., 0.), FVector(590., 490., 30.)));
		AddRequest(TEXT("Wall"), 4., 5, {FIntPoint(1, 1)}, FBox(FVector(110., 110., 0.), FVector(390., 190., 30.)));
		AddRequest(TEXT("Wall"), 5., 3, {}, FBox(FVector(10., 410., 0.), FVector(190., 590., 30.)));
		AddRequest(TEXT("Outside"), 6., 2, {FIntPoint(40, 40), FIntPoint(41, 40)}, FBox(FVector(4000.), FVector(4200.)));
		AddRequest(TEXT("Late"), 20., 1, {FIntPoint(0, 0)}, GetFoldTileBounds(0, 0, 0));
		Mesh.FoldDirtyRequestsBefore(10.);

		return DescribeFoldedMesh(Mesh);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFoldRecordedStateTest,
	"System.Navigation.Insights.Rewind.State.FoldMatchesRecordedState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFoldRecordedStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	// The digest includes the requested bounds retained in each source's folded totals.
	struct FExpected
	{
		const TCHAR* Label;
		const FString& Digest;
		uint32 Crc;
		int32 Length;
	};
	FNavigationStateModel Model;
	const FString History = FoldHistory(Model, 12, 30, 20.);
	const FString Exact = FoldMesh(false);
	const FString Grid = FoldMesh(true);
	const FExpected Expected[] = {
		{TEXT("History"), History, 1707035937u, 121427},
		{TEXT("Mesh"), Exact, 1647585591u, 57070},
		{TEXT("Grid mesh"), Grid, 3154802124u, 56879},
	};
	for (const FExpected& Entry : Expected)
	{
		const uint32 Crc = FCrc::StrCrc32(*Entry.Digest);
		AddInfo(FString::Printf(TEXT("%s digest crc=%u length=%d"), Entry.Label, Crc, Entry.Digest.Len()));
		TestEqual(*FString::Printf(TEXT("%s folds to the recorded state"), Entry.Label), Crc, Entry.Crc);
		TestEqual(*FString::Printf(TEXT("%s digest has the recorded length"), Entry.Label), Entry.Digest.Len(), Entry.Length);
	}
	TestTrue(TEXT("The navmesh-wide rebuild folds into per-column totals"), History.Contains(TEXT("S Rebuild")));
	TestTrue(TEXT("The inexact wall folds into inexact column totals"), Exact.Contains(TEXT("IT ")));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFoldWorkBoundTest,
	"System.Navigation.Insights.Rewind.State.FoldWorkBound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFoldWorkBoundTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	constexpr int32 Columns = 40;
	constexpr int32 Doors = 60;
	FNavigationStateModel Model;
	FNavigationStateWorkCounters Work;
	FoldHistory(Model, Columns, Doors, 30., &Work);
	const int64 Tiles = Columns * Columns * FoldLayers;
	const int64 MarkedColumns = Columns * Columns + Doors;
	AddInfo(FString::Printf(TEXT("Fold work: events=%lld states=%lld requests=%lld column_lookups=%lld focus_tiles=%lld "
		"inexact_tiles=%lld dirty_tiles=%lld column_checks=%lld"), Work.FoldedEvents, Work.FoldedStates, Work.FoldedDirtyRequests,
		Work.ColumnFocusLookups, Work.FocusTileVisits, Work.InexactTileVisits, Work.DirtyTileVisits, Work.MarkedColumnChecks));
	TestTrue(TEXT("The base state and the kept keyframes fold"), Work.FoldedStates >= 3);
	TestTrue(TEXT("The navmesh-wide rebuild and the early doors fold"), Work.FoldedDirtyRequests >= Work.FoldedStates);
	// A folded state may visit each of its tiles twice; each folded column then costs only its own layers.
	const int64 FocusBound = Work.FoldedStates * (2 * Tiles + 2 * FoldLayers * MarkedColumns);
	TestTrue(*FString::Printf(TEXT("Focus work %lld stays within %lld"), Work.FocusTileVisits + Work.InexactTileVisits, FocusBound),
		Work.FocusTileVisits + Work.InexactTileVisits <= FocusBound);
	// Each folded dirty request visits the layers of its own columns, never every tile again.
	const int64 DirtyBound = FoldLayers * MarkedColumns;
	TestTrue(*FString::Printf(TEXT("Dirty marking work %lld stays within %lld"), Work.DirtyTileVisits, DirtyBound),
		Work.DirtyTileVisits <= DirtyBound);
	const int64 MarkedColumnBound = 8 * (Work.FoldedEvents + MarkedColumns + DirtyBound);
	TestTrue(*FString::Printf(TEXT("Marked-column checks %lld stay within %lld"), Work.MarkedColumnChecks, MarkedColumnBound),
		Work.MarkedColumnChecks <= MarkedColumnBound);

	return !HasAnyErrors();
}

#endif
