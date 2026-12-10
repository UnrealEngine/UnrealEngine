// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The navigation and behavior tree cases of the Log Visualizer reader: what AI code records reaches script with its own categories.

// AITestSuite is PrecompileForTargets.Any, so this file also builds into targets that have no CQTest.
#if WITH_AITESTSUITE_CQTEST

#include "CQTest.h"
#include "Components/MapTestSpawner.h"

#include "AI/NavigationSystemBase.h"
#include "AIController.h"
#include "AITestsCommon.h"
#include "AutoRTFM.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Bool.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "Engine/Engine.h"
#include "GameFramework/DefaultPawn.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "Scripting/LogVisualizerSubsystem.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerRecordingLibrary.h"

// WITH_AUTOMATION_TESTS is defined by Misc/AutomationTest.h, which CQTest.h pulls in, so this cannot be hoisted above the includes.
#if WITH_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG

namespace UE::AITestSuite::VisualLoggerScripting
{
	/**
	 * Recording into the Log Visualizer store while a test runs, restoring the previous recording, pause, recorder category filter, capture,
	 * AI logging, log search and persisted-filter load state after it.
	 * The store is cleared on both ends, and the capture cap returns to the default.
	 * The clear empties the category and owner filters, which the subsystem only edits for recorded data, so those are not restored.
	 */
	struct FScopedCapture
	{
		FScopedCapture()
			: bWerePersistentFiltersLoaded(ULogVisualizerSubsystem::ArePersistentFiltersLoaded())
			, bWasRecording(FVisualLogger::IsRecording())
			, bWasPaused(ULogVisualizerSubsystem::IsPaused())
			, bWasCapturing(ULogVisualizerSubsystem::IsDataCaptureEnabled())
			, bWasLoggingDisabled(GEngine->bDisableAILogging)
			, SavedSearchString(ULogVisualizerSubsystem::GetLogSearchString())
		{
			AutoRTFM::UnreachableIfClosed("Visual Logger test fixtures never run in a transaction");
			FVisualLogger::SnapshotCategoryFilters(SavedCategoryFilters);
			UE::VisualLogger::FCategoryFilterPackedState RecordAll(0);
			RecordAll.SetShouldRecord(true);
			RecordAll.SetRecordingMaxVerbosity(ELogVerbosity::All);
			FVisualLogger::ApplyFilterToAllCategories(RecordAll.Word
				, static_cast<uint16>(UE::VisualLogger::EFilterField::ShouldRecord | UE::VisualLogger::EFilterField::RecordingMaxVerbosity));

			GEngine->bDisableAILogging = false;
			ULogVisualizerSubsystem::ClearData();
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);
			// starting a recording that is already on would end its file recording
			if (!bWasRecording)
			{
				FVisualLogger::Get().SetIsRecording(true);
			}
			// a paused store holds the test's entries back from the reader
			if (bWasPaused)
			{
				ULogVisualizerSubsystem::SetPaused(false);
			}
		}

		~FScopedCapture()
		{
			AutoRTFM::UnreachableIfClosed("Visual Logger test fixtures never run in a transaction");
			if (!bWasRecording)
			{
				FVisualLogger::Get().SetIsRecording(false);
			}
			ULogVisualizerSubsystem::ClearData();
			ULogVisualizerSubsystem::SetLogSearchString(SavedSearchString);
			ULogVisualizerSubsystem::SetDataCaptureEnabled(bWasCapturing);
			// pausing raises without a recording
			if (bWasPaused && FVisualLogger::IsRecording())
			{
				ULogVisualizerSubsystem::SetPaused(true);
			}
			GEngine->bDisableAILogging = bWasLoggingDisabled;
			for (const TPair<FName, uint32>& Filter : SavedCategoryFilters)
			{
				FVisualLogger::ApplyFilterToCategory(Filter.Key, Filter.Value, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
			}
			ULogVisualizerSubsystem::SetPersistentFiltersLoaded(bWerePersistentFiltersLoaded);
		}

		// read before the log search initializer below, which loads the persisted filters
		const bool bWerePersistentFiltersLoaded;
		const bool bWasRecording;
		const bool bWasPaused;
		const bool bWasCapturing;
		const bool bWasLoggingDisabled;
		const FString SavedSearchString;
		TArray<TPair<FName, uint32>> SavedCategoryFilters;
	};

