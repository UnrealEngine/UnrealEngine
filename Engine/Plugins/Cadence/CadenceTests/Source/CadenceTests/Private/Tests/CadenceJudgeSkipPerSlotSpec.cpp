// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceTestWorlds.h"

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec
{
	/** A predicted tick that moves its actor at a constant velocity, so where it should be at any instant is known; forward from the tick manager, replayed from OnPredictedStep. */
	struct FMoveTick : public FTickFunction
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UCadenceSubsystem> Cadence;
		FVector Velocity = FVector::ZeroVector;
		FDelegateHandle ReplayHandle;
		/** What the last forward frame stepped by: the physics clock's delta, which is not the world's when the scene's time is dilated. */
		float LastForwardDelta = 0.0f;

		void Step(float DeltaTime)
		{
			AActor* Moved = Actor.Get();
			const UCadenceSubsystem* Driver = Cadence.Get();
			if (Moved == nullptr || (Driver != nullptr && Driver->IsPartialStepActive() && !Driver->GetPartialStepObjects().Contains(Moved)))
			{
				return;
			}
			Moved->AddActorWorldOffset(Velocity * DeltaTime);
		}
		virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override
		{
			/** The forward frame steps by what the physics clock advances, as a predicted handler does. */
			const UCadenceSubsystem* Driver = Cadence.Get();
			const float ForwardDelta = (Driver != nullptr) ? Driver->GetForwardFrameDeltaSeconds() : 0.0f;
			LastForwardDelta = ForwardDelta > 0.0f ? ForwardDelta : DeltaTime;
			Step(LastForwardDelta);
		}
		virtual FString DiagnosticMessage() override
		{
			return TEXT("JudgeSkipPerSlotSpec::FMoveTick");
		}
	};

	/** A tracked actor the client moves on a straight path, and where each slot holds it. */
	struct FMover
	{
		FMoveTick Tick;
		TWeakObjectPtr<AActor> Actor;
		/** Slot N + 1 holds the state frame N ended with. */
		TMap<uint64, FVector> SlotLocations;
	};

	/** The server states that land before one client frame, each given as its distance off the path the client predicted. */
	struct FArrivals
	{
		/** The first mover's state, four slots behind the head: the rewind slot. */
		double RewindSlotOffPathCm = 0.0;
		/** The second mover's state, one slot behind the head. */
		double LaterSlotOffPathCm = 0.0;
		/** A second state of the first mover, two slots behind the head; none when unset. */
		TOptional<double> SecondStateOffPathCm;
		/** The third mover's state, two slots behind the head: a second later slot; none when unset. */
		TOptional<double> MiddleSlotOffPathCm;
	};

	/** What the client frame after the server states landed did with the resim they queued. */
	struct FOutcome
	{
		int32 Replayed = 0;
		int32 Skipped = 0;
		/** Frames the last resim replayed, and what a replay from each slot that got a server state comes to. */
		int32 ReplayedFrames = 0;
		int32 FramesFromRewindSlot = 0;
		int32 FramesFromMiddleSlot = 0;
		int32 FramesFromLaterSlot = 0;
		/** How far each mover ended from where its prediction alone puts it, along the path. */
		double OffPredictionCm[3] = { 0.0, 0.0, 0.0 };
	};

	const FVector Velocity(600.0, 0.0, 0.0);

	/** Past cadence.Resim.SkipWithinCm, so the judge cannot take the state for the prediction. */
	const double OutsideToleranceCm = 20.0;

	/** Inside cadence.Resim.SkipWithinCm. */
	const double InsideToleranceCm = 3.0;
}

