// Copyright Epic Games, Inc. All Rights Reserved.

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

namespace UE::Cadence::Tests::Private::SharedSlotSpec
{
	/** A predicted tick at constant velocity; in an alignment step it moves only when its actor is one of the step's objects. */
	struct FMoveTick : public FTickFunction
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UCadenceSubsystem> Cadence;
		FVector Velocity = FVector::ZeroVector;
		FDelegateHandle ReplayHandle;

		/** Forward from the tick manager, replayed from OnPredictedStep; a partial step moves only the objects it restored. */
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
			Step(ForwardDelta > 0.0f ? ForwardDelta : DeltaTime);
		}
		virtual FString DiagnosticMessage() override
		{
			return TEXT("SharedSlotSpec::FMoveTick");
		}
	};

	/** A server state for Slot: the instant Back of the way to the slot before, and the position the path had there. */
	struct FServerState
	{
		int32 ServerFrame = 0;
		FVector Location = FVector::ZeroVector;
	};
}

/** Several tracked objects whose server states share a client slot from different instants, or arrive out of order. */
BEGIN_DEFINE_SPEC(FCadenceSharedSlotSpec, "Cadence.Tests.VariableFrame.SharedSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::Private::SharedSlotSpec::FMoveTick TickA;
	UE::Cadence::Tests::Private::SharedSlotSpec::FMoveTick TickB;
	TWeakObjectPtr<UCadenceSubsystem> ClientCadence;
	UCadenceStateCacheSubsystem* StateCache = nullptr;
	TWeakObjectPtr<AActor> ActorA;
	TWeakObjectPtr<AActor> ActorB;
	TMap<uint64, FVector> SlotsA;
	TMap<uint64, FVector> SlotsB;
	const FVector Velocity = FVector(600.0, 0.0, 0.0);

	/** Independent frame times, Cadence engaged, two client-only tracked actors moving along X, 30 recorded slots. */
	bool SetUpMoving(TConstArrayView<TPair<const TCHAR*, int32>> CVars);
	AActor* SpawnMover(UWorld& World, const FVector& Location, UE::Cadence::Tests::Private::SharedSlotSpec::FMoveTick& Tick);
	void RecordSlots();

	/** False (with an error) when Slot has no stamped meta or the instant does not map back onto it. */
	bool MakeServerState(const TMap<uint64, FVector>& Slots, uint64 Slot, double Back, UE::Cadence::Tests::Private::SharedSlotSpec::FServerState& OutState);

	/** One on-path server state per object at Slot, consumed and replayed, so each source has a previous state and a velocity. */
	bool Prime(uint64 Slot);

	/** How far each actor is from where its own path puts it after one more frame; logged with Label. */
	void MeasureOffPath(const TCHAR* Label, const FVector& BeforeA, const FVector& BeforeB, double& OutOffA, double& OutOffB);
	void ReleaseActors();
END_DEFINE_SPEC(FCadenceSharedSlotSpec)

bool FCadenceSharedSlotSpec::SetUpMoving(TConstArrayView<TPair<const TCHAR*, int32>> CVars)
{
	using namespace UE::Cadence::Tests;
	Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.StampFractionBits"), 10);
	for (const TPair<const TCHAR*, int32>& CVar : CVars)
	{
		Fixture.CVars.SetInt(CVar.Key, CVar.Value);
	}
	Fixture.FrameTimes.Reset(FFrameTimes::EMode::VariableIndependent);
	if (!Fixture.SetUp(*this, FFixtureOptions()))
	{
		return false;
	}
	UWorld* ClientWorld = Fixture.ClientContext.World;
	const bool bEngaged = Fixture.TickUntil([this, ClientWorld]()
	{
		return UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World) != nullptr && UCadenceSubsystem::GetActiveFor(ClientWorld) != nullptr;
	}, 300);
	StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
	ClientCadence = UCadenceSubsystem::GetActiveFor(ClientWorld);
	if (!bEngaged || StateCache == nullptr || !ClientCadence.IsValid())
	{
		AddError(TEXT("Cadence didn't engage on the client within 300 ticks"));
		return false;
	}
	ActorA = SpawnMover(*ClientWorld, FVector(0.0, 0.0, 0.0), TickA);
	ActorB = SpawnMover(*ClientWorld, FVector(0.0, 300.0, 0.0), TickB);
	if (!ActorA.IsValid() || !ActorB.IsValid())
	{
		AddError(TEXT("Couldn't spawn and track two movers on the client"));
		return false;
	}
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Fixture.Tick(1);
		RecordSlots();
	}
	return true;
}

