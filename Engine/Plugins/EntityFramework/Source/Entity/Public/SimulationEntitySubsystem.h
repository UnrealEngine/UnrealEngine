// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectPtr.h"

#include "SimulationEntitySubsystem.generated.h"

#define UE_API ENTITY_API

class ASimulationEntity;
class UNetDriver;

// Owns the world's ASimulationEntity actor: spawns one no later than PostInitialize and caches a pointer to it.
UCLASS(MinimalAPI)
class USimulationEntitySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	ASimulationEntity* GetSimulationEntityActor() const { return SimulationEntityActor; }
	UE_API ASimulationEntity* GetOrCreateSimulationEntityActor();

	//~UWorldSubsystem interface
	UE_API virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void PreDeinitialize() override;
	//~End of UWorldSubsystem interface

private:
	/** A world can start replicating long after its entities began simulating, as UGameInstance::EnableListenServer does. */
	void OnStartReplicatingWorldForNetDriver(UWorld* World, UNetDriver* NetDriver);

	void OnStopReplicatingWorldForNetDriver(UWorld* World, UNetDriver* NetDriver);

	UPROPERTY(Transient)
	TObjectPtr<ASimulationEntity> SimulationEntityActor;

	FDelegateHandle StartReplicatingWorldHandle;
	FDelegateHandle StopReplicatingWorldHandle;
};

#undef UE_API
