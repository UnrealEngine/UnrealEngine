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

	// Called when we are beginning simulation (already attached to an entity)
	void BeginSimulation();

	// Called when we are ending simulation (already attached to an entity)
	void EndSimulation();

protected:
	// IVerseModifierImplInterface interface
	UE_API virtual void BindToStack(TNonNullPtr<verse::modifier_stack> InModifierStack, TInterfaceInstance<verse::cancelable> InCancelable) override final;
	virtual void OnModifierAdded() override PURE_VIRTUAL(UEntityModifierBase::OnModifierAdded, )
	virtual void OnModifierRemoved() override PURE_VIRTUAL(UEntityModifierBase::OnModifierRemoved, )
	UE_API virtual void UnbindFromStack() override final;
	virtual bool RequestResourcesReady() override PURE_VIRTUAL(UEntityModifierBase::RequestResourcesReady, return false; )

	// INetRootObjectFactoryExtension interface
	UE_API virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const override;

	// UObject interface
	UE_API virtual void BeginDestroy() override;
	virtual bool IsSupportedForNetworking() const override { return true; }
	UE_API virtual bool IsNameStableForNetworking() const override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UE_API virtual UWorld* GetWorld() const override;

	// Called when an entity we are bound to begins a simulation
	virtual void OnBeginSimulation() {}

	// Called when an entity we are bound to ends a simulation
	virtual void OnEndSimulation() {}

	// Called when this modifier is bound to a stack
	virtual void OnBindToStack() {}

	// Called when this modifier is unbound from a stack
	virtual void OnUnbindFromStack() {}

	// Called when we bind to a world. We may unbind and rebind to multiple worlds (such as in edit sessions/play sessions)
	virtual void OnBindToWorld() {}

	// Called when we unbind from a world. We may unbind and rebind to multiple worlds (such as in edit sessions/play sessions)
	virtual void OnUnbindFromWorld() {}

	// For use by derived classes - attempts to bind to an entity outer
	UE_API void BindToEntity();

	// For use by derived classes - unbinds form an entity outer
	UE_API void UnbindFromEntity();

	verse::entity* GetEntity() const
	{
		return Cast<verse::entity>(Entity);
	}

	TInterfaceInstance<verse::cancelable> GetCancelable() const
	{
		return WeakCancelable.Get();
	}

	verse::modifier_stack* GetStack() const
	{
		return Cast<verse::modifier_stack>(WeakStack.Get());
	}

private:
	friend UEntityModifierStackImpl;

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

	UPROPERTY(ReplicatedUsing = OnRep_Entity)
	TObjectPtr<UObject> Entity;

	// Owning verse::cancelable in the modifier stack, valid when bound to a stack
	UPROPERTY(Transient)
	TWeakObjectPtr<UObject> WeakCancelable;

	// Weak reference to owning modifier_stack, valid when bound to a stack
	UPROPERTY(Transient)
	TWeakObjectPtr<UObject> WeakStack;

	// Weak reference to world, valid when in a world (replicated, constructed or loaded)
	UPROPERTY(Transient)
	TWeakObjectPtr<UWorld> WeakWorld;

	// Net adapter used for replication
	UE::Net::FNetRootObjectAdapter NetAdapter;

	// Whether we are currently in a simulation
	uint8 bInSimulation : 1 = false;
};

#undef UE_API