AActor* FCadenceSharedSlotSpec::SpawnMover(UWorld& World, const FVector& Location, UE::Cadence::Tests::Private::SharedSlotSpec::FMoveTick& Tick)
{
	AActor* Actor = World.SpawnActor<AActor>();
	USceneComponent* Root = Actor ? NewObject<USceneComponent>(Actor, TEXT("Root")) : nullptr;
	if (Root == nullptr)
	{
		return nullptr;
	}
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	Actor->SetActorLocation(Location);
	if (StateCache->RegisterActorSource(Actor) == INDEX_NONE)
	{
		return nullptr;
	}
	Tick.Actor = Actor;
	Tick.Cadence = ClientCadence;
	Tick.Velocity = Velocity;
	Tick.bCanEverTick = true;
	Tick.bStartWithTickEnabled = true;
	Tick.RegisterTickFunction(World.PersistentLevel);
	Tick.ReplayHandle = ClientCadence->OnPredictedStep().AddRaw(&Tick, &UE::Cadence::Tests::Private::SharedSlotSpec::FMoveTick::Step);
	return Actor;
}

void FCadenceSharedSlotSpec::RecordSlots()
{
	/** Slot N + 1 holds the state frame N ended with. */
	const uint64 Slot = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
	SlotsA.Add(Slot, ActorA->GetActorLocation());
	SlotsB.Add(Slot, ActorB->GetActorLocation());
}

bool FCadenceSharedSlotSpec::MakeServerState(const TMap<uint64, FVector>& Slots, uint64 Slot, double Back, UE::Cadence::Tests::Private::SharedSlotSpec::FServerState& OutState)
{
	const UWorld* ClientWorld = Fixture.ClientContext.World;
	const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
	const FCadenceFrameMeta* Meta = StateCache->FindFrameMeta(Slot);
	const FCadenceFrameMeta* Previous = StateCache->FindFrameMeta(Slot - 1);
	const FVector* SlotLocation = Slots.Find(Slot);
	if (StepSeconds <= 0.0 || Meta == nullptr || Previous == nullptr || SlotLocation == nullptr || Meta->ServerStamp == INDEX_NONE || Previous->ServerStamp == INDEX_NONE)
	{
		AddError(FString::Printf(TEXT("No stamped client slots at %llu and the one before"), static_cast<unsigned long long>(Slot)));
		return false;
	}
	const auto InstantInSteps = [StepSeconds](const FCadenceFrameMeta& InMeta) { return static_cast<double>(InMeta.ServerStamp) + InMeta.CarrySeconds / StepSeconds; };
	const double SlotInstant = InstantInSteps(*Meta);
	const double Instant = SlotInstant - Back * (SlotInstant - InstantInSteps(*Previous));
	const int64 Encoded = UCadenceSubsystem::EncodeStamp(FMath::FloorToInt64(Instant), Instant - FMath::FloorToDouble(Instant));
	int64 ServerStep = 0;
	double ServerFraction = 0.0;
	UCadenceSubsystem::DecodeStamp(Encoded, ServerStep, ServerFraction);
	uint64 Mapped = 0;
	if (!StateCache->MapServerFrameToLocal(Encoded, Mapped) || Mapped != Slot)
	{
		AddError(FString::Printf(TEXT("Server frame %lld maps to slot %llu, not %llu"), static_cast<long long>(Encoded), static_cast<unsigned long long>(Mapped), static_cast<unsigned long long>(Slot)));
		return false;
	}
	const double LeadSeconds = (SlotInstant - (static_cast<double>(ServerStep) + ServerFraction)) * StepSeconds;
	OutState.ServerFrame = static_cast<int32>(Encoded);
	OutState.Location = *SlotLocation - Velocity * LeadSeconds;
	return true;
}

