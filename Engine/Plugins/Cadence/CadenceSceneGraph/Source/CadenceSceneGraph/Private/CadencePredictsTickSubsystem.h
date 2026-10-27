// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CadencePredictsTickEventsComponent.h"
#include "Engine/EngineBaseTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtr.h"

#include "CadencePredictsTickSubsystem.generated.h"

class UCadencePredictsTickSubsystem;
class UCadenceSubsystem;
class UWorldExecutionSubsystem;

/** Enrolled with Cadence as a predicted tick, so every entity's TickPredicts event is signaled at the same point of forward and replayed frames. */
struct FCadencePredictsTickFunction : public FTickFunction
{
	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;

	UCadencePredictsTickSubsystem* Owner = nullptr;
};

/** Signals every entity's TickPredicts event once per Cadence frame, in the order their components began simulating. */
UCLASS()
class UCadencePredictsTickSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin UWorldSubsystem / FTickableGameObject interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End interface

	void AddComponent(verse::predicts_tick_events_component& Component);
	void RemoveComponent(verse::predicts_tick_events_component& Component);

	void StepComponents(float DeltaTime);

private:
	/** Enrols the tick function while Cadence runs and there is something to step, and withdraws it otherwise. */
	void SyncEnrolment();
	void Withdraw();
	void OrderPrePhysicsAfterPredictedTicks(UWorld* World, UCadenceSubsystem* Cadence);

	FCadencePredictsTickFunction TickFunction;
	TWeakObjectPtr<UCadenceSubsystem> EnrolledWith;

	/** SceneGraph's PrePhysics execution tick, ordered after the predicted ticks while enrolled. */
	FTickFunction* OrderedPrePhysicsTick = nullptr;
	TWeakObjectPtr<UWorldExecutionSubsystem> OrderedPrePhysicsOwner;

	TArray<TWeakObjectPtr<verse::predicts_tick_events_component>> Components;
};
