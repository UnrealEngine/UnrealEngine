// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModifierStack/EntitySkeletonModifierStackImpl.h"

#include "EntitySkeletalAnimation.h"
#include "Module/AnimNextModuleInitMethod.h"
#include "VerseModifierStack.h"
#include "Cancelable.h"
#include "Entity.h"
#include "EntityEasingModifier.h"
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
	BumpStructureGeneration();
	ReconcileModifierSystems();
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

uint32 UEntitySkeletonModifierStackImpl::GetGeneration() const
{
	return GetStructureGeneration();
}

void UEntitySkeletonModifierStackImpl::BumpGeneration()
{
	BumpStructureGeneration();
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

	// Early out if structure hasnt changed
	const uint32 CurrentGeneration = GetStructureGeneration();
	if (LastAppliedGeneration == CurrentGeneration)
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
		if (UObject* Subsequent = CachedSubsequentModifier.Get())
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
	
	LastAppliedGeneration = CurrentGeneration;
}

void UEntitySkeletonModifierStackImpl::ResetModifierSystems()
{
	for (TWeakObjectPtr<UObject> CachedSubsequentModifier : CachedSubsequentModifiers)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedSubsequentModifier.Get()))
		{
			const IEntitySkeletonModifierImplInterface* ModifierImpl = verse::skeletal_animation::GetImplForModifier(EntityModifier);
			check(ModifierImpl);
			ModifierImpl->OnDetachInput(EntityModifier);
		}
	}

	CachedSubsequentModifiers.Reset();

	for (TWeakObjectPtr<UObject> CachedRelevantModifier : CachedRelevantModifiers)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedRelevantModifier.Get()))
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

	BumpStructureGeneration();
}

void UEntitySkeletonModifierStackImpl::ReconcileModifierRelevancy()
{
	// Phase 1: Clear cached modifiers that were relevant to this stack
	for (TWeakObjectPtr<UObject> CachedRelevantModifier : CachedRelevantModifiers)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedRelevantModifier.Get()))
		{
			EntityModifier->ClearRelevancy(this);
		}
	}

	// Phase 2: Record the modifiers that are relevant this time
	// Note on VisitNonCreated: We must visit non-'fully'-created here as relevancy is recorded in modifier's mass fragments
	// which are only added on creation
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
	
	// Phase 3: Cleanup any modifiers that are no longer relevant to ANY stack
	// If a modifier is no longer relevant to ANY source, release its UAF resources here to ensure that cleanup happens before the end of
	// the frame - this is because tick functions and rendering primitives cannot outlive this frame
	for (TWeakObjectPtr<UObject> CachedRelevantModifier : CachedRelevantModifiers)
	{
		if (UEntityModifierBase* EntityModifier = Cast<UEntityModifierBase>(CachedRelevantModifier.Get()))
		{
			if (!EntityModifier->IsRelevant())
			{
				if (FEntitySkeletonModifierSystemFragment* SystemFragment = EntityModifier->GetMassFragment<FEntitySkeletonModifierSystemFragment>())
				{
					SystemFragment->DestroySystem();
				}
			}
		}
	}
	
	CachedRelevantModifiers = MoveTemp(NewlyRelevantModifiers);
}

void UEntitySkeletonModifierStackImpl::OnAddedToWorld()
{
	Super::OnAddedToWorld();

	ReconcileModifierSystems();
}

void UEntitySkeletonModifierStackImpl::OnRemoveFromWorld()
{
	// Disable reconcile when tearing down so we dont recreate UAF systems
	TGuardValue<bool> Guard(bReconcileEnabled, false);

	ResetModifierSystems();

	Super::OnRemoveFromWorld();
}

