// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#include "Engine/TimerHandle.h"

#include "GameFramework/Actor.h"

#include "Interfaces/ReplicatedObjectInterface.h"

#include "Logging/LogMacros.h"

#include "Net/DataBunch.h"
#include "Net/Serialization/FastArraySerializer.h"

#include "UObject/ObjectPtr.h"

#include "EntityReplicator.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogEntityReplicator, Log, All);

namespace verse
{
	class entity;
	class component;
	class replication_component;
}

// TODO: UE-223612 Iris migration cleanup
namespace EntityReplicatorConstants
{
	static auto constexpr StaticReplicatorNameSuffix = TEXT("_StableReplicator");
};

USTRUCT()
struct FFastEntityComponentArrayItem : public FFastArraySerializerItem
{
	GENERATED_BODY()

public:
	FFastEntityComponentArrayItem() = default;
	explicit FFastEntityComponentArrayItem(TNotNull<verse::component*> InComponent);

public:
	UPROPERTY()
	FName ComponentName;
};

USTRUCT()
struct FFastEntityComponentArray : public FFastArraySerializer
{
	GENERATED_BODY()

public:
	void AddComponent(TNotNull<verse::component*> InComponent);
	int32 RemoveComponent(TNotNull<verse::component*> InComponent);
	bool ContainsComponent(TNotNull<verse::component*> InComponent) const;

	TArray<FFastEntityComponentArrayItem>& GetComponents() { return Components; }

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FFastEntityComponentArrayItem, FFastEntityComponentArray>(Components, DeltaParms, *this);
	}

private:
	UPROPERTY()
	TArray<FFastEntityComponentArrayItem> Components;
};

template<>
struct TStructOpsTypeTraits<FFastEntityComponentArray> : public TStructOpsTypeTraitsBase2<FFastEntityComponentArray>
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};

/**
 * Transient actor used to replicate an entity and its components.
 */
UCLASS(Transient)
class AEntityReplicator : public AActor, public IReplicatedObjectInterface
{
	GENERATED_BODY()

public:

	AEntityReplicator(const FObjectInitializer& ObjectInitializer);

	/**
	 * Called on the client to initialize this replicator for the given entity.
	*/
	void Client_Initialize(TNotNull<verse::entity*> Entity);

#if WITH_SERVER_CODE
	/**
	 * Called on the server to initialize this replicator for the given entity.
	 */
	void Server_Initialize(TNotNull<verse::entity*> Entity);

	/**
	 * Called on the server when a non-dynamic entity component is removed from the entity being replicated.
	 */
	void Server_RemoveNonDynamicEntityComponent(TNotNull<verse::component*> EntityComponent);
#endif // WITH_SERVER_CODE

#if WITH_EDITOR
	virtual bool IsListedInSceneOutliner() const override;
	virtual bool IsSelectable() const override;
#endif // WITH_EDITOR

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual bool IsSupportedForNetworking() const override { return true; }
	virtual bool IsNameStableForNetworking() const override;
	virtual void OnSubobjectCreatedFromReplication(UObject* NewSubobject) override;
	virtual void OnSubobjectDestroyFromReplication(UObject* Subobject) override;
	virtual void PreDestroyFromReplication() override;
	virtual void PostNetInit() override;
	virtual void Destroyed() override;
	
	virtual void OnSerializeNewActor(FOutBunch& OutBunch) override
	{
		OutBunch.bOutWantsFullInitState = true;
	}

	virtual void FillReplicationParams(const FFillReplicationParamsContext& Context, FActorReplicationParams& OutParams) override;

	virtual bool ShouldClientDestroyWhenNotRelevant() override;
	virtual void OnLostRelevancy() override;
	virtual bool IsStaticReplicator() override;

	verse::entity* GetEntity() const;
	verse::entity* GetEntityOwner() const;

private:
	void OnNetInit();
	void InitializePendingReplicatedComponents();

	void InitializeReplicatedEntity(TNotNull<verse::entity*> Entity);

	void DestroyMissingNonDynamicComponents();

#if WITH_EDITOR
	void FixupReplicatedSoftObjectPathsForPIE();
#endif // WITH_EDITOR

