// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityAnimationSequenceImpl.h"

#include "EntityModifiersUtils.h"
#include "EntitySkeletalAnimation.h"
#include "MassEntitySubsystem.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "MassExecutionContext.h"
#include "TimeControlTrait.h"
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
#include "Traits/SequencePlayerTraitData.h"
#include "Verse.Verse.gen.h"
#include "Mass/EntityModifierEvaluateRelevancyFragment.h"
#include "UAF/UAFAssetFactory.h"

FTopLevelAssetPath UEntityAnimationSequenceImpl::GetClassKeyType() const
{
	return verse::animation_sequence::StaticClass()->GetClassPathName();
}

void UEntityAnimationSequenceImpl::OnSkeletonModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnSkeletonModifierCreate: Creating Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	
	TArray<FConstStructView, TInlineAllocator<2>> Fragments;

	double DefiniteDuration = std::numeric_limits<float>::infinity();

	TOptional<double> MaybeDuration = FDecidesContext::Transact([&](FDecidesContext DecidesContext) -> TOptional<double>
	{
		TIfNoRuntimeError<TOptional<double>> Result = SkeletalAnimation->GetDuration(verse::FExecutionContext::GetActiveContext(), DecidesContext);
		return Result ? *Result : TOptional<double>{};
	});
	if (MaybeDuration.IsSet())
	{
		DefiniteDuration = MaybeDuration.GetValue();
	}

	bool bIsLooping = false;
	if (TIfNoRuntimeError<bool> Result = SkeletalAnimation->GetIsLooping(verse::FExecutionContext::GetActiveContext()))
	{
		bIsLooping = Result.GetValue();
	}

	FEntityTimerFragment TimerFragment(SkeletalAnimation, DefiniteDuration, GET_MEMBER_NAME_CHECKED(verse::skeletal_animation, StopEvent));
	if (bIsLooping)
	{
		TimerFragment.bIsLooping = true;
		TimerFragment.AddOrUpdateEvent(TEXT("LoopEvent"), SkeletalAnimation->EndTime);
	}
	
	Fragments.Add(FConstStructView::Make(TimerFragment));
	FEntityModifierEvaluateRelevancyFragment RelevancyFragment(SkeletalAnimation);
	Fragments.Add(FConstStructView::Make(RelevancyFragment));
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(), Fragments));
}

void UEntityAnimationSequenceImpl::OnSkeletonModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{
	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnSkeletonModifierDestroy: Destroying Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(SkeletalAnimation, SkeletalAnimation->GetMassEntityHandle());
	SkeletalAnimation->SetMassEntityHandle(FMassEntityHandle());
	SkeletalAnimation->ResetGraphReference();
}

void UEntityAnimationSequenceImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, const FUAFWeakSystemReference& InSystem) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	// Idempotent: the graph is built once, lazily, on first visit by a target's Evaluate traversal.
	UE::UAF::FWeakAnimGraphReference GraphReference = SkeletalAnimation->GetGraphReference();
	if (GraphReference.IsValid() && GraphReference.GetHostSystemReference() == InSystem)
	{
		return;
	}

	TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
	UObject* AssetObject = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;
	if (AssetObject == nullptr)
	{
		return;
	}

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::EnsureUAFDataPresent: Creating UAF graph.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));

	FUAFGraphFactoryAsset_EntityAnimSequence Asset(SkeletalAnimation);
	FAnimNextFactoryParams FactoryParams = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(Asset);
	const UUAFAnimGraph* UAFAnimGraph = UE::UAF::FAnimGraphFactory::GetOrBuildGraph(Asset, FactoryParams);
	if (ensure(UAFAnimGraph))
	{
		// Graph is owned by the evaluating target's UAF system
		SkeletalAnimation->SetUAFData(UE::UAF::FAnimGraphReference(UAFAnimGraph, InSystem, MoveTemp(FactoryParams)));
	}
}

UE::UAF::FWeakAnimGraphReference UEntityAnimationSequenceImpl::GetGraphReference(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	return SkeletalAnimation->GetGraphReference();
}

void UEntityAnimationSequenceImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& InPropertyName, FVerseValue const& InVerseValue) const
{
	static const FName NAME_IsLooping("IsLooping");
	static const FName NAME_Loop("Loop");
	
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	// FVerseValue is not safe to copy and access in a worker thread so we extract the value on the main thread first.
	TVariant<bool> Value;
	FName PropertyName(InPropertyName);
	if (InVerseValue.Is<bool>() && PropertyName == NAME_IsLooping)
	{
		Value.Set<bool>(InVerseValue.AsChecked<bool>());
		PropertyName = NAME_Loop;
	}
	else
	{
		return;
	}

	SkeletalAnimation->GetGraphReference().QueueTask([PropertyName, Value](const UE::UAF::FInstanceTaskContext& InContext)
	{
		FAnimNextGraphInstance* GraphInstance = InContext.GetAssetInstance().AsPtr<FAnimNextGraphInstance>();
		if (!GraphInstance)
		{
			return;
		}

		if (Value.IsType<bool>() && PropertyName == NAME_Loop)
		{
			GraphInstance->AccessVariablesStruct<UE::UAF::FSequencePlayerData>([&Value](UE::UAF::FSequencePlayerData& InSequencePlayerData)
			{
				InSequencePlayerData.LoopMode = Value.Get<bool>() ? UE::UAF::EAnimAssetLoopMode::ForceLoop : UE::UAF::EAnimAssetLoopMode::ForceNonLoop;
			});
		}
	});
}

void UEntityAnimationSequenceImpl::HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(InModifier.GetObject(), SkeletalAnimation->GetMassEntityHandle());
	if (MassEntityView.IsValid())
	{
		if (FEntityTimerFragment* TimerFragment = MassEntityView.GetFragmentDataPtr<FEntityTimerFragment>())
		{
			TimerFragment->Play();
		}
	}

	SkeletalAnimation->GetGraphReference().QueueTask([](const UE::UAF::FInstanceTaskContext& InContext)
	{
		FAnimNextGraphInstance* GraphInstance = InContext.GetAssetInstance().AsPtr<FAnimNextGraphInstance>();
		if (!GraphInstance)
		{
			return;
		}

		GraphInstance->AccessVariablesStruct<FTimeControlTraitSharedData>([](FTimeControlTraitSharedData& InTimeControlTraitSharedData)
		{
			InTimeControlTraitSharedData.bPlaying = true;
		});
	});
}

void UEntityAnimationSequenceImpl::HandlePause(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(InModifier.GetObject(), SkeletalAnimation->GetMassEntityHandle());
	if (MassEntityView.IsValid())
	{
		if (FEntityTimerFragment* TimerFragment = MassEntityView.GetFragmentDataPtr<FEntityTimerFragment>())
		{
			TimerFragment->Pause();
		}
	}
	
	SkeletalAnimation->GetGraphReference().QueueTask([](const UE::UAF::FInstanceTaskContext& InContext)
	{
		FAnimNextGraphInstance* GraphInstance = InContext.GetAssetInstance().AsPtr<FAnimNextGraphInstance>();
		if (!GraphInstance)
		{
			return;
		}

		GraphInstance->AccessVariablesStruct<FTimeControlTraitSharedData>([](FTimeControlTraitSharedData& InTimeControlTraitSharedData)
		{
			InTimeControlTraitSharedData.bPlaying = false;
		});
	});
}

void UEntityAnimationSequenceImpl::HandleSetCurrentTime(TInterfaceInstance<verse::modifier> InModifier, double InCurrentTime) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	FMassEntityView MassEntityView = verse::Easing::MassUtils::GetEntityView(InModifier.GetObject(), SkeletalAnimation->GetMassEntityHandle());
	if (MassEntityView.IsValid())
	{
		if (FEntityTimerFragment* TimerFragment = MassEntityView.GetFragmentDataPtr<FEntityTimerFragment>())
		{
			TimerFragment->CurrentTime = InCurrentTime;
		}
	}
	
	SkeletalAnimation->GetGraphReference().QueueTask([InCurrentTime](const UE::UAF::FInstanceTaskContext& InContext)
	{
		FAnimNextGraphInstance* GraphInstance = InContext.GetAssetInstance().AsPtr<FAnimNextGraphInstance>();
		if (!GraphInstance)
		{
			return;
		}

		GraphInstance->AccessVariablesStruct<FTimeControlTraitSharedData>([InCurrentTime](FTimeControlTraitSharedData& InTimeControlTraitSharedData)
		{
			InTimeControlTraitSharedData.CurrentTimeRequest = InCurrentTime;
			InTimeControlTraitSharedData.CurrentTimeRequestCounter++;
		});
	});
}