	// Every entry of Owner carrying something of Category.
	TArray<FVisualLoggerRecordedEntry> EntriesOf(UObject* Owner, const FName Category)
	{
		UVisualLoggerRecordingLibrary::FlushRecording();
		FVisualLoggerEntryQuery Query;
		Query.Categories = { Category };
		return ULogVisualizerSubsystem::GetEntries(ULogVisualizerSubsystem::GetOwnerName(Owner)
			, TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), Query).Entries;
	}

	// The first shape of Type across Entries, null when none.
	const FVisualLoggerShapeInfo* FindShape(const TArray<FVisualLoggerRecordedEntry>& Entries, const EVisualLoggerShapeType Type)
	{
		for (const FVisualLoggerRecordedEntry& Entry : Entries)
		{
			const FVisualLoggerShapeInfo* Shape = Entry.Entry.Shapes.FindByPredicate([Type](const FVisualLoggerShapeInfo& Candidate)
			{
				return Candidate.Type == Type;
			});
			if (Shape)
			{
				return Shape;
			}
		}
		return nullptr;
	}

	// Whether any line or shape description across Entries contains Text.
	bool ContainsText(const TArray<FVisualLoggerRecordedEntry>& Entries, const TCHAR* Text)
	{
		for (const FVisualLoggerRecordedEntry& Entry : Entries)
		{
			for (const FVisualLoggerShapeInfo& Shape : Entry.Entry.Shapes)
			{
				if (Shape.Description.Contains(Text))
				{
					return true;
				}
			}
			for (const FVisualLoggerLogLineInfo& Line : Entry.Entry.LogLines)
			{
				if (Line.Line.Contains(Text))
				{
					return true;
				}
			}
		}
		return false;
	}

	// A random navmesh point and a reachable goal at least MinGoalDistance away from it; false when the map yields none.
	bool FindStartAndGoal(UNavigationSystemV1& NavSys, FNavLocation& OutStart, FNavLocation& OutGoal)
	{
		constexpr int32 MaxAttempts = 20;
		constexpr float GoalRadius = 800.f;
		constexpr float MinGoalDistance = 100.f;
		if (!NavSys.GetRandomPoint(OutStart))
		{
			return false;
		}
		for (int32 Attempt = 0; Attempt < MaxAttempts; ++Attempt)
		{
			if (NavSys.GetRandomReachablePointInRadius(OutStart.Location, GoalRadius, OutGoal)
				&& FVector::Dist2D(OutGoal.Location, OutStart.Location) > MinGoalDistance)
			{
				return true;
			}
		}
		return false;
	}
}

TEST_CLASS_WITH_FLAGS(FVisualLoggerNavigationPathsScriptingTest, "System.AI.Scripting.VisualLogger.NavigationPaths"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FMapTestSpawner> Spawner;
	TUniquePtr<UE::AITestSuite::VisualLoggerScripting::FScopedCapture> Capture;

	BEFORE_EACH()
	{
		Spawner = MakeUnique<FMapTestSpawner>(TEXT("/Game/Tests/AI"), TEXT("MoveTo"));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]() { Capture = MakeUnique<UE::AITestSuite::VisualLoggerScripting::FScopedCapture>(); });
	}

	AFTER_EACH()
	{
		Capture.Reset();
	}

	TEST_METHOD(MoveTo_RecordsThePathUnderLogNavigation_AndAProjectionFailureUnderLogAINavigation)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::VisualLoggerScripting;

			UWorld& World = Spawner->GetWorld();
			UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
			ASSERT_THAT(IsNotNull(NavSys));

			constexpr float SpawnHeight = 50.f;
			constexpr float AcceptanceRadius = 10.f;
			constexpr float FarOffDistance = 1000000.f;

			FNavLocation Start;
			FNavLocation Goal;
			ASSERT_THAT(IsTrue(FindStartAndGoal(*NavSys, Start, Goal), TEXT("no reachable goal far enough from a navmesh start")));

			ADefaultPawn& Pawn = Spawner->SpawnActorAt<ADefaultPawn>(Start.Location + FVector(0.f, 0.f, SpawnHeight), FRotator::ZeroRotator);
			AAIController& Controller = Spawner->SpawnActor<AAIController>();
			Controller.Possess(&Pawn);

			const EPathFollowingRequestResult::Type MoveResult = Controller.MoveToLocation(Goal.Location, AcceptanceRadius);
			ASSERT_THAT(AreEqual(static_cast<int32>(EPathFollowingRequestResult::RequestSuccessful), static_cast<int32>(MoveResult)));

			const TArray<FVisualLoggerRecordedEntry> PathEntries = EntriesOf(&Controller, LogNavigation.GetCategoryName());
			const FVisualLoggerShapeInfo* Path = FindShape(PathEntries, EVisualLoggerShapeType::Path);
			ASSERT_THAT(IsNotNull(Path, TEXT("no Path shape under LogNavigation for the controller")));
			ASSERT_THAT(IsTrue(Path->Points.Num() >= 2));
			ASSERT_THAT(AreEqual(LogNavigation.GetCategoryName(), Path->Category));

			// the path entry itself is filed under the path following category, which the element category does not change
			ASSERT_THAT(IsTrue(EntriesOf(&Controller, LogPathFollowing.GetCategoryName()).Num() > 0));

			// a goal far off the navmesh with projection on fails before pathfinding and says so under LogAINavigation
			const FVector FarOff = Start.Location + FVector(FarOffDistance, 0.f, 0.f);
			Controller.MoveToLocation(FarOff, AcceptanceRadius, /*bStopOnOverlap*/ true, /*bUsePathfinding*/ true
				, /*bProjectDestinationToNavigation*/ true);
			ASSERT_THAT(IsTrue(ContainsText(EntriesOf(&Controller, TEXT("LogAINavigation")), TEXT("failed to project destination"))
				, TEXT("no projection failure text under LogAINavigation")));
		});
	}
};

