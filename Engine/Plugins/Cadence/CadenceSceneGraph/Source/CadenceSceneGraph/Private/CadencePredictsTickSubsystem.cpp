// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadencePredictsTickSubsystem.h"

#include "Cadence/CadenceSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "ExecutionEngine.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadencePredictsTickSubsystem)

void FCadencePredictsTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
{
	if (Owner != nullptr)
	{
		Owner->StepComponents(DeltaTime);
	}
}

FString FCadencePredictsTickFunction::DiagnosticMessage()
{
	return TEXT("FCadencePredictsTickFunction");
}

FName FCadencePredictsTickFunction::DiagnosticContext(bool bDetailed)
{
	return FName(TEXT("CadencePredictsTick"));
}

bool UCadencePredictsTickSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCadencePredictsTickSubsystem::Deinitialize()
{
	Withdraw();
	if (TickFunction.IsTickFunctionRegistered())
	{
		TickFunction.UnRegisterTickFunction();
	}
	Components.Reset();

	Super::Deinitialize();
}

void UCadencePredictsTickSubsystem::Tick(float DeltaTime)
{
	SyncEnrolment();
}

TStatId UCadencePredictsTickSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCadencePredictsTickSubsystem, STATGROUP_Tickables);
}

void UCadencePredictsTickSubsystem::AddComponent(verse::predicts_tick_events_component& Component)
{
	Components.AddUnique(&Component);
	SyncEnrolment();
}

void UCadencePredictsTickSubsystem::RemoveComponent(verse::predicts_tick_events_component& Component)
{
	/** RemoveSingle keeps the order, which forward and replayed frames must share. */
	Components.RemoveSingle(&Component);
}

void UCadencePredictsTickSubsystem::StepComponents(float DeltaTime)
{
	/** A partial step integrates only the entities whose state was restored from the server; the rest already sit at the slot's instant. */
	const UWorld* World = GetWorld();
	const UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	const bool bPartialStep = Cadence != nullptr && Cadence->IsPartialStepActive();
	TSet<const verse::entity*> PartialStepEntities;
	if (bPartialStep)
	{
		for (UObject* Object : Cadence->GetPartialStepObjects())
		{
			if (const verse::component* OwnedComponent = Cast<verse::component>(Object))
			{
				PartialStepEntities.Add(OwnedComponent->GetEntity());
			}
			else if (const verse::entity* Entity = Cast<verse::entity>(Object))
			{
				PartialStepEntities.Add(Entity);
			}
		}
	}

	/** A copy, since a handler may add or remove tick event components. */
	const TArray<TWeakObjectPtr<verse::predicts_tick_events_component>> ToSignal = Components;
	for (const TWeakObjectPtr<verse::predicts_tick_events_component>& Component : ToSignal)
	{
		if (verse::predicts_tick_events_component* Live = Component.Get())
		{
			verse::entity* Entity = Live->GetEntity();
			if (bPartialStep && !PartialStepEntities.Contains(Entity))
			{
				continue;
			}
			Live->SignalTickPredicts(DeltaTime);
		}
	}
}

void UCadencePredictsTickSubsystem::SyncEnrolment()
{
	UWorld* World = GetWorld();
	UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	const bool bWantEnrolled = Cadence != nullptr && UCadenceSubsystem::IsRunning(World) && !Components.IsEmpty();
	/** Asks Cadence rather than trusting EnrolledWith, so a registry Cadence cleared gets the tick again. */
	const bool bEnrolled = Cadence != nullptr && EnrolledWith.Get() == Cadence && Cadence->IsPredictedTickRegistered(&TickFunction);
	if (bWantEnrolled == bEnrolled)
	{
		/** The execution subsystem can appear after the enrolment, so a missed ordering is taken as soon as it exists. */
		if (bEnrolled && OrderedPrePhysicsTick == nullptr)
		{
			OrderPrePhysicsAfterPredictedTicks(World, Cadence);
		}
		return;
	}

	Withdraw();
	if (!bWantEnrolled)
	{
		return;
	}

	ULevel* PersistentLevel = World->PersistentLevel.Get();
	if (PersistentLevel == nullptr)
	{
		return;
	}

	if (!TickFunction.IsTickFunctionRegistered())
	{
		TickFunction.Owner = this;
		TickFunction.TickGroup = TG_PrePhysics;
		TickFunction.EndTickGroup = TG_PrePhysics;
		TickFunction.bCanEverTick = true;
		TickFunction.bStartWithTickEnabled = false;
		TickFunction.bAllowTickOnDedicatedServer = true;
		TickFunction.RegisterTickFunction(PersistentLevel);
	}

	/** Registered but disabled: Cadence runs it from its predicted-tick bucket, never the tick manager. */
	TickFunction.SetTickFunctionEnable(false);
	Cadence->RegisterPredictedTick(&TickFunction);
	EnrolledWith = Cadence;

	OrderPrePhysicsAfterPredictedTicks(World, Cadence);
}

/** Entity moves reach their physics bodies in the PrePhysics phase, so it runs after the predicted ticks: otherwise a move made there lands in the next physics step, while a replay pushes it in the same step. */
void UCadencePredictsTickSubsystem::OrderPrePhysicsAfterPredictedTicks(UWorld* World, UCadenceSubsystem* Cadence)
{
	UWorldExecutionSubsystem* Execution = World->GetSubsystem<UWorldExecutionSubsystem>();
	if (FTickFunction* PrePhysicsTick = Execution ? Execution->GetPrePhysicsTickFunction() : nullptr)
	{
		Cadence->OrderAfterPredictedTicks(*PrePhysicsTick);
		OrderedPrePhysicsTick = PrePhysicsTick;
		OrderedPrePhysicsOwner = Execution;
	}
}

void UCadencePredictsTickSubsystem::Withdraw()
{
	if (UCadenceSubsystem* Cadence = EnrolledWith.Get())
	{
		Cadence->UnregisterPredictedTick(&TickFunction);
		/** Only through a live owner that still has that tick, since world subsystems deinitialize in no fixed order. */
		UWorldExecutionSubsystem* Execution = OrderedPrePhysicsOwner.Get();
		if (OrderedPrePhysicsTick != nullptr && Execution != nullptr && Execution->GetPrePhysicsTickFunction() == OrderedPrePhysicsTick)
		{
			Cadence->RemovePredictedTicksOrdering(*OrderedPrePhysicsTick);
		}
	}
	OrderedPrePhysicsTick = nullptr;
	OrderedPrePhysicsOwner.Reset();
	EnrolledWith.Reset();
}
