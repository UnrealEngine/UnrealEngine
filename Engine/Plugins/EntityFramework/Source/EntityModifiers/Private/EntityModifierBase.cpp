// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityModifierBase.h"

#include "Verse.modifier.gen.h"
#include "EntityModifiersUtils.h"
#include "ExecutionEngine.h"
#include "MassExecutionContext.h"
#include "SimulationEntity.h"
#include "VerseModifierStack.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "UObject/UObjectIterator.h"
#include "Verse.Verse.gen.h"

void UEntityModifierBase::OnRep_Entity()
{
	if (ensure(Entity))
	{
		UWorld* World = Entity->GetWorld();
		if (World)
		{
			BindToWorld(World);
			
			UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::OnRep_Entity: Entity replicated.", *verse::Modifiers::NetModeToString(this));
			if (verse::modifier_stack* Stack = GetStack())
			{
				Stack->NotifyModifierResourcesReady();
			}
		}
	}
}

void UEntityModifierBase::BeginDestroy()
{
	if (!IsTemplate())
	{
		UnbindFromEntity();
	}

	Super::BeginDestroy();
}

void UEntityModifierBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
}

bool UEntityModifierBase::IsNameStableForNetworking() const
{
	if (IsTemplate())
	{
		return true;
	}

	const bool bIsStable = Super::IsNameStableForNetworking();

	// We can only be considered stable if our entire outer chain is also stable.
	// Since this object can be referenced externally any stable object part of a dynamic prefab must also be considered dynamic.
	if (bIsStable && GetOuter() && !GetOuter()->IsFullNameStableForNetworking())
	{
		// Force the stable object to be dynamic, this will cause the replicated object to have a different Outer on the client side.
		return false;
	}

	return bIsStable;
}

void UEntityModifierBase::FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const
{
	NetAdapter.FillRootObjectReplicationParams(Context, OutParams);
}

UWorld* UEntityModifierBase::GetWorld() const
{
	return WeakWorld.Get();
}

void UEntityModifierBase::BindToStack(TNonNullPtr<verse::modifier_stack> InModifierStack, TInterfaceInstance<verse::cancelable> InCancelable)
{
	WeakStack = InModifierStack;
	WeakCancelable = InCancelable.GetObject();

	// Bind to a world if we havent already. This is here to catch modifiers in stacks that are held on entities in editor worlds
	BindToEntity();

	OnBindToStack();
}

void UEntityModifierBase::UnbindFromStack()
{
	OnUnbindFromStack();

	WeakStack = nullptr;
	WeakCancelable = nullptr;
}

void UEntityModifierBase::BindToWorld(TNotNull<UWorld*> InWorld)
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToWorld.", *verse::Modifiers::NetModeToString(this));

	// Skip binding to worlds if we are already bound
	if (!WeakWorld.IsExplicitlyNull())
	{
		if (WeakWorld.Get() != InWorld)
		{
			// If we cross worlds (can happen e.g. in live edit -> play scenarios), we have to unbind first
			UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToWorld: Switching worlds", *verse::Modifiers::NetModeToString(this));
			UnbindFromWorld();
		}
		else
		{
			// Early-out, dont rebind to the same world twice
			return;
		}
	}

	WeakWorld = InWorld;

	if (!NetAdapter.IsInitialized())
	{
		const UE::Net::FRootObjectSettings ReplicationSettings
		{
			.bIsNotRouted = true,  // Can only be replicated via other root objects
			.bOnlyReplicateWhenLinked = true,  // StopReplication when not linked to other root objects
		};
		NetAdapter.Configure(ReplicationSettings);
		NetAdapter.InitAdapter(this);
	}

	if (IsInNetworkedWorld())
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToWorld: Setting up replication.", *verse::Modifiers::NetModeToString(this));
		NetAdapter.StartReplication(InWorld->PersistentLevel);
	}

	OnBindToWorld();
}

void UEntityModifierBase::UnbindFromWorld()
{
	OnUnbindFromWorld();

	if (!WeakWorld.IsStale())	// If the world has already been torn down we dont need to stop replication
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::UnbindFromWorld: Stopping replication.", *verse::Modifiers::NetModeToString(this));
		NetAdapter.StopReplication();
	}
	WeakWorld = nullptr;
}

void UEntityModifierBase::BindToEntity()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToEntity.", *verse::Modifiers::NetModeToString(this));

	auto BindToEntityWorld = [this]()
	{
		if (Entity != nullptr)
		{
			// Attempt to bind to the entities world
			if (UWorld* EntityWorld = Entity->GetWorld())
			{
				BindToWorld(EntityWorld);
			}
			// In certain cases (e.g. entity not added to simulation yet, editor worlds etc.) the entity world will be null.
			// In those cases we fall back to the outer UWorld, if any.
			else if (UWorld* OuterWorld = Entity->GetTypedOuter<UWorld>())
			{
				BindToWorld(OuterWorld);
			}
		}
	};

	if (Entity != nullptr)
	{
		BindToEntityWorld();
		return;
	}

	// We may be embedded in a stack that is being serialized/duplicated as part of an entity/prefab. If so, we will have an outer world
	if (verse::entity* OuterEntity = GetTypedOuter<verse::entity>())
	{
		Entity = OuterEntity;
		BindToEntityWorld();
	}
}

void UEntityModifierBase::UnbindFromEntity()
{
	Entity = nullptr;

	UnbindFromWorld();
}

void UEntityModifierBase::BeginSimulation()
{

	if (!bInSimulation)
	{
		if(IsInNetworkedWorld())
		{
			// Make sure we are replicated when relevant to the stack we are on
			NetAdapter.RelevantWith(Entity);
		}
		OnBeginSimulation();
		bInSimulation = true;
	}
}

void UEntityModifierBase::EndSimulation()
{
	if (bInSimulation)
	{
		OnEndSimulation();

		// This guard is here to cover cases where we have been marked as garbage (e.g. on Verse class reinstancing)
		// If the NetAdapter's weak ptr is evaluated as nullptr, then it will ensure()
		if (IsValid(this) && IsInNetworkedWorld() && NetAdapter.IsReplicating())
		{
			NetAdapter.RemoveRelevantWith(Entity);
		}
		bInSimulation = false;
	}
}

bool UEntityModifierBase::IsInNetworkedWorld() const
{
	UWorld* World = GetWorld();
	return World && World->GetNetDriver();
}