TEST_CLASS_WITH_FLAGS(FVisualLoggerBehaviorTreeSnapshotScriptingTest, "System.AI.Scripting.VisualLogger.BehaviorTreeSnapshot"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FMapTestSpawner> Spawner;
	TUniquePtr<UE::AITestSuite::VisualLoggerScripting::FScopedCapture> Capture;

	BEFORE_EACH()
	{
		Spawner = FMapTestSpawner::CreateFromTempLevel(TestCommandBuilder);
		ASSERT_THAT(IsNotNull(Spawner));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]() { Capture = MakeUnique<UE::AITestSuite::VisualLoggerScripting::FScopedCapture>(); });
	}

	AFTER_EACH()
	{
		Capture.Reset();
	}

	TEST_METHOD(RunningTree_AppearsAsABehaviorTreeStatusCategory)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::VisualLoggerScripting;

			// a tree built in code: a selector running one long wait
			UBehaviorTree* Tree = NewObject<UBehaviorTree>(GetTransientPackage(), TEXT("VisualLoggerScriptingTestTree"), RF_Transient);
			UBTComposite_Selector* Root = NewObject<UBTComposite_Selector>(Tree, NAME_None, RF_Transient);
			UBTTask_Wait* Wait = NewObject<UBTTask_Wait>(Tree, NAME_None, RF_Transient);
			constexpr float LongWait = 1000.f;
			Wait->WaitTime = LongWait;
			FBTCompositeChild& Child = Root->Children.AddDefaulted_GetRef();
			Child.ChildTask = Wait;
			Tree->RootNode = Root;
			// a keyless blackboard ensures when its values are destroyed, and the self key is added only with bAddBlackboardSelfKey
			UBlackboardData* Blackboard = NewObject<UBlackboardData>(GetTransientPackage(), NAME_None, RF_Transient);
			FBlackboardEntry& Key = Blackboard->Keys.AddDefaulted_GetRef();
			Key.EntryName = TEXT("VisualLoggerScriptingTestKey");
			Key.KeyType = NewObject<UBlackboardKeyType_Bool>(Blackboard);
			Blackboard->UpdateParentKeys();
			Tree->BlackboardAsset = Blackboard;

			AAIController& Controller = Spawner->SpawnActor<AAIController>();
			ASSERT_THAT(IsTrue(Controller.RunBehaviorTree(Tree)));

			// the snapshot is grabbed when the controller's entry is created, so one line is enough
			UE_VLOG(&Controller, LogAITestSuite, Log, TEXT("snapshot"));
			const TArray<FVisualLoggerRecordedEntry> Entries = EntriesOf(&Controller, LogAITestSuite.GetCategoryName());
			ASSERT_THAT(AreEqual(1, Entries.Num()));
			const FVisualLoggerStatusEntry* TreeStatus = Entries[0].Entry.Status.FindByPredicate([](const FVisualLoggerStatusEntry& Status)
			{
				return Status.CategoryPath.StartsWith(TEXT("BehaviorTree"));
			});
			ASSERT_THAT(IsNotNull(TreeStatus, TEXT("no BehaviorTree status category in the controller's entry")));
			ASSERT_THAT(IsTrue(TreeStatus->CategoryPath.Contains(TEXT("VisualLoggerScriptingTestTree"))));
		});
	}
};

#endif // WITH_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG
#endif // WITH_AITESTSUITE_CQTEST
