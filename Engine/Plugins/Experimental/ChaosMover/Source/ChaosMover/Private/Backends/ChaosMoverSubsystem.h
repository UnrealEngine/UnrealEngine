// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Chaos/Declares.h"
#include "ChaosMover/ChaosMoverSimulationBehavior.h"
#include "Subsystems/WorldSubsystem.h"

#include "ChaosMoverSubsystem.generated.h"

namespace UE::ChaosMover
{
	class FAsyncCallback;
	class FSimulation;
}

class FChaosScene;
class UChaosMoverBackendComponent;
struct FMoverTimeStep;

DECLARE_MULTICAST_DELEGATE_OneParam(FChaosMoverOnPopulateBehaviors, UChaosMoverSubsystem&);

UCLASS()
class UChaosMoverSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Register(TWeakObjectPtr<UChaosMoverBackendComponent> Backend);
	void Unregister(TWeakObjectPtr<UChaosMoverBackendComponent> Backend);

	// Remove invalid backends before returning
	TArray<TWeakObjectPtr<UChaosMoverBackendComponent>>& ValidateAndGetBackends();

	FMoverTimeStep GetMoverTimeStep() const;
	int32 GetNetworkPhysicsTickOffset() const;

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

	void OnPostPhysicsTick(FChaosScene* Scene);

	TArray<TWeakObjectPtr<UChaosMoverBackendComponent>> Backends;
	TArray<FChaosMoverBehaviorEntry>                    Behaviors;

	FDelegateHandle InjectInputsExternalCallbackHandle;
	FDelegateHandle PhysScenePostTickCallbackHandle;
	class UE::ChaosMover::FAsyncCallback* AsyncCallback = nullptr;
};
