// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModifierStack/EntitySkeletonModifierStackImpl.h"

#include "EntitySkeletalAnimation.h"
#include "Module/AnimNextModuleInitMethod.h"
#include "VerseModifierStack.h"
#include "Cancelable.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityEasingModifier.h"
#include "EntityModifierRelevancySubsystem.h"
#include "EntitySkeleton.h"
#include "EntityVerseEngineSubsystem.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "ReplicationEntityComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "Utils/ContentScopeRepository.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/UAFAssetData.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/MassUtils.h"
#include "Module/ModuleTaskContext.h"
#include "Module/UAFWeakSystemReference.h"
#include "Module/UAFSystemAssetData.h"
#include "Module/SystemDependency.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Graph/UAFIncomingPoseComponent.h"
#include "UAF/EntityUAFUtils.h"

void UEntitySkeletonModifierStackImpl::OnModifierAdded(const FVerseModifierStackEntry& InEntry)
{
	AddReplicatedData(InEntry);
}

void UEntitySkeletonModifierStackImpl::OnModifierRemoved(const FVerseModifierStackEntry& InEntry)
{
	RemoveReplicatedData(InEntry);
}

void UEntitySkeletonModifierStackImpl::OnModifiersChanged()
{
	// Redundant with OnStructureChanged in practice, since every OnModifiersChanged caller bumps the structure
	// generation first. Kept so the stack still reconciles if a future caller does not.
	InvalidateStructure();
}

void UEntitySkeletonModifierStackImpl::OnStructureChanged()
{
	InvalidateStructure();
}

FUAFWeakSystemReference UEntitySkeletonModifierStackImpl::GetRenderOutputSystemRef() const
{
	TNonNullPtr<verse::modifier_stack> Stack = GetStack();
	
	// The top entry's system drives the mesh; invalid when the stack is empty (the mesh renders its ref pose).
	TOptional<FVerseModifierStackEntry> LastEntry = Stack->GetStackEntry(Stack->GetNumStackEntries() - 1);
	if (LastEntry.IsSet())
	{
		if (const UEntityModifierBase* TopModifier = Cast<UEntityModifierBase>(LastEntry.GetValue().GetModifier().GetObject().Get()))
		{
			if (const FEntitySkeletonModifierSystemFragment* Fragment = TopModifier->GetMassFragment<FEntitySkeletonModifierSystemFragment>())
			{
				return FUAFWeakSystemReference(Fragment->System);
			}
		}
	}

	return FUAFWeakSystemReference();
}

void UEntitySkeletonModifierStackImpl::InvalidateStructure()
{
	// Already queued - nothing to do. This makes repeated invalidation within a frame free, which matters because
	// every modifier that finishes creating invalidates the stack it belongs to.
	if (bReconcilePending)
	{
		return;
	}

	UWorld* World = GetStack()->GetWorld();
	UEntityModifierRelevancySubsystem* RelevancySubsystem = World ? World->GetSubsystem<UEntityModifierRelevancySubsystem>() : nullptr;
	if (RelevancySubsystem == nullptr)
	{
		// Deliberately leave bReconcilePending clear so that a later invalidation retries, rather than latching this
		// stack out of reconciliation for good. Nothing will drain us in the meantime, which shows up as a mesh stuck
		// in its ref pose, so make it loud rather than letting it look like an animation bug.
		UE_LOGF(LogEntitySkeletalAnimation, Warning, "UEntitySkeletonModifierStackImpl::InvalidateStructure: no UEntityModifierRelevancySubsystem for world %ls; this stack will not be reconciled.", World ? *World->GetName() : TEXT("<null>"));
		return;
	}

	// bReconcilePending means 'queued', so only set it once the enqueue has actually happened.
	bReconcilePending = true;
	RelevancySubsystem->MarkPendingReconcile(this);
}

void UEntitySkeletonModifierStackImpl::ReconcilePendingStructure()
{
	if (!bReconcilePending)
	{
		return;
	}

	// Clear before reconciling. We have already been dequeued, so leaving this set would make InvalidateStructure()
	// early-out for good and the stack would never be reconciled again. Clearing here also means an invalidation raised
	// during the reconcile below re-queues for the next drain instead of being swallowed or recursing.
	bReconcilePending = false;

	ReconcileModifierSystems();
}

TObjectPtr<UObject> UEntitySkeletonModifierStackImpl::GetNetRelevantObject() const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);
	return Entity;
}

TObjectPtr<UStruct> UEntitySkeletonModifierStackImpl::GetStructType() const
{
	return verse::skeleton::StaticClass();
}

