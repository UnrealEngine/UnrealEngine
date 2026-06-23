// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletonEasingModifierImpl.h"

#include "Entity.h"
#include "EntityEasingModifier.h"
#include "EntityModifiersUtils.h"
#include "EntitySkeletalAnimation.h"
#include "MassExecutionContext.h"
#include "UAFEntitySkeletonEasingModifierInput.h"
#include "UAFGraphFactoryAsset_EntitySkeletonEasingModifier.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "VerseModifierStack.h"
#include "Factory/AnimGraphFactory.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextGraphInstance.h"
#include "Graph/WeakAnimGraphReference.h"
#include "Mass/EntitySkeletonEasingModifierUAFFragment.h"
#include "Mass/MassUtils.h"
#include "ModifierStack/LayerStackTrait.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Graph/VirtualValueBundle_ExternalGraph.h"
#include "VerseValue.h"
#include "EntitySkeleton.h"
#include "EntitySkeletonModifierUAFContextData.h"
#include "UAF/UAFAssetFactory.h"

FTopLevelAssetPath UEntitySkeletonEasingModifierImpl::GetValueType() const
{
	return verse::skeleton::StaticClass()->GetClassPathName();
}

void UEntitySkeletonEasingModifierImpl::OnEasingModifierDestroy(TNonNullPtr<verse::easing_modifier> InModifier) const
{
	// Reset the graph reference held for this modifier
	GetGraphReference(TInterfaceInstance<verse::modifier>(InModifier.Get())).Reset();
}

void UEntitySkeletonEasingModifierImpl::OnSkeletonModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	
}

void UEntitySkeletonEasingModifierImpl::OnSkeletonModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{

}

void UEntitySkeletonEasingModifierImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, const FUAFWeakSystemReference& InSystem) const
{
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.GetObject().Get());

	UE::UAF::FWeakAnimGraphReference WeakGraphReference = GetGraphReference(InModifier);
	
	// Build the easing graph once, lazily, on first visit by a target's Evaluate traversal
	if (WeakGraphReference.IsValid() && WeakGraphReference.GetHostSystemReference() == InSystem)
	{
		return;
	}

	// The easing graph + UAF fragment hang off the easing modifier's own Mass entity (created in
	// TryCreateModifier). If creation hasn't happened yet, contribute nothing - the next poll retries.
	if (!EasingModifier->GetMassEntityHandle().IsValid())
	{
		return;
	}

	// Ensure the eased target is replicated
	if (!EasingModifier->Target.Get().GetObject().IsInitialized())
	{
		return;
	}

	// Ensure the eased target's graph exists
	TInterfaceInstance<verse::modifier> TargetModifier = EasingModifier->Target.Get();
	const IEntitySkeletonModifierImplInterface* TargetSkeletonModifierImpl = verse::skeletal_animation::GetImplForModifier(TargetModifier);
	if (ensure(TargetSkeletonModifierImpl))
	{
		TargetSkeletonModifierImpl->EnsureUAFDataPresent(TargetModifier, InSystem);

		if (!TargetSkeletonModifierImpl->GetGraphReference(TargetModifier).IsValid())
		{
			return;
		}
	}

	FUAFGraphFactoryAsset_EntitySkeletonEasingModifier Asset(EasingModifier);
	FAnimNextFactoryParams FactoryParams = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(Asset);
	const UUAFAnimGraph* UAFAnimGraph = UE::UAF::FAnimGraphFactory::GetOrBuildGraph(Asset, FactoryParams);
	if (ensure(UAFAnimGraph))
	{
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntitySkeletonEasingModifierImpl::EnsureUAFDataPresent: Creating UAF graph.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));

		UE::UAF::FAnimGraphReference GraphReference = UE::UAF::FAnimGraphReference(UAFAnimGraph, InSystem, MoveTemp(FactoryParams));
		WeakGraphReference = UE::UAF::FWeakAnimGraphReference(GraphReference);

		// Create UAF fragment now we have a valid graph instance
		TArray<FConstStructView, TInlineAllocator<1>> Fragments;
		FEntitySkeletonEasingModifierUAFFragment UAFFragment = FEntitySkeletonEasingModifierUAFFragment(MoveTemp(GraphReference));
		UAFFragment.UAFLayerStackElement.ElementDesc.Asset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(InModifier.GetObject());
		UAFFragment.UAFLayerStackElement.ElementDesc.WeakGraphReference = WeakGraphReference;
		Fragments.Add(FConstStructView::Make(UAFFragment));

		if (TargetSkeletonModifierImpl)
		{
			// Initialize target link prior to first update
			UE::UAF::FWeakAnimGraphReference WeakTargetGraphReference(TargetSkeletonModifierImpl->GetGraphReference(TargetModifier));
			WeakGraphReference.QueueTask([WeakTargetGraphReference](const UE::UAF::FAnimGraphTaskContext& InContext)
			{
				ensure(InContext.AccessVariablesStruct<FUAFLayerIncomingValue>([](FUAFLayerIncomingValue& InIncomingValue)
				{
					// Hook input to refpose by default, presented at weight 0
					InIncomingValue.Input.SetAsRefPose();
				}));

				ensure(InContext.AccessVariablesStruct<FUAFEntitySkeletonEasingModifierInput>([&WeakTargetGraphReference](FUAFEntitySkeletonEasingModifierInput& InEasingModifierInput)
				{
					// Hook up target, presented at weight 1.0
					InEasingModifierInput.TargetInputPose.SetAs<UE::UAF::FVirtualValueBundle_ExternalGraph>(WeakTargetGraphReference);
				}));
			});
		}

		verse::Easing::MassUtils::AddFragmentListToEntity(EasingModifier, EasingModifier->GetMassEntityHandle(), Fragments);
	}
}

