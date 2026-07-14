// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModifierStack/EntitySkeletonModifierStackImpl.h"

#include "EntitySkeletalAnimation.h"
#include "EntitySkeleton.h"
#include "ExecutionEngine.h"
#include "VerseValue.h"
#include "Verse.modifier.gen.h"
#include "Injection/InjectionUtils.h"
#include "Module/AnimNextModuleInitMethod.h"
#include "VerseModifierStack.h"
#include "Injection/InjectionSiteTrait.h"
#include "Cancelable.h"
#include "Entity.h"
#include "EntityModifierStackAsset.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.h"
#include "EntityVerseEngineSubsystem.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "LayerStackTrait.h"
#include "ReplicationEntityComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/UAFAssetFactory.h"
#include "Utils/ContentScopeRepository.h"
#include "EntityEasingModifier.h"
#include "EntityModifiersUtils.h"
#include "EntitySkeletonModifierUAFContextData.h"

FUAFWeakSystemReference UEntitySkeletonModifierStackImpl::GetSystemReference() const
{
	return FUAFWeakSystemReference(SystemReference);
}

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
	UWorld* World = GetWorld();
	if (World && World->IsNetMode(NM_DedicatedServer))
	{
		// Call EvaluateStack on the server to ensure we get our stack properly updated
		EvaluateStackForRelevancy();
	}
}

uint32 UEntitySkeletonModifierStackImpl::GetGeneration() const
{
	return GetStructureGeneration();
}

TObjectPtr<UObject> UEntitySkeletonModifierStackImpl::GetSourceObject() const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);
	return Entity;
}

void UEntitySkeletonModifierStackImpl::EvaluateStack(TFunctionRef<void(TInterfaceInstance<verse::modifier>)> InVisitorFunc) const
{
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);

	const int32 NumEntries = GetNumStackEntries();
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const TOptional<FVerseModifierStackEntry> Entry = GetStackEntry(EntryIndex);
		if (Entry.IsSet())
		{
			InVisitorFunc(Entry.GetValue().GetModifier());
		}
	}
}

void UEntitySkeletonModifierStackImpl::EvaluateStackForRelevancy()
{
	// Should only need this on servers
	ensure(GetWorld() && GetWorld()->IsNetMode(NM_DedicatedServer));

	verse::modifier_stack* Stack = GetStack();
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);

	FEntityModifierEvaluateRelevancyContextData ContextData
	{
		.Source = this,
	};

	FEntityModifierContext Context
	{
		.Entity = Entity,
		.Type = verse::skeleton::StaticClass(),
		.Generation = GetStructureGeneration(),
		.ContextData = FStructView::Make(ContextData)
	};

	EvaluateStack([Context](TInterfaceInstance<verse::modifier> InModifier)
	{
		if (IEntityModifierInterface* SkeletonModifier = Cast<IEntityModifierInterface>(InModifier.GetObject().Get()))
		{
			SkeletonModifier->CustomEvaluate(Context);
		}
	});
}

void UEntitySkeletonModifierStackImpl::EvaluateStackForUAF(bool bForce)
{
	verse::modifier_stack* Stack = GetStack();
	if (!verse::SkeletalAnimation::IsOutputObservable(Stack))
	{
		return;
	}
	
	if (bForce)
	{
		BumpStructureGeneration();
	}
	
	verse::entity* Entity = GetTypedOuter<verse::entity>();
	check(Entity);
	
	FEntitySkeletonModifierUAFContextData ContextData
	{
		.System = GetSystemReference(),
	};

	FEntityModifierContext Context
	{
		.Entity = Entity,
		.Type = verse::skeleton::StaticClass(),
		.Generation = GetStructureGeneration(),
		.ContextData = FStructView::Make(ContextData)
	};

	FUAFWeakSystemReference WeakSystemReference = GetSystemReference();
	EvaluateStack([&Context](TInterfaceInstance<verse::modifier> InModifier)
	{
		if (IEntityModifierInterface* SkeletonModifier = Cast<IEntityModifierInterface>(InModifier.GetObject().Get()))
		{
			SkeletonModifier->CustomEvaluate(Context);
		}
	});

	// Apply on change only. The structure fingerprint is the fast-path early-out for the common no-change
	// frame; the collected element hash catches readiness transitions with no structural change (e.g. an
	// asset finishing its async load makes a previously-unready modifier contribute an element), or
	// Add/removes within a pass single window
	FSHA1 CollectedHasher;
	for (FUAFLayerStackElement& Element : ContextData.CollectedElements)
	{
		CollectedHasher.Update(Element.ElementDesc.Asset.Get().GetAssetTypeHash());
	}

	FSHAHash CollectedHash = CollectedHasher.Finalize();
	if (Context.Generation == LastAppliedGeneration && CollectedHash == LastAppliedElementHash)
	{
		return;
	}

	LastAppliedGeneration = Context.Generation;
	LastAppliedElementHash = CollectedHash;

	// The ordered, traversal-collected element set replaces UpdateStackMirror's entry-iterated set.
	SystemReference.QueueInputTraitEvent(MakeShared<UE::UAF::FLayerStack_RefreshEvent>(MoveTemp(ContextData.CollectedElements)));
}

void UEntitySkeletonModifierStackImpl::OnAddedToWorld()
{
	if (verse::SkeletalAnimation::IsOutputObservable(GetStack()))
	{
		SystemReference = UE::UAF::FSystemReference(FUAFGraphFactoryAsset_EntitySkeletonModifierStack(GetStack()), GetStack(), EAnimNextModuleInitMethod::InitializeAndPauseInEditor);
	}

	Super::OnAddedToWorld();

	if (verse::SkeletalAnimation::IsOutputObservable(GetStack()))
	{
		// Seed the initial layer set via the traversal poll so the editor preview's initial tick has a pose.
		EvaluateStackForUAF(true);

#if WITH_EDITOR
		SystemReference.RunInitialTickInEditor();
#endif
	}

	UWorld* World = GetWorld();
	if (World && World->IsNetMode(NM_DedicatedServer))
	{
		// Call EvaluateStack on the server to ensure we get our stack properly updated
		EvaluateStackForRelevancy();
	}
}

void UEntitySkeletonModifierStackImpl::OnRemoveFromWorld()
{
	Super::OnRemoveFromWorld();

	SystemReference.Reset();
}