/** cadence.VariableFrame.JudgeSkipPerSlot: a resim whose targets sit at more than one slot is judged slot by slot. */
BEGIN_DEFINE_SPEC(FCadenceJudgeSkipPerSlotSpec, "Cadence.Tests.VariableFrame.JudgeSkipPerSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FMover Movers[3];
	TWeakObjectPtr<UCadenceSubsystem> ClientCadence;

	/** Three tracked actors on the client, each moved by a predicted tick, with 30 frames of history; false after an error. */
	bool SetUpMovers(int32 JudgeSkipPerSlot, int32 MaxLaterSlots = 4);

	/** Runs NumFrames client frames and notes where each slot holds the movers. */
	void TickMovers(int32 NumFrames);

	/** Lands a server state for Mover at Slot, taken halfway between the slot and the one before it, OffPathCm off the path; false after an error. */
	bool LandServerState(const UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FMover& Mover, uint64 Slot, double OffPathCm);

	/** Lands Arrivals, then runs one client frame; false after an error. */
	bool LandAndTick(const UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FArrivals& Arrivals, UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FOutcome& OutOutcome);
END_DEFINE_SPEC(FCadenceJudgeSkipPerSlotSpec)

bool FCadenceJudgeSkipPerSlotSpec::SetUpMovers(int32 JudgeSkipPerSlot, int32 MaxLaterSlots)
{
	using namespace UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec;

	Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.JudgeSkipPerSlot"), JudgeSkipPerSlot);
	Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.JudgeSkipMaxLaterSlots"), MaxLaterSlots);
	Fixture.CVars.SetString(TEXT("cadence.Resim.SkipWithinCm"), TEXT("5"));
	/** A server state on the path is inside the compare thresholds, so only this queues a resim for it. */
	Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.ResimAlways"), 1);
	/** A replay that reaches the later slot then ends where the server state there puts the object. */
	Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.AlignEveryAuthoritativeSlot"), 1);
	Fixture.FrameTimes.Reset(UE::Cadence::Tests::FFrameTimes::EMode::VariableIndependent);
	if (!Fixture.SetUp(*this, UE::Cadence::Tests::FFixtureOptions()))
	{
		return false;
	}
	/** The judge per slot is the partial step's: the FromClientState alignment's resim applies each later state at its own instant. */
	Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.Alignment.FromClientState"), 0);
	UWorld* ClientWorld = Fixture.ClientContext.World;
	const bool bEngaged = Fixture.TickUntil([this, ClientWorld]()
	{
		return UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World) != nullptr && UCadenceSubsystem::GetActiveFor(ClientWorld) != nullptr;
	}, 300);
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
	if (!bEngaged || StateCache == nullptr)
	{
		AddError(TEXT("Cadence didn't engage on the client within 300 ticks"));
		return false;
	}
	ClientCadence = UCadenceSubsystem::GetActiveFor(ClientWorld);

	for (FMover& Mover : Movers)
	{
		AActor* Actor = ClientWorld->SpawnActor<AActor>();
		USceneComponent* Root = Actor ? NewObject<USceneComponent>(Actor, TEXT("Root")) : nullptr;
		if (Root == nullptr)
		{
			AddError(TEXT("Couldn't spawn an actor on the client"));
			return false;
		}
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		if (StateCache->RegisterActorSource(Actor) == INDEX_NONE)
		{
			AddError(TEXT("Couldn't track the actor on the client"));
			return false;
		}
		Mover.Actor = Actor;
		Mover.Tick.Actor = Actor;
		Mover.Tick.Velocity = Velocity;
		Mover.Tick.bCanEverTick = true;
		Mover.Tick.bStartWithTickEnabled = true;
		Mover.Tick.RegisterTickFunction(ClientWorld->PersistentLevel);
		Mover.Tick.Cadence = ClientCadence;
		Mover.Tick.ReplayHandle = ClientCadence->OnPredictedStep().AddRaw(&Mover.Tick, &FMoveTick::Step);
	}

	TickMovers(30);
	return true;
}

void FCadenceJudgeSkipPerSlotSpec::TickMovers(int32 NumFrames)
{
	using namespace UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec;

	const UWorld* ClientWorld = Fixture.ClientContext.World;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Fixture.Tick(1);
		const uint64 Slot = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + 1;
		for (FMover& Mover : Movers)
		{
			if (const AActor* Actor = Mover.Actor.Get())
			{
				Mover.SlotLocations.Add(Slot, Actor->GetActorLocation());
			}
		}
	}
}

