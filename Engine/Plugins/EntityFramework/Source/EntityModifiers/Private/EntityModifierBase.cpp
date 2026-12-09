// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityModifierBase.h"

#include "EntityModifiersModule.h"
#include "Verse.modifier.gen.h"
#include "EntityModifiersUtils.h"
#include "Engine/World.h"
#include "ExecutionEngine.h"
#include "IEntityModifierImplInterface.h"
#include "IEntityModifierRelevancyTarget.h"
#include "Mass/ExecutionContext.h"
#include "SimulationEntity.h"
#include "VerseModifierStack.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "UObject/UObjectIterator.h"
#include "Verse.h"
#include "VerseVM/VVMExecutionBlock.h"

namespace UE::EntityModifiers::Private
{

// Whether FNetRootObjectAdapter::RelevantWith(InTargetObject) can actually do anything yet.
//
// RelevantWith needs a server bridge for the world AND a valid net ref handle for the object it is being linked to. If
// there is no bridge it silently does nothing (ForEachServerBridge just iterates nothing); if the other object is not
// replicating it logs an Iris error and ensures. Both are reachable while a world is still coming up, so test for them
// rather than firing and hoping.
bool CanEstablishNetRelevancy(const UWorld* InWorld, const UObject* InTargetObject)
{
	if (InWorld == nullptr || InTargetObject == nullptr)
	{
		return false;
	}

	bool bTargetIsReplicating = false;
	UE::Net::FReplicationSystemUtil::ForEachServerBridge(InWorld, [InTargetObject, &bTargetIsReplicating](UEngineReplicationBridge* Bridge)
	{
		bTargetIsReplicating |= Bridge->GetReplicatedRefHandle(InTargetObject).IsValid();
	});

	return bTargetIsReplicating;
}

}

void UEntityModifierBase::OnRep_Entity()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::OnRep_Entity: Entity replicated.", *verse::Modifiers::NetModeToString(this));

	if (ensure(Entity))
	{
		UWorld* World = Entity->GetWorld();
		if (World)
		{
			BindToWorld(World);

			// Create the modifier's resources on the replicated client
			LazyCreate();
		}
	}
}

void UEntityModifierBase::BeginDestroy()
{
	if (!IsTemplate())
	{
		UnbindFromEntity();

		if (bIsLazyCreated)
		{
			OnDestroyModifier();
			bIsLazyCreated = false;
		}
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

bool UEntityModifierBase::LazyCreate()
{
	if (!bIsLazyCreated && !bIsLazyCreating)
	{
		BindToEntity();

		if (GetWorld() != nullptr && GetWorld()->bIsWorldInitialized && !verse::IsExecutionBlocked())
		{
			FGuardValue_Bitfield(bIsLazyCreating, true);
			bIsLazyCreated = TryCreateModifier();
		}
	}
	
	return bIsLazyCreated;
}

void UEntityModifierBase::RecordRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	UObject* TargetObject = Cast<UObject>(InTarget);
	if (TargetObject == nullptr)
	{
		return;
	}

	const bool bAlreadyRecorded = RelevancyTargets.ContainsByPredicate(
		[TargetObject](const FRelevancyTarget& InEntry) { return InEntry.Target == TargetObject; });

	if (!bAlreadyRecorded)
	{
		RelevancyTargets.Add(FRelevancyTarget{ .Target = TargetObject });
	}
}

void UEntityModifierBase::ClearRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	UObject* TargetObject = Cast<UObject>(InTarget);
	int32 EntryIndex = INDEX_NONE;
	if (TargetObject != nullptr)
	{
		EntryIndex = RelevancyTargets.IndexOfByPredicate(
		[TargetObject](const FRelevancyTarget& InEntry)
			{
				constexpr bool bEvenIfGarbage = true;
				return InEntry.Target.Get(bEvenIfGarbage) == TargetObject;
			});
	}

	if (EntryIndex == INDEX_NONE)
	{
		return;
	}

	// Only unwind the halves of the handshake that actually completed.
	if (RelevancyTargets[EntryIndex].bNetRelevant)
	{
		NetAdapter.RemoveRelevantWith(InTarget->GetNetRelevantObject());
	}

	if (RelevancyTargets[EntryIndex].bNotified)
	{
		UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::ClearRelevancy: %ls RemoveRelevantWith %ls", *verse::Modifiers::NetModeToString(this), *GetFName().ToString(), *InTarget->GetNetRelevantObject()->GetFName().ToString());

		OnRemoveRelevantWith(InTarget);
	}

	RelevancyTargets.RemoveAt(EntryIndex);
}

