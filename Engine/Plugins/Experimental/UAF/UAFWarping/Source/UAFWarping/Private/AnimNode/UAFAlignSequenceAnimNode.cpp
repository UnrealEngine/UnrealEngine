// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAlignSequenceAnimNode.h"

#include "Animation/AnimRootMotionProvider.h"
#include "AnimNextWarpingLog.h"
#include "TwoBoneIK.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/ValueRuntime/Transformers/BoneSpace.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::UAF
{

FUAFAlignSequencePostAnimOp::FUAFAlignSequencePostAnimOp()
	: FUAFAnimOp(1, 1)
{
	InitializeAs<FUAFAlignSequencePostAnimOp>();
}

void FUAFAlignSequencePostAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
{
	if (!Sequence || AccumulatedTime < StartTime || AccumulatedTime > EndTime)
	{
		return;
	}

	const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();

	const USkeleton* Skeleton = AnimOpEvaluationContext.GetSkeleton();
	FPoseValueBundleCoWRef* InputRef = Evaluator.GetEvaluationStack().PeekMutable();
	FPoseValueBundle& ValueBundle = InputRef->GetMutable();

	if (ValueBundle.IsEmpty())
	{
		return;
	}

	const FAttributeNamedSetPtr NamedSet = ValueBundle.GetNamedSet();
	if (!NamedSet)
	{
		UE_LOGF(LogAnimNextWarping, Error, "FUAFAlignSequencePostAnimOp::EvaluateValues, NamedSet not found");
		return;
	}

	const FAttributeTypedSetPtr AttributeTypedSet = NamedSet->FindTypedSet<FTransformAnimationAttribute>();
	if (!AttributeTypedSet)
	{
		UE_LOGF(LogAnimNextWarping, Error, "FUAFAlignSequencePostAnimOp::EvaluateValues, AttributeTypedSet not found");
		return;
	}

	const FAttributeSetIndex SetIndex = AttributeTypedSet->FindIndex(UE::Anim::IAnimRootMotionProvider::AttributeName);
	if (!SetIndex)
	{
		UE_LOGF(LogAnimNextWarping, Error, "FUAFAlignSequencePostAnimOp::EvaluateValues, SetIndex for IAnimRootMotionProvider not found");
		return;
	}

	// This attribute is present within the current named set
	const FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FTransformAnimationAttribute>();
	TBoundValueMap<FTransformAnimationAttribute>* Map = ValueBundle.GetBoundValueMaps().Find<FTransformAnimationAttribute>(MappingKey);

	if (!Map)
	{
		UE_LOGF(LogAnimNextWarping, Error, "FUAFAlignSequencePostAnimOp::EvaluateValues, This attribute exists within our named set but isn't present in the output value bundle");
		return;
	}

	FTransform RootMotionTransform = Map->GetValue(SetIndex).Value;

	const FAnimExtractContext EndTimeExtractionCtx(0.0, true, FDeltaTimeRecord(EndTime), true);
	const FAnimExtractContext AccumulatedTimeExtractionCtx(0.0, true, FDeltaTimeRecord(AccumulatedTime), true);

	const FTransform AccumulatedTimeRootMotion = Sequence->ExtractRootMotion(AccumulatedTimeExtractionCtx);
	const FTransform EndTimeRootMotion = Sequence->ExtractRootMotion(EndTimeExtractionCtx);

	FTransform OffsettedAlignBoneTransform = AlignBoneTransform;
	if (AlignBone.Initialize(Skeleton))
	{
		TArray<uint16> BoneIndicesWithParents;
		BoneIndicesWithParents.Reserve(16);
		BoneIndicesWithParents.Add(AlignBone.BoneIndex);
		FAnimationRuntime::EnsureParentsPresent(BoneIndicesWithParents, Skeleton->GetReferenceSkeleton());

		FBoneContainer BoneContainer;
		BoneContainer.InitializeTo(BoneIndicesWithParents, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Skeleton);

		FCompactPose Pose;
		Pose.SetBoneContainer(&BoneContainer);

		UE::Anim::FStackAttributeContainer UnusedAtrribute;
		FBlendedCurve UnusedCurve;
		UnusedCurve.InitFrom(Pose.GetBoneContainer());
		FAnimationPoseData AnimPoseData = { Pose, UnusedCurve, UnusedAtrribute };

		Sequence->GetAnimationPose(AnimPoseData, EndTimeExtractionCtx);

		const FCompactPoseBoneIndex CompactBoneIndex = BoneContainer.MakeCompactPoseIndex(FMeshPoseBoneIndex(AlignBone.BoneIndex));
		const FTransform EndTimeAlignBoneTransform = Pose[CompactBoneIndex];

		const FTransform BoneTransformOffset = EndTimeRootMotion.GetRelativeTransform(EndTimeAlignBoneTransform);
		
		OffsettedAlignBoneTransform = BoneTransformOffset * AlignBoneTransform;
	}

	const FTransform RootMotionOffset = AccumulatedTimeRootMotion.GetRelativeTransform(EndTimeRootMotion);

	FTransform CurrentRootBoneTransform = RootMotionOffset * OffsettedAlignBoneTransform;

	// @todo: implemnent a proper skew warp / precomputed warp
	float Alpha = 0.f;
	const float TotalTime = EndTime - StartTime;
	if (TotalTime > 0.f)
	{
		const float DeltaTime = AccumulatedTime - StartTime;
		Alpha = 1.f - FMath::Clamp(DeltaTime / TotalTime, 0.f, 1.f);
	}
	// @todo: make a frame rate independent smooth transition 
	CurrentRootBoneTransform.BlendWith(RootBoneTransform, Alpha);

	RootMotionTransform = CurrentRootBoneTransform.GetRelativeTransform(RootBoneTransform);
	Map->SetValue(SetIndex, FBoneTransformAnimationAttribute{ RootMotionTransform });

#if ENABLE_VISUAL_LOG && ENABLE_ANIM_DEBUG
	if (FVisualLogger::IsRecording())
	{
		if (const UObject* VLogObject = Evaluator.GetHostObject())
		{
			UE_VLOG_COORDINATESYSTEM(VLogObject, "AlignSequence", Display, RootBoneTransform.GetLocation(), RootBoneTransform.GetRotation().Rotator(), 10.f, FColor::Red, 1, TEXT(""));
			UE_VLOG_COORDINATESYSTEM(VLogObject, "AlignSequence", Display, AlignBoneTransform.GetLocation(), AlignBoneTransform.GetRotation().Rotator(), 50.f, FColor::Green, 1, TEXT(""));
			UE_VLOG_COORDINATESYSTEM(VLogObject, "AlignSequence", Display, OffsettedAlignBoneTransform.GetLocation(), OffsettedAlignBoneTransform.GetRotation().Rotator(), 50.f, FColor::Yellow, 1, TEXT(""));
			UE_VLOG_COORDINATESYSTEM(VLogObject, "AlignSequence", Display, CurrentRootBoneTransform.GetLocation(), CurrentRootBoneTransform.GetRotation().Rotator(), 50.f, FColor::Blue, 1, TEXT(""));
		}
	}
#endif // ENABLE_VISUAL_LOG && ENABLE_ANIM_DEBUG
}

///////////////////////////////////////////////////////////
// FUAFAlignSequenceAnimNode
FUAFAlignSequenceAnimNode::FUAFAlignSequenceAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFAlignSequenceAnimNodeDesc& InData)
	: FUAFModifierAnimNode(Context)
{
	InitializeAs<FUAFAlignSequenceAnimNode>(Context);
	InitializeModifier(Context, InData);

	Data = &InData;

	if (HasChild())
	{
		PostAnimOp.SetDebugOwner(this);

		SetPostAnimOp(&PostAnimOp);
	}
}

void FUAFAlignSequenceAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
{
	check(Data);

	PostAnimOp.Sequence = nullptr;

	FUAFAnimNode* Child = GetChild();
	if (!Child)
	{
		return;
	}

	const IUAFAnimNodeTimeline* Timeline = Child->FindInterface<IUAFAnimNodeTimeline>();
	if (!Timeline)
	{
		return;
	}

	UAnimSequence* Sequence = Cast<UAnimSequence>(Data->Sequence.GetValue(Context.GetVariablesOwner()));
	if (!Sequence)
	{
		return;
	}

	FUAFAnimNodeTimelineState TimelineState;
	Timeline->GetTimelineState(TimelineState);
	PostAnimOp.AccumulatedTime = TimelineState.CurrentTime;

	FAnimNotifyContext AnimNotifyContext;
	const float ExtractionInterval = 1.0f / 120.0f;
	const float ExtractionStartTime = FMath::Min(PostAnimOp.AccumulatedTime, Sequence->GetPlayLength()) - (ExtractionInterval * 0.5f);
	Sequence->GetAnimNotifies(ExtractionStartTime, ExtractionInterval, AnimNotifyContext);

	for (const FAnimNotifyEventReference& EventReference : AnimNotifyContext.ActiveNotifies)
	{
		if (const FAnimNotifyEvent* NotifyEvent = EventReference.GetNotify())
		{
			if (NotifyEvent->NotifyStateClass)
			{
				if (const UClass* NotifyStateClass = NotifyEvent->NotifyStateClass->GetClass())
				{
					if (NotifyStateClass->IsChildOf<UNotifyState_UAFAlignSequence>())
					{
						const UNotifyState_UAFAlignSequence* AlignSequenceNotifyState = Cast<UNotifyState_UAFAlignSequence>(NotifyEvent->NotifyStateClass);
						check(AlignSequenceNotifyState);
					
						PostAnimOp.StartTime = NotifyEvent->GetTime();
						PostAnimOp.EndTime = PostAnimOp.StartTime + NotifyEvent->GetDuration();
						PostAnimOp.AlignBone = AlignSequenceNotifyState->AlignBone;

						PostAnimOp.RootBoneTransform = AlignSequenceNotifyState->RootBoneTransform.GetValue(Context.GetVariablesOwner());
						const FTransform AlignBoneTransform = AlignSequenceNotifyState->AlignBoneTransform.GetValue(Context.GetVariablesOwner());
						const FTransform AlignBoneTransformOffset = AlignSequenceNotifyState->AlignBoneTransformOffset.GetValue(Context.GetVariablesOwner());
						PostAnimOp.AlignBoneTransform = AlignBoneTransformOffset * AlignBoneTransform;
						PostAnimOp.Sequence = Sequence;
						break;
					}
				}
			}
		}
	}
}

#if UAF_TRACE_ENABLED
FString FUAFAlignSequenceAnimNode::GetDebugName() const
{
	static FString Name("Align Sequence");
	return Name;
}

UStruct* FUAFAlignSequenceAnimNode::GetDebugStruct() const
{
	return FUAFAlignSequenceAnimNodeDesc::StaticStruct();
}
#endif

FUAFAnimNodePtr FUAFAlignSequenceAnimNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFAlignSequenceAnimNode>(Context, *this);
}

} // namespace UE::UAF