bool FCadenceJudgeSkipPerSlotSpec::LandServerState(const UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FMover& Mover, uint64 Slot, double OffPathCm)
{
	using namespace UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec;

	UWorld* ClientWorld = Fixture.ClientContext.World;
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
	AActor* Actor = Mover.Actor.Get();
	const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
	const FCadenceFrameMeta* Meta = StateCache ? StateCache->FindFrameMeta(Slot) : nullptr;
	const FCadenceFrameMeta* Previous = StateCache ? StateCache->FindFrameMeta(Slot - 1) : nullptr;
	const FVector* SlotLocation = Mover.SlotLocations.Find(Slot);
	if (Actor == nullptr || StepSeconds <= 0.0 || Meta == nullptr || Previous == nullptr || SlotLocation == nullptr || Meta->ServerStamp == INDEX_NONE || Previous->ServerStamp == INDEX_NONE)
	{
		AddError(FString::Printf(TEXT("No stamped client slots at %llu and the one before"), static_cast<unsigned long long>(Slot)));
		return false;
	}

	const auto InstantInSteps = [StepSeconds](const FCadenceFrameMeta& FrameMeta) { return static_cast<double>(FrameMeta.ServerStamp) + FrameMeta.CarrySeconds / StepSeconds; };
	const double SlotInstant = InstantInSteps(*Meta);
	const double Halfway = SlotInstant - 0.5 * (SlotInstant - InstantInSteps(*Previous));
	const int64 Encoded = UCadenceSubsystem::EncodeStamp(FMath::FloorToInt64(Halfway), Halfway - FMath::FloorToDouble(Halfway));
	int64 ServerStep = 0;
	double ServerFraction = 0.0;
	UCadenceSubsystem::DecodeStamp(Encoded, ServerStep, ServerFraction);
	uint64 Mapped = 0;
	if (!StateCache->MapServerFrameToLocal(Encoded, Mapped) || Mapped != Slot)
	{
		AddError(FString::Printf(TEXT("Server frame %lld maps to slot %llu, not %llu"), Encoded, static_cast<unsigned long long>(Mapped), static_cast<unsigned long long>(Slot)));
		return false;
	}
	const double LeadSeconds = (SlotInstant - (static_cast<double>(ServerStep) + ServerFraction)) * StepSeconds;
	const FVector Location = *SlotLocation - Velocity * LeadSeconds + FVector(OffPathCm, 0.0, 0.0);
	if (!StateCache->TryConsumeAuthoritativeState(Actor, static_cast<int32>(Encoded), Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr))
	{
		AddError(FString::Printf(TEXT("The state cache did not take the server state for slot %llu"), static_cast<unsigned long long>(Slot)));
		return false;
	}
	return true;
}

bool FCadenceJudgeSkipPerSlotSpec::LandAndTick(const UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FArrivals& Arrivals, UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec::FOutcome& OutOutcome)
{
	using namespace UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec;

	UWorld* ClientWorld = Fixture.ClientContext.World;
	const UCadenceSubsystem* Cadence = ClientCadence.Get();
	if (Cadence == nullptr || !Movers[0].Actor.IsValid() || !Movers[1].Actor.IsValid() || !Movers[2].Actor.IsValid())
	{
		AddError(TEXT("The client lost its Cadence driver or a mover"));
		return false;
	}

	/** All land before the next client frame, as when a slow frame holds several server frames. */
	const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
	if (!LandServerState(Movers[0], Head - 4, Arrivals.RewindSlotOffPathCm) || !LandServerState(Movers[1], Head - 1, Arrivals.LaterSlotOffPathCm))
	{
		return false;
	}
	if (Arrivals.SecondStateOffPathCm.IsSet() && !LandServerState(Movers[0], Head - 2, Arrivals.SecondStateOffPathCm.GetValue()))
	{
		return false;
	}
	if (Arrivals.MiddleSlotOffPathCm.IsSet() && !LandServerState(Movers[2], Head - 2, Arrivals.MiddleSlotOffPathCm.GetValue()))
	{
		return false;
	}

	const uint64 ReplayedBefore = Cadence->GetDriverStats().TotalGameThreadResims;
	const uint64 SkippedBefore = Cadence->GetDriverStats().TotalSkippedGameThreadResims;
	const FVector LocationsBefore[3] = { Movers[0].Actor->GetActorLocation(), Movers[1].Actor->GetActorLocation(), Movers[2].Actor->GetActorLocation() };
	Fixture.Tick(1);

	OutOutcome.Replayed = static_cast<int32>(Cadence->GetDriverStats().TotalGameThreadResims - ReplayedBefore);
	OutOutcome.Skipped = static_cast<int32>(Cadence->GetDriverStats().TotalSkippedGameThreadResims - SkippedBefore);
	/** A resim replays from its first slot to the slot after the head it ran at. */
	const int64 SlotAfterHead = static_cast<int64>(UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld)) + 1;
	OutOutcome.ReplayedFrames = OutOutcome.Replayed > 0 ? Cadence->GetDriverStats().LastResimSpanFrames : 0;
	OutOutcome.FramesFromRewindSlot = static_cast<int32>(SlotAfterHead - static_cast<int64>(Head - 4));
	OutOutcome.FramesFromMiddleSlot = static_cast<int32>(SlotAfterHead - static_cast<int64>(Head - 2));
	OutOutcome.FramesFromLaterSlot = static_cast<int32>(SlotAfterHead - static_cast<int64>(Head - 1));
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FVector Predicted = LocationsBefore[Index] + Velocity * Movers[Index].Tick.LastForwardDelta;
		OutOutcome.OffPredictionCm[Index] = Movers[Index].Actor->GetActorLocation().X - Predicted.X;
	}
	return true;
}

