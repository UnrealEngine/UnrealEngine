// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Why AI Move To did nothing or ended early, as a script reads it from the Log Visualizer: each case is a LogAINavigation line of the controller or the pawn.

// AITestSuite is PrecompileForTargets.Any, so this file also builds into targets that have no CQTest.
#if WITH_AITESTSUITE_CQTEST

#include "CQTest.h"
#include "Components/MapTestSpawner.h"

#include "AI/NavigationSystemBase.h"
#include "AIController.h"
#include "AutoRTFM.h"
#include "Blueprint/AIAsyncTaskBlueprintProxy.h"
#include "Blueprint/AIBlueprintHelperLibrary.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "GameFramework/DefaultPawn.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "Scripting/LogVisualizerSubsystem.h"
#include "Tasks/AITask_MoveTo.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerRecordingLibrary.h"

// WITH_AUTOMATION_TESTS is defined by Misc/AutomationTest.h, which CQTest.h pulls in, so this cannot be hoisted above the includes.
#if WITH_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG

namespace UE::AITestSuite::AIMoveToVisualLogger
{
	/**
	 * Recording into the Log Visualizer store while a test runs, restoring the previous recording, pause, recorder category filter, capture,
	 * AI logging, log search and persisted-filter load state after it.
	 * The store is cleared on both ends, and the capture cap returns to the default.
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

	// LogAINavigation is private to AIModule, so the category is named rather than referenced
	const FName AINavigationCategory(TEXT("LogAINavigation"));

	// Whether a LogAINavigation line of Owner contains Text.
	bool HasAINavigationLine(UObject* Owner, const TCHAR* Text)
	{
		UVisualLoggerRecordingLibrary::FlushRecording();
		FVisualLoggerEntryQuery Query;
		Query.Categories = { AINavigationCategory };
		const TArray<FVisualLoggerRecordedEntry> Entries = ULogVisualizerSubsystem::GetEntries(ULogVisualizerSubsystem::GetOwnerName(Owner)
			, TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), Query).Entries;
		for (const FVisualLoggerRecordedEntry& Entry : Entries)
		{
			for (const FVisualLoggerLogLineInfo& Line : Entry.Entry.LogLines)
			{
				if (Line.Category == AINavigationCategory && Line.Line.Contains(Text))
				{
					return true;
				}
			}
		}
		return false;
	}
}

TEST_CLASS_WITH_FLAGS(FAIMoveToVisualLoggerTest, "System.AI.Scripting.VisualLogger.AIMoveTo"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FMapTestSpawner> Spawner;
	TUniquePtr<UE::AITestSuite::AIMoveToVisualLogger::FScopedCapture> Capture;

	static constexpr float SpawnHeight = 50.f;

	BEFORE_EACH()
	{
		Spawner = MakeUnique<FMapTestSpawner>(TEXT("/Game/Tests/AI"), TEXT("MoveTo"));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]() { Capture = MakeUnique<UE::AITestSuite::AIMoveToVisualLogger::FScopedCapture>(); });
	}

	AFTER_EACH()
	{
		Capture.Reset();
		// AutomationOpenMap leaves the PIE session it starts running, and later tests may require none
		// ended here rather than through queued commands, which a failed case does not run
		if (GEditor->PlayWorld != nullptr)
		{
			GEditor->EndPlayMap();
		}
	}

	// An AI controller possessing a default pawn placed on the navmesh; null when the map has no navigation system or navmesh.
	AAIController* SpawnPossessedController(FNavLocation& OutStart)
	{
		UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&Spawner->GetWorld());
		if (NavSys == nullptr || !NavSys->GetRandomPoint(OutStart))
		{
			return nullptr;
		}
		ADefaultPawn& Pawn = Spawner->SpawnActorAt<ADefaultPawn>(OutStart.Location + FVector(0.f, 0.f, SpawnHeight), FRotator::ZeroRotator);
		AAIController& Controller = Spawner->SpawnActor<AAIController>();
		Controller.Possess(&Pawn);
		return &Controller;
	}

	TEST_METHOD(GoalOffTheNavmeshWithoutPartialPaths_SaysPartialPathsAreNotAllowed)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::AIMoveToVisualLogger;
			constexpr float FarOffDistance = 1000000.f;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));

			// without goal projection or a navigable end, the pathfinder finds only a partial path toward a point far off the navmesh, which the request refuses
			FAIMoveRequest MoveRequest(Start.Location + FVector(FarOffDistance, 0.f, 0.f));
			MoveRequest.SetUsePathfinding(true);
			MoveRequest.SetProjectGoalLocation(false);
			MoveRequest.SetRequireNavigableEndLocation(false);
			MoveRequest.SetAllowPartialPath(false);
			ASSERT_THAT(IsTrue(Controller->MoveTo(MoveRequest).Code == EPathFollowingRequestResult::Failed));
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("partial paths are not allowed"))));
		});
	}

	TEST_METHOD(GoalActorDestroyedDuringTheMove_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::AIMoveToVisualLogger;
			constexpr float SearchRadius = 2000.f;
			constexpr float MinGoalDistance = 300.f;
			constexpr int32 MaxGoalTries = 16;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));
			const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&Spawner->GetWorld());

			// far enough from the start that the move does not finish at once
			FNavLocation GoalPoint;
			bool bFoundGoal = false;
			for (int32 Try = 0; Try < MaxGoalTries && !bFoundGoal; ++Try)
			{
				bFoundGoal = NavSys->GetRandomReachablePointInRadius(Start.Location, SearchRadius, GoalPoint)
					&& FVector::Dist2D(GoalPoint.Location, Start.Location) > MinGoalDistance;
			}
			ASSERT_THAT(IsTrue(bFoundGoal, TEXT("no reachable navmesh point far enough from the start in the MoveTo map")));

			ADefaultPawn& Goal = Spawner->SpawnActorAt<ADefaultPawn>(GoalPoint.Location + FVector(0.f, 0.f, SpawnHeight), FRotator::ZeroRotator);
			ASSERT_THAT(IsTrue(Controller->MoveToActor(&Goal) == EPathFollowingRequestResult::RequestSuccessful));

			Goal.Destroy();
			Controller->StopMovement();
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("goal actor was destroyed during the move"))));
		});
	}

	TEST_METHOD(MoveStoppedFromGoalActorDestruction_SaysGoalWasDestroyed)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::AIMoveToVisualLogger;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));

			// a direct move to a goal far off, so the move is still on when the goal is destroyed
			constexpr float GoalDistance = 1000.f;
			ADefaultPawn& Goal = Spawner->SpawnActorAt<ADefaultPawn>(Start.Location + FVector(GoalDistance, 0.f, SpawnHeight), FRotator::ZeroRotator);
			FAIMoveRequest MoveRequest(&Goal);
			MoveRequest.SetUsePathfinding(false);
			ASSERT_THAT(IsTrue(Controller->MoveTo(MoveRequest).Code == EPathFollowingRequestResult::RequestSuccessful));

			// OnActorDestroyed broadcasts before the actor is marked garbage
			UWorld& World = Spawner->GetWorld();
			bool bWasBeingDestroyed = false;
			const FDelegateHandle Handle = World.AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateLambda(
				[Controller, &Goal, &bWasBeingDestroyed](AActor* DestroyedActor)
				{
					if (DestroyedActor == &Goal)
					{
						bWasBeingDestroyed = IsValid(DestroyedActor) && DestroyedActor->IsActorBeingDestroyed();
						Controller->StopMovement();
					}
				}));
			Goal.Destroy();
			World.RemoveOnActorDestroyedHandler(Handle);

			ASSERT_THAT(IsTrue(bWasBeingDestroyed, TEXT("the stop ran after the goal was marked garbage, so the mid-destroy case is not covered")));
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("goal actor was destroyed during the move"))));
		});
	}

	TEST_METHOD(MoveTaskWithoutPathFollowingComponent_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::AIMoveToVisualLogger;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));
			UPathFollowingComponent* PathFollowing = Controller->GetPathFollowingComponent();
			ASSERT_THAT(IsNotNull(PathFollowing));

			UAITask_MoveTo* Task = UAITask_MoveTo::AIMoveTo(Controller, Start.Location, /*GoalActor*/nullptr);
			ASSERT_THAT(IsNotNull(Task));
			Controller->SetPathFollowingComponent(nullptr);
			Task->ReadyForActivation();
			Controller->SetPathFollowingComponent(PathFollowing);
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("AI MoveTo failed: missing PathFollowingComponent"))));
		});
	}

	TEST_METHOD(MoveNodeForPawnWithoutAIController_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::AIMoveToVisualLogger;
			ADefaultPawn& Pawn = Spawner->SpawnActor<ADefaultPawn>();
			ASSERT_THAT(IsNull(Pawn.GetController(), TEXT("the spawned pawn was possessed")));

			ASSERT_THAT(IsNull(UAIBlueprintHelperLibrary::CreateMoveToProxyObject(&Pawn, &Pawn, Pawn.GetActorLocation())));
			ASSERT_THAT(IsTrue(HasAINavigationLine(&Pawn, TEXT("pawn is not controlled by an AIController"))));
		});
	}

	TEST_METHOD(MoveNodeWithoutPawn_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::AIMoveToVisualLogger;
			AAIController& Controller = Spawner->SpawnActor<AAIController>();

			ASSERT_THAT(IsNull(UAIBlueprintHelperLibrary::CreateMoveToProxyObject(&Controller, /*Pawn*/nullptr, FVector::ZeroVector)));
			ASSERT_THAT(IsTrue(HasAINavigationLine(&Controller, TEXT("AI MoveTo failed: no pawn"))));
		});
	}
};

#endif // WITH_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG
#endif // WITH_AITESTSUITE_CQTEST
