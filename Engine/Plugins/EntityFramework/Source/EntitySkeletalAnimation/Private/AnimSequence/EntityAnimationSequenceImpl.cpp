// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityAnimationSequenceImpl.h"

#include "EntityModifiersUtils.h"
#include "EntitySkeletalAnimation.h"
#include "EntitySkeleton.h"
#include "Mass/ExecutionContext.h"
#include "VerseModifierStack.h"
#include "Animation/AnimSequence.h"
#include "Assets/AssetTypes.h"
#include "Mass/EntitySkeletonModifierSystemFragment.h"
#include "Mass/EntityTimerFragment.h"
#include "Mass/MassUtils.h"
#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "Traits/SequencePlayerTraitData.h"
#include "Verse.Verse.gen.h"
#include "Mass/EntityModifierRelevancyFragment.h"
#include "Mass/EntitySkeletonModifierTaskQueueFragment.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "UAF/UAFAssetFactory.h"
#include "UAF/UAFTaskQueueNode.h"
#include "UAF/AnimNodes/IUAFAnimNodeScalePlayRate.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"

TNotNull<UClass*> UEntityAnimationSequenceImpl::GetModifierType() const
{
	return verse::modifier::StaticClass();
}

TNotNull<UStruct*> UEntityAnimationSequenceImpl::GetValueType() const
{
	return verse::skeleton::StaticClass();
}

UClass* UEntityAnimationSequenceImpl::GetImplType() const
{
	return verse::animation_sequence::StaticClass();
}

void UEntityAnimationSequenceImpl::OnRelevantWith(TInterfaceInstance<verse::modifier> InModifier, TNotNull<IEntityModifierRelevancyTarget*> InTarget) const
{
	UEntitySkeletonModifierStackImpl* StackImpl = Cast<UEntitySkeletonModifierStackImpl>(InTarget);
	FMeshEntityComponentImpl_Skinned* MeshImpl = StackImpl ? StackImpl->GetMeshImpl() : nullptr;
	if (MeshImpl)
	{
		EnsureUAFDataPresent(InModifier, MeshImpl);
	}
}

void UEntityAnimationSequenceImpl::OnModifierCreate(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnModifierCreate: Creating Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));
	
	TArray<FConstStructView, TInlineAllocator<4>> Fragments;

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

	FEntitySkeletonModifierTaskQueueFragment TaskQueueFragment;
	Fragments.Add(FConstStructView::Make(TaskQueueFragment));
	FEntitySkeletonModifierSystemFragment SystemFragment;
	Fragments.Add(FConstStructView::Make(SystemFragment));
	FEntityModifierRelevancyFragment RelevancyFragment(SkeletalAnimation);
	Fragments.Add(FConstStructView::Make(RelevancyFragment));
	SkeletalAnimation->SetMassEntityHandle(verse::Easing::MassUtils::CreateEntity(InModifier.GetObject(), Fragments));
}

void UEntityAnimationSequenceImpl::OnModifierDestroy(TInterfaceInstance<verse::modifier> InModifier) const
{
	using namespace verse::Modifiers;

	UE_LOGF(LogEntitySkeletalAnimation, Verbose, "%ls: UEntityAnimationSequenceImpl::OnModifierDestroy: Destroying Mass entity.", *verse::Modifiers::NetModeToString(InModifier.GetObject()));

	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());
	verse::Easing::MassUtils::DestroyEntity(SkeletalAnimation, SkeletalAnimation->GetMassEntityHandle());
	SkeletalAnimation->SetMassEntityHandle(FMassEntityHandle());
}

