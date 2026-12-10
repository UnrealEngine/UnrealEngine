// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AITestSuite is PrecompileForTargets.Any, so this file also builds into targets that have no CQTest.
#if WITH_AITESTSUITE_CQTEST

#include "CQTest.h"
#include "Components/ActorTestSpawner.h"

#include "AIController.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISenseConfig_Team.h"
#include "Perception/AISenseEvent_Team.h"
#include "Perception/AISense_Team.h"

#if WITH_AUTOMATION_TESTS

// sibling AITestSuite tests define same-named helpers, and unity builds share one translation unit across them
namespace UE::AI::PerceptionTeamEventTest
{
	/** Runs Func in a script frame, so UKismetSystemLibrary::RaiseScriptError broadcasts, and returns what it raised. */
	FString CaptureScriptError(TFunction<void()>&& Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Func));
		return Capture.GetCapturedMessage();
	}

	/** Restores GFrameCounter, which TickOneFrame bumps so the perception system ticks, on any exit path. */
	struct FScopedFrameCounter
	{
		FScopedFrameCounter()
			: Cached(GFrameCounter)
		{
		}

		~FScopedFrameCounter()
		{
			GFrameCounter = Cached;
		}

		uint64 Cached;
	};
} // namespace UE::AI::PerceptionTeamEventTest

TEST_CLASS(FAIPerceptionTeamEventCQTest, "System.AI.Perception.TeamEvent")
{
	using FScopedFrameCounter = UE::AI::PerceptionTeamEventTest::FScopedFrameCounter;

	FActorTestSpawner Spawner;

	static void TickOneFrame(UWorld& World)
	{
		World.Tick(LEVELTICK_All, 0.1f);
		if (World.HasBegunPlay())
		{
			++GFrameCounter;
		}
	}

	/** A bare actor has no root, so it can't be placed; this one gets a scene root at Location. */
	template<typename TActor = AActor>
	TActor& SpawnPositionedActor(const FVector& Location)
	{
		TActor& Actor = Spawner.SpawnActorAt<TActor>(FVector::ZeroVector, FRotator::ZeroRotator);
		USceneComponent* RootComponent = NewObject<USceneComponent>(&Actor, TEXT("Root"));
		Actor.SetRootComponent(RootComponent);
		RootComponent->RegisterComponent();
		// controllers hide AActor's transform setters, so the root is what gets placed
		RootComponent->SetWorldLocation(Location);
		return Actor;
	}

	/** A controller on TeamId at Location whose perception component listens to the team sense only. */
	UAIPerceptionComponent& SpawnTeamListener(const FGenericTeamId TeamId, const FVector& Location)
	{
		// a controller's listener location is its pawn's, and a pawnless controller reports the origin
		APawn& Pawn = SpawnPositionedActor<APawn>(Location);
		AAIController& Controller = Spawner.SpawnActor<AAIController>();
		Controller.SetPawn(&Pawn);
		Controller.SetGenericTeamId(TeamId);
		UAIPerceptionComponent* Listener = NewObject<UAIPerceptionComponent>(&Controller);
		Listener->ConfigureSense(*NewObject<UAISenseConfig_Team>(Listener));
		Controller.SetPerceptionComponent(*Listener);
		Listener->RegisterComponent();
		return *Listener;
	}

	static UAISenseEvent_Team* MakeTeamEvent(AActor* Broadcaster, AActor* Enemy, const float Range)
	{
		UAISenseEvent_Team* TeamEvent = NewObject<UAISenseEvent_Team>();
		TeamEvent->Broadcaster = Broadcaster;
		TeamEvent->Enemy = Enemy;
		TeamEvent->LastKnownLocation = Enemy ? Enemy->GetActorLocation() : FVector::ZeroVector;
		TeamEvent->Range = Range;
		return TeamEvent;
	}

	static bool KnowsActor(const UAIPerceptionComponent& Listener, AActor& Actor)
	{
		TArray<AActor*> Known;
		Listener.GetKnownPerceivedActors(UAISense_Team::StaticClass(), Known);
		return Known.Contains(&Actor);
	}

	TEST_METHOD(CanBeReported_NullBroadcasterOrEnemy_ReportsWhichIsMissing)
	{
		AActor& Actor = SpawnPositionedActor(FVector::ZeroVector);
		FString Error;

		ASSERT_THAT(IsFalse(MakeTeamEvent(nullptr, &Actor, 100.f)->CanBeReported(Error)));
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("Broadcaster"))));

		Error.Reset();
		ASSERT_THAT(IsFalse(MakeTeamEvent(&Actor, nullptr, 100.f)->CanBeReported(Error)));
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("Enemy"))));

		Error.Reset();
		ASSERT_THAT(IsTrue(MakeTeamEvent(&Actor, &Actor, 100.f)->CanBeReported(Error)));
		ASSERT_THAT(IsTrue(Error.IsEmpty()));
	}

	TEST_METHOD(ReportEvent_IncompleteEvent_RaisesScriptErrorAndReachesNobody)
	{
		FScopedFrameCounter FrameCounterGuard;
		UWorld& World = Spawner.GetWorld();
		World.CreateAISystem();
		AAIController& Broadcaster = SpawnPositionedActor<AAIController>(FVector::ZeroVector);
		Broadcaster.SetGenericTeamId(FGenericTeamId(1));
		UAIPerceptionComponent& Teammate = SpawnTeamListener(FGenericTeamId(1), FVector::ZeroVector);
		AActor& Enemy = SpawnPositionedActor(FVector(1000.f, 0.f, 0.f));
		World.BeginPlay();
		TickOneFrame(World);

		UAISenseEvent_Team* EnemylessEvent = MakeTeamEvent(&Broadcaster, nullptr, 5000.f);
		ASSERT_THAT(IsTrue(UE::AI::PerceptionTeamEventTest::CaptureScriptError([&World, EnemylessEvent]
			{ UAIPerceptionSystem::ReportPerceptionEvent(&World, EnemylessEvent); }).Contains(TEXT("has no Enemy"))));

		UAISenseEvent_Team* BroadcasterlessEvent = MakeTeamEvent(nullptr, &Enemy, 5000.f);
		ASSERT_THAT(IsTrue(UE::AI::PerceptionTeamEventTest::CaptureScriptError([&World, BroadcasterlessEvent]
			{ UAIPerceptionSystem::ReportPerceptionEvent(&World, BroadcasterlessEvent); }).Contains(TEXT("has no Broadcaster"))));

		for (int32 Frame = 0; Frame < 5; ++Frame)
		{
			TickOneFrame(World);
		}
		ASSERT_THAT(IsFalse(KnowsActor(Teammate, Enemy)));
	}

	TEST_METHOD(ReportEvent_TeammateInRange_ReceivesStimulusAtLastKnownLocation)
	{
		FScopedFrameCounter FrameCounterGuard;
		UWorld& World = Spawner.GetWorld();
		World.CreateAISystem();
		AAIController& Broadcaster = SpawnPositionedActor<AAIController>(FVector::ZeroVector);
		Broadcaster.SetGenericTeamId(FGenericTeamId(1));
		UAIPerceptionComponent& Teammate = SpawnTeamListener(FGenericTeamId(1), FVector(500.f, 0.f, 0.f));
		AActor& Enemy = SpawnPositionedActor(FVector(1000.f, 0.f, 0.f));
		World.BeginPlay();
		TickOneFrame(World);

		UAIPerceptionSystem::ReportPerceptionEvent(&World, MakeTeamEvent(&Broadcaster, &Enemy, 5000.f));
		for (int32 Frame = 0; Frame < 10 && !KnowsActor(Teammate, Enemy); ++Frame)
		{
			TickOneFrame(World);
		}
		ASSERT_THAT(IsTrue(KnowsActor(Teammate, Enemy)));

		FActorPerceptionBlueprintInfo Info;
		ASSERT_THAT(IsTrue(Teammate.GetActorsPerception(&Enemy, Info)));
		const FAIStimulus* TeamStimulus = Info.LastSensedStimuli.FindByPredicate([](const FAIStimulus& Stimulus)
			{ return Stimulus.Type == UAISense::GetSenseID<UAISense_Team>(); });
		ASSERT_THAT(IsNotNull(TeamStimulus));
		ASSERT_THAT(IsTrue(TeamStimulus->StimulusLocation.Equals(Enemy.GetActorLocation())));
	}

	TEST_METHOD(ReportEvent_ListenerOutOfRangeOrOnOtherTeam_ReceivesNothing)
	{
		FScopedFrameCounter FrameCounterGuard;
		UWorld& World = Spawner.GetWorld();
		World.CreateAISystem();
		AAIController& Broadcaster = SpawnPositionedActor<AAIController>(FVector::ZeroVector);
		Broadcaster.SetGenericTeamId(FGenericTeamId(1));
		UAIPerceptionComponent& InRange = SpawnTeamListener(FGenericTeamId(1), FVector(500.f, 0.f, 0.f));
		UAIPerceptionComponent& OutOfRange = SpawnTeamListener(FGenericTeamId(1), FVector(3000.f, 0.f, 0.f));
		UAIPerceptionComponent& OtherTeam = SpawnTeamListener(FGenericTeamId(2), FVector(500.f, 0.f, 0.f));
		AActor& Enemy = SpawnPositionedActor(FVector(1000.f, 0.f, 0.f));
		World.BeginPlay();
		TickOneFrame(World);

		UAIPerceptionSystem::ReportPerceptionEvent(&World, MakeTeamEvent(&Broadcaster, &Enemy, 1000.f));
		// the in-range teammate receiving it proves the report was processed, so the other two absences are not just a missed tick
		for (int32 Frame = 0; Frame < 10 && !KnowsActor(InRange, Enemy); ++Frame)
		{
			TickOneFrame(World);
		}
		ASSERT_THAT(IsTrue(KnowsActor(InRange, Enemy)));
		ASSERT_THAT(IsFalse(KnowsActor(OutOfRange, Enemy)));
		ASSERT_THAT(IsFalse(KnowsActor(OtherTeam, Enemy)));
	}
};

#endif // WITH_AUTOMATION_TESTS
#endif // WITH_AITESTSUITE_CQTEST
