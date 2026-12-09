// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "GameFramework/Actor.h"

#include "SceneGraph.simulation_entity.gen.h"
#include "SimulationEntity.generated.h"

#define UE_API ENTITY_API

ENTITY_API DECLARE_LOG_CATEGORY_EXTERN(LogSimulationEntity, Log, All);


namespace UE::SimulationEntityStatics
{
	ENTITY_API extern bool bAllowCustomSimulationEntities;
}

namespace verse
{

class content_scope_component;

class simulation_entity : public entity
{
	SIMULATION_ENTITY_DEF();

public:
	ENTITY_API simulation_entity();

	ENTITY_API virtual TOptional<TNonNullPtr<entity>> GetParent() override;

	virtual bool IsNameStableForNetworking() const override
	{
		return bForceNetStable || Super::IsNameStableForNetworking();
	}

	ENTITY_API void ForceNetStable();

	ENTITY_API virtual bool SendDownNative(TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) override;
	ENTITY_API virtual bool SendUpNative(TInterfaceInstance<verse::scene_event> SceneEvent, const bool bOriginIsExternalSim) override;

public:
	TVal<TNonNullPtr<verse::content_scope_component>> ContentScopeComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	virtual bool IsRootEntity() const override { return true; }

protected:

	ENTITY_API void SetParentInternal(entity* InParent) override;

	/** Can this sim entity receive events from external sims (parents sending down, children sending up). */
	bool bCanReceiveExternalSceneEvents{ false };

private:
	bool bForceNetStable = false;
};

} // verse

/*
 * class which hold the simulation entity which is the root of all the entities
 */
UCLASS(MinimalAPI, NotBlueprintable, hidecategories = (Rendering, Replication, Collision, Input, HLOD, Actor, LOD, Cooking, WorldPartition, Networking, Physics, DataLayers), notplaceable, config = Engine)
class ASimulationEntity : public AActor
{
	GENERATED_BODY()

	ASimulationEntity();

#if WITH_EDITOR
	virtual bool CanChangeIsSpatiallyLoadedFlag() const override { return false; }
#endif

	UE_API virtual void PostLoad() override;
	UE_API virtual void PostInitProperties() override;
	void ConstructSimulationEntity();
	UE_API virtual void BeginDestroy() override;
	void SetupSimulationEntity();

	UE_API virtual void PreRegisterAllComponents() override;
	UE_API virtual void UnregisterAllComponents(bool bForReregister = false) override;

	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UE_API virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams&) override;
	UE_API virtual void OnStopReplicationForIris(const FOnStopReplicationParams&) override;
	
	virtual bool IsNameStableForNetworking() const override
	{
		// There is always a SimulationEntity actor in every level and it is created using a deterministic name.
		return true;
	}

	TNotNull<verse::simulation_entity*> GetSimulationEntity() const
	{
		return CastChecked<verse::simulation_entity>(SimulationEntity, ECastCheckedType::NullChecked);
	}

public:

	/** Starts replication for every entity that was already simulating when the world became replicated */
	UE_API void StartReplicationForSimulatingEntities();
	
	/** Stops replication for every entity that is simulating when the world stopped replicating */
	UE_API void StopReplicationForSimulatingEntities();

public:
	// Returns the simulation entity actor for the world, or nullptr if none exists.
	// The actor is eagerly spawned by USimulationEntitySubsystem::PostInitialize for all supported world types
	// and the resulting pointer is cached on that subsystem; this lookup just reads that cached pointer.
	// A null result means either the world has not yet finished subsystem init or the world type is unsupported.
	static UE_API ASimulationEntity* GetSimulationEntityActor(TNotNull<const UWorld*> InWorld);

	// Returns the root simulation entity for a particular world.
	// This should only ever be used if you need to add global services etc.
	static UE_API verse::simulation_entity* GetRootSimulationEntity(TNotNull<const UWorld*> InWorld);

	// Returns the most relevant simulation entity associated with a location.
	static UE_API verse::simulation_entity* GetSimulationEntity(TNotNull<const UWorld*> InWorld, const FVector& InLocation);

	// Returns the most relevant simulation entity associated with an actor.
	static UE_API verse::simulation_entity* GetSimulationEntity(TNotNull<const UWorld*> InWorld, const AActor* InActor);

	// Returns the most relevant simulation entity associated with a level.
	static UE_API verse::simulation_entity* GetSimulationEntity(TNotNull<const UWorld*> InWorld, const ULevel* InLevel);

	// Returns the simulation entity that owns the given entity. Returns InEntity if InEntity is of type simulation_entity. 
	static UE_API verse::simulation_entity* GetSimulationEntity(verse::entity* InEntity);

	// Returns the simulation entity that owns the given entity. If InEntity is of type simulation_entity this function will try to find the outer simulation_entity to InEntity if it exists.
	static UE_API verse::simulation_entity* GetOuterSimulationEntity(verse::entity* InEntity);

	// Returns the owner of the entity. If the entity belongs to a simulation entity, it will return this entity, otherwise it will return itself.
	static UE_API verse::entity* GetEntityOwner(verse::entity* InEntity);

protected:
#if WITH_EDITOR
	UE_API virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	UE_API virtual void PreEditChange(FEditPropertyChain& PropertyChainAboutToChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
	UE_API virtual void PreEditUndo() override;
	UE_API virtual void PostEditUndo() override;

	UE_API void HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);
	UE_API void HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& OldToNewInstanceMap);
	FDelegateHandle ObjectReplaceHandle;
	FDelegateHandle ObjectsReInstantiatedHandle;
#endif // WITH_EDITOR

	UPROPERTY(Transient)
	TObjectPtr<UObject> SimulationEntity;

	// Save classes pointers, needed during re-instantiation as Cast isn't working on old instances because verse compiler replaces them completely.
	UPROPERTY(Transient)
	TObjectPtr<UClass> SavedEntityClass = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UClass> SavedEntityComponentClass = nullptr;

	UPROPERTY(Config)
	TArray<FString> DefaultComponentClassNames;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UClass>> DefaultComponentClasses;

private:
	// Used to get the simulation entity of this actor without exposing for broader use/misuse.
	friend class UFortSimulationLifetimeComponent;

	void StartSimulationInternal();
	void EndSimulationInternal();
	void LoadDefaultComponents();

	bool bInitialized = false;
	bool bAddedToScene = false;
	bool bStartedSimulation = false;
	bool bSuspendWorldNotification = false;
	bool bSynchingProxies = false;
};

#undef UE_API
