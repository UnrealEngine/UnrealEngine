// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/Declares.h"
#include "ChaosMover/ChaosMoverSimulationBehavior.h"
#include "Engine/EngineBaseTypes.h"
#include "Subsystems/WorldSubsystem.h"

#include "ChaosMoverSubsystem.generated.h"

namespace UE::ChaosMover
{
	class FAsyncCallback;
	class FSimulation;
}

class FChaosScene;
class UChaosMoverBackend;
class UChaosMoverSubsystem;
struct FMoverTimeStep;

// This tick runs right after StartPhysics and marks the point where this frame's inputs have been produced and handed
// to the solver: a tick ordered After it sees the frame's inputs as final.
USTRUCT()
struct FChaosMoverProduceInputTickFunction : public FTickFunction
{
	GENERATED_BODY()

	UChaosMoverSubsystem* Target = nullptr;

	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override { return TEXT("UChaosMoverSubsystem::ProduceInputTick"); }
	virtual FName DiagnosticContext(bool bDetailed) override { return FName(TEXT("ChaosMoverProduceInput")); }
};

template<>
struct TStructOpsTypeTraits<FChaosMoverProduceInputTickFunction> : public TStructOpsTypeTraitsBase2<FChaosMoverProduceInputTickFunction>
{
	enum
	{
		WithCopy = false
	};
};

// Consumes the physics outputs that are ready and finalizes every registered backend.
USTRUCT()
struct FChaosMoverFinalizeTickFunction : public FTickFunction
{
	GENERATED_BODY()

	UChaosMoverSubsystem* Target = nullptr;

	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override { return TEXT("UChaosMoverSubsystem::FinalizeTick"); }
	virtual FName DiagnosticContext(bool bDetailed) override { return FName(TEXT("ChaosMoverFinalize")); }
};

template<>
struct TStructOpsTypeTraits<FChaosMoverFinalizeTickFunction> : public TStructOpsTypeTraitsBase2<FChaosMoverFinalizeTickFunction>
{
	enum
	{
		WithCopy = false
	};
};

DECLARE_MULTICAST_DELEGATE_OneParam(FChaosMoverOnPopulateBehaviors, UChaosMoverSubsystem&);

UCLASS()
class UChaosMoverSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Register(TWeakObjectPtr<UChaosMoverBackend> Backend);
	void Unregister(TWeakObjectPtr<UChaosMoverBackend> Backend);

	// Remove invalid backends before returning
	TArray<TWeakObjectPtr<UChaosMoverBackend>>& ValidateAndGetBackends();

	FMoverTimeStep GetMoverTimeStep() const;
	int32 GetNetworkPhysicsTickOffset() const;

	// Game-thread phases exposed as tick functions; see the tick function types above for what each one marks.
	FTickFunction* GetProduceInputTickFunction() { return &ProduceInputTickFunction; }
	FTickFunction* GetFinalizeTickFunction() { return &FinalizeTickFunction; }

	// Body of the Finalize tick.
	void TickFinalize();

	// ---------------------------------------------------------------------------
	// Simulation behavior registry
	//
	// Behaviors are registered by binding to OnPopulateBehaviors in StartupModule.
	// The delegate fires during Initialize so all behaviors are present before any
	// simulation ticks. Simulations cache a raw pointer to GetBehaviors() in OnInit
	// and read from it on the worker thread -- safe because behaviors are fixed at
	// startup and the subsystem outlives all simulations in the world.
	// ---------------------------------------------------------------------------

	// Bind in StartupModule to register default behaviors for every world (in your plugin's IModuleInterface)
	// Ex:
	// virtual void StartupModule() override
	// {
	//     UChaosMoverSubsystem::OnPopulateBehaviors.AddLambda(
	//     [](UChaosMoverSubsystem& Subsystem)
	//     {
	//         // Register a new behavior
	//         Subsystem.RegisterBehavior(FName("MyModuleBehaviorName"),    MakeShared<FMyModuleBehavior>());
	//         // Replace an exsiting behavior with a new implementation
	//         Subsystem.ReplaceBehavior(FName("AlreadyRegisterdBehaviorName"),    MakeShared<FMyModuleBehaviorReplacement>());
	//         // Remove a behavior (e.g. if unused)
	//         Subsystem.UnregisterBehavior(FName("UnnecessaryBehaviorName"));
	//     }
	// }
	//
	// An example can be found in ChaosMoverModule
	static FChaosMoverOnPopulateBehaviors OnPopulateBehaviors;

	// Add a new named behavior at the end of the dispatch order.
	// ensureMsgf fires if Name is already registered (original is kept).
	void RegisterBehavior(FName Name, TSharedRef<IChaosMoverSimulationBehavior> Behavior);

	// Replace an existing named behavior in-place, preserving dispatch position.
	// ensureMsgf fires if Name is not found (replacement is still inserted at end).
	void ReplaceBehavior(FName Name, TSharedRef<IChaosMoverSimulationBehavior> Replacement);

	// Remove a named behavior entirely. ensureMsgf fires if Name is not found.
	void UnregisterBehavior(FName Name);

	const TArray<FChaosMoverBehaviorEntry>& GetBehaviors() const { return Behaviors; }

protected:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	TArray<TWeakObjectPtr<UChaosMoverBackend>> Backends;
	TArray<FChaosMoverBehaviorEntry>                    Behaviors;

	FChaosMoverProduceInputTickFunction ProduceInputTickFunction;
	FChaosMoverFinalizeTickFunction FinalizeTickFunction;

	class UE::ChaosMover::FAsyncCallback* AsyncCallback = nullptr;

	// Mover time and solver time are two different clocks. The solver's "physics results time", which tells the game thread
	// how far the physics results have progressed, is purely local: it is this machine's own solver time. Outputs and
	// events are stamped in mover time (FMoverTimeStep::BaseSimTimeMs), which in a networked game is server time.
	// This is how far mover time is ahead of the local solver time, as reported by the newest async output taken
	// (FAsyncCallbackOutput::SimTimeShiftMs). TickFinalize adds it to the physics results time, so backends look up their
	// outputs and events on the clock they were stamped with.
	// It is kept from one tick to the next because a game frame can go by without a new output arriving, and that frame
	// still has to look up its results.
	// On the server, and in a game that is not networked, the two clocks agree and, give or take rounding, it is zero.
	double OutputSimTimeShiftMs = 0.0;
};
