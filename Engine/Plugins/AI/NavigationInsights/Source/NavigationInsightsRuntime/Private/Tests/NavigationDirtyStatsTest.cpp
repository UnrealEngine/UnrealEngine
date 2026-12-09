// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavMeshDirtyStats.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationDirtyArea.h"
#include "AI/Navigation/NavigationElement.h"
#include "Components/SceneComponent.h"
#include "Containers/Map.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityHandle.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavMesh/NavigationDebugRecordQueue.h"
#include "NavMesh/NavigationHistogram.h"
#include "NavMesh/NavigationTileDebug.h"
#include "NavigationData.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationDebugObserver.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "NavigationPathfindingTrace.h"
#include "Tests/NavigationInsightsTestAccess.h"
#include "ObjectTraceDefines.h"
#include "Templates/SharedPointer.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/NavigationDirtyStatsTestSource.h"
#include "Trace/Trace.h"
#include "UObject/Package.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Navigation::DirtyStatsTest
{

	static FNavigationDirtyArea MakeArea(uint64 SourceId)
	{
		const TSharedRef<FNavigationElement> Element = MakeShared<FNavigationElement>(*GetTransientPackage(), SourceId);

		return FNavigationDirtyArea(FBox(FVector::ZeroVector, FVector(100.)), ENavigationDirtyFlag::All, Element);
	}

	static FNavMeshDirtyStatsCounts MakeCounts(uint64 Marks)
	{
		FNavMeshDirtyStatsCounts Counts;
		Counts.DirtyEvents = 1;
		Counts.TileMarks = Marks;

		return Counts;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsWindowsTest,
	"System.Navigation.Insights.DirtyStats.WindowsAndRanking",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsWindowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea First = MakeArea(1);
	const FNavigationDirtyArea Second = MakeArea(2);
	Stats.RecordDirtyArea(First, MakeCounts(10), 0.);
	Stats.RecordDirtyArea(Second, MakeCounts(30), 0.);
	Stats.RecordDirtyArea(First, MakeCounts(5), 5.);
	FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(5.);
	if (!TestEqual(TEXT("Both sources ranked"), Snapshot.Last60Seconds.Sources.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("Largest mark count ranks first"), Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(30));
	TestEqual(TEXT("First source aggregates its events"), Snapshot.Last60Seconds.Sources[1].Counts.TileMarks, uint64(15));
	TestEqual(TEXT("Row limit enforced"), Stats.GetSnapshot(5., 1).Last60Seconds.Sources.Num(), 1);
	Snapshot = Stats.GetSnapshot(60.);
	TestEqual(TEXT("60 s source window retains its oldest coarse bucket"), Snapshot.Last60Seconds.Sources.Num(), 2);
	Snapshot = Stats.GetSnapshot(65.);
	TestEqual(TEXT("Source window retains the next coarse bucket"), Snapshot.Last60Seconds.Sources.Num(), 1);
	Snapshot = Stats.GetSnapshot(70.);
	TestTrue(TEXT("Quiet source window is empty"), Snapshot.Last60Seconds.Sources.IsEmpty());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsSourceWindowsTest,
	"System.Navigation.Insights.DirtyStats.SourceWindowBoundaries",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsSourceWindowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea First = MakeArea(1);
	const FNavigationDirtyArea Second = MakeArea(2);
	Stats.RecordDirtyArea(First, MakeCounts(10), 3.);
	Stats.RecordDirtyArea(First, MakeCounts(30), 60.);
	Stats.RecordDirtyArea(Second, MakeCounts(10), 61.);
	FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(62.);
	if (!TestEqual(TEXT("60 s source window contains both sources"), Snapshot.Last60Seconds.Sources.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("Thirteenth source bucket preserves the mark at 3 s"),
		Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(40));
	Snapshot = Stats.GetSnapshot(63., 1);
	TestEqual(TEXT("Source row limit still applies"), Snapshot.Last60Seconds.Sources.Num(), 1);
	Snapshot = Stats.GetSnapshot(65.);
	if (!TestEqual(TEXT("Recent sources remain after oldest source bucket expires"),
		Snapshot.Last60Seconds.Sources.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("Expired source bucket no longer contributes marks"),
		Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(30));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsSourceActivityTest,
	"System.Navigation.Insights.DirtyStats.SourceActivityPrerequisiteAndIdentity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsSourceActivityTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea Area = MakeArea(1);
	for (int32 Epoch = 0; Epoch < 12; ++Epoch)
	{
		Stats.RecordDirtyArea(Area, MakeCounts(0), Epoch * 5.);
	}

	FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(55., 5);
	TestEqual(TEXT("Unmarked requests allocate no source histories"), Snapshot.Last60Seconds.Sources.Num(), 0);
	TestTrue(TEXT("Unmarked requests create no minute source activity"),
		Snapshot.Last60Seconds.Sources.IsEmpty());
	Stats.RecordDirtyArea(Area, MakeCounts(2), 60.);
	Stats.RecordDirtyArea(Area, MakeCounts(3), 65.);
	Stats.RecordDirtyArea(Area, MakeCounts(4), 70.);
	Snapshot = Stats.GetSnapshot(70., 5);
	if (!TestEqual(TEXT("Marked requests create one minute source"),
			Snapshot.Last60Seconds.Sources.Num(), 1))
	{
		return false;
	}

	const uint32 SourceId = Snapshot.Last60Seconds.Sources[0].SourceId;
	TestEqual(TEXT("Minute rows count the same activity buckets"),
		Snapshot.Last60Seconds.Sources[0].ActiveBuckets60Seconds, 3);
	TestEqual(TEXT("Source counts include every marked request"),
		Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(9));
	Stats.RecordDirtyArea(MakeArea(2), MakeCounts(1), 70.);
	Snapshot = Stats.GetSnapshot(70., 5);
	if (!TestEqual(TEXT("Two elements owned by one object remain separate sources"),
		Snapshot.Last60Seconds.Sources.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("Adding a source preserves the first identity"),
		Snapshot.Last60Seconds.Sources[0].SourceId, SourceId);
	TestTrue(TEXT("Elements with equal names and paths have distinct identities"),
		Snapshot.Last60Seconds.Sources[0].SourceId != Snapshot.Last60Seconds.Sources[1].SourceId);
	TestEqual(TEXT("The identity control uses the same owner path"),
		Snapshot.Last60Seconds.Sources[0].SourcePath, Snapshot.Last60Seconds.Sources[1].SourcePath);
	Snapshot = Stats.GetSnapshot(130., 5);
	if (!TestEqual(TEXT("Source rows survive activity expiry"),
		Snapshot.Last60Seconds.Sources.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("Expired source activity reports zero current buckets"),
		Snapshot.Last60Seconds.Sources[0].ActiveBuckets60Seconds, 0);
	TestEqual(TEXT("Expiry preserves source-window counts"),
		Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(4));
	TestEqual(TEXT("Expiry preserves source identity"), Snapshot.Last60Seconds.Sources[0].SourceId, SourceId);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsBucketTest,
	"System.Navigation.Insights.DirtyStats.BucketReuseAndTiming",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsBucketTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea Area = MakeArea(1);
	Stats.RecordDirtyArea(Area, MakeCounts(100), 0.);
	Stats.RecordTileCompleted(2.);
	Stats.RecordTileCompleted(4.);
	Stats.RecordTileCompleted(-1.);
	Stats.RecordTileCompleted(-1.);
	const FNavMeshDirtyDebugSnapshot Frame = Stats.GetDebugSnapshot(2.);
	TestEqual(TEXT("The current frame retains all completions"), Frame.CompletedFrame, uint64(4));
	TestEqual(TEXT("Unavailable durations do not reduce frame build time"), Frame.BuildMillisecondsFrame, 6.);
	Stats.RecordDirtyArea(Area, MakeCounts(7), 60.);
	FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(60.);
	if (!TestEqual(TEXT("Source survives bucket reuse"), Snapshot.Last60Seconds.Sources.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("Source window retains its oldest coarse bucket"),
		Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(107));
	Stats.RecordDirtyArea(Area, MakeCounts(3), 65.);
	Snapshot = Stats.GetSnapshot(65.);
	if (!TestEqual(TEXT("Source survives thirteenth-bucket reuse"), Snapshot.Last60Seconds.Sources.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("Reused source bucket clears old marks"),
		Snapshot.Last60Seconds.Sources[0].Counts.TileMarks, uint64(10));

	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsCapTest,
	"System.Navigation.Insights.DirtyStats.SourceCap",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsCapTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	uint32 FirstId = 0;
	uint32 SecondId = 0;
	for (int32 SourceIndex = 0; SourceIndex < FNavMeshDirtyStats::MaxSources; ++SourceIndex)
	{
		Stats.RecordDirtyArea(MakeArea(SourceIndex), MakeCounts(1), SourceIndex);
		if (SourceIndex <= 1)
		{
			const FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(SourceIndex);
			for (const FNavMeshDirtyStatsSource& Row : Snapshot.Last60Seconds.Sources)
			{
				if (SourceIndex == 0)
				{
					FirstId = Row.SourceId;
				}
				else if (Row.SourceId != FirstId)
				{
					SecondId = Row.SourceId;
				}
			}
		}
	}

	Stats.RecordDirtyArea(MakeArea(0), MakeCounts(1), 256.);
	Stats.RecordDirtyArea(MakeArea(256), MakeCounts(1), 257.);
	FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(257., FNavMeshDirtyStats::MaxSources);
	TestTrue(TEXT("Refreshing a source preserves its identity through eviction"),
		Snapshot.Last60Seconds.Sources.ContainsByPredicate([FirstId](const FNavMeshDirtyStatsSource& Row)
		{
			return Row.SourceId == FirstId;
		}));
	Stats.RecordDirtyArea(MakeArea(1), MakeCounts(1), 258.);
	Snapshot = Stats.GetSnapshot(258., FNavMeshDirtyStats::MaxSources);
	TestFalse(TEXT("Reinserting the least recently seen source assigns a fresh identity"),
		Snapshot.Last60Seconds.Sources.ContainsByPredicate([SecondId](const FNavMeshDirtyStatsSource& Row)
		{
			return Row.SourceId == SecondId;
		}));

	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsReasonTest,
	"System.Navigation.Insights.DirtyStats.UnknownSourceAndSnapshot",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsReasonTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavigationDirtyArea Area;
	FNavigationDirtyArea CopiedArea(Area);
	FNavigationDirtyArea MovedArea(MoveTemp(CopiedArea));
	FNavigationDirtyArea AssignedArea;
	AssignedArea = MovedArea;
	FNavigationDirtyArea MoveAssignedArea;
	MoveAssignedArea = MoveTemp(AssignedArea);
	TestTrue(TEXT("A sourceless request stays unknown after copies and moves"),
		!MoveAssignedArea.OptionalSourceElement);

	FNavMeshDirtyStats Stats;
	FNavMeshDirtyStatsCounts Counts = MakeCounts(4);
	Stats.RecordDirtyArea(MoveAssignedArea, Counts, 0.);
	FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(0.);
	if (!TestEqual(TEXT("Sourceless request has a row"), Snapshot.Last60Seconds.Sources.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("Raw bounds have no known source"), Snapshot.Last60Seconds.Sources[0].Name, FString(TEXT("unknown source")));

	// A navigation bounds change dirties the navmesh without a source; it is named and kept apart from unknown sources.
	const FNavigationDirtyArea BoundsArea(FBox(FVector(-100.), FVector(100.)), ENavigationDirtyFlag::All | ENavigationDirtyFlag::NavigationBounds);
	Stats.RecordDirtyArea(BoundsArea, Counts, 0.);
	const FNavMeshDirtyDebugBox& BoundsEvent = Stats.RecordDirtyGeometry(BoundsArea, 0., {}, 1);
	TestEqual(TEXT("A bounds change event is named"), BoundsEvent.SourceName, FString(TEXT("navigation bounds change")));
	Snapshot = Stats.GetSnapshot(0.);
	TestEqual(TEXT("A bounds change has its own source row"), Snapshot.Last60Seconds.Sources.Num(), 2);
	TestTrue(TEXT("The bounds change row is named"), Snapshot.Last60Seconds.Sources.ContainsByPredicate(
		[](const FNavMeshDirtyStatsSource& Source) { return Source.Name == TEXT("navigation bounds change"); }));

	return !HasAnyErrors();
}
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsEnableTest,
	"System.Navigation.Insights.DirtyStats.AtomicEnableFlag",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsEnableTest::RunTest(const FString& Parameters)
{
	if (UE::Navigation::IsNavigationInsightsActive() || UE::Navigation::IsNavigationInsightsCollectionRequested()
		|| UE::Navigation::IsNavigationTileDebugEnabled() || UE::Navigation::IsNavigationEventsChannelEnabled()
		|| UE::Navigation::IsNavigationPathfindingEnabled() || UE::Navigation::GetNavigationDebugObserver() != nullptr)
	{
		AddInfo(TEXT("An active recording owns navigation state; this isolated gate test is skipped."));
		return true;
	}
	IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!TestNotNull(TEXT("Collection console variable registered"), Variable))
	{
		return false;
	}

	const int32 InitialValue = Variable->GetInt();
	Variable->SetWithCurrentPriority(0);
	UE::Navigation::PollNavigationInsightsGates();
	const bool bExistingRecording = UE::Navigation::IsNavMeshDirtyStatsEnabled();
	Variable->SetWithCurrentPriority(1);
	UE::Navigation::PollNavigationInsightsGates();
	TestTrue(TEXT("One enables the published flag"), UE::Navigation::IsNavMeshDirtyStatsEnabled());
	Variable->SetWithCurrentPriority(0);
	UE::Navigation::PollNavigationInsightsGates();
	TestEqual(TEXT("Zero preserves active recording demand"), UE::Navigation::IsNavMeshDirtyStatsEnabled(), bExistingRecording);
	Variable->SetWithCurrentPriority(-1);
	UE::Navigation::PollNavigationInsightsGates();
	TestTrue(TEXT("Any nonzero value enables collection"), UE::Navigation::IsNavMeshDirtyStatsEnabled());
	Variable->SetWithCurrentPriority(0);
	UE::Navigation::PollNavigationInsightsGates();
	Variable->SetWithCurrentPriority(InitialValue);
	UE::Navigation::PollNavigationInsightsGates();

	return true;
}

#endif

#if WITH_RECAST
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsTileTintTest,
	"System.Navigation.Insights.DirtyStats.DirtyTileTint",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsTileTintTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	// A gate requested before this test, such as the cvar or a trace channel, keeps the observer after the test's
	// collection console variable is cleared, even if no poll has activated it yet.
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled()
		|| GetNavigationDebugObserver())
	{
		AddInfo(TEXT("An active or requested recording owns the observer; this isolated lifecycle test is skipped."));

		return true;
	}

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	IConsoleVariable* const Duration = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.nav.RecentlyBuildTileDisplayTime"));
	if (!TestNotNull(TEXT("Engine recent-tile duration exists"), Duration))
	{
		return false;
	}

	IConsoleVariable* const CollectionVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!CollectionVariable)
	{
		AddInfo(TEXT("The development collection console variable is unavailable in this target."));

		return true;
	}

	const float OriginalDuration = Duration->GetFloat();
	Duration->SetWithCurrentPriority(1.f);
	const int32 PreviousCollectionValue = CollectionVariable->GetInt();
	CollectionVariable->SetWithCurrentPriority(1);
	PollNavigationInsightsGates();
	ON_SCOPE_EXIT
	{
		CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
		PollNavigationInsightsGates();
		Duration->SetWithCurrentPriority(OriginalDuration);
	};

	ARecastNavMesh* const NavMesh = GetMutableDefault<ARecastNavMesh>();
	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	Observer.OnNavDataRegistered(NavMesh);
	const FIntPoint Queued(7, 8);
	const FIntPoint Running(9, 10);
	Observer.OnTileQueued(NavMesh, Queued);
	FNavigationInsightsTestAccess::SeedBaselineTile(*NavMesh, Running, ENavigationDebugTileState::Running);
	TestFalse(TEXT("Queued work alone does not mark a raw reference recent"),
		IsNavigationInsightsTileRecentlyBuilt(*NavMesh, 7));
	TestFalse(TEXT("Running work does not mark a raw reference recent"),
		IsNavigationInsightsTileRecentlyBuilt(*NavMesh, 9));
	Observer.OnTileAdded(NavMesh, FNavTileRef(11));
	TestTrue(TEXT("Only an applied tile reference becomes recent"),
		IsNavigationInsightsTileRecentlyBuilt(*NavMesh, 11));
	TestFalse(TEXT("An invalid reference stays unchanged"),
		IsNavigationInsightsTileRecentlyBuilt(*NavMesh, 0));
	Observer.OnBeforeNavMeshReset(NavMesh);
	TestFalse(TEXT("A mesh reset clears recent references"),
		IsNavigationInsightsTileRecentlyBuilt(*NavMesh, 11));
	CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
	PollNavigationInsightsGates();
	TestTrue(TEXT("Stopping clears the engine observer"), GetNavigationDebugObserver() == nullptr);
	Observer.OnTileAdded(NavMesh, FNavTileRef(12));
	TestFalse(TEXT("An inactive callback creates no recent state"),
		IsNavigationInsightsTileRecentlyBuilt(*NavMesh, 12));
#else
	TestFalse(TEXT("Trace-off builds cannot activate collection"), StartNavigationInsightsCollection());
	TestTrue(TEXT("Trace-off builds leave the engine observer null"), GetNavigationDebugObserver() == nullptr);
#endif

	return true;
}
#endif

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST && OBJECT_TRACE_ENABLED && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsTraceGateTest,
	"System.Navigation.Insights.DirtyStats.TraceCollectionGate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsTraceGateTest::RunTest(const FString& Parameters)
{
	if (UE::Navigation::IsNavigationInsightsActive() || UE::Navigation::IsNavigationInsightsCollectionRequested()
		|| UE::Navigation::IsNavigationTileDebugEnabled() || UE::Navigation::IsNavigationEventsChannelEnabled()
		|| UE::Navigation::IsNavigationPathfindingEnabled() || UE::Navigation::GetNavigationDebugObserver() != nullptr)
	{
		AddInfo(TEXT("An active recording owns navigation state; this isolated gate test is skipped."));
		return true;
	}
	IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!TestNotNull(TEXT("Collection console variable registered"), Variable))
	{
		return false;
	}

	const int32 InitialValue = Variable->GetInt();
	const bool bTraceWasEnabled = UE::Navigation::IsNavigationEventsChannelEnabled();
	const bool bTileTraceWasEnabled = UE::Navigation::IsNavigationTileDebugEnabled();
	const bool bWasCollectionRequested = UE::Navigation::IsNavigationInsightsCollectionRequested();
	const bool bWasCollectionActive = UE::Navigation::IsNavigationInsightsActive();
	INavigationDebugObserver* const PreviousObserver = UE::Navigation::GetNavigationDebugObserver();
	bool bStateRestored = false;
	const auto RestoreFixtureState = [this, Variable, InitialValue, bTraceWasEnabled, bTileTraceWasEnabled,
		bWasCollectionRequested, bWasCollectionActive, PreviousObserver, &bStateRestored]()
	{
		if (bStateRestored)
		{
			return;
		}
		bStateRestored = true;
		Variable->SetWithCurrentPriority(InitialValue);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bTileTraceWasEnabled);
		UE::Navigation::ToggleNavigationEventsChannel(bTraceWasEnabled);
		UE::Navigation::PollNavigationInsightsGates();
		if (bWasCollectionActive)
		{
			UE::Navigation::StartNavigationInsightsCollection();
		}
		else
		{
			UE::Navigation::StopNavigationInsightsCollection();
		}
		TestEqual(TEXT("Cleanup restores the NavigationEvents channel"),
			UE::Navigation::IsNavigationEventsChannelEnabled(), bTraceWasEnabled);
		TestEqual(TEXT("Cleanup restores the NavigationTiles channel"),
			UE::Navigation::IsNavigationTileDebugEnabled(), bTileTraceWasEnabled);
		TestEqual(TEXT("Cleanup restores collection demand"),
			UE::Navigation::IsNavigationInsightsCollectionRequested(), bWasCollectionRequested);
		TestEqual(TEXT("Cleanup restores collection activity"),
			UE::Navigation::IsNavigationInsightsActive(), bWasCollectionActive);
		TestTrue(TEXT("Cleanup restores the published observer"), UE::Navigation::GetNavigationDebugObserver() == PreviousObserver);
		TestEqual(TEXT("Cleanup restores the collection console variable"), Variable->GetInt(), InitialValue);
	};
	ON_SCOPE_EXIT
	{
		RestoreFixtureState();
	};

	Variable->SetWithCurrentPriority(0);
	UE::Navigation::PollNavigationInsightsGates();
	UE::Navigation::ToggleNavigationEventsChannel(false);
	UE::Navigation::PollNavigationInsightsGates();
	const bool bViewers = UE::Navigation::IsNavMeshDirtyStatsEnabled();
	TestTrue(TEXT("Standard trace channel toggle succeeds"), UE::Trace::ToggleChannel(TEXT("NavigationEvents"), true));
	UE::Navigation::PollNavigationInsightsGates();
	TestTrue(TEXT("Navigation events trace enables collection with cvar zero"), UE::Navigation::IsNavMeshDirtyStatsEnabled());
	UE::Navigation::ToggleNavigationEventsChannel(false);
	UE::Navigation::PollNavigationInsightsGates();
	TestEqual(TEXT("Disabling the trace channel restores the viewer gate"),
		UE::Navigation::IsNavMeshDirtyStatsEnabled(), bViewers);
	RestoreFixtureState();

	return !HasAnyErrors();
}
#endif

#if WITH_RECAST && OBJECT_TRACE_ENABLED && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsRecordingDemandTest,
	"System.Navigation.Insights.DirtyStats.RecordingDemandAndIdleCleanup",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsRecordingDemandTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled()
		|| IsNavigationPathfindingEnabled() || GetNavigationDebugObserver())
	{
		AddInfo(TEXT("Existing navigation demand owns collection; the isolated recording test is skipped."));

		return true;
	}

	ON_SCOPE_EXIT
	{
		ToggleNavigationEventsChannel(false);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		PollNavigationInsightsGates();
	};

	ARecastNavMesh* const NavMesh = GetMutableDefault<ARecastNavMesh>();
	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	const FNavigationDirtyArea Area = DirtyStatsTest::MakeArea(1);
	const FIntPoint Tile(7, 8);
	for (const bool bRecordEvents : {true, false})
	{
		const TCHAR* const Channel = bRecordEvents ? TEXT("NavigationEvents") : TEXT("NavigationTiles");
		AddInfo(FString::Printf(TEXT("Independent recording demand: %s"), Channel));
		if (!TestTrue(TEXT("The recording channel accepts demand"), UE::Trace::ToggleChannel(Channel, true)))
		{
			return false;
		}

		PollNavigationInsightsGates();
		if (!TestTrue(TEXT("Recording alone publishes the production observer"),
			GetNavigationDebugObserver() == &Observer))
		{
			return false;
		}

		TestFalse(TEXT("Recording needs no dirty-stats subscription or console demand"),
			IsNavigationInsightsCollectionRequested());
		TestTrue(TEXT("Recording registers collection frame work"), IsNavigationInsightsFrameRegistered());
		Observer.OnNavDataRegistered(NavMesh);
		Observer.OnDirtyAreaMarked(NavMesh, Area, {Tile});
		const double Now = FPlatformTime::Seconds();
		const FNavMeshDirtyDebugSnapshot Snapshot = GetNavMeshDirtyDebugSnapshot(*NavMesh, Now);
		TestFalse(TEXT("Recording demand exposes dirty geometry"), Snapshot.Boxes.IsEmpty());
		TestEqual(TEXT("Only event recording accepts copied text rows"),
			QueueNavMeshDirtyDebugText(*NavMesh, TEXT("Frame: pending=1 running=0 completed=0 build_ms=0.000")), bRecordEvents);
		const FNavigationInsightsTestStorage Active = GetNavigationInsightsTestStorage();
		TestTrue(TEXT("Recording owns collection storage"), Active.Collection > 0);
		TestTrue(TEXT("Recording owns recording storage"), Active.Recording > 0);
		TestEqual(TEXT("Only event recording owns queued text-row storage"), Active.Backlog > 0, bRecordEvents);
		TestTrue(TEXT("Collection lifetime is observable while recording"), Active.CollectionLifetime.IsValid());
		TestTrue(TEXT("Recording lifetime is observable while recording"), Active.RecordingLifetime.IsValid());

		UE::Trace::ToggleChannel(Channel, false);
		TestFalse(TEXT("The selected recording channel releases demand"),
			bRecordEvents ? IsNavigationEventsChannelEnabled() : IsNavigationTileDebugEnabled());
		PollNavigationInsightsGates();
		TestFalse(TEXT("Idle stops collection"), IsNavigationInsightsActive());
		TestFalse(TEXT("Idle removes collection frame work"), IsNavigationInsightsFrameRegistered());
		TestTrue(TEXT("Idle removes the production observer"), GetNavigationDebugObserver() == nullptr);
		TestEqual(TEXT("Idle releases collection and recording storage"),
			GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
		TestFalse(TEXT("Idle destroys the collection owner"), Active.CollectionLifetime.IsValid());
		TestFalse(TEXT("Idle destroys the recording owner"), Active.RecordingLifetime.IsValid());
		Observer.OnDirtyAreaMarked(NavMesh, Area, {Tile});
		TestEqual(TEXT("Late callbacks cannot allocate idle storage"),
			GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
		TestFalse(TEXT("Late callbacks cannot restart frame work"), IsNavigationInsightsFrameRegistered());
	}

	return !HasAnyErrors();
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsRecordingBacklogTest,
	"System.Navigation.Insights.DirtyStats.RecordingBacklog",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsRecordingBacklogTest::RunTest(const FString& Parameters)
{
	const ANavigationData* const Owner = GetDefault<ANavigationData>();
	FNavigationDebugRecordQueue Queue;
	Queue.SetLimits(3., 2, 1024 * 1024);
	const auto AddPolygonRecord = [&Queue, Owner](double TimeStamp, double Now)
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		Record.TimeStamp = TimeStamp;
		Record.Kind = ENavigationDebugRecordKind::Polygon;
		Record.Polygon.Kind = ENavigationTileDebugRecordKind::TileSnapshot;
		Record.Polygon.Data.SetNumZeroed(64);

		return Queue.Enqueue(MoveTemp(Record), Now);
	};
	const auto AddTextRecord = [&Queue, Owner](double TimeStamp, double Now)
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		Record.TimeStamp = TimeStamp;
		Record.Kind = ENavigationDebugRecordKind::Text;
		Record.Text = FString::Printf(TEXT("Tiles: x=1 y=2 layer=0 state=Queued sample=%.1f"), TimeStamp);

		return Queue.Enqueue(MoveTemp(Record), Now);
	};
	TestTrue(TEXT("First polygon record enters the FIFO"), AddPolygonRecord(1., 10.));
	TestTrue(TEXT("Second polygon record enters the FIFO"), AddPolygonRecord(2., 10.1));
	TestEqual(TEXT("A frame budget postpones records without dropping them"),
		Queue.GetDroppedRecords(Owner), uint64(0));
	TestFalse(TEXT("Capacity overflow rejects a polygon record"), AddPolygonRecord(3., 10.2));
	TestEqual(TEXT("Only overflow increments DroppedRecords"),
		Queue.GetDroppedRecords(Owner), uint64(1));

	FNavigationDebugRecord Record;
	TestTrue(TEXT("The oldest record is drained first"), Queue.Dequeue(Record, 12.));
	TestEqual(TEXT("Postponing preserves the original event timestamp"), Record.TimeStamp, 1.);
	const FNavigationDebugRecord* const Head = Queue.Peek(12.);
	if (!TestNotNull(TEXT("The next record is still pending"), Head))
	{
		return false;
	}
	TestEqual(TEXT("Deferral does not change the second timestamp"), Head->TimeStamp, 2.);
	TestTrue(TEXT("The second record follows the first"), Queue.Dequeue(Record, 12.));
	TestEqual(TEXT("FIFO order survives capacity overflow"), Record.TimeStamp, 2.);
	TestFalse(TEXT("A drained record is never re-emitted"), Queue.Dequeue(Record, 12.));
	TestTrue(TEXT("A new polygon event can enter after draining"), AddPolygonRecord(4., 20.));
	TestTrue(TEXT("The maximum backlog age is inclusive"), Queue.Peek(23.) != nullptr);
	TestTrue(TEXT("An expired polygon event leaves the queue"), Queue.Peek(23.01) == nullptr);
	TestEqual(TEXT("Age overflow contributes one drop"), Queue.GetDroppedRecords(Owner), uint64(2));

	TestTrue(TEXT("Drained recording queues retain capacity before reset"),
		UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(Queue) > 0);
	Queue.Reset();
	TestEqual(TEXT("Queue reset releases record and drop-table capacity"),
		UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(Queue), uint64(0));
	Queue.SetLimits(3., 2, 1);
	TestFalse(TEXT("The copied byte bound rejects an oversized polygon record"), AddPolygonRecord(5., 30.));
	TestEqual(TEXT("Byte overflow contributes one drop"), Queue.GetDroppedRecords(Owner), uint64(1));
	TestTrue(TEXT("Text records are never rejected by byte overflow"), AddTextRecord(6., 30.));
	TestTrue(TEXT("Text records are never expired by age"), Queue.Peek(100.) != nullptr);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugRecordQueuePolygonOnlyDropsTest,
	"System.Navigation.Insights.DirtyStats.RecordingBacklog.OnlyPolygonsDrop",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugRecordQueuePolygonOnlyDropsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns window-tile counters; the isolated queue test is skipped."));
		return true;
	}

	const ANavigationData* const Owner = GetDefault<ANavigationData>();
	ResetNavigationWindowTileStats();
	ON_SCOPE_EXIT
	{
		ResetNavigationWindowTileStats();
	};

	FNavigationDebugRecordQueue Queue;
	Queue.SetLimits(5., 2, 2048);

	const auto MakePolygon = [Owner](double TimeStamp, int32 PayloadBytes)
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		Record.TimeStamp = TimeStamp;
		Record.Kind = ENavigationDebugRecordKind::Polygon;
		Record.Polygon.Kind = ENavigationTileDebugRecordKind::TileSnapshot;
		Record.Polygon.Data.SetNumZeroed(PayloadBytes);
		return Record;
	};
	const auto MakeText = [Owner](double TimeStamp, const TCHAR* Label)
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		Record.TimeStamp = TimeStamp;
		Record.Kind = ENavigationDebugRecordKind::Text;
		Record.Text = Label;
		return Record;
	};
	const auto MakeHistogram = [Owner](double TimeStamp, double Value)
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		Record.TimeStamp = TimeStamp;
		Record.Kind = ENavigationDebugRecordKind::Histogram;
		Record.Histogram = {Value};
		return Record;
	};

	// Fill with 2 polygons, then enqueue Text and Histogram: each evicts the oldest polygon and preserves FIFO.
	TestTrue(TEXT("First polygon enqueues"), Queue.Enqueue(MakePolygon(1., 100), 10.));
	TestTrue(TEXT("Second polygon enqueues"), Queue.Enqueue(MakePolygon(2., 100), 10.1));
	TArray<FNavigationDebugRecord> Evicted;
	TestTrue(TEXT("Text never drops on MaxRecords overflow"), Queue.Enqueue(MakeText(3., TEXT("RowA")), 10.2, &Evicted));
	TestEqual(TEXT("Text evicted the oldest polygon"), Evicted.Num(), 1);
	if (Evicted.Num() == 1)
	{
		TestEqual(TEXT("Oldest polygon was evicted first"), Evicted[0].TimeStamp, 1.);
	}
	Evicted.Reset();
	TestTrue(TEXT("Histogram never drops on MaxRecords overflow"), Queue.Enqueue(MakeHistogram(4., 7.), 10.3, &Evicted));
	TestEqual(TEXT("Histogram evicted the remaining polygon"), Evicted.Num(), 1);
	if (Evicted.Num() == 1)
	{
		TestEqual(TEXT("Second polygon was evicted"), Evicted[0].TimeStamp, 2.);
	}

	// Queue now has 2 non-polygon records (at MaxRecords). Adding another Text still succeeds without dropping.
	Evicted.Reset();
	TestTrue(TEXT("Text still enqueues when only non-polygons occupy the queue"),
		Queue.Enqueue(MakeText(5., TEXT("RowB")), 10.4, &Evicted));
	TestEqual(TEXT("No polygon existed to evict"), Evicted.Num(), 0);
	TestEqual(TEXT("Queue keeps all three non-polygon records"), Queue.Num(), 3);

	// A new polygon is rejected while queue is at/over MaxRecords.
	TestFalse(TEXT("Polygon is rejected when over MaxRecords"), Queue.Enqueue(MakePolygon(6., 64), 10.5));
	TestEqual(TEXT("Overflow drop counter counts 2 evicted + 1 rejected polygon"),
		GetNavigationWindowTileStats().QueuePolygonsDroppedOverflow, int64(3));

	// Age: advancing well past MaxAge does not drop Text or Histogram; FIFO order is preserved.
	FNavigationDebugRecord Out;
	TestTrue(TEXT("Old Text survives past MaxAge"), Queue.Dequeue(Out, 100.));
	TestEqual(TEXT("First out is RowA"), Out.Text, FString(TEXT("RowA")));
	TestTrue(TEXT("Old Histogram survives past MaxAge"), Queue.Dequeue(Out, 100.));
	TestEqual(TEXT("Second out is Histogram"), Out.Kind, ENavigationDebugRecordKind::Histogram);
	TestTrue(TEXT("Third out is RowB"), Queue.Dequeue(Out, 100.));
	TestEqual(TEXT("Third out text matches"), Out.Text, FString(TEXT("RowB")));
	TestEqual(TEXT("No age drops occurred for non-polygons"),
		GetNavigationWindowTileStats().QueuePolygonsDroppedAge, int64(0));

	// Byte-limit eviction and age expiration for polygons.
	Queue.Reset();
	Queue.SetLimits(5., 10, 1);
	TestFalse(TEXT("Polygon rejected by byte limit"), Queue.Enqueue(MakePolygon(7., 64), 20.));
	TestTrue(TEXT("Text accepted even under 1-byte limit"), Queue.Enqueue(MakeText(8., TEXT("RowC")), 20.));
	TestTrue(TEXT("Histogram accepted even under 1-byte limit"), Queue.Enqueue(MakeHistogram(9., 1.), 20.));
	TestEqual(TEXT("Non-polygons kept under tight byte limit"), Queue.Num(), 2);

	Queue.Reset();
	Queue.SetLimits(5., 10, FNavigationDebugRecordQueue::MaximumBytes);
	TestTrue(TEXT("Polygon enqueues for age test"), Queue.Enqueue(MakePolygon(10., 64), 30.));
	TestTrue(TEXT("Expired polygon drops on Peek"), Queue.Peek(36.) == nullptr);
	TestEqual(TEXT("Age drop counter incremented for expired polygon"),
		GetNavigationWindowTileStats().QueuePolygonsDroppedAge, int64(1));

	// TileRemoved records are never evicted by Text/Histogram overflow so playback does not miss removals.
	Queue.Reset();
	Queue.SetLimits(5., 2, FNavigationDebugRecordQueue::MaximumBytes);
	FNavigationDebugRecord Removal;
	Removal.Owner = Owner;
	Removal.TimeStamp = 11.;
	Removal.Kind = ENavigationDebugRecordKind::Polygon;
	Removal.Polygon.Kind = ENavigationTileDebugRecordKind::TileRemoved;
	TestTrue(TEXT("TileRemoved enqueues"), Queue.Enqueue(MoveTemp(Removal), 40.));
	TestTrue(TEXT("Snapshot enqueues after TileRemoved"), Queue.Enqueue(MakePolygon(12., 64), 40.1));
	Evicted.Reset();
	TestTrue(TEXT("Text evicts the TileSnapshot, not the TileRemoved"), Queue.Enqueue(MakeText(13., TEXT("RowD")), 40.2, &Evicted));
	TestEqual(TEXT("One snapshot evicted"), Evicted.Num(), 1);
	if (Evicted.Num() == 1)
	{
		TestEqual(TEXT("Evicted record is the TileSnapshot"), Evicted[0].Polygon.Kind, ENavigationTileDebugRecordKind::TileSnapshot);
	}
	TestTrue(TEXT("First dequeued record is the preserved TileRemoved"), Queue.Dequeue(Out, 100.));
	TestEqual(TEXT("Preserved record is TileRemoved even past MaxAge"), Out.Polygon.Kind, ENavigationTileDebugRecordKind::TileRemoved);
	TestTrue(TEXT("Second dequeued record is RowD"), Queue.Dequeue(Out, 100.));
	TestEqual(TEXT("RowD follows TileRemoved"), Out.Text, FString(TEXT("RowD")));

	// Only TileSnapshot polygon records are evictable; PathTileDropped, ChannelSettings and ViewerWindow survive overflow and age.
	for (const ENavigationTileDebugRecordKind ProtectedKind : {
		ENavigationTileDebugRecordKind::PathTileDropped,
		ENavigationTileDebugRecordKind::ChannelSettings,
		ENavigationTileDebugRecordKind::ViewerWindow})
	{
		Queue.Reset();
		Queue.SetLimits(5., 2, FNavigationDebugRecordQueue::MaximumBytes);
		FNavigationDebugRecord Protected;
		Protected.Owner = Owner;
		Protected.TimeStamp = 14.;
		Protected.Kind = ENavigationDebugRecordKind::Polygon;
		Protected.Polygon.Kind = ProtectedKind;
		TestTrue(TEXT("Protected non-snapshot polygon record enqueues"), Queue.Enqueue(MoveTemp(Protected), 50.));
		TestTrue(TEXT("Snapshot enqueues after protected record"), Queue.Enqueue(MakePolygon(15., 64), 50.1));
		Evicted.Reset();
		TestTrue(TEXT("Text evicts the TileSnapshot, not the protected record"),
			Queue.Enqueue(MakeText(16., TEXT("RowE")), 50.2, &Evicted));
		TestEqual(TEXT("One snapshot evicted while protected record stays"), Evicted.Num(), 1);
		if (Evicted.Num() == 1)
		{
			TestEqual(TEXT("Evicted record is TileSnapshot"), Evicted[0].Polygon.Kind, ENavigationTileDebugRecordKind::TileSnapshot);
		}
		TestTrue(TEXT("First dequeued record is the protected kind even past MaxAge"), Queue.Dequeue(Out, 110.));
		TestEqual(TEXT("Protected record kind matches"), Out.Polygon.Kind, ProtectedKind);
		TestTrue(TEXT("Second dequeued record is RowE"), Queue.Dequeue(Out, 110.));
		TestEqual(TEXT("RowE follows protected record"), Out.Text, FString(TEXT("RowE")));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsRecordingSettingsTest,
	"System.Navigation.Insights.DirtyStats.RecordingSettingLimits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsRecordingSettingsTest::RunTest(const FString& Parameters)
{
	struct FSettingLimit
	{
		const TCHAR* Name;
		float Minimum;
		float Maximum;
		int32 (*ReadEffective)() = nullptr;
	};
	const FSettingLimit Limits[] =
	{
		{TEXT("ai.debug.nav.Recording.RecordsPerFrame"), 1.f, 1024.f},
		{TEXT("ai.debug.nav.Recording.BacklogSeconds"), 0.f, 60.f},
		{TEXT("ai.debug.nav.Recording.MetricsRate"), 0.1f, 60.f},
		{TEXT("ai.debug.nav.Tiles.WindowTiles"), 1.f, 63.f, &UE::Navigation::GetNavigationTileDebugWindow},
		{TEXT("ai.debug.nav.Tiles.BytesPerSecond"), 1024.f, 16777216.f, &UE::Navigation::GetNavigationTileDebugBytesPerSecond}
	};
	for (const FSettingLimit& Limit : Limits)
	{
		IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(Limit.Name);
		if (!TestNotNull(Limit.Name, Variable))
		{
			continue;
		}

		const FString Original = Variable->GetString();
		Variable->SetWithCurrentPriority(TEXT("2147483647"));
		UE::Navigation::PollNavigationInsightsGates();
		TestEqual(FString::Printf(TEXT("%s has an effective maximum"), Limit.Name),
			Limit.ReadEffective ? static_cast<float>(Limit.ReadEffective()) : Variable->GetFloat(), Limit.Maximum);
		if (Limit.ReadEffective)
		{
			TestEqual(TEXT("Reading a polygon limit preserves the raw console value"), Variable->GetInt(), MAX_int32);
		}
		Variable->SetWithCurrentPriority(TEXT("-1"));
		UE::Navigation::PollNavigationInsightsGates();
		TestEqual(FString::Printf(TEXT("%s has an effective lower bound"), Limit.Name),
			Limit.ReadEffective ? static_cast<float>(Limit.ReadEffective()) : Variable->GetFloat(), Limit.Minimum);
		if (Limit.ReadEffective)
		{
			TestEqual(TEXT("Reading a polygon limit preserves its negative console value"), Variable->GetInt(), -1);
		}
		Variable->SetWithCurrentPriority(*Original);
		UE::Navigation::PollNavigationInsightsGates();
	}

	IConsoleVariable* const Duration = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.nav.RecentlyBuildTileDisplayTime"));
	if (Duration)
	{
		const float Original = Duration->GetFloat();
		Duration->SetWithCurrentPriority(1000.f);
		TestEqual(TEXT("Runtime hold has an effective maximum"),
			UE::Navigation::GetNavMeshDirtyDebugRecentTileDuration(), 10.f);
		Duration->SetWithCurrentPriority(-1.f);
		TestEqual(TEXT("Runtime hold has an effective lower bound"),
			UE::Navigation::GetNavMeshDirtyDebugRecentTileDuration(), 0.f);
		Duration->SetWithCurrentPriority(Original);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsSourceOriginTest,
	"System.Navigation.Insights.DirtyStats.SourceSpawnOrigin",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsSourceOriginTest::RunTest(const FString& Parameters)
{
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("A game world exists"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	World->PersistentLevel->bAlreadyInitializedNetworkActors = true;
	AActor* const Actor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("A runtime source actor exists"), Actor))
	{
		return false;
	}

	USceneComponent* const Component = NewObject<USceneComponent>(Actor);
	const TSharedRef<FNavigationElement> Element = MakeShared<FNavigationElement>(*Component);
	TestTrue(TEXT("A runtime actor without data layers still belongs to base navigation"),
		Element->IsInBaseNavigationData());
	const FNavigationDirtyArea Area(FBox(FVector::ZeroVector, FVector(100.)),
		ENavigationDirtyFlag::All, Element);
	FNavMeshDirtyStats Stats;
	TestTrue(TEXT("Base-navigation membership does not hide a runtime-spawned component owner"),
		Stats.RecordDirtyGeometry(Area, 1., {}, 1).bSpawnedAtRuntime);
	UNavigationDirtyStatsTestSource* const Source = NewObject<UNavigationDirtyStatsTestSource>(Actor);
	const TSharedRef<FNavigationElement> SourceElement = MakeShared<FNavigationElement>(*Source);
	TestFalse(TEXT("A non-component source is outside base navigation"),
		SourceElement->IsInBaseNavigationData());
	const FNavigationDirtyArea ObjectArea(Area.Bounds, ENavigationDirtyFlag::All, SourceElement);
	TestTrue(TEXT("An actor-owned source outside base navigation is attributed to its spawned actor"),
		Stats.RecordDirtyGeometry(ObjectArea, 1., {}, 1).bSpawnedAtRuntime);
	// A runtime-created component of a placed actor keeps editor fallback: the resolver only maps it through the editor
	// counterpart of its placed owner, which is the actor the Select action picks.
	TestFalse(TEXT("A runtime-created component starts without the loaded flag"), Component->HasAnyFlags(RF_WasLoaded));
	Actor->SetFlags(RF_WasLoaded);
	TestFalse(TEXT("A component owned by a loaded actor is not labeled as spawned"),
		Stats.RecordDirtyGeometry(Area, 2., {}, 1).bSpawnedAtRuntime);
	TestFalse(TEXT("A loaded level actor source is not labeled as spawned"),
		Stats.RecordDirtyGeometry(ObjectArea, 2., {}, 1).bSpawnedAtRuntime);
	Actor->ClearFlags(RF_WasLoaded);
	Actor->bNetStartup = true;
	TestFalse(TEXT("A runtime-created component of a net startup actor is not labeled as spawned"),
		Stats.RecordDirtyGeometry(Area, 3., {}, 1).bSpawnedAtRuntime);
	Actor->bNetStartup = false;
	TestTrue(TEXT("Clearing the placed-owner state restores the spawned label"),
		Stats.RecordDirtyGeometry(Area, 4., {}, 1).bSpawnedAtRuntime);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsMassEntitySourceTest,
	"System.Navigation.Insights.DirtyStats.MassEntitySourceIdentity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsMassEntitySourceTest::RunTest(const FString& Parameters)
{
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("A game world exists"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	UMassEntitySubsystem* const Subsystem = World->GetSubsystem<UMassEntitySubsystem>();
	const IConsoleVariable* const RuntimeSubsystems = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.RuntimeSubsystemsEnabled"));
	if (!Subsystem && RuntimeSubsystems && !RuntimeSubsystems->GetBool())
	{
		AddInfo(TEXT("Skipped: mass.RuntimeSubsystemsEnabled is off, so game worlds have no Mass entity subsystem."));
		return true;
	}
	if (!TestNotNull(TEXT("The game world has a Mass entity subsystem"), Subsystem))
	{
		return false;
	}

	FMassEntityManager& EntityManager = Subsystem->GetMutableEntityManager();
	const FInstancedStruct Fragments[] = {FInstancedStruct::Make(FTransformFragment())};
	const FMassEntityHandle FirstEntity = EntityManager.CreateEntity(Fragments);
	const FMassEntityHandle SecondEntity = EntityManager.CreateEntity(Fragments);
	ON_SCOPE_EXIT
	{
		for (const FMassEntityHandle& Entity : {FirstEntity, SecondEntity})
		{
			if (EntityManager.IsEntityValid(Entity))
			{
				EntityManager.DestroyEntity(Entity);
			}
		}
	};
	if (!TestTrue(TEXT("Both Mass entities exist"), EntityManager.IsEntityValid(FirstEntity) && EntityManager.IsEntityValid(SecondEntity)))
	{
		return false;
	}

	FNavMeshDirtyStats Stats;
	const FBox Bounds(FVector::ZeroVector, FVector(100.));
	const FNavigationDirtyArea FirstArea(Bounds, ENavigationDirtyFlag::All,
		MakeShared<FNavigationElement>(*Subsystem, FirstEntity.AsNumber()));
	const FNavigationDirtyArea SecondArea(Bounds, ENavigationDirtyFlag::All,
		MakeShared<FNavigationElement>(*Subsystem, SecondEntity.AsNumber()));
	Stats.RecordDirtyArea(FirstArea, UE::Navigation::DirtyStatsTest::MakeCounts(2), 1.);
	Stats.RecordDirtyArea(SecondArea, UE::Navigation::DirtyStatsTest::MakeCounts(1), 1.);
	const FNavMeshDirtyDebugBox FirstEvent = Stats.RecordDirtyGeometry(FirstArea, 1., {}, 2);
	const FNavMeshDirtyDebugBox SecondEvent = Stats.RecordDirtyGeometry(SecondArea, 1., {}, 1);
	const FNavMeshDirtyStatsSnapshot Snapshot = Stats.GetSnapshot(1.);
	if (!TestEqual(TEXT("Each Mass entity has its own source row"), Snapshot.Last60Seconds.Sources.Num(), 2))
	{
		return false;
	}

	const FString SubsystemPath = Subsystem->GetPathName();
	const FString SubsystemName = Subsystem->GetName();
	TestNotEqual(TEXT("Mass entities without a Verse entity have distinct source names"),
		Snapshot.Last60Seconds.Sources[0].Name, Snapshot.Last60Seconds.Sources[1].Name);
	TestNotEqual(TEXT("Mass entity dirty events have distinct source names"), FirstEvent.SourceName, SecondEvent.SourceName);
	for (const FNavMeshDirtyStatsSource& Row : Snapshot.Last60Seconds.Sources)
	{
		TestNotEqual(TEXT("A Mass entity row is not named after the shared subsystem"), Row.Name, SubsystemName);
		TestNotEqual(TEXT("A Mass entity row does not resolve to the shared subsystem"), Row.SourcePath, SubsystemPath);
		TestTrue(TEXT("A Mass entity row in a game world is labeled as spawned"), Row.bSpawnedAtRuntime);
	}
	TestNotEqual(TEXT("A Mass entity event does not resolve to the shared subsystem"), FirstEvent.SourcePath, SubsystemPath);
	TestNotEqual(TEXT("The second Mass entity event does not resolve to the shared subsystem"), SecondEvent.SourcePath, SubsystemPath);
	TestTrue(TEXT("A Mass entity event in a game world is labeled as spawned"), FirstEvent.bSpawnedAtRuntime && SecondEvent.bSpawnedAtRuntime);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsGeometryTest,
	"System.Navigation.Insights.DirtyStats.RecentGeometryAndSnapshot",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsGeometryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea Area = MakeArea(1);
	TArray<FIntPoint> Tiles;
	for (int32 TileIndex = 0; TileIndex < 100; ++TileIndex)
	{
		Tiles.Add(FIntPoint(TileIndex, 0));
	}

	Stats.RecordDirtyArea(Area, MakeCounts(100), 1.);
	Stats.RecordDirtyGeometry(Area, 1., Tiles, 100);
	FNavMeshDirtyDebugSnapshot Snapshot = Stats.GetDebugSnapshot(10.99);
	if (!TestEqual(TEXT("A short dirty event survives the preview interval"), Snapshot.Boxes.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("Exact mark total is preserved beyond the coordinate cap"), Snapshot.Boxes[0].TileMarks, uint32(100));
	TestEqual(TEXT("Coordinates are capped"), Snapshot.Boxes[0].MarkedTiles.Num(), 64);
	TestEqual(TEXT("Recording baselines retain every coordinate beyond the preview cap"), Snapshot.Boxes[0].RecordingMarkedTiles.Num(), 100);
	TestTrue(TEXT("World bounds copied"), Snapshot.Boxes[0].Bounds.Equals(Area.Bounds));
	TestFalse(TEXT("A non-actor source has no known runtime spawn origin"), Snapshot.Boxes[0].bSpawnedAtRuntime);
	const FNavigationDirtyArea Sourceless(Area.Bounds, ENavigationDirtyFlag::Geometry);
	TestFalse(TEXT("An area without a source element is not labeled as spawned"),
		Stats.RecordDirtyGeometry(Sourceless, 1., Tiles, 1).bSpawnedAtRuntime);
	TestEqual(TEXT("Recording attribution preserves the source object path"),
		Snapshot.Boxes[0].SourcePath, GetTransientPackage()->GetPathName());
	Snapshot.Boxes[0].Bounds = FBox(ForceInit);
	const FNavMeshDirtyDebugSnapshot CollectorSnapshot = Stats.GetDebugSnapshot(2.);
	const FNavMeshDirtyDebugBox* const Original = CollectorSnapshot.Boxes.FindByPredicate([&Snapshot](const FNavMeshDirtyDebugBox& Box)
	{
		return Box.SourcePath == Snapshot.Boxes[0].SourcePath;
	});
	if (TestNotNull(TEXT("The edited source remains in the collector"), Original))
	{
		TestTrue(TEXT("Editing a snapshot does not change the collector"), Original->Bounds.IsValid != 0);
	}
	TestTrue(TEXT("History expires exactly at ten seconds"), Stats.GetDebugSnapshot(11.).Boxes.IsEmpty());
	for (int32 EventIndex = 0; EventIndex < FNavMeshDirtyStats::MaxDirtyEvents + 10; ++EventIndex)
	{
		Stats.RecordDirtyGeometry(Area, 20., Tiles, 100);
	}

	Snapshot = Stats.GetDebugSnapshot(20., 768);
	TestEqual(TEXT("Dirty ring count is bounded"), Snapshot.Boxes.Num(), FNavMeshDirtyStats::MaxDirtyEvents);
	Snapshot = Stats.GetDebugSnapshot(20., 7);
	TestEqual(TEXT("Consumer count limit applies"), Snapshot.Boxes.Num(), 7);
	TestEqual(TEXT("Snapshot reports omitted events"), Snapshot.OmittedBoxes, FNavMeshDirtyStats::MaxDirtyEvents - 7);
	TestTrue(TEXT("Negative consumer limit produces no boxes"), Stats.GetDebugSnapshot(20., -1).Boxes.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsCoordinateBudgetTest,
	"System.Navigation.Insights.DirtyStats.RecentDirtyCoordinateBudget",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsCoordinateBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea Area = MakeArea(1);
	TArray<FIntPoint> Tiles;
	for (int32 TileIndex = 0; TileIndex < FNavMeshDirtyStats::MaxRetainedDirtyCoordinates / 4; ++TileIndex)
	{
		Tiles.Add(FIntPoint(TileIndex, 0));
	}

	for (int32 EventIndex = 0; EventIndex < 8; ++EventIndex)
	{
		Stats.RecordDirtyGeometry(Area, 1., Tiles, Tiles.Num());
	}

	const FNavMeshDirtyDebugSnapshot Snapshot = Stats.GetDebugSnapshot(1., FNavMeshDirtyStats::MaxDirtyEvents);
	TestEqual(TEXT("Coordinate pressure evicts complete oldest events"), Snapshot.Boxes.Num(), 3);
	int64 RetainedCoordinates = 0;
	for (const FNavMeshDirtyDebugBox& Event : Snapshot.Boxes)
	{
		TestTrue(TEXT("Every retained baseline keeps its complete marks"), Event.RecordingMarkedTiles == Tiles);
		RetainedCoordinates += static_cast<int64>(Event.MarkedTiles.Num()) + Event.RecordingMarkedTiles.Num();
	}
	TestTrue(TEXT("Aggregate coordinates remain inside the retention budget"), RetainedCoordinates <= FNavMeshDirtyStats::MaxRetainedDirtyCoordinates);
	const uint64 BeforeExpiry = UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(Stats);
	TestTrue(TEXT("Retained coordinate allocations remain below four megabytes"), BeforeExpiry < 4 * 1024 * 1024);
	Stats.RecordQueueSample(11., 0);
	TestTrue(TEXT("Quiet collection releases expired dirty geometry"), Stats.GetDebugSnapshot(11.).Boxes.IsEmpty());
	TestTrue(TEXT("Quiet collection frees the retained coordinate allocation"),
		UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(Stats) < BeforeExpiry / 10);
	Tiles.SetNum(FNavMeshDirtyStats::MaxRetainedDirtyCoordinates + 1);
	for (int32 TileIndex = 0; TileIndex < Tiles.Num(); ++TileIndex)
	{
		Tiles[TileIndex] = FIntPoint(TileIndex, 0);
	}
	Stats.RecordDirtyGeometry(Area, 20., Tiles, Tiles.Num());
	const FNavMeshDirtyDebugSnapshot Oversized = Stats.GetDebugSnapshot(20.);
	if (TestEqual(TEXT("A single oversized newest event remains available"), Oversized.Boxes.Num(), 1))
	{
		TestTrue(TEXT("Oversized newest events keep complete baseline marks"), Oversized.Boxes[0].RecordingMarkedTiles == Tiles);
	}
	Stats.RecordDirtyGeometry(Area, 20., TConstArrayView<FIntPoint>(Tiles.GetData(), 1), 1);
	TestEqual(TEXT("A later event evicts the oversized predecessor"), Stats.GetDebugSnapshot(20.).Boxes.Num(), 1);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsSpatialHistoryTest,
	"System.Navigation.Insights.DirtyStats.TileAndQueueHistory",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsSpatialHistoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	FNavMeshDirtyStats Stats;
	const FNavigationDirtyArea Area = MakeArea(1);
	for (int32 BucketIndex = 0; BucketIndex < 12; ++BucketIndex)
	{
		Stats.RecordDirtyArea(Area, MakeCounts(1), BucketIndex * 5.);
	}

	FNavMeshDirtyStatsSnapshot SourceSnapshot = Stats.GetSnapshot(59.);
	if (!TestEqual(TEXT("The source snapshot retains its source"), SourceSnapshot.Last60Seconds.Sources.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("Source activity counts distinct five-second buckets"),
		SourceSnapshot.Last60Seconds.Sources[0].ActiveBuckets60Seconds, 12);
	SourceSnapshot = Stats.GetSnapshot(64.);
	if (!TestEqual(TEXT("The later source snapshot retains its source"), SourceSnapshot.Last60Seconds.Sources.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("Issue activity expires even while coarse totals retain a bucket"),
		SourceSnapshot.Last60Seconds.Sources[0].ActiveBuckets60Seconds, 11);
	for (int32 QueueIndex = 0; QueueIndex < 4; ++QueueIndex)
	{
		Stats.RecordQueueSample(QueueIndex * 5., QueueIndex + 1);
	}

	TestEqual(TEXT("Four samples detect three consecutive growth buckets"), Stats.GetDebugSnapshot(15.).QueueGrowingBuckets, 3);
	Stats.RecordQueueSample(15., 1);
	TestEqual(TEXT("A shrinking queue breaks consecutive growth"), Stats.GetDebugSnapshot(15.).QueueGrowingBuckets, 0);
	TestEqual(TEXT("A missing bucket cannot imply growth"), Stats.GetDebugSnapshot(25.).QueueGrowingBuckets, 0);
	FNavMeshDirtyStats LongerGrowth;
	for (int32 QueueIndex = 0; QueueIndex < 8; ++QueueIndex)
	{
		LongerGrowth.RecordQueueSample(QueueIndex * 5., QueueIndex + 1);
	}
	TestEqual(TEXT("Queue growth survives wrapping the four-bucket ring"), LongerGrowth.GetDebugSnapshot(35.).QueueGrowingBuckets, 7);
	FNavMeshDirtyDebugBox Tile;
	Tile.Bounds = Area.Bounds;
	Tile.Tile = FIntPoint(3, 4);
	Tile.BuildMilliseconds = 7.;
	Tile.WaitMilliseconds = 6000.;
	for (int32 BuildIndex = 0; BuildIndex < 5; ++BuildIndex)
	{
		Tile.Time = BuildIndex * 12.;
		Stats.RecordCompletedGeometry(Tile);
	}

	FNavMeshDirtyDebugSnapshot Snapshot = Stats.GetDebugSnapshot(49.);
	if (!TestEqual(TEXT("Only the recent completion box remains"), Snapshot.Boxes.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("Completion includes build time"), Snapshot.Boxes[0].BuildMilliseconds, 7.);
	Tile.Time = 60.;
	Stats.RecordCompletedGeometry(Tile);
	Snapshot = Stats.GetDebugSnapshot(60.);
	if (!TestEqual(TEXT("The minute boundary retains one completion box"), Snapshot.Boxes.Num(), 1))
	{
		return false;
	}
	for (int32 BuildIndex = 0; BuildIndex < FNavMeshDirtyStats::MaxCompletedTiles + 1; ++BuildIndex)
	{
		Tile.Time = 80.;
		Stats.RecordCompletedGeometry(Tile);
	}

	Snapshot = Stats.GetDebugSnapshot(80., 768);
	TestEqual(TEXT("Finished ring is bounded"), Snapshot.Boxes.Num(), FNavMeshDirtyStats::MaxCompletedTiles);

	return true;
}

#if WITH_RECAST
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyStatsInfoTest,
	"System.Navigation.Insights.DirtyStats.NavmeshInfo",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyStatsInfoTest::RunTest(const FString& Parameters)
{
	const ARecastNavMesh* const NavMesh = GetDefault<ARecastNavMesh>();
	const FNavMeshDirtyDebugInfo Info = UE::Navigation::GatherNavMeshDirtyDebugInfo(*NavMesh);
	const FNavDataConfig& Config = NavMesh->GetConfig();
	TestEqual(TEXT("Actor identity is copied"), Info.ActorName, NavMesh->GetName());
	TestEqual(TEXT("Concrete navdata class is copied"), Info.ClassName, NavMesh->GetClass()->GetName());
	TestEqual(TEXT("Agent name is copied"), Info.AgentName, Config.Name.ToString());
	TestEqual(TEXT("Agent radius is independent of project agent count"), Info.AgentRadius, Config.AgentRadius);
	TestEqual(TEXT("Agent height is copied"), Info.AgentHeight, Config.AgentHeight);
	TestEqual(TEXT("Default resolution cell size is copied"), Info.CellSize,
		NavMesh->GetCellSize(ENavigationDataResolution::Default));
	TestEqual(TEXT("Tile size is copied"), Info.TileSize, static_cast<double>(NavMesh->GetTileSizeUU()));
	TestEqual(TEXT("No navigation system means no supported-agent index"), Info.SupportedAgentIndex, INDEX_NONE);
	TestFalse(TEXT("An unassociated navdata is not the default"), Info.bDefault);
	TestFalse(TEXT("An unassociated navdata does not imply invokers"), Info.bInvokerGeneration);
	TestFalse(TEXT("Generation mode has a display value"), Info.GenerationMode.IsEmpty());

	return true;
}
#endif



IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationHistogramSnapshotTest,
	"System.Navigation.Insights.Histogram.SnapshotValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationHistogramSnapshotTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	TestEqual(TEXT("Recording drops keep their series name"),
		GetHistogramMetricName(ENavigationHistogramMetric::DroppedRecords), FName("DroppedRecords"));
	TestEqual(TEXT("Count is not a series"), GetHistogramMetricName(ENavigationHistogramMetric::Count), FName(NAME_None));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtySourceIssueIdentityTest,
	"System.Navigation.Insights.DirtyStats.SourceIssueIdentity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtySourceIssueIdentityTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	const FNavMeshDirtyIssueThresholds Thresholds;
	FNavMeshDirtyStats Stats;
	const TSharedRef<FNavigationElement> First = MakeShared<FNavigationElement>(
		*GetTransientPackage(), 1);
	const TSharedRef<FNavigationElement> Second = MakeShared<FNavigationElement>(
		*GetTransientPackage(), 2);
	const FBox Bounds(FVector::ZeroVector, FVector(100.));
	const FNavigationDirtyArea FirstArea(Bounds, ENavigationDirtyFlag::All, First);
	const FNavigationDirtyArea SecondArea(Bounds, ENavigationDirtyFlag::All, Second);
	FNavMeshDirtyStatsCounts Counts;
	Counts.DirtyEvents = 1;
	for (int32 Epoch = 0; Epoch < 12; ++Epoch)
	{
		Stats.RecordDirtyArea(FirstArea, Counts, Epoch * 5.);
	}

	FNavMeshDirtyDebugSnapshot Snapshot;
	Snapshot.Stats = Stats.GetSnapshot(55., 5);
	TArray<FNavMeshDirtyIssue> Issues;
	EvaluateDirtyIssues(Snapshot, Issues, Thresholds);
	TestTrue(TEXT("Repeated unmarked requests cannot report rebuilding activity"), Issues.IsEmpty());
	Counts.TileMarks = 1;
	for (int32 Epoch = 12; Epoch < 24; ++Epoch)
	{
		Stats.RecordDirtyArea(FirstArea, Counts, Epoch * 5.);
		Stats.RecordDirtyArea(SecondArea, Counts, Epoch * 5.);
	}

	Snapshot.Stats = Stats.GetSnapshot(115., 5);
	EvaluateDirtyIssues(Snapshot, Issues, Thresholds);
	if (!TestEqual(TEXT("Equal source names, paths and centers yield two persistent issues"),
		Issues.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("The identity control uses the same source path"),
		Issues[0].SourcePath, Issues[1].SourcePath);
	TestEqual(TEXT("The identity control uses the same source name"),
		Issues[0].SourceName, Issues[1].SourceName);
	TestTrue(TEXT("The identity control uses the same center"),
		Issues[0].Bounds.GetCenter() == Issues[1].Bounds.GetCenter());
	TMap<uint32, FNavMeshDirtyIssue> Previous;
	TArray<uint32> Activated;
	TArray<uint32> Cleared;
	bool bAcceptRecords = true;
	const auto Record = [&Activated, &Cleared, &bAcceptRecords](uint32 Id, bool bActive, const FNavMeshDirtyIssue& Issue)
	{
		(bActive ? Activated : Cleared).Add(Id);
		return bAcceptRecords;
	};
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	if (!TestEqual(TEXT("The production recorder retains two independent issue identities"),
		Previous.Num(), 2)
		|| !TestEqual(TEXT("Both sources emit active records"), Activated.Num(), 2))
	{
		return false;
	}

	const uint32 FirstId = Activated[0];
	const uint32 SecondId = Activated[1];
	TestTrue(TEXT("Same-kind same-center sources use distinct IDs"), FirstId != SecondId);
	Activated.Reset();
	Swap(Issues[0], Issues[1]);
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestTrue(TEXT("Reordering sources preserves IDs without emitting updates"),
		Activated.IsEmpty() && Cleared.IsEmpty());
	Issues[0].Bounds = FBox(FVector(100.), FVector(200.));
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Moving a source emits one update"), Activated.Num(), 1);
	if (!Activated.IsEmpty())
	{
		TestEqual(TEXT("Moving a source preserves its stable issue ID"), Activated[0], SecondId);
	}

	TestTrue(TEXT("Moving a source emits no clear for its old center"), Cleared.IsEmpty());
	Issues.RemoveAt(0);
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Removing one source emits one clear record"), Cleared.Num(), 1);
	if (!Cleared.IsEmpty())
	{
		TestEqual(TEXT("The clear record identifies the removed source"), Cleared[0], SecondId);
	}

	TestTrue(TEXT("Clearing one source preserves the other active identity"),
		Previous.Num() == 1 && Previous.Contains(FirstId));
	Issues.Reset();
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Removing both sources emits two independent clear records"),
		Cleared.Num(), 2);
	if (Cleared.IsValidIndex(1))
	{
		TestEqual(TEXT("The final clear uses the remaining stable ID"), Cleared[1], FirstId);
	}

	TestTrue(TEXT("All issue state is released after both sources clear"), Previous.IsEmpty());

	FNavMeshDirtyIssue Wide;
	Wide.Kind = ENavMeshDirtyIssueKind::LargeDirtyArea;
	Wide.Bounds = FBox(FVector(-200.), FVector(200.));
	Wide.Message = TEXT("Wide");
	FNavMeshDirtyIssue Narrow = Wide;
	Narrow.SourceName = TEXT("OtherSource");
	Narrow.Bounds = FBox(FVector(-100.), FVector(100.));
	Narrow.Message = TEXT("Narrow");
	Issues = {Wide, Narrow};
	Activated.Reset();
	Cleared.Reset();
	bAcceptRecords = false;
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Same-center areas emit two active records"), Activated.Num(), 2);
	TestTrue(TEXT("Rejected active records are not stored as recorded"), Previous.IsEmpty());
	Activated.Reset();
	bAcceptRecords = true;
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Rejected active records are retried"), Activated.Num(), 2);
	TestEqual(TEXT("Same-center areas keep separate identities"), Previous.Num(), 2);
	Issues = {Wide};
	bAcceptRecords = false;
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Clearing one same-center area emits one clear record"), Cleared.Num(), 1);
	TestEqual(TEXT("A rejected clear keeps the cleared issue"), Previous.Num(), 2);
	Cleared.Reset();
	bAcceptRecords = true;
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("A rejected clear is retried"), Cleared.Num(), 1);
	TestEqual(TEXT("The retried clear releases the cleared issue"), Previous.Num(), 1);
	FNavMeshDirtyIssue OtherSource = Wide;
	OtherSource.SourcePath = TEXT("/Game/Other.Other");
	Issues = {Wide, OtherSource};
	Activated.Reset();
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Same-bounds areas from another source emit their own record"), Activated.Num(), 1);
	TestEqual(TEXT("Same-bounds areas from two sources keep separate identities"), Previous.Num(), 2);

	Wide.SourceName = TEXT("FirstSource");
	OtherSource.SourceName = TEXT("SecondSource");
	OtherSource.SourcePath.Reset();
	Issues = {Wide, OtherSource};
	Previous.Reset();
	Activated.Reset();
	Cleared.Reset();
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Same-bounds sources without paths emit independent records"), Activated.Num(), 2);
	TestEqual(TEXT("Source names distinguish issue identities when paths are empty"), Previous.Num(), 2);
	Activated.Reset();
	Swap(Issues[0], Issues[1]);
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestTrue(TEXT("Reordering sources without paths preserves IDs"), Activated.IsEmpty() && Cleared.IsEmpty());
	Issues = {Wide};
	UpdateDirtyIssueRecords(Issues, Previous, Record);
	TestEqual(TEXT("Clearing one source without a path emits one clear"), Cleared.Num(), 1);
	TestEqual(TEXT("The other source without a path remains active"), Previous.Num(), 1);
	for (const ENavMeshDirtyIssueKind Kind : {ENavMeshDirtyIssueKind::GrowingQueue,
		ENavMeshDirtyIssueKind::LargeDirtyArea, ENavMeshDirtyIssueKind::SlowTile})
	{
		Previous.Reset();
		Activated.Reset();
		Cleared.Reset();
		Wide.Kind = Kind;
		Wide.Bounds = FBox(FVector(-10.), FVector(10.));
		Issues = {Wide};
		UpdateDirtyIssueRecords(Issues, Previous, Record);
		if (!TestEqual(TEXT("Each issue kind emits an activation"), Activated.Num(), 1))
		{
			return false;
		}
		const uint32 StableId = Activated[0];
		Activated.Reset();
		Issues[0].Bounds = FBox(FVector(-100.), FVector(100.));
		UpdateDirtyIssueRecords(Issues, Previous, Record);
		TestTrue(TEXT("Expanding an issue updates its identity without a false clear"),
			Activated.Num() == 1 && Activated[0] == StableId && Cleared.IsEmpty() && Previous.Num() == 1);
	}

	return !HasAnyErrors();
}

namespace UE::Navigation::DirtyIssueTest
{
	static int32 CountIssues(const TArray<FNavMeshDirtyIssue>& Issues, ENavMeshDirtyIssueKind Kind)
	{
		int32 Count = 0;
		for (const FNavMeshDirtyIssue& Issue : Issues)
		{
			Count += Issue.Kind == Kind ? 1 : 0;
		}

		return Count;
	}

	static FNavMeshDirtyDebugBox MakeTile(ENavMeshDirtyDebugBoxKind Kind, FIntPoint Coordinate)
	{
		FNavMeshDirtyDebugBox Box;
		Box.Kind = Kind;
		Box.Tile = Coordinate;
		Box.Bounds = FBox(FVector(10., 20., 30.), FVector(40., 50., 60.));

		return Box;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtyIssueRulesTest,
	"System.Navigation.Insights.DirtyStats.IssueRules",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtyIssueRulesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::DirtyIssueTest;

	const FNavMeshDirtyIssueThresholds Defaults;
	TArray<FNavMeshDirtyIssue> Issues;
	FNavMeshDirtyDebugSnapshot Snapshot;
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Empty snapshot is healthy"), Issues.IsEmpty());

	FNavMeshDirtyStatsSource Source;
	Source.Name = TEXT("Moving source");
	Source.SourcePath = TEXT("/Game/Test.Test:PersistentLevel.MovingSource");
	Source.LastBounds = FBox(FVector(1., 2., 3.), FVector(4., 5., 6.));
	Source.ActiveBuckets60Seconds = 9;
	Snapshot.Stats.Last60Seconds.Sources.Add(Source);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Nine active buckets stay hidden"), Issues.IsEmpty());
	Snapshot.Stats.Last60Seconds.Sources[0].ActiveBuckets60Seconds = 10;
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Ten active buckets report a source"),
		CountIssues(Issues, ENavMeshDirtyIssueKind::PersistentSource), 1);
	if (Issues.IsValidIndex(0))
	{
		TestTrue(TEXT("Source bounds survive evaluation"), Issues[0].Bounds == Source.LastBounds);
		TestTrue(TEXT("Source name survives evaluation"), Issues[0].Message.Contains(Source.Name));
		TestEqual(TEXT("The inspector receives the source identity"), Issues[0].SourcePath, Source.SourcePath);
		TestFalse(TEXT("A source issue is not attributed to an arbitrary tile"), Issues[0].bHasTile);
		TestFalse(TEXT("The inspector receives a stable rule identifier"), Issues[0].Rule.IsEmpty());
		TestFalse(TEXT("The rule provides a creator-facing fix"), Issues[0].Fix.IsEmpty());
	}

	Snapshot.Stats.Last60Seconds.Sources[0].ActiveBuckets60Seconds = 12;
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Twelve active buckets report one source"), Issues.Num(), 1);
	Snapshot.Stats.Last60Seconds.Sources.Reset();
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Expired minute source ignores lifetime and ten-second rows"), Issues.IsEmpty());

	Snapshot = FNavMeshDirtyDebugSnapshot();
	Snapshot.QueueGrowingBuckets = 2;
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Two growing buckets stay hidden"), Issues.IsEmpty());
	Snapshot.QueueGrowingBuckets = 3;
	Snapshot.Boxes.Add(MakeTile(ENavMeshDirtyDebugBoxKind::QueuedTile, FIntPoint(1, 2)));
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Three growing buckets report falling behind"),
		CountIssues(Issues, ENavMeshDirtyIssueKind::GrowingQueue), 1);
	if (Issues.IsValidIndex(0))
	{
		TestTrue(TEXT("Queue issue uses queued geometry"), Issues[0].Bounds == Snapshot.Boxes[0].Bounds);
	}

	Snapshot.QueueGrowingBuckets = 0;
	Snapshot.Stats.PendingTiles = 100;
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Queue size alone cannot retain an expired growth issue"), Issues.IsEmpty());

	const ENavMeshDirtyDebugBoxKind TileKinds[] = {
		ENavMeshDirtyDebugBoxKind::QueuedTile,
		ENavMeshDirtyDebugBoxKind::RunningTile,
		ENavMeshDirtyDebugBoxKind::RebuiltTile
	};
	for (const ENavMeshDirtyDebugBoxKind Kind : TileKinds)
	{
		Snapshot = FNavMeshDirtyDebugSnapshot();
		Snapshot.Boxes.Add(MakeTile(Kind, FIntPoint(3, 4)));
		Snapshot.Boxes[0].WaitMilliseconds = -1.;
		EvaluateDirtyIssues(Snapshot, Issues, Defaults);
		TestTrue(TEXT("Unavailable timing stays hidden for every tile state"), Issues.IsEmpty());
		Snapshot.Boxes[0].WaitMilliseconds = 5000.;
		EvaluateDirtyIssues(Snapshot, Issues, Defaults);
		TestTrue(TEXT("Exactly five seconds stays hidden for every tile state"), Issues.IsEmpty());
		Snapshot.Boxes[0].WaitMilliseconds = 5000.01;
		EvaluateDirtyIssues(Snapshot, Issues, Defaults);
		TestEqual(TEXT("Over five seconds reports each tile state"),
			CountIssues(Issues, ENavMeshDirtyIssueKind::SlowTile), 1);
		Snapshot.Boxes.Reset();
		EvaluateDirtyIssues(Snapshot, Issues, Defaults);
		TestTrue(TEXT("Expired recent geometry clears the slow issue"), Issues.IsEmpty());
	}

	Snapshot = FNavMeshDirtyDebugSnapshot();
	FNavMeshDirtyDebugBox DirtyArea = MakeTile(ENavMeshDirtyDebugBoxKind::DirtyArea, FIntPoint(0, 0));
	DirtyArea.SourceName = TEXT("Large source");
	DirtyArea.TileMarks = 64;
	DirtyArea.WaitMilliseconds = 6000.;
	Snapshot.Boxes.Add(DirtyArea);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("64 marks and dirty-area timing cannot report issues"), Issues.IsEmpty());
	Snapshot.Boxes[0].TileMarks = 65;
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("65 marks report one large dirty event"),
		CountIssues(Issues, ENavMeshDirtyIssueKind::LargeDirtyArea), 1);
	Snapshot.Boxes.Reset();
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Expired dirty geometry clears the large-area issue"), Issues.IsEmpty());
	DirtyArea.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	DirtyArea.WaitMilliseconds = -1.;
	Snapshot.Boxes.Add(DirtyArea);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Tile geometry cannot report large dirty events"), Issues.IsEmpty());

	// Two large requests from one source report once; another source reports on its own.
	Snapshot = FNavMeshDirtyDebugSnapshot();
	DirtyArea.Kind = ENavMeshDirtyDebugBoxKind::DirtyArea;
	DirtyArea.WaitMilliseconds = -1.;
	DirtyArea.SourceName = TEXT("Floor");
	DirtyArea.SourcePath = TEXT("/Game/Map.Map:PersistentLevel.Floor");
	DirtyArea.TileMarks = 70;
	DirtyArea.Bounds = FBox(FVector(0.), FVector(10.));
	Snapshot.Boxes.Add(DirtyArea);
	DirtyArea.TileMarks = 90;
	DirtyArea.Bounds = FBox(FVector(100.), FVector(110.));
	Snapshot.Boxes.Add(DirtyArea);
	DirtyArea.SourceName = TEXT("Wall");
	DirtyArea.SourcePath = TEXT("/Game/Map.Map:PersistentLevel.Wall");
	DirtyArea.TileMarks = 80;
	Snapshot.Boxes.Add(DirtyArea);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Large dirty events report once per source"),
		CountIssues(Issues, ENavMeshDirtyIssueKind::LargeDirtyArea), 2);
	const FNavMeshDirtyIssue* const FloorIssue = Issues.FindByPredicate([](const FNavMeshDirtyIssue& Issue)
	{
		return Issue.SourceName == TEXT("Floor");
	});
	if (TestNotNull(TEXT("The source with two large events has an issue"), FloorIssue))
	{
		TestTrue(TEXT("The issue keeps the largest tile-mark count"), FloorIssue->Message.Contains(TEXT("90 tile marks")));
		TestTrue(TEXT("The issue bounds cover every large event"),
			FloorIssue->Bounds.Min.Equals(FVector(0.)) && FloorIssue->Bounds.Max.Equals(FVector(110.)));
	}

	Snapshot = FNavMeshDirtyDebugSnapshot();
	FNavMeshDirtyDebugBox Tile = MakeTile(ENavMeshDirtyDebugBoxKind::RunningTile, FIntPoint(5, 6));
	for (int32 Index = 0; Index < 15; ++Index)
	{
		FNavMeshDirtyDebugBox Earlier = MakeTile(ENavMeshDirtyDebugBoxKind::RunningTile, FIntPoint(Index, 99));
		Earlier.WaitMilliseconds = 6000.;
		Snapshot.Boxes.Add(Earlier);
	}
	DirtyArea.SourceName = TEXT("AtCap");
	DirtyArea.SourcePath = TEXT("/Game/Map.AtCap");
	DirtyArea.TileMarks = 70;
	DirtyArea.Bounds = FBox(FVector(0.), FVector(10.));
	Snapshot.Boxes.Add(DirtyArea);
	Snapshot.Boxes.Add(Tile);
	DirtyArea.TileMarks = 120;
	DirtyArea.Bounds = FBox(FVector(200.), FVector(210.));
	Snapshot.Boxes.Add(DirtyArea);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("The issue cap still admits only sixteen cards"), Issues.Num(), 16);
	const FNavMeshDirtyIssue* const CappedIssue = Issues.FindByPredicate([](const FNavMeshDirtyIssue& Issue)
	{
		return Issue.SourceName == TEXT("AtCap");
	});
	if (TestNotNull(TEXT("The source admitted at the cap remains visible"), CappedIssue))
	{
		TestTrue(TEXT("Later source boxes merge through the cap"), CappedIssue->Bounds.Max.Equals(FVector(210.)));
		TestTrue(TEXT("Later source boxes update the largest count through the cap"), CappedIssue->Message.Contains(TEXT("120 tile marks")));
	}
	Snapshot = FNavMeshDirtyDebugSnapshot();
	Tile.WaitMilliseconds = 6000.;
	Snapshot.Boxes.Add(Tile);
	Tile.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	Tile.Bounds = FBox(FVector(100.), FVector(200.));
	Snapshot.Boxes.Add(Tile);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Duplicate states report one slow-tile issue independently"),
		CountIssues(Issues, ENavMeshDirtyIssueKind::SlowTile), 1);
	if (Issues.IsValidIndex(0))
	{
		TestTrue(TEXT("Newest-first duplicate keeps newest bounds"),
			Issues[0].Bounds == Snapshot.Boxes[0].Bounds);
	}

	Tile.Tile = FIntPoint(6, 6);
	Snapshot.Boxes.Add(Tile);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("A different coordinate retains both slow-tile issues"), Issues.Num(), 2);

	Snapshot = FNavMeshDirtyDebugSnapshot();
	Source.ActiveBuckets60Seconds = 10;
	Source.Name = TEXT("Source");
	Source.Name.AppendChar(static_cast<TCHAR>(0x00e9));
	Source.Name.AppendChar('\n');
	Snapshot.Stats.Last60Seconds.Sources.Add(Source);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	for (const FNavMeshDirtyIssue& Issue : Issues)
	{
		for (const TCHAR Character : Issue.Message)
		{
			TestTrue(TEXT("Source issue text is printable ASCII"), Character >= 32 && Character <= 126);
		}
	}

	Snapshot = FNavMeshDirtyDebugSnapshot();
	for (int32 SourceIndex = 0; SourceIndex < MaxDirtyIssues + 4; ++SourceIndex)
	{
		Snapshot.Stats.Last60Seconds.Sources.Add(Source);
	}

	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Source output is capped at 16"), Issues.Num(), MaxDirtyIssues);
	Snapshot.Stats.Last60Seconds.Sources.SetNum(MaxDirtyIssues - 1);
	Snapshot.Boxes.Add(Tile);
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("A tile with two issue kinds cannot overrun the cap"), Issues.Num(), MaxDirtyIssues);
	Snapshot.Stats.Last60Seconds.Sources.Reset();
	Snapshot.Boxes.Reset();
	for (int32 TileIndex = 0; TileIndex < MaxDirtyIssues + 4; ++TileIndex)
	{
		Tile.Tile = FIntPoint(TileIndex, 0);
		Snapshot.Boxes.Add(Tile);
	}

	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestEqual(TEXT("Tile output is capped at 16"), Issues.Num(), MaxDirtyIssues);
	Snapshot.Boxes.Reset();
	EvaluateDirtyIssues(Snapshot, Issues, Defaults);
	TestTrue(TEXT("Evaluation replaces prior output without retaining issues"), Issues.IsEmpty());

	Snapshot.Boxes.Add(MakeTile(ENavMeshDirtyDebugBoxKind::QueuedTile, FIntPoint(1, 1)));
	FNavMeshDirtyIssueThresholds Thresholds;
	Thresholds.WaitMilliseconds = -100.f;
	EvaluateDirtyIssues(Snapshot, Issues, Thresholds);
	TestTrue(TEXT("Unavailable negative timing stays hidden with a negative threshold"), Issues.IsEmpty());
	Thresholds.WaitMilliseconds = 100.f;
	Snapshot.Boxes[0].WaitMilliseconds = 101.;
	EvaluateDirtyIssues(Snapshot, Issues, Thresholds);
	TestEqual(TEXT("Explicit threshold changes remain value-only"),
		CountIssues(Issues, ENavMeshDirtyIssueKind::SlowTile), 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDirtySequenceRestartTest,
	"System.Navigation.Insights.DirtyStats.SequenceSurvivesCollectionRestart",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationDirtySequenceRestartTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DirtyStatsTest;
	const FNavigationDirtyArea Area = MakeArea(1);

	// Each collection run builds new per-navmesh stats, so a restart is a new instance.
	uint64 HighestSequence = 0;
	{
		FNavMeshDirtyStats FirstRun;
		const uint64 Dirty = FirstRun.RecordDirtyGeometry(Area, 0., {}, 1).Sequence;
		FNavMeshDirtyDebugBox Tile;
		Tile.Tile = FIntPoint(1, 2);
		const uint64 Completed = FirstRun.RecordCompletedGeometry(Tile).Sequence;
		TestTrue(TEXT("Sequence zero stays reserved for no request"), Dirty != 0);
		TestTrue(TEXT("Sequences grow within one run"), Completed > Dirty);
		HighestSequence = Completed;
	}

	FNavMeshDirtyStats RestartedRun;
	TestTrue(TEXT("A dirty request after a restart is newer than every sequence of the first run"),
		RestartedRun.RecordDirtyGeometry(Area, 0., {}, 1).Sequence > HighestSequence);
	FNavMeshDirtyStats SecondNavMesh;
	TestTrue(TEXT("Another navmesh of the same run never repeats a sequence"),
		SecondNavMesh.RecordDirtyGeometry(Area, 0., {}, 1).Sequence > HighestSequence);

	return !HasAnyErrors();
}

#endif
