// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAlignSequenceAnimNode.h"

#include "Animation/AnimRootMotionProvider.h"
#include "AnimNextWarpingLog.h"
#include "Module/AnimNextModuleInstance.h"
#include "Notify/UAFNotifyPayload.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::UAF
{

namespace AlignSequencePrivate
{
	// Namespaced names this node's requests publish under and the op reads back. Fixed per node
	// (only one align node is active at a time; the requests' Add mode ensures if that is violated).
	static const FName FinalTargetPoseName(TEXT("UAF::Warping::FinalTargetPose"));
	static const FName RemainingRootMotionName(TEXT("UAF::Warping::RemainingRootMotionDelta"));
}

FUAFAlignSequencePostAnimOp::FUAFAlignSequencePostAnimOp()
	: FUAFAnimOp(1, 1)
{
	InitializeAs<FUAFAlignSequencePostAnimOp>();
}

void FUAFAlignSequencePostAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
{
	if (!bWindowActive || AccumulatedTime < StartTime || AccumulatedTime > EndTime)
	{
		return;
	}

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

	// Warp target: walk the authored align transform back by where the requested value will be
	// at the window end, relative to the source's current root-motion frame - the align bone
	// when its request was fulfilled, otherwise the root via the remaining root-motion delta.
	// Neither available = sources could not fulfill this frame - leave the pose unwarped (ops
	// fall back safely, never crash).
	FTransform CurrentRootBoneTransform;
	bool bHasWarpTarget = false;

	if (!TargetPoseName.IsNone())
	{
		const TUnboundValueMap<FTransformAnimationAttribute>* BoneResultMap = ValueBundle.GetUnboundValueMaps().Find<FTransformAnimationAttribute>();
		const FTransformAnimationAttribute* WindowEndAlignBone = BoneResultMap != nullptr ? BoneResultMap->Find(TargetPoseName) : nullptr;
		if (WindowEndAlignBone != nullptr)
		{
			CurrentRootBoneTransform = WindowEndAlignBone->Value.Inverse() * AlignBoneTransform;
			bHasWarpTarget = true;
		}
	}

	if (!bHasWarpTarget)
	{
		const TUnboundValueMap<FTransformAnimationAttribute>* RemainingMap = ValueBundle.GetUnboundValueMaps().Find<FTransformAnimationAttribute>();
		const FTransformAnimationAttribute* RemainingRootMotion = RemainingMap != nullptr ? RemainingMap->Find(RemainingRootMotionName) : nullptr;
		if (RemainingRootMotion == nullptr)
		{
			return;
		}

		CurrentRootBoneTransform = RemainingRootMotion->Value.Inverse() * AlignBoneTransform;
	}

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

	const FTransform RootMotionTransform = CurrentRootBoneTransform.GetRelativeTransform(RootBoneTransform);
	Map->SetValue(SetIndex, FBoneTransformAnimationAttribute{ RootMotionTransform });

#if ENABLE_VISUAL_LOG && ENABLE_ANIM_DEBUG
	if (FVisualLogger::IsRecording())
	{
		if (const UObject* VLogObject = Evaluator.GetHostObject())
		{
			UE_VLOG_COORDINATESYSTEM(VLogObject, "AlignSequence", Display, RootBoneTransform.GetLocation(), RootBoneTransform.GetRotation().Rotator(), 10.f, FColor::Red, 1, TEXT(""));
			UE_VLOG_COORDINATESYSTEM(VLogObject, "AlignSequence", Display, AlignBoneTransform.GetLocation(), AlignBoneTransform.GetRotation().Rotator(), 50.f, FColor::Green, 1, TEXT(""));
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

	// Op is (1 in, 1 out): consumes the child subtree's pose (notify-spawned nodes receive
	// theirs when the injection site nests them into its chain).
	PostAnimOp.SetDebugOwner(this);
	SetPostAnimOp(&PostAnimOp);
}

void FUAFAlignSequenceAnimNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	FUAFModifierAnimNode::PreUpdate(Context);

	check(Data);

	if (Data->bNotifySpawned)
	{
		PostAnimOp.bWindowActive = false;
		bRequestWindowValid = false;
		bRequestBoneValid = false;
		UpdateFromNotifySpawn(Context);
	}

	// Requests reconcile in PreUpdate (global rule): the notify path just computed window state;
	// the graph path consumes the state its last PostUpdate cached.
	UpdatePoseAttributeRequests();
}

void FUAFAlignSequenceAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
{
	check(Data);

	PostAnimOp.bWindowActive = false;
	bRequestWindowValid = false;
	bRequestBoneValid = false;

	// Recompute with the child timeline advanced so op params are frame-accurate.
	if (Data->bNotifySpawned)
	{
		UpdateFromNotifySpawn(Context);
	}
	else
	{
		PostUpdateFromChildTimeline(Context);
	}

	// Ranges are time-derived and eval-consumed, so they are written on the post-advance side of
	// the frame: an offset encoded against the pre-advance timeline PreUpdate sees would overshoot
	// the window end by one frame's delta once the fulfiller decodes it at its advanced time.
	UpdatePoseAttributeRequestRanges();
}

void FUAFAlignSequenceAnimNode::UpdateFromNotifySpawn(FUAFAnimGraphUpdateContext& Context)
{
	// Time comes from our child subtree's timeline (the injection chain nests us above the
	// site's Base); no fallback exists.
	const IUAFAnimNodeTimeline* Timeline = nullptr;
	if (const FUAFAnimNodePtr& Child = GetChild())
	{
		Timeline = Child->FindInterface<IUAFAnimNodeTimeline>();
	}
	if (!ensureMsgf(Timeline != nullptr, TEXT("Align Sequence injected above a subtree that exposes no timeline; warping requires one.")))
	{
		return;
	}

	FUAFAnimNodeTimelineState TimelineState;
	Timeline->GetTimelineState(TimelineState);

	PostAnimOp.AccumulatedTime = TimelineState.CurrentTime;
	PostAnimOp.StartTime = Data->SpanStartTime;
	PostAnimOp.EndTime = Data->SpanEndTime;
	PostAnimOp.TargetPoseName = AlignSequencePrivate::FinalTargetPoseName;
	PostAnimOp.RemainingRootMotionName = AlignSequencePrivate::RemainingRootMotionName;

	RequestBoneLabel = Data->SpawnAlignBoneLabel;
	bRequestBoneValid = RequestBoneLabel.LabelReference.LabelCollection != nullptr;

	PostAnimOp.RootBoneTransform = Data->SpawnRootBoneTransform.GetValue(Context.GetVariablesOwner());
	const FTransform AlignBoneTransformValue = Data->SpawnAlignBoneTransform.GetValue(Context.GetVariablesOwner());
	const FTransform AlignBoneTransformOffsetValue = Data->SpawnAlignBoneTransformOffset.GetValue(Context.GetVariablesOwner());
	PostAnimOp.AlignBoneTransform = AlignBoneTransformOffsetValue * AlignBoneTransformValue;
	PostAnimOp.bWindowActive = true;

	// Consumed by the request reconcile that follows in PreUpdate.
	RequestSecondsToWindowEnd = Data->SpanEndTime - TimelineState.CurrentTime;
	bRequestWindowValid = RequestSecondsToWindowEnd > 0.f;
}

void FUAFAlignSequenceAnimNode::PostUpdateFromChildTimeline(FUAFAnimGraphUpdateContext& Context)
{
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
						// The legacy marker has no label authoring, so no bone request is posted
						// and the op warps via the remaining root motion alone.
						PostAnimOp.TargetPoseName = AlignSequencePrivate::FinalTargetPoseName;
						PostAnimOp.RemainingRootMotionName = AlignSequencePrivate::RemainingRootMotionName;

						PostAnimOp.RootBoneTransform = AlignSequenceNotifyState->RootBoneTransform.GetValue(Context.GetVariablesOwner());
						const FTransform AlignBoneTransform = AlignSequenceNotifyState->AlignBoneTransform.GetValue(Context.GetVariablesOwner());
						const FTransform AlignBoneTransformOffset = AlignSequenceNotifyState->AlignBoneTransformOffset.GetValue(Context.GetVariablesOwner());
						PostAnimOp.AlignBoneTransform = AlignBoneTransformOffset * AlignBoneTransform;
						PostAnimOp.bWindowActive = true;

						RequestSecondsToWindowEnd = PostAnimOp.EndTime - PostAnimOp.AccumulatedTime;
						bRequestWindowValid = RequestSecondsToWindowEnd > 0.f;
						break;
					}
				}
			}
		}
	}
}

