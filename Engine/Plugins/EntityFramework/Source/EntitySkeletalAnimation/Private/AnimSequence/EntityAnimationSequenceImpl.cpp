// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityAnimationSequenceImpl.h"

#include "EntityModifiersUtils.h"
#include "EntitySkeletalAnimation.h"
#include "MassEntitySubsystem.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "MassExecutionContext.h"
#include "VerseModifierStack.h"
#include "Animation/AnimSequence.h"
#include "Assets/AssetTypes.h"
#include "Factory/AnimGraphFactory.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextGraphInstance.h"
#include "Graph/AnimGraphReference.h"
#include "Graph/WeakAnimGraphReference.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/MassUtils.h"

FTopLevelAssetPath UEntityAnimationSequenceImpl::GetClassKeyType() const
{
	return verse::animation_sequence::StaticClass()->GetClassPathName();
}

void UEntityAnimationSequenceImpl::OnSkeletonModifierBindToWorld(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnSkeletonModifierBindToWorld: Creating Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	FEntityTimerFragment TimerFragment(SkeletalAnimation);
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(), { FConstStructView::Make(TimerFragment) }));
}

void UEntityAnimationSequenceImpl::OnSkeletonModifierUnbindFromWorld(TInterfaceInstance<verse::modifier> InModifier) const
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnSkeletonUnbindFromWorld: Destroying Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(SkeletalAnimation, SkeletalAnimation->GetMassEntityHandle());
	SkeletalAnimation->SetMassEntityHandle(FMassEntityHandle());
}

void UEntityAnimationSequenceImpl::OnSkeletonModifierAdded(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	// Skip creating UAF graph if we are not observable
	if (!verse::SkeletalAnimation::IsOutputObservable(InModifierStack))
	{
		return;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnModifierAdded: Creating UAF graph.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));

	FUAFGraphFactoryAsset_EntityAnimSequence Asset(SkeletalAnimation);
	FAnimNextFactoryParams FactoryParams = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(Asset);
	const UUAFAnimGraph* UAFAnimGraph = UE::UAF::FAnimGraphFactory::GetOrBuildGraph(Asset, FactoryParams);
	if (ensure(UAFAnimGraph))
	{
		UEntitySkeletonModifierStackImpl* StackImpl = InModifierStack->GetImplChecked<UEntitySkeletonModifierStackImpl>();
		SkeletalAnimation->GraphReference = UE::UAF::FAnimGraphReference(UAFAnimGraph, StackImpl->GetSystemReference(), MoveTemp(FactoryParams));
	}
}

void UEntityAnimationSequenceImpl::OnSkeletonModifierRemoved(TInterfaceInstance<verse::modifier> InModifier, TNonNullPtr<verse::modifier_stack> InModifierStack) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	SkeletalAnimation->GraphReference.Reset();
}

UE::UAF::FWeakAnimGraphReference UEntityAnimationSequenceImpl::GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	return UE::UAF::FWeakAnimGraphReference(SkeletalAnimation->GraphReference);
}

TOptional<double> UEntityAnimationSequenceImpl::GetLifetime(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	const TValueOrError<UObject*, verse::skeletal_animation::EAssetError> Asset = SkeletalAnimation->GetUEAsset();
	if (Asset.HasError() && Asset.GetError() == verse::skeletal_animation::UnloadedAsset)
	{
		// Potentially unloaded asset, so cant report duration (yet)
		return TOptional<double>();
	}

	const UAnimSequence* AnimSequence = CastChecked<UAnimSequence>(Asset.GetValue());
	if (AnimSequence->bLoop)
	{
		return TOptional<double>(std::numeric_limits<double>::infinity());
	}
	else
	{
		return TOptional<double>(AnimSequence->GetPlayLength());
	}
}

void UEntityAnimationSequenceImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& PropertyName, FVerseValue const& NewValue) const
{
}