void UEntityAnimationSequenceImpl::EnsureUAFDataPresent(TInterfaceInstance<verse::modifier> InModifier, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl) const
{
	using namespace UE::UAF;
	using namespace verse::Modifiers;

	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	FEntitySkeletonModifierSystemFragment* SystemFragment = GetMassFragmentFor<FEntitySkeletonModifierSystemFragment>(InModifier);
	FEntitySkeletonModifierTaskQueueFragment* TaskQueueFragment = GetMassFragmentFor<FEntitySkeletonModifierTaskQueueFragment>(InModifier);
	if (ensure(SystemFragment && TaskQueueFragment))
	{
		if (SystemFragment->IsValid())
		{
			return;
		}

		const TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
		if (AssetOrError.HasError() && AssetOrError.GetError() == verse::skeletal_animation::EAssetError::UnloadedAsset)
		{
			return;
		}
		
		UObject* Object = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;
		
		bool bIsLooping = false;
		if (TIfNoRuntimeError<bool> Result = SkeletalAnimation->GetIsLooping(verse::FExecutionContext::GetActiveContext()))
		{
			bIsLooping = Result.GetValue();
		}
		
		// Build a sequence-player anim node; the modifier stack wraps it for input-pose blending where needed.
		TInstancedStruct<FUAFAnimNodeDesc> BaseNode = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>();
		FUAFSequencePlayerNodeDesc& SeqDesc = BaseNode.GetMutable<FUAFSequencePlayerNodeDesc>();
		SeqDesc.Sequence = Cast<UAnimSequence>(Object);
		SeqDesc.StartTime = SkeletalAnimation->GetStartOffset();
		SeqDesc.LoopMode = bIsLooping ? EAnimAssetLoopMode::ForceLoop : EAnimAssetLoopMode::ForceNonLoop;

		TInstancedStruct<FUAFModifierAnimNodeDesc> ScalePlayRateNode = TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>();
		TInstancedStruct<FUAFModifierAnimNodeDesc> TaskQueueNode = TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFTaskQueueNodeDesc>();
		FUAFTaskQueueNodeDesc& TaskQueueDesc = TaskQueueNode.GetMutable<FUAFTaskQueueNodeDesc>();
		TaskQueueDesc.Queue = TaskQueueFragment->GetQueue();

		TInstancedStruct<FUAFSystemFactoryAsset> SystemFactoryAsset = TInstancedStruct<FUAFSystemFactoryAsset>::Make<FUAFSystemFactoryAsset_AnimNode>(FUAFAnimNodeDescEx::Make(BaseNode, { MoveTemp(ScalePlayRateNode), MoveTemp(TaskQueueNode) }));
		SystemFragment->CreateSystem(InModifier, SystemFactoryAsset, InMeshImpl);
		SystemFragment->RunInitialTickInEditor();
	}
}

void UEntityAnimationSequenceImpl::HandleSetPropertyFromVerse(TInterfaceInstance<verse::modifier> InModifier, verse::string const& InPropertyName, FVerseValue const& InVerseValue) const
{

}

void UEntityAnimationSequenceImpl::HandlePlay(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	if (FEntityTimerFragment* TimerFragment = SkeletalAnimation->GetMassFragment<FEntityTimerFragment>())
	{
		TimerFragment->Play();
	}

	if (FEntitySkeletonModifierTaskQueueFragment* TaskQueueFragment = SkeletalAnimation->GetMassFragment<FEntitySkeletonModifierTaskQueueFragment>())
	{
		TaskQueueFragment->QueueTask([](UE::UAF::FUAFAnimNode& InNode, UE::UAF::FUAFAnimGraphUpdateContext& Context)
		{
			UE::UAF::IUAFAnimNodeScalePlayRate* ScalePlayRate = InNode.FindInterface<UE::UAF::IUAFAnimNodeScalePlayRate>();
			if (ensure(ScalePlayRate))
			{
				ScalePlayRate->SetPlayRate(1.0f);
			}
		});
	}
}

void UEntityAnimationSequenceImpl::HandlePause(TInterfaceInstance<verse::modifier> InModifier) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	if (FEntityTimerFragment* TimerFragment = SkeletalAnimation->GetMassFragment<FEntityTimerFragment>())
	{
		TimerFragment->Pause();
	}

	if (FEntitySkeletonModifierTaskQueueFragment* TaskQueueFragment = SkeletalAnimation->GetMassFragment<FEntitySkeletonModifierTaskQueueFragment>())
	{
		TaskQueueFragment->QueueTask([](UE::UAF::FUAFAnimNode& InNode, UE::UAF::FUAFAnimGraphUpdateContext& Context)
		{
			UE::UAF::IUAFAnimNodeScalePlayRate* ScalePlayRate = InNode.FindInterface<UE::UAF::IUAFAnimNodeScalePlayRate>();
			if (ensure(ScalePlayRate))
			{
				ScalePlayRate->SetPlayRate(0.0f);
			}
		});
	}
}

void UEntityAnimationSequenceImpl::HandleSetCurrentTime(TInterfaceInstance<verse::modifier> InModifier, double InCurrentTime) const
{
	TNonNullPtr<verse::skeletal_animation> SkeletalAnimation = CastChecked<verse::skeletal_animation>(InModifier.GetObject().Get());

	if (FEntityTimerFragment* TimerFragment = SkeletalAnimation->GetMassFragment<FEntityTimerFragment>())
	{
		TimerFragment->CurrentTime = InCurrentTime;
	}

	if (FEntitySkeletonModifierTaskQueueFragment* TaskQueueFragment = SkeletalAnimation->GetMassFragment<FEntitySkeletonModifierTaskQueueFragment>())
	{
		TaskQueueFragment->QueueTask([InCurrentTime](UE::UAF::FUAFAnimNode& InNode, UE::UAF::FUAFAnimGraphUpdateContext& Context)
		{
			UE::UAF::IUAFAnimNodeTimeline* Timeline = InNode.FindInterface<UE::UAF::IUAFAnimNodeTimeline>();
			if (ensure(Timeline))
			{
				Timeline->SetTimelineInitParams({ .Type = UE::UAF::EUAFAnimNodeTimelineInitType::Time, .Offset = (float)InCurrentTime });
			}
		});
	}

}