void UEntitySkeletonModifierStackImpl::ReconcileModifierSystems()
{
	using namespace UE::UAF;

	// Skip if we are tearing down/disabled
	if (!bReconcileEnabled)
	{
		return;
	}

	// Phase 1: Detach every input we attached on the previous reconcile, BEFORE relevancy (below) can destroy any
	// system. Two reasons this must come first:
	//   - RemoveSystemEventDependency pins the prerequisite system to locate the tick function to unhook; once that
	//     system is destroyed the edge can never be removed and the subsequent is left with a dangling FTickPrerequisite.
	//   - A prerequisite's tick function must not be freed while a subsequent still lists it as a prerequisite.
	// Runs unconditionally (not gated on IsOutputObservable): these edges were created under IsOutputObservable on an
	// earlier reconcile and must be torn down even if output has since become unobservable. Mirrors ResetModifierSystems.
	for (TWeakObjectPtr<UObject> CachedSubsequentModifier : CachedSubsequentModifiers)
	{
		constexpr bool bEvenIfGarbage = true;	// Get even if marked as garbage by replication, as we still need to unhook dependencies
		if (UObject* Subsequent = CachedSubsequentModifier.Get(bEvenIfGarbage))
		{
			const IEntitySkeletonModifierImplInterface* SubsequentImpl = verse::skeletal_animation::GetImplForModifier(Subsequent);
			check(SubsequentImpl);
			SubsequentImpl->OnDetachInput(Subsequent);
		}
	}
	CachedSubsequentModifiers.Reset();

	// Phase 2: Reconcile relevancy. Any system this destroys (a modifier now relevant to no stack) is safe to free here:
	// Phase 1 has already removed every inbound tick-function prerequisite we created that could reference it.
	ReconcileModifierRelevancy();

	if (verse::SkeletalAnimation::IsOutputObservable(GetStack()))
	{
		verse::modifier_stack* Stack = GetStack().Get();

		CachedSubsequentModifiers.Reserve(Stack->GetNumStackEntries() * 2);

		// Phase 3: Ensure UAF data is present
		UE::UAF::FEntityUtils::VisitModifiers(Stack, [this](TInterfaceInstance<verse::modifier> InModifier)
		{
			if (const IEntitySkeletonModifierImplInterface* ModifierImpl = verse::skeletal_animation::GetImplForModifier(InModifier))
			{
				ModifierImpl->EnsureUAFDataPresent(InModifier, MeshImpl);
			}
		});

		// Phase 4: Recreate dependencies according to the new stack ordering
		UE::UAF::FEntityUtils::VisitModifierDependencies(Stack, [this](TInterfaceInstance<verse::modifier> InPrerequisite, TInterfaceInstance<verse::modifier> InSubsequent)
		{
			const IEntitySkeletonModifierImplInterface* PrerequisiteImpl = verse::skeletal_animation::GetImplForModifier(InPrerequisite);
			const IEntitySkeletonModifierImplInterface* SubsequentImpl = verse::skeletal_animation::GetImplForModifier(InSubsequent);
			UEntityModifierBase* PrerequisiteModifier = Cast<UEntityModifierBase>(InPrerequisite.GetObject().Get());
			if (PrerequisiteImpl && PrerequisiteModifier && SubsequentImpl)
			{
				if (const FEntitySkeletonModifierSystemFragment* PrerequisiteFragment = PrerequisiteModifier->GetMassFragment<FEntitySkeletonModifierSystemFragment>())
				{
					SubsequentImpl->OnAttachInput(InSubsequent.GetObject().Get(), FUAFWeakSystemReference(PrerequisiteFragment->System));
				}
				
				CachedSubsequentModifiers.Add(InSubsequent.GetObject());
			}
		});
	}
}

void UEntitySkeletonModifierStackImpl::ResetModifierSystems()
{
	for (TWeakObjectPtr<UObject> CachedSubsequentModifier : CachedSubsequentModifiers)
	{
		constexpr bool bEvenIfGarbage = true;	// Get even if marked as garbage by replication, as we still need to unhook dependencies
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedSubsequentModifier.Get(bEvenIfGarbage)))
		{
			const IEntitySkeletonModifierImplInterface* ModifierImpl = verse::skeletal_animation::GetImplForModifier(EntityModifier);
			check(ModifierImpl);
			ModifierImpl->OnDetachInput(EntityModifier);
		}
	}

	CachedSubsequentModifiers.Reset();

	for (TWeakObjectPtr<UObject> CachedRelevantModifier : CachedRelevantModifiers)
	{
		constexpr bool bEvenIfGarbage = true;	// Get even if marked as garbage by replication, as we still need to unhook dependencies
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedRelevantModifier.Get(bEvenIfGarbage)))
		{
			EntityModifier->ClearRelevancy(this);

			if (!EntityModifier->IsRelevant())
			{
				// If a modifier is no longer relevant to ANY source, release its UAF resources here to ensure that cleanup happens before the end of
				// the frame - this is because tick functions and rendering primitives cannot outlive this frame
				if (FEntitySkeletonModifierSystemFragment* SystemFragment = EntityModifier->GetMassFragment<FEntitySkeletonModifierSystemFragment>())
				{
					SystemFragment->DestroySystem();
				}
			}
		}
	}

	CachedRelevantModifiers.Reset();

	// We are tearing down, so drop any queued reconcile rather than leaving one armed for a stack that is going away.
	bReconcilePending = false;
}

