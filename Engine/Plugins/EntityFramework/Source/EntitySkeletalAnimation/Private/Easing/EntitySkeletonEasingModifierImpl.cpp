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

FTopLevelAssetPath UEntitySkeletonEasingModifierImpl::GetStackType() const
{
	return UEntitySkeletonModifierStackImpl::StaticClass()->GetClassPathName();
}

void UEntitySkeletonEasingModifierImpl::OnSkeletonModifierBindToWorld(TInterfaceInstance<verse::modifier> InModifier) const
{
	
}
void UEntitySkeletonEasingModifierImpl::OnSkeletonModifierUnbindFromWorld(TInterfaceInstance<verse::modifier> InModifier) const
{
	
}

void UEntitySkeletonEasingModifierImpl::OnEasingModifierAdded(TNonNullPtr<verse::modifier_stack> InModifierStack, TInterfaceInstance<verse::cancelable> InCancelable, TNonNullPtr<verse::easing_modifier> InModifier) const
{
	// Only create animation-related data if we are observable
	if (!verse::SkeletalAnimation::IsOutputObservable(InModifierStack))
	{
		return;
	}

	FUAFGraphFactoryAsset_EntitySkeletonEasingModifier Asset(InModifier);
	FAnimNextFactoryParams FactoryParams = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(Asset);
	const UUAFAnimGraph* UAFAnimGraph = UE::UAF::FAnimGraphFactory::GetOrBuildGraph(Asset, FactoryParams);
	if (ensure(UAFAnimGraph))
	{
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntitySkeletonEasingModifierImpl::OnEasingModifierAdded: Creating UAF graph.", *verse::Modifiers::NetModeToString(InModifier.Get()));

		UEntitySkeletonModifierStackImpl* StackImpl = InModifierStack->GetImplChecked<UEntitySkeletonModifierStackImpl>();
		UE::UAF::FAnimGraphReference GraphReference(UAFAnimGraph, StackImpl->GetSystemReference(), MoveTemp(FactoryParams));
		UE::UAF::FWeakAnimGraphReference WeakGraphReference(GraphReference);

		// Create UAF fragment now we have a valid graph instance
		TArray<FConstStructView, TInlineAllocator<1>> Fragments;
		FEntitySkeletonEasingModifierUAFFragment UAFFragment = FEntitySkeletonEasingModifierUAFFragment(MoveTemp(GraphReference));
		Fragments.Add(FConstStructView::Make(UAFFragment));

		TInterfaceInstance<verse::modifier> TargetModifier = InModifier->Target.Get();
		const IEntitySkeletonModifierImplInterface* TargetSkeletonModifierImpl = verse::skeletal_animation::GetImplForModifier(TargetModifier);
		if (ensure(TargetSkeletonModifierImpl))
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
		
		UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntitySkeletonEasingModifierImpl::OnEasingModifierAdded: Creating Mass entity.", *verse::Modifiers::NetModeToString(InModifier.Get()));
		verse::Easing::MassUtils::AddFragmentListToEntity(InModifier, InModifier->GetMassEntityHandle(), Fragments);
	}
}

void UEntitySkeletonEasingModifierImpl::OnEasingModifierRemoved(TNonNullPtr<verse::modifier_stack> InModifierStack, TNonNullPtr<verse::easing_modifier> InModifier) const
{
	TArray<const UScriptStruct*, TInlineAllocator<1>> Fragments;
	Fragments.Add(FEntitySkeletonEasingModifierUAFFragment::StaticStruct());
	verse::Easing::MassUtils::RemoveFragmentListFromEntity(InModifier, InModifier->GetMassEntityHandle(), Fragments);
}

FTopLevelAssetPath UEntitySkeletonEasingModifierImpl::GetClassKeyType() const
{
	return verse::easing_modifier::StaticClass()->GetClassPathName();
}

void UEntitySkeletonEasingModifierImpl::OnSkeletonModifierAdded(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const
{
	ensureAlways(false);	// Should be added via easing modifier impl
}

void UEntitySkeletonEasingModifierImpl::OnSkeletonModifierRemoved(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const
{
	ensureAlways(false);	// Should be removed via easing modifier impl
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

TOptional<double> UEntitySkeletonEasingModifierImpl::GetLifetime(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::easing_modifier> EasingModifier = CastChecked<verse::easing_modifier>(InModifier.GetObject().Get());
	TInterfaceInstance<verse::modifier> TargetModifier = EasingModifier->Target.Get();
	if (IEntityTimerInterface* TimelineInterface = Cast<IEntityTimerInterface>(TargetModifier.GetObject().Get()))
	{
		return TimelineInterface->GetLifetime();
	}
	return std::numeric_limits<double>::infinity();
}

void UEntitySkeletonEasingModifierImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const
{
}
