// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Why Simple Move To did nothing, as a script reads it from the Log Visualizer: each refusal is a LogAINavigation line of the controller.

// AITestSuite is PrecompileForTargets.Any, so this file also builds into targets that have no CQTest.
#if WITH_AITESTSUITE_CQTEST

#include "CQTest.h"
#include "Components/MapTestSpawner.h"

#include "AI/NavigationSystemBase.h"
#include "AIController.h"
#include "AutoRTFM.h"
#include "Blueprint/AIBlueprintHelperLibrary.h"
#include "Engine/Engine.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/Pawn.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationSystem.h"
#include "Scripting/LogVisualizerSubsystem.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerRecordingLibrary.h"

// WITH_AUTOMATION_TESTS is defined by Misc/AutomationTest.h, which CQTest.h pulls in, so this cannot be hoisted above the includes.
#if WITH_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG

namespace UE::AITestSuite::SimpleMoveToVisualLogger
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

TEST_CLASS_WITH_FLAGS(FSimpleMoveToVisualLoggerTest, "System.AI.Scripting.VisualLogger.SimpleMoveTo"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FMapTestSpawner> Spawner;
	TUniquePtr<UE::AITestSuite::SimpleMoveToVisualLogger::FScopedCapture> Capture;

	static constexpr float SpawnHeight = 50.f;

	BEFORE_EACH()
	{
		Spawner = MakeUnique<FMapTestSpawner>(TEXT("/Game/Tests/AI"), TEXT("MoveTo"));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]() { Capture = MakeUnique<UE::AITestSuite::SimpleMoveToVisualLogger::FScopedCapture>(); });
	}

	AFTER_EACH()
	{
		Capture.Reset();
	}

	// An AI controller possessing a pawn of PawnClass placed on the navmesh; null when the map has no navigation system or navmesh.
	template<typename PawnClass>
	AAIController* SpawnPossessedController(FNavLocation& OutStart)
	{
		UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&Spawner->GetWorld());
		if (NavSys == nullptr || !NavSys->GetRandomPoint(OutStart))
		{
			return nullptr;
		}
		PawnClass& Pawn = Spawner->SpawnActorAt<PawnClass>(OutStart.Location + FVector(0.f, 0.f, SpawnHeight), FRotator::ZeroRotator);
		AAIController& Controller = Spawner->SpawnActor<AAIController>();
		Controller.Possess(&Pawn);
		return &Controller;
	}

	TEST_METHOD(ControllerWithoutPawn_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::SimpleMoveToVisualLogger;
			ASSERT_THAT(IsNotNull(FNavigationSystem::GetCurrent<UNavigationSystemV1>(&Spawner->GetWorld())));
			AAIController& Controller = Spawner->SpawnActor<AAIController>();

			UAIBlueprintHelperLibrary::SimpleMoveToLocation(&Controller, FVector::ZeroVector);
			ASSERT_THAT(IsTrue(HasAINavigationLine(&Controller, TEXT("controller has no pawn"))));
		});
	}

	TEST_METHOD(NullGoalActor_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::SimpleMoveToVisualLogger;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController<ADefaultPawn>(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));

			UAIBlueprintHelperLibrary::SimpleMoveToActor(Controller, nullptr);
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("goal actor is None"))));
		});
	}

	TEST_METHOD(MissingPathFollowingComponent_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::SimpleMoveToVisualLogger;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController<ADefaultPawn>(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));
			UPathFollowingComponent* PathFollowing = Controller->GetPathFollowingComponent();
			ASSERT_THAT(IsNotNull(PathFollowing));

			Controller->SetPathFollowingComponent(nullptr);
			UAIBlueprintHelperLibrary::SimpleMoveToLocation(Controller, Start.Location);
			Controller->SetPathFollowingComponent(PathFollowing);
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("missing PathFollowingComponent"))));
		});
	}

	TEST_METHOD(PawnWithoutMovementComponent_SaysPathFollowingIsNotAllowed)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::SimpleMoveToVisualLogger;
			FNavLocation Start;
			// a bare APawn has no movement component, so its path following cannot start
			AAIController* Controller = SpawnPossessedController<APawn>(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));

			UAIBlueprintHelperLibrary::SimpleMoveToLocation(Controller, Start.Location);
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("path following not allowed"))));
		});
	}

	TEST_METHOD(GoalOffTheNavmesh_SaysThereIsNoPath)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::SimpleMoveToVisualLogger;
			constexpr float FarOffDistance = 1000000.f;
			FNavLocation Start;
			AAIController* Controller = SpawnPossessedController<ADefaultPawn>(Start);
			ASSERT_THAT(IsNotNull(Controller, TEXT("no navigation system or navmesh point in the MoveTo map")));

			// Simple Move To does not project the goal, so pathfinding to a point far off the navmesh fails
			UAIBlueprintHelperLibrary::SimpleMoveToLocation(Controller, Start.Location + FVector(FarOffDistance, 0.f, 0.f));
			ASSERT_THAT(IsTrue(HasAINavigationLine(Controller, TEXT("no path to"))));
		});
	}
};

TEST_CLASS_WITH_FLAGS(FSimpleMoveToWithoutNavigationDataVisualLoggerTest, "System.AI.Scripting.VisualLogger.SimpleMoveToWithoutNavigationData"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FMapTestSpawner> Spawner;
	TUniquePtr<UE::AITestSuite::SimpleMoveToVisualLogger::FScopedCapture> Capture;

	BEFORE_EACH()
	{
		Spawner = FMapTestSpawner::CreateFromTempLevel(TestCommandBuilder);
		ASSERT_THAT(IsNotNull(Spawner));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]() { Capture = MakeUnique<UE::AITestSuite::SimpleMoveToVisualLogger::FScopedCapture>(); });
	}

	AFTER_EACH()
	{
		Capture.Reset();
	}

	TEST_METHOD(LevelWithoutNavigationData_SaysSo)
	{
		TestCommandBuilder.Do([this]()
		{
			using namespace UE::AITestSuite::SimpleMoveToVisualLogger;
			ADefaultPawn& Pawn = Spawner->SpawnActor<ADefaultPawn>();
			AAIController& Controller = Spawner->SpawnActor<AAIController>();
			Controller.Possess(&Pawn);

			// the temp level has a navigation system but no navmesh to build navigation data from
			const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&Spawner->GetWorld());
			ASSERT_THAT(IsNotNull(NavSys, TEXT("the temp level has no navigation system")));
			ASSERT_THAT(IsNull(NavSys->GetNavDataForProps(Controller.GetNavAgentPropertiesRef(), Controller.GetNavAgentLocation())
				, TEXT("the temp level has navigation data for the agent")));

			UAIBlueprintHelperLibrary::SimpleMoveToLocation(&Controller, Pawn.GetActorLocation() + FVector(500.f, 0.f, 0.f));
			ASSERT_THAT(IsTrue(HasAINavigationLine(&Controller, TEXT("no navigation data for the agent"))));
		});
	}
};

#endif // WITH_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && ENABLE_VISUAL_LOG && UE_DEBUG_RECORDING_USING_VLOG
#endif // WITH_AITESTSUITE_CQTEST