	/**
	 * Is this replicator initialized?
	 * This is always true on the server, and on a client will be true once PostNetInit has run.
	 */
	UPROPERTY()
	bool bIsNetInitialized = false;

	/**
	 * The entity being replicated.
	 * This is always set on the server, and on a client will be set once PostNetInit has run.
	 */
	UPROPERTY(ReplicatedUsing=OnRep_EntityPtr)
	TSoftObjectPtr<UObject> EntityPtr; // @Todo: convert to TSoftObjectPtr<verse::entity> when possible

	/**
	 * The owner of the entity being replicated, if any.
	 */
	UPROPERTY(ReplicatedUsing=OnRep_EntityOwnerPtr)
	TSoftObjectPtr<UObject> EntityOwnerPtr; // @Todo: convert to TSoftObjectPtr<verse::entity> when possible

	/**
	 * Raw path to the entity being replicated.
	 * @note This path isn't updated by network replication, so will be the path of the entity on the SERVER. This is only useful for matching-up replicators that arrive out-of-order.
	 */
	UPROPERTY(Replicated)
	FSoftObjectPath EntityServerPath;

	/**
	 * Raw path to the owner of the entity being replicated, if any.
	 * @note This path isn't updated by network replication, so will be the path of the owner on the SERVER. This is only useful for matching-up replicators that arrive out-of-order.
	 */
	UPROPERTY(Replicated)
	FSoftObjectPath EntityOwnerServerPath;

	/**
	 * Set of non-dynamic (RF_WasLoaded) entity components that are marked as replicated on the authority (server).
	 *
	 * If a replication_component is added to an entity in the same network update that a non-dynamic component is destroyed, then this destruction will be missed by OnSubobjectDestroyFromReplication.
	 * This list is used by PostNetInit on the client to catch any non-dynamic replicated components that had been destroyed on the server before its replication_component was created, and to sync that destruction on the client.
	 */
	UPROPERTY(Replicated)
	FFastEntityComponentArray NonDynamicEntityComponents;

	/**
	 * The entity created via OnSubobjectCreatedFromReplication prior to PostNetInit.
	 * This will only be used by the client.
	 */
	UPROPERTY()
	TObjectPtr<UObject> EntityPendingInitialization; // @Todo: convert to TObjectPtr<verse::entity> when possible

	/**
	 * The entity components created via OnSubobjectCreatedFromReplication prior to PostNetInit or the deferred calls to InitializePendingReplicatedComponents.
	 * This will only be used by the client.
	 */
	UPROPERTY()
	TArray<TObjectPtr<UObject>> EntityComponentsPendingInitialization; // @Todo: convert to TObjectPtr<verse::component> when possible

	/**
	 * Handle for the pending deferred call to InitializePendingReplicatedComponents, if any.
	 * This will only be used by the client.
	 */
	FTimerHandle InitializePendingReplicatedComponentsHandle;

	/**
	 * Counts the number of async load requests for this entity assets.
	 */
	int32 NumAssetsAsyncLoadRequests = INDEX_NONE;

	/**
	 * Counts the number of async load requests from replicated components.
	 */
	int32 NumAssetsAsyncLoadRequestsComponents = INDEX_NONE;

	UFUNCTION()
	void OnRep_EntityPtr();

	UFUNCTION()
	void OnRep_EntityOwnerPtr();
	/**
	 * Map of replicators that arrived before their outer entity was available.
	 * The replicators in this map are ready to run PostNetInit, but deferred that request due to their missing outer (which is the key of this map).
	 * When an entity runs its own PostNetInit, it should query this map and also run PostNetInit on any inner replicators in the array.
	 * This will only be used by the client.
	 */
	static TMap<FSoftObjectPath, TArray<TWeakObjectPtr<AEntityReplicator>>> EntityToInnerReplicatorsPendingPostNetInit;
};

UCLASS(Transient)
class AEntityReplicator_AlwaysRelevant : public AEntityReplicator
{
	GENERATED_BODY()

public:
	AEntityReplicator_AlwaysRelevant(const FObjectInitializer& ObjectInitializer);
		
	virtual void FillReplicationParams(const FFillReplicationParamsContext& Context, FActorReplicationParams& OutParams) override;
};