void FUAFAlignSequenceAnimNode::UpdatePoseAttributeRequests()
{
	FUAFPoseAttributeRequestComponent* RequestComponent = GetCachedComponent<FUAFPoseAttributeRequestComponent>();
	if (!bRequestWindowValid || RequestComponent == nullptr)
	{
		RequestOwner.RemoveAll();
		BoneRequestHandle = INDEX_NONE;
		RootMotionRequestHandle = INDEX_NONE;
		return;
	}

	if (RequestOwner.HasRequests())
	{
		// Already registered. The shrinking range is time-derived and maintained in PostUpdate;
		// only registration/removal live here, where fulfilling sources' view refresh sees them.
		return;
	}

	// Both paths sit above their source subtree (the injection chain nests notify-spawned
	// modifiers above the site's Base), so this node is uniformly the requesting node.

	if (bRequestBoneValid)
	{
		FInstancedStruct Request;
		Request.InitializeAs<FUAFBoneAttributeRequest>(AlignSequencePrivate::FinalTargetPoseName);
		FUAFBoneAttributeRequest& BoneRequest = Request.GetMutable<FUAFBoneAttributeRequest>();
		BoneRequest.SampleOffsetTime = RequestSecondsToWindowEnd;
		BoneRequest.Mode = EUAFPoseAttributeRequestMode::Add;
		BoneRequest.BoneLabel = RequestBoneLabel;
		BoneRequestHandle = RequestOwner.AddRequest(*RequestComponent, this, MoveTemp(Request));
	}

	{
		FInstancedStruct Request;
		Request.InitializeAs<FUAFRootMotionDeltaRequest>(AlignSequencePrivate::RemainingRootMotionName);
		FUAFRootMotionDeltaRequest& RootMotionRequest = Request.GetMutable<FUAFRootMotionDeltaRequest>();
		RootMotionRequest.SampleOffsetTime = RequestSecondsToWindowEnd;
		RootMotionRequest.Mode = EUAFPoseAttributeRequestMode::Add;
		RootMotionRequestHandle = RequestOwner.AddRequest(*RequestComponent, this, MoveTemp(Request));
	}
}