void UEntitySkeletonEasingModifierImpl::CustomEvaluate(TNonNullPtr<verse::easing_modifier> InModifier, const FEntityModifierContext& InContext) const
{
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.Get());

	// Collect this easing modifier's UAF layer element into the context token, in visitation order
	if (FEntitySkeletonModifierUAFContextData* UAFContextData = InContext.ContextData.GetPtr<FEntitySkeletonModifierUAFContextData>())
	{
		EnsureUAFDataPresent(EasingModifier.Get(), UAFContextData->System);

		FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(EasingModifier, EasingModifier->GetMassEntityHandle());
		if (MassEntityView.IsValid())
		{
			if (FEntitySkeletonEasingModifierUAFFragment* UAFFragment = MassEntityView.GetFragmentDataPtr<FEntitySkeletonEasingModifierUAFFragment>())
			{
				if (UAFFragment->GraphReference.IsValid())
				{
					UAFContextData->CollectedElements.Add(UAFFragment->UAFLayerStackElement);
				}
			}
		}
	}

	// Participate in relevancy traversals
	if (FEntityModifierEvaluateRelevancyContextData* RelevancyContextData = InContext.ContextData.GetPtr<FEntityModifierEvaluateRelevancyContextData>())
	{
		EasingModifier->RecordRelevancy(RelevancyContextData->Source);
		
		// Note we dont forward to the target expect for relevancy traversals - we dont want e.g. UAF traversals to pick up
		// an animation nested inside the easing modifier as if it was in the stack
		if (EasingModifier->Target.Get().GetObject().IsInitialized())
		{
			if (IEntityModifierInterface* ModifierInterface = Cast<IEntityModifierInterface>(EasingModifier->Target.Get().GetObject().Get()))
			{
				ModifierInterface->CustomEvaluate(InContext);
			}
		}
	}
}

FTopLevelAssetPath UEntitySkeletonEasingModifierImpl::GetClassKeyType() const
{
	return verse::easing_modifier::StaticClass()->GetClassPathName();
}

UE::UAF::FWeakAnimGraphReference UEntitySkeletonEasingModifierImpl::GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.GetObject().Get());
	FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(InModifier.GetObject(), EasingModifier->GetMassEntityHandle());
	if (MassEntityView.IsValid())
	{
		if (FEntitySkeletonEasingModifierUAFFragment* UAFFragment = MassEntityView.GetFragmentDataPtr<FEntitySkeletonEasingModifierUAFFragment>())
		{
			return UE::UAF::FWeakAnimGraphReference(UAFFragment->GraphReference);
		}
	}
	return UE::UAF::FWeakAnimGraphReference();
}