bool UEntityModifierBase::NotifyRelevantWith(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	// A modifier with no resources yet cannot be driven. Its own creation calls InvalidateRelevancyTargets(), which
	// queues another reconcile, so it will be notified then rather than being dropped.
	if (!bIsLazyCreated)
	{
		return false;
	}

	UObject* TargetObject = Cast<UObject>(InTarget);
	FRelevancyTarget* Entry = nullptr;
	if (TargetObject != nullptr)
	{
		Entry = RelevancyTargets.FindByPredicate(
			[TargetObject](const FRelevancyTarget& InEntry)
			{
				constexpr bool bEvenIfGarbage = true;
				return InEntry.Target.Get(bEvenIfGarbage) == TargetObject;
			});
	}

	if (Entry == nullptr)
	{
		return false;
	}

	UWorld* World = GetWorld();
	bool bDidNotify = false;

	// Net relevancy, server only, and deliberately gated on replication actually being ready for this pairing.
	// Establishing it too early leaves the modifier permanently unreplicated: RelevantWith silently does nothing without
	// a server bridge, clients then never satisfy the bReplicatedCurrentSeconds check in
	// skeletal_animation::TryCreateModifier, and the mesh stays in its ref pose. Reconciles can be driven from
	// render-state creation during world init (UMeshEntityComponentImpl_Skinned::UpdateSkinning), so this really does
	// happen. Ask the target to reconcile us again instead, and establish net relevancy on a later pass.
	if (!Entry->bNetRelevant && World != nullptr && World->IsNetMode(NM_DedicatedServer))
	{
		if (UE::EntityModifiers::Private::CanEstablishNetRelevancy(World, InTarget->GetNetRelevantObject()))
		{
			// Ensure our net adapter is initialized
			if (!NetAdapter.IsInitialized())
			{
				const UE::Net::FRootObjectSettings ReplicationSettings
				{
					.bIsNotRouted = true,  // Can only be replicated via other root objects
					.bOnlyReplicateWhenLinked = true,  // StopReplication when not linked to other root objects
				};
				NetAdapter.Configure(ReplicationSettings);
				NetAdapter.InitAdapter(this);
				NetAdapter.SetAttachedLevel(World->PersistentLevel);
			}

			NetAdapter.RelevantWith(InTarget->GetNetRelevantObject());
			Entry->bNetRelevant = true;
			bDidNotify = true;
		}
		else
		{
			InTarget->InvalidateStructure();
		}
	}

	// Evaluation relevancy is independent of replication, so deliver it regardless: a client, or a server whose net is
	// not up yet, still needs its UAF data built in order to animate.
	if (!Entry->bNotified)
	{
		Entry->bNotified = true;

		UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::NotifyRelevantWith: %ls RelevantWith %ls", *verse::Modifiers::NetModeToString(this), *GetFName().ToString(), *InTarget->GetNetRelevantObject()->GetFName().ToString());

		OnRelevantWith(InTarget);
		bDidNotify = true;
	}

	return bDidNotify;
}

void UEntityModifierBase::InvalidateRelevancyTargets()
{
	for (const FRelevancyTarget& Entry : RelevancyTargets)
	{
		if (IEntityModifierRelevancyTarget* Target = Cast<IEntityModifierRelevancyTarget>(Entry.Target.Get()))
		{
			Target->InvalidateStructure();
		}
	}
}

bool UEntityModifierBase::IsRelevant() const
{
	return RelevancyTargets.ContainsByPredicate([](const FRelevancyTarget& InEntry) { return InEntry.Target.IsValid(); });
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
}

void UEntityModifierBase::UnbindFromWorld()
{
	WeakWorld = nullptr;
}

void UEntityModifierBase::HandleNativeConstructInternal()
{
	// On servers and in editor, we will have a world-embedded instantiation outer (usually the simulation entity)
	// On clients, we need our entity replicated to us
	if (UObject* Object = verse::GetInstantiationOuter())
	{
		if (UWorld* OuterWorld = Object->GetWorld())
		{
			if (OuterWorld && (OuterWorld->IsNetMode(NM_DedicatedServer) || OuterWorld->IsNetMode(NM_Standalone)))
			{
				Entity = Object;
			}
		}
	}

	LazyCreate();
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

bool UEntityModifierBase::IsInNetworkedWorld() const
{
	UWorld* World = GetWorld();
	return World && World->GetNetDriver();
}

const IEntityModifierImplInterface* UEntityModifierBase::GetModifierImpl(TObjectPtr<UStruct> InStructType) const
{
	if (CachedImpl == nullptr)
	{
		// The InStructType encodes the type t
		CachedImpl = Cast<UObject>(CacheModifierImpl(InStructType));
	}
	return Cast<IEntityModifierImplInterface>(CachedImpl);
}

const IEntityModifierImplInterface* UEntityModifierBase::CacheModifierImpl(TObjectPtr<UStruct> InStructType) const
{
	// The InStructType encodes the type t
	return Cast<IEntityModifierImplInterface>(EntityModifiers::GetModifierImpl(GetClass(), InStructType));
}