void FUAFAlignSequenceAnimNode::UpdatePoseAttributeRequestRanges()
{
	FUAFPoseAttributeRequestComponent* RequestComponent = GetCachedComponent<FUAFPoseAttributeRequestComponent>();
	if (!bRequestWindowValid || RequestComponent == nullptr || !RequestOwner.HasRequests())
	{
		return;
	}

	// Write-through: the shared payload updates in place, no revision bump, so the bound fulfiller
	// reads the fresh offset at eval this frame. Stale/invalid handles no-op.
	RequestComponent->UpdateRequestSampleOffset(BoneRequestHandle, RequestSecondsToWindowEnd);
	RequestComponent->UpdateRequestSampleOffset(RootMotionRequestHandle, RequestSecondsToWindowEnd);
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
	// The node retains a pointer into its desc (Data) either way. Graph-authored: the asset owns this desc
	// for the node's whole life, so point at it - no copy, same overhead as any desc-pointing node. Notify-
	// spawned: the desc is transient (built per span in MakeModifierNodeDesc), so the node must own a copy
	// via the container.
	return bNotifySpawned
		? MakeAnimNodeWithDesc<FUAFAlignSequenceAnimNode>(Context, *this)
		: MakeAnimNode<FUAFAlignSequenceAnimNode>(Context, *this);
}

UUAFAlignSequenceNotifyState::UUAFAlignSequenceNotifyState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

TInstancedStruct<FUAFAnimNodeDesc> UUAFAlignSequenceNotifyState::MakeModifierNodeDesc(const FUAFNotifyPayload& InPayload) const
{
	TInstancedStruct<FUAFAnimNodeDesc> Desc;
	Desc.InitializeAs<FUAFAlignSequenceAnimNodeDesc>();
	FUAFAlignSequenceAnimNodeDesc& AlignDesc = Desc.GetMutable<FUAFAlignSequenceAnimNodeDesc>();
	AlignDesc.bNotifySpawned = true;
	AlignDesc.SpanStartTime = InPayload.GetNotifyStartTime();
	AlignDesc.SpanEndTime = InPayload.GetNotifyStartTime() + InPayload.GetNotifyTotalDuration();
	AlignDesc.SpawnAlignBoneLabel = AlignBoneLabel;
	AlignDesc.SpawnRootBoneTransform = RootBoneTransform;
	AlignDesc.SpawnAlignBoneTransform = AlignBoneTransform;
	AlignDesc.SpawnAlignBoneTransformOffset = AlignBoneTransformOffset;
	return Desc;
}

} // namespace UE::UAF