void FCadenceJudgeSkipPerSlotSpec::Define()
{
	using namespace UE::Cadence::Tests::Private::JudgeSkipPerSlotSpec;

	AfterEach([this]()
	{
		for (FMover& Mover : Movers)
		{
			if (UCadenceSubsystem* Cadence = ClientCadence.Get())
			{
				Cadence->OnPredictedStep().Remove(Mover.Tick.ReplayHandle);
			}
			if (Mover.Tick.IsTickFunctionRegistered())
			{
				Mover.Tick.UnRegisterTickFunction();
			}
			Mover.Tick.Actor.Reset();
			Mover.Tick.Cadence.Reset();
			Mover.Actor.Reset();
			Mover.SlotLocations.Reset();
		}
		ClientCadence.Reset();
		Fixture.TearDown();
	});

	It("replays nothing when the server states of two objects land at two slots and both confirm the prediction", [this]()
	{
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(FArrivals(), Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 0);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 1);
		TestEqual(TEXT("The object at the rewind slot stays on its prediction (cm)"), Outcome.OffPredictionCm[0], 0.0, 0.5);
		TestEqual(TEXT("The object at the later slot stays on its prediction (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
	});

	It("replays the same resim with cadence.VariableFrame.JudgeSkipPerSlot 0", [this]()
	{
		FOutcome Outcome;
		if (!SetUpMovers(0) || !LandAndTick(FArrivals(), Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("Frames replayed: from the rewind slot"), Outcome.ReplayedFrames, Outcome.FramesFromRewindSlot);
		TestEqual(TEXT("The object at the rewind slot ends on its path (cm)"), Outcome.OffPredictionCm[0], 0.0, 0.5);
		TestEqual(TEXT("The object at the later slot ends on its path (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
	});

	It("replays from the later slot when the server state there is off the prediction", [this]()
	{
		FArrivals Arrivals;
		Arrivals.LaterSlotOffPathCm = OutsideToleranceCm;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("Frames replayed: from the later slot, not from the rewind slot"), Outcome.ReplayedFrames, Outcome.FramesFromLaterSlot);
		TestEqual(TEXT("The object at the rewind slot ends on its path (cm)"), Outcome.OffPredictionCm[0], 0.0, 0.5);
		TestEqual(TEXT("The object at the later slot takes the server's correction (cm)"), Outcome.OffPredictionCm[1], OutsideToleranceCm, 1.0);
	});

	It("keeps the prediction of the object at the rewind slot when the replay starts from the later slot", [this]()
	{
		/** Inside the tolerance at the rewind slot, so that slot matches; a replay from the rewind slot would apply those 3 cm, one from the later slot leaves them. */
		FArrivals Arrivals;
		Arrivals.RewindSlotOffPathCm = InsideToleranceCm;
		Arrivals.LaterSlotOffPathCm = OutsideToleranceCm;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Frames replayed: from the later slot"), Outcome.ReplayedFrames, Outcome.FramesFromLaterSlot);
		TestEqual(TEXT("The object at the rewind slot stays on its prediction (cm)"), Outcome.OffPredictionCm[0], 0.0, 0.5);
		TestEqual(TEXT("The object at the later slot takes the server's correction (cm)"), Outcome.OffPredictionCm[1], OutsideToleranceCm, 1.0);
	});

	It("replays nothing when the server states of three objects land at three slots and all confirm the prediction", [this]()
	{
		FArrivals Arrivals;
		Arrivals.MiddleSlotOffPathCm = 0.0;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 0);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 1);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TestEqual(*FString::Printf(TEXT("Object %d stays on its prediction (cm)"), Index), Outcome.OffPredictionCm[Index], 0.0, 0.5);
		}
	});

	It("replays from the middle slot when the first of two later slots is off the prediction", [this]()
	{
		FArrivals Arrivals;
		Arrivals.MiddleSlotOffPathCm = OutsideToleranceCm;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("Frames replayed: from the middle slot"), Outcome.ReplayedFrames, Outcome.FramesFromMiddleSlot);
		TestEqual(TEXT("The object at the rewind slot ends on its path (cm)"), Outcome.OffPredictionCm[0], 0.0, 0.5);
		TestEqual(TEXT("The object at the last slot ends on its path (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
		TestEqual(TEXT("The object at the middle slot takes the server's correction (cm)"), Outcome.OffPredictionCm[2], OutsideToleranceCm, 1.0);
	});

	It("replays from the first slot past cadence.VariableFrame.JudgeSkipMaxLaterSlots", [this]()
	{
		/** One later slot may be judged: the middle slot matches, and the last one is not judged, so the replay starts from it. */
		FArrivals Arrivals;
		Arrivals.MiddleSlotOffPathCm = 0.0;
		FOutcome Outcome;
		if (!SetUpMovers(1, 1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("Frames replayed: from the last slot"), Outcome.ReplayedFrames, Outcome.FramesFromLaterSlot);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TestEqual(*FString::Printf(TEXT("Object %d ends on its path (cm)"), Index), Outcome.OffPredictionCm[Index], 0.0, 0.5);
		}
	});

	It("replays when the server state at the rewind slot is off the prediction and the later one confirms it", [this]()
	{
		FArrivals Arrivals;
		Arrivals.RewindSlotOffPathCm = OutsideToleranceCm;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("Frames replayed: from the rewind slot"), Outcome.ReplayedFrames, Outcome.FramesFromRewindSlot);
		TestEqual(TEXT("The object at the rewind slot takes the server's correction (cm)"), Outcome.OffPredictionCm[0], OutsideToleranceCm, 1.0);
		TestEqual(TEXT("The object at the later slot ends on its path (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
	});

	It("replays when an object queued at the rewind slot also holds a server state at a later slot", [this]()
	{
		/** The first mover's target stays at its earliest slot, so no slot judges its second state: the replay has to apply it. */
		FArrivals Arrivals;
		Arrivals.SecondStateOffPathCm = OutsideToleranceCm;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("The object with two server states takes the later one's correction (cm)"), Outcome.OffPredictionCm[0], OutsideToleranceCm, 1.0);
		TestEqual(TEXT("The object at the later slot ends on its path (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
	});

	It("replays when a tracked object has no state at the rewind slot", [this]()
	{
		if (!SetUpMovers(1))
		{
			return;
		}
		/** Tracked for three frames: it has a state at the later slot and none at the rewind slot, so a rewind to the later slot would restore an object the replay leaves alone. */
		UWorld* ClientWorld = Fixture.ClientContext.World;
		UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
		AActor* Young = ClientWorld->SpawnActor<AActor>();
		USceneComponent* Root = Young ? NewObject<USceneComponent>(Young, TEXT("Root")) : nullptr;
		if (Root == nullptr || StateCache == nullptr)
		{
			AddError(TEXT("Couldn't spawn the third actor on the client"));
			return;
		}
		Young->SetRootComponent(Root);
		Root->RegisterComponent();
		if (StateCache->RegisterActorSource(Young) == INDEX_NONE)
		{
			AddError(TEXT("Couldn't track the third actor on the client"));
			return;
		}
		TickMovers(3);

		FOutcome Outcome;
		if (!LandAndTick(FArrivals(), Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 1);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 0);
		TestEqual(TEXT("The object at the rewind slot ends on its path (cm)"), Outcome.OffPredictionCm[0], 0.0, 0.5);
		TestEqual(TEXT("The object at the later slot ends on its path (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
	});

	It("keeps the prediction when the server state at the later slot is off it by less than cadence.Resim.SkipWithinCm", [this]()
	{
		FArrivals Arrivals;
		Arrivals.LaterSlotOffPathCm = InsideToleranceCm;
		FOutcome Outcome;
		if (!SetUpMovers(1) || !LandAndTick(Arrivals, Outcome))
		{
			return;
		}
		TestEqual(TEXT("Resims that replayed"), Outcome.Replayed, 0);
		TestEqual(TEXT("Resims the judge skipped"), Outcome.Skipped, 1);
		/** The skip trades the correction for the replay: what is inside the tolerance stays in the prediction. */
		TestEqual(TEXT("The object at the later slot stays on its prediction (cm)"), Outcome.OffPredictionCm[1], 0.0, 0.5);
	});
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