bool FCadenceSharedSlotSpec::Prime(uint64 Slot)
{
	using namespace UE::Cadence::Tests::Private::SharedSlotSpec;
	FServerState StateA;
	FServerState StateB;
	if (!MakeServerState(SlotsA, Slot, 0.5, StateA) || !MakeServerState(SlotsB, Slot, 0.5, StateB))
	{
		return false;
	}
	StateCache->TryConsumeAuthoritativeState(ActorA.Get(), StateA.ServerFrame, StateA.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
	StateCache->TryConsumeAuthoritativeState(ActorB.Get(), StateB.ServerFrame, StateB.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
	Fixture.Tick(1);
	RecordSlots();
	return true;
}

void FCadenceSharedSlotSpec::MeasureOffPath(const TCHAR* Label, const FVector& BeforeA, const FVector& BeforeB, double& OutOffA, double& OutOffB)
{
	const double Dt = Fixture.ClientContext.World->GetDeltaSeconds();
	OutOffA = ActorA->GetActorLocation().X - (BeforeA.X + Velocity.X * Dt);
	OutOffB = ActorB->GetActorLocation().X - (BeforeB.X + Velocity.X * Dt);
	AddInfo(FString::Printf(TEXT("SHAREDSLOT|%s|offA=%.3f|offB=%.3f"), Label, OutOffA, OutOffB));
}

void FCadenceSharedSlotSpec::ReleaseActors()
{
	if (UCadenceSubsystem* Cadence = ClientCadence.Get())
	{
		Cadence->OnPredictedStep().Remove(TickA.ReplayHandle);
		Cadence->OnPredictedStep().Remove(TickB.ReplayHandle);
	}
	for (UE::Cadence::Tests::Private::SharedSlotSpec::FMoveTick* Tick : { &TickA, &TickB })
	{
		if (Tick->IsTickFunctionRegistered())
		{
			Tick->UnRegisterTickFunction();
		}
		Tick->Actor.Reset();
		Tick->Cadence.Reset();
	}
	ActorA.Reset();
	ActorB.Reset();
	ClientCadence.Reset();
	StateCache = nullptr;
	SlotsA.Reset();
	SlotsB.Reset();
}

void FCadenceSharedSlotSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::SharedSlotSpec;

	AfterEach([this]()
	{
		ReleaseActors();
		Fixture.TearDown();
	});

	It(TEXT("two objects whose server states land in one slot from different instants: how far each ends off its path"), [this]()
	{
		const TPair<const TCHAR*, int32> CVars[] = { { TEXT("cadence.VariableFrame.AlignEveryAuthoritativeSlot"), 1 }, { TEXT("cadence.VariableFrame.SkipResimWithinCm"), 0 } };
		if (!SetUpMoving(CVars) || !Prime(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) - 5))
		{
			return;
		}
		const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
		FServerState StateA;
		FServerState StateB;
		/** A's state is from early in the frame before the slot, B's from just before the slot; both map onto the slot. */
		if (!MakeServerState(SlotsA, Head - 2, 0.9, StateA) || !MakeServerState(SlotsB, Head - 2, 0.1, StateB))
		{
			return;
		}
		const FVector BeforeA = ActorA->GetActorLocation();
		const FVector BeforeB = ActorB->GetActorLocation();
		StateCache->TryConsumeAuthoritativeState(ActorA.Get(), StateA.ServerFrame, StateA.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
		StateCache->TryConsumeAuthoritativeState(ActorB.Get(), StateB.ServerFrame, StateB.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
		Fixture.Tick(1);
		double OffA = 0.0;
		double OffB = 0.0;
		MeasureOffPath(TEXT("case=OneSlot"), BeforeA, BeforeB, OffA, OffB);
		/** The tick-function step moves both over the last consumed gap, so the older state stays short: measured, not asserted. */
	});

	for (const int32 EverySlot : { 0, 1 })
	{
		const FString Suffix = FString::Printf(TEXT(" (cadence.VariableFrame.AlignEveryAuthoritativeSlot %d)"), EverySlot);

		It(*(TEXT("server states arriving out of order over two frames leave both objects on their paths") + Suffix), [this, EverySlot]()
		{
			const TPair<const TCHAR*, int32> CVars[] = { { TEXT("cadence.VariableFrame.AlignEveryAuthoritativeSlot"), EverySlot }, { TEXT("cadence.VariableFrame.SkipResimWithinCm"), 0 } };
			if (!SetUpMoving(CVars) || !Prime(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) - 6))
			{
				return;
			}
			const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
			FServerState A1;
			FServerState B1;
			FServerState A2;
			if (!MakeServerState(SlotsA, Head - 4, 0.5, A1) || !MakeServerState(SlotsB, Head - 4, 0.5, B1) || !MakeServerState(SlotsA, Head - 3, 0.5, A2))
			{
				return;
			}

			/** Frame 1: only A's older state. */
			FVector BeforeA = ActorA->GetActorLocation();
			FVector BeforeB = ActorB->GetActorLocation();
			StateCache->TryConsumeAuthoritativeState(ActorA.Get(), A1.ServerFrame, A1.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Fixture.Tick(1);
			double OffA = 0.0;
			double OffB = 0.0;
			MeasureOffPath(*FString::Printf(TEXT("case=OutOfOrder1|every=%d"), EverySlot), BeforeA, BeforeB, OffA, OffB);
			TestEqual(TEXT("A stays on its path after the first resim (cm)"), OffA, 0.0, 0.5);
			TestEqual(TEXT("B stays on its path after the first resim (cm)"), OffB, 0.0, 0.5);
			RecordSlots();

			/** Frame 2: B's state for the older slot and A's for the newer one. */
			BeforeA = ActorA->GetActorLocation();
			BeforeB = ActorB->GetActorLocation();
			StateCache->TryConsumeAuthoritativeState(ActorB.Get(), B1.ServerFrame, B1.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			StateCache->TryConsumeAuthoritativeState(ActorA.Get(), A2.ServerFrame, A2.Location, FQuat::Identity, nullptr, nullptr, nullptr, nullptr);
			Fixture.Tick(1);
			MeasureOffPath(*FString::Printf(TEXT("case=OutOfOrder2|every=%d"), EverySlot), BeforeA, BeforeB, OffA, OffB);
			/** Without alignment of every authoritative slot the newer state is restored at the server's instant and left there. */
			if (EverySlot == 1)
			{
				TestEqual(TEXT("A stays on its path after the second resim (cm)"), OffA, 0.0, 0.5);
				TestEqual(TEXT("B stays on its path after the second resim (cm)"), OffB, 0.0, 0.5);
			}
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
