// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseModifier.h"
#include "IVerseModifierImplInterface.h"
#include "Mass/EntityHandle.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Cancelable.h"
#include "Entity.h"
#include "VerseModifierStack.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactory.h"
#include "EntityModifierBase.generated.h"

class FEntityModifiersModule;
class UWorld;
class UEntityModifierStackImpl;
class UEntityModifierReplicationProcessor;
class IEntityModifierEvaluateRelevancySource;

#define UE_API ENTITYMODIFIERS_API

UCLASS(MinimalAPI, Abstract)
class UEntityModifierBase 
	: public UObject
	, public IVerseModifierImplInterface
	, public INetRootObjectFactoryExtension
{
	GENERATED_BODY()

public:
	// Access this modifier's Mass entity handle
	FMassEntityHandle GetMassEntityHandle() const
	{
		return MassEntityHandle;
	}

	// Set this modifier's Mass entity handle
	void SetMassEntityHandle(FMassEntityHandle InMassEntityHandle)
	{
		MassEntityHandle = InMassEntityHandle;
	}

	// Lazily call OnCreateModifier, return whether we are created
	UE_API bool LazyCreate();

	// Records participation in an Evaluate() chain
	UE_API void RecordRelevancy(TNotNull<IEntityModifierEvaluateRelevancySource*> InSource);

protected:
	// INetRootObjectFactoryExtension interface
	UE_API virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const override;

	// UObject interface
	UE_API virtual void BeginDestroy() override;
	virtual bool IsSupportedForNetworking() const override { return true; }
	UE_API virtual bool IsNameStableForNetworking() const override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UE_API virtual UWorld* GetWorld() const override;

	// Called lazily via LazyCreate for a modifier to create its resources
	// Returning false allows modifiers to prevent creation until some future time when all their resources are ready
	// Use this for instance to defer 'creation' on clients until all data is replicated
	virtual bool TryCreateModifier() { return true; }

	// Called when a modifier is about to be destroyed
	virtual void OnDestroyModifier() {}

	// Called when the modifier is constructed by Verse
	UE_API void HandleNativeConstructInternal();

	// Attempts to bind to an entity outer
	UE_API void BindToEntity();

	// Unbinds form an entity outer
	UE_API void UnbindFromEntity();

	verse::entity* GetEntity() const
	{
		return Cast<verse::entity>(Entity);
	}

private:
	friend UEntityModifierStackImpl;
	friend UEntityModifierReplicationProcessor;

	// Bind to a world & set up replication. Will not bind to a world if we are already bound
	void BindToWorld(TNotNull<UWorld*> InWorld);

	// Unbind from a world and shut down replication.
	void UnbindFromWorld();

	// On clients we only consider ourselves replicated once we are in a simulation, which requires an Entity
	UFUNCTION()
	void OnRep_Entity();
	
	// Check whether our current world has a valid net driver
	bool IsInNetworkedWorld() const;

	// Handle for the Mass entity representing the modifier
	UPROPERTY(Transient)
	FMassEntityHandle MassEntityHandle;

	UPROPERTY(Transient, Replicated, ReplicatedUsing = OnRep_Entity)
	TObjectPtr<UObject> Entity;

	// Weak reference to world, valid when in a world (replicated, constructed or loaded)
	UPROPERTY(Transient)
	TWeakObjectPtr<UWorld> WeakWorld;

	// Net adapter used for replication
	UE::Net::FNetRootObjectAdapter NetAdapter;

	// Whether are currently trying to create our resources (used to avoid re-entrant calls to TryCreateModifier())
	uint8 bIsLazyCreating : 1 = false;

	// Whether we have lazily created our resources
	uint8 bIsLazyCreated : 1 = false;
};

#undef UE_API