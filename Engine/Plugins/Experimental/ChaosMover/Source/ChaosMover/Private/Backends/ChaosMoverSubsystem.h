// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Chaos/Declares.h"

#include "ChaosMoverSubsystem.generated.h"

namespace UE::ChaosMover
{
	class FAsyncCallback;
	class FSimulation;
}

class FChaosScene;
class UChaosMoverBackendComponent;

UCLASS()
class UChaosMoverSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void Register(TWeakObjectPtr<UChaosMoverBackendComponent> Backend);
	void Unregister(TWeakObjectPtr<UChaosMoverBackendComponent> Backend);

	/**
	 * Registers a backend simulation's object shared pointer so it is kept alive during simulation,
	 * even if its owner actor gets destroyed and garbage collected
	 */ 
	void RegisterSimulation(TSharedPtr<UE::ChaosMover::FSimulation> Simulation);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	int32 GetNetworkPhysicsTickOffset() const;

	void InjectInputs_External(int32 PhysicsStep, int32 NumSteps);
	void OnPostPhysicsTick(FChaosScene* Scene);

	/**
	 * Unregisters all simulations. This is called internally when the list of backends is refreshed
	 * The existing backends then all register their simulations again so they are kept alive
	 */
	void UnregisterAllSimulations();

	TArray<TWeakObjectPtr<UChaosMoverBackendComponent>> Backends;
	bool bBackendsListDirty = true;

	FDelegateHandle InjectInputsExternalCallbackHandle;
	FDelegateHandle PhysScenePostTickCallbackHandle;
	class UE::ChaosMover::FAsyncCallback* AsyncCallback = nullptr;
};