void UEntitySkeletonModifierStackImpl::ReconcileModifierRelevancy()
{
	// Relevancy is set membership: a modifier is relevant to this stack exactly while it is reachable from the
	// stack's entries. We compute the current membership, diff it against the previous one, and deliver the
	// transitions. There is no separate relevancy state that can drift out of step with the stack's contents.

	// Phase 1: Give every modifier in the stack the chance to create its resources, as its own pass. Creating can
	// invalidate this stack (UEntityModifierBase::InvalidateRelevancyTargets), so doing it up front keeps those
	// invalidations out of the membership decision below.
	UE::UAF::FEntityUtils::VisitModifiers(GetStack().Get(), [](TInterfaceInstance<verse::modifier> InModifier)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(InModifier.GetObject().Get()))
		{
			EntityModifier->LazyCreate();
		}
	},
	UE::UAF::FEntityUtils::EVisitMode::VisitNonCreated);

	// Phase 2: Record the current membership.
	// Note on VisitNonCreated: we must visit non-'fully'-created modifiers too, so that a modifier still waiting on
	// its resources is tracked as a member now and gets notified by a later reconcile once it can be driven.
	TArray<TWeakObjectPtr<UObject>> NewlyRelevantModifiers;
	NewlyRelevantModifiers.Reserve(GetStack()->GetNumStackEntries());
	UE::UAF::FEntityUtils::VisitModifiers(GetStack().Get(), [this, &NewlyRelevantModifiers](TInterfaceInstance<verse::modifier> InModifier)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(InModifier.GetObject().Get()))
		{
			EntityModifier->RecordRelevancy(this);
			NewlyRelevantModifiers.Add(EntityModifier);
		}
	},
	UE::UAF::FEntityUtils::EVisitMode::VisitNonCreated);

	// Phase 3: Drop the modifiers that are no longer members. ClearRelevancy delivers OnRemoveRelevantWith if this
	// stack had notified them.
	for (TWeakObjectPtr<UObject> CachedRelevantModifier : CachedRelevantModifiers)
	{
		constexpr bool bEvenIfGarbage = true;	// Get even if marked as garbage by replication, as we still need to unhook dependencies
		UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedRelevantModifier.Get(bEvenIfGarbage));
		if (EntityModifier == nullptr || NewlyRelevantModifiers.ContainsByPredicate([EntityModifier](TWeakObjectPtr<UObject> InNewlyRelevantModifier){ return EntityModifier == InNewlyRelevantModifier.Get(); }))
		{
			continue;
		}

		EntityModifier->ClearRelevancy(this);

		if (!EntityModifier->IsRelevant())
		{
			// If a modifier is no longer relevant to ANY source, release its UAF resources here to ensure that cleanup
			// happens before the end of the frame - this is because tick functions and rendering primitives cannot
			// outlive this frame
			if (FEntitySkeletonModifierSystemFragment* SystemFragment = EntityModifier->GetMassFragment<FEntitySkeletonModifierSystemFragment>())
			{
				SystemFragment->DestroySystem();
			}
		}
	}

	// Phase 4: Notify the members that have not been notified yet. NotifyRelevantWith is idempotent, so members
	// carried over from the previous reconcile are left alone rather than having their systems churned, and a member
	// that could not be driven last time is picked up as soon as it can be.
	for (TWeakObjectPtr<UObject> NewlyRelevantModifier : NewlyRelevantModifiers)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(NewlyRelevantModifier.Get()))
		{
			EntityModifier->NotifyRelevantWith(this);
		}
	}

	CachedRelevantModifiers = MoveTemp(NewlyRelevantModifiers);
}

void UEntitySkeletonModifierStackImpl::OnAddedToWorld()
{
	// Re-enable reconciliation; OnRemoveFromWorld leaves it disabled for the whole time we are out of the world.
	bReconcileEnabled = true;

	Super::OnAddedToWorld();

	// Queue rather than reconcile inline. OnAddedToWorld runs during world init, before the world has an Iris
	// ReplicationSystem or a net driver, and reconciling establishes net relevancy (UEntityModifierBase::
	// NotifyRelevantWith -> FNetRootObjectAdapter::InitAdapter/RelevantWith). Doing that before replication exists
	// silently registers nothing, so the modifier never replicates, clients never satisfy the
	// bReplicatedCurrentSeconds check in skeletal_animation::TryCreateModifier, and the mesh stays in its ref pose.
	// Draining on OnWorldPreActorTick puts the reconcile after the world is up for play.
	InvalidateStructure();
}

void UEntitySkeletonModifierStackImpl::OnRemoveFromWorld()
{
	// Disable reconcile for as long as we are out of the world, so that nothing can recreate the UAF systems that
	// ResetModifierSystems is about to tear down. Deliberately not scoped to this function: a reconcile can be driven
	// from scene proxy creation (UMeshEntityComponentImpl_Skinned::InitializeSkinning), which can run after this
	// returns, and a system created then would register render primitives that nothing removes before the FScene is
	// destroyed. OnAddedToWorld re-enables it.
	bReconcileEnabled = false;

	ResetModifierSystems();

	Super::OnRemoveFromWorld();
}

