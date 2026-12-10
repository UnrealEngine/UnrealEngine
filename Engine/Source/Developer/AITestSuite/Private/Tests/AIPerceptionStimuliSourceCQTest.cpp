// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// AITestSuite is PrecompileForTargets.Any, so this file also builds into targets that have no CQTest.
#if WITH_AITESTSUITE_CQTEST

#include "CQTest.h"
#include "Components/ActorTestSpawner.h"

#include "AISystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceptionStimuliSourceComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "UObject/UnrealType.h"

#if WITH_AUTOMATION_TESTS

// sibling AITestSuite tests define same-named helpers, and unity builds share one translation unit across them
namespace UE::AI::PerceptionStimuliSourceTest
{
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

	using FSenseClassArray = TArray<TSubclassOf<UAISense>>;

	FSenseClassArray& GetSourceSenses(UAIPerceptionStimuliSourceComponent& Component)
	{
		const FArrayProperty* Property = FindFProperty<FArrayProperty>(UAIPerceptionStimuliSourceComponent::StaticClass(),
			TEXT("RegisterAsSourceForSenses"));
		check(Property);
		return *Property->ContainerPtrToValuePtr<FSenseClassArray>(&Component);
	}

	/** Notifies Component of a RegisterAsSourceForSenses edit the way ChangeType's sources do. */
	void NotifySourceSensesChanged(UAIPerceptionStimuliSourceComponent& Component, const EPropertyChangeType::Type ChangeType,
		const int32 ArrayIndex = INDEX_NONE)
	{
		FProperty* Property = FindFProperty<FProperty>(UAIPerceptionStimuliSourceComponent::StaticClass(), TEXT("RegisterAsSourceForSenses"));
		const UObject* const ChangedObjects[] = { &Component };
		FPropertyChangedEvent ChangedEvent(Property, ChangeType, ChangedObjects);
		TArray<TMap<FPropertyChangeEventContainerKey, int32>> ArrayIndices;
		if (ArrayIndex != INDEX_NONE)
		{
			ArrayIndices.AddDefaulted_GetRef().Add(Property, ArrayIndex);
			ChangedEvent.SetArrayIndexPerObject(ArrayIndices);
			ChangedEvent.ObjectIteratorIndex = 0;
		}
		Component.PostEditChangeProperty(ChangedEvent);
	}
} // namespace UE::AI::PerceptionStimuliSourceTest

TEST_CLASS(FAIPerceptionStimuliSourceCQTest, "System.AI.Perception.StimuliSource")
{
	using FScopedFrameCounter = UE::AI::PerceptionStimuliSourceTest::FScopedFrameCounter;
	using FSenseClassArray = UE::AI::PerceptionStimuliSourceTest::FSenseClassArray;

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
		Actor.SetActorLocation(Location);
		return Actor;
	}

	/** A sight listener facing +X that detects every affiliation and never expires stimuli. */
	UAIPerceptionComponent& AddSightListener(AActor& Observer)
	{
		UAIPerceptionComponent* Perception = NewObject<UAIPerceptionComponent>(&Observer);
		UAISenseConfig_Sight* SightConfig = NewObject<UAISenseConfig_Sight>(Perception);
		SightConfig->SightRadius = 5000.f;
		SightConfig->LoseSightRadius = 5500.f;
		SightConfig->PeripheralVisionAngleDegrees = 90.f;
		SightConfig->DetectionByAffiliation = FAISenseAffiliationFilter(/*Enemies*/ true, /*Neutrals*/ true, /*Friendlies*/ true);
		Perception->ConfigureSense(*SightConfig);
		Perception->RegisterComponent();
		return *Perception;
	}

	static bool IsCurrentlyPerceived(UAIPerceptionComponent& Listener, AActor& Actor)
	{
		TArray<AActor*> Perceived;
		Listener.GetCurrentlyPerceivedActors(UAISense_Sight::StaticClass(), Perceived);
		return Perceived.Contains(&Actor);
	}

	/** Ticks until Listener's perception of Actor matches bPerceived, then reports whether it does. */
	static bool DriveUntilPerceived(UWorld& World, UAIPerceptionComponent& Listener, AActor& Actor, const bool bPerceived, const int32 MaxFrames = 50)
	{
		for (int32 Frame = 0; Frame < MaxFrames && IsCurrentlyPerceived(Listener, Actor) != bPerceived; ++Frame)
		{
			TickOneFrame(World);
		}
		return IsCurrentlyPerceived(Listener, Actor) == bPerceived;
	}

	TEST_METHOD(SourceSenses_UnspecifiedWrite_DropsDuplicatesAndEmpties)
	{
		UAIPerceptionStimuliSourceComponent* Component = NewObject<UAIPerceptionStimuliSourceComponent>();
		FSenseClassArray& Senses = UE::AI::PerceptionStimuliSourceTest::GetSourceSenses(*Component);
		Senses = { UAISense_Sight::StaticClass(), UAISense_Sight::StaticClass(), nullptr, UAISense_Hearing::StaticClass() };

		// Python's set_editor_property notifies a whole-array write as Unspecified
		UE::AI::PerceptionStimuliSourceTest::NotifySourceSensesChanged(*Component, EPropertyChangeType::Unspecified);

		const FSenseClassArray Expected = { UAISense_Sight::StaticClass(), UAISense_Hearing::StaticClass() };
		ASSERT_THAT(IsTrue(Senses == Expected));
	}

	TEST_METHOD(SourceSenses_ArrayAdd_KeepsEmptiesAndDropsDuplicates)
	{
		UAIPerceptionStimuliSourceComponent* Component = NewObject<UAIPerceptionStimuliSourceComponent>();
		FSenseClassArray& Senses = UE::AI::PerceptionStimuliSourceTest::GetSourceSenses(*Component);
		Senses = { UAISense_Sight::StaticClass(), nullptr, UAISense_Sight::StaticClass(), nullptr };

		UE::AI::PerceptionStimuliSourceTest::NotifySourceSensesChanged(*Component, EPropertyChangeType::ArrayAdd, /*ArrayIndex*/ 3);

		const FSenseClassArray Expected = { UAISense_Sight::StaticClass(), nullptr, nullptr };
		ASSERT_THAT(IsTrue(Senses == Expected));
	}

	TEST_METHOD(AddedAtRuntime_UnregisterFromSenseStopsPerceptionOfAutoRegisteredPawn)
	{
		FScopedFrameCounter FrameCounterGuard;
		UWorld& World = Spawner.GetWorld();
		World.CreateAISystem();
		AActor& Observer = SpawnPositionedActor(FVector::ZeroVector);
		APawn& Pawn = SpawnPositionedActor<APawn>(FVector(500.f, 0.f, 0.f));
		UAIPerceptionComponent& Listener = AddSightListener(Observer);
		World.BeginPlay();
		// UWorld::BeginPlay starts the AI system only in worlds with a game mode, and its StartPlay is what auto-registers pawns as sight sources
		CastChecked<UAISystem>(World.GetAISystem())->StartPlay();

		ASSERT_THAT(IsTrue(DriveUntilPerceived(World, Listener, Pawn, /*bPerceived*/ true)));

		UAIPerceptionStimuliSourceComponent* StimuliSource = NewObject<UAIPerceptionStimuliSourceComponent>(&Pawn);
		StimuliSource->RegisterComponent();

		StimuliSource->UnregisterFromPerceptionSystem();
		ASSERT_THAT(IsFalse(DriveUntilPerceived(World, Listener, Pawn, /*bPerceived*/ false, /*MaxFrames*/ 30)));

		StimuliSource->UnregisterFromSense(UAISense_Sight::StaticClass());
		ASSERT_THAT(IsTrue(DriveUntilPerceived(World, Listener, Pawn, /*bPerceived*/ false, /*MaxFrames*/ 30)));
	}
};

#endif // WITH_AUTOMATION_TESTS
#endif // WITH_AITESTSUITE_CQTEST
