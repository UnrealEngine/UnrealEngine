// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFPoseHistoryNode.h"

#include "Animation/AnimCurveUtils.h"
#include "PoseHistoryEvaluation.h"
#include "PoseSearch/PoseSearchContext.h"
#include "UAFAssetInstance.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/AnimNodeCore/UAFAnimNodeSerialization.h"

UAF_IMPLEMENT_ANIMNODE_CLONE(UE::UAF::FUAFPoseHistoryNode);

namespace UE::UAF
{
const FUAFStackName POSE_HISTORY_STACK_NAME = FName("Pose History Stack");
UE_UAF_REGISTER_STACK_TYPE(UE::PoseSearch::FPoseHistoryEvaluationHelper);

FUAFHistoryCollectorPreAnimOp::FUAFHistoryCollectorPreAnimOp()
	: FUAFAnimOp(0, 0)
{
	InitializeAs<FUAFHistoryCollectorPreAnimOp>();
}

void FUAFHistoryCollectorPreAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
{
	using namespace UE::PoseSearch;

	Evaluator.GetOrCreateStack<FPoseHistoryEvaluationHelper>(POSE_HISTORY_STACK_NAME).Push(FPoseHistoryEvaluationHelper{ PoseHistory });
}

// @todo: revisit this code once a FCSPose<FLODPoseStack> is implemented!
struct FUAFComponentSpacePoseProvider : public UE::PoseSearch::IComponentSpacePoseProvider
{
	FUAFComponentSpacePoseProvider(const FPoseValueBundle& InValueBundle, const USkeleton* InSkeleton)
		: ValueBundle(InValueBundle)
		, Skeleton(InSkeleton)
	{
		DefaultBoneTransforms = ValueBundle.GetNamedSet().GetDefaultAttributeValues().FindBoneTransforms();
		BoneTransforms = ValueBundle.FindBoneTransforms();
		DefaultBoneSet = &DefaultBoneTransforms->GetTypedSet();
		BoneSet = &BoneTransforms->GetTypedSet();

		const int32 NumBones = DefaultBoneTransforms->Num();
		ComponentSpaceFlags.SetNumZeroed(NumBones);
		ComponentSpaceTransforms.SetNum(NumBones);
	}

	virtual FTransform CalculateComponentSpaceTransform(const FSkeletonPoseBoneIndex SkeletonBoneIdx) override
	{
		FTransform& ComponentSpaceTransform = ComponentSpaceTransforms[SkeletonBoneIdx.GetInt()];
		uint8& ComponentSpaceFlag = ComponentSpaceFlags[SkeletonBoneIdx.GetInt()];

		if (ComponentSpaceFlag)
		{
			return ComponentSpaceTransform;
		}

		const FAttributeBindingIndex BoneBindingIndex(SkeletonBoneIdx);

		const FAttributeSetIndex BoneDefaultSetIndex = DefaultBoneSet->GetIndex(BoneBindingIndex);
		const FAttributeSetIndex BoneSetIndex = BoneSet->GetIndex(BoneBindingIndex);

		if (BoneSetIndex.IsValid())
		{
			ComponentSpaceTransform = BoneTransforms->GetValue(BoneSetIndex).Value;
		}
		else
		{
			// @todo: use the skeletal mesh reference pose instead of the skeleton one to account for retargeting
			ComponentSpaceTransform = DefaultBoneTransforms->GetValue(BoneDefaultSetIndex).Value;
		}

		if (!BoneDefaultSetIndex.IsRootBone())
		{
			// If we aren't the root, apply our parent transform
			const FAttributeBindingIndex ParentBindingIndex = DefaultBoneSet->GetBindingIndex(DefaultBoneSet->GetParentIndex(BoneDefaultSetIndex));
			ComponentSpaceTransform *= CalculateComponentSpaceTransform(ParentBindingIndex);
		}

		ComponentSpaceFlag = 1;
		return ComponentSpaceTransform;
	}

	virtual const USkeleton* GetSkeletonAsset() const override
	{
		return Skeleton;
	}

private:
	const FPoseValueBundle& ValueBundle;
	const USkeleton* Skeleton;

	const TBoundValueMap<FBoneTransformAnimationAttribute>* DefaultBoneTransforms;
	const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms;
	const FTypedSetSchema* DefaultBoneSet = nullptr;
	const FTypedSetSchema* BoneSet = nullptr;

	TArray<uint8, TInlineAllocator<256, TMemStackAllocator<>>> ComponentSpaceFlags;
	TArray<FTransform, TInlineAllocator<256, TMemStackAllocator<>>> ComponentSpaceTransforms;
};

FUAFHistoryCollectorPostAnimOp::FUAFHistoryCollectorPostAnimOp()
	: FUAFAnimOp(1, 1)
{
	InitializeAs<FUAFHistoryCollectorPostAnimOp>();
}

void FUAFHistoryCollectorPostAnimOp::NetSerialize(FArchive& Ar)
{
	FUAFAnimOp::NetSerialize(Ar);

	// Only BoneName of each bone reference travels: EvaluateValues resolves the index against the skeleton
	// it is handed
	Ar << DeltaTime;
	Ar << bStoreScales;
	Ar << PoseCount;
	Ar << SamplingInterval;
	Ar << RootBoneRecoveryTime;
	Ar << RootBoneTranslationRecoveryRatio;
	Ar << RootBoneRotationRecoveryRatio;

	int32 NumCollectedBones = CollectedBones.Num();
	Ar << NumCollectedBones;

	if (Ar.IsLoading())
	{
		if (!IsPlausibleSnapshotCount(Ar, NumCollectedBones))
		{
			// The walk checks the error flag after every node and reports which one
			Ar.SetError();
			return;
		}

		CollectedBones.SetNum(NumCollectedBones);
	}

	for (FBoneReference& CollectedBone : CollectedBones)
	{
		Ar << CollectedBone.BoneName;
	}

	Ar << CollectedCurves;
}

void FUAFHistoryCollectorPostAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
{
	using namespace UE::PoseSearch;

	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "StoreScales", bStoreScales);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "DeltaTime", DeltaTime);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "PoseCount", PoseCount);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "SamplingInterval", SamplingInterval);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "RootBoneRecoveryTime", RootBoneRecoveryTime);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "RootBoneTranslationRecoveryRatio", RootBoneTranslationRecoveryRatio);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "RootBoneRotationRecoveryRatio", RootBoneRotationRecoveryRatio);

	const FUAFAnimOpValueEvaluationContext& AnimOpEvaluationContext = Evaluator.GetActiveEvaluationContext();

	const USkeleton* Skeleton = AnimOpEvaluationContext.GetSkeleton();
	FPoseValueBundleCoWRef* InputRef = Evaluator.GetEvaluationStack().PeekMutable();
	FPoseValueBundle& Input = InputRef->GetMutable();

	if (!Input.HasBoneTransforms())
	{
		// Our input pose is empty, fill it with the local space bind pose
		Input.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));
	}

	bool bNeedsReset = false;
	bool bCacheBones = false;

	FMemMark Mark(FMemStack::Get());

	TArray<FBoneIndexType> BoneIndicesWithParents;

	if (PoseCount != PoseHistory->GetMaxNumPoses() || SamplingInterval != PoseHistory->GetSamplingInterval())
	{
		bCacheBones = true;
		PoseHistory->Initialize_AnyThread(PoseCount, SamplingInterval);
	}

	if (bCacheBones)
	{
		BoneIndicesWithParents.Add(UE::PoseSearch::RootBoneIndexType);

		for (const FBoneReference& CollectedBone : CollectedBones)
		{
			if (CollectedBone.BoneName != NAME_None)
			{
				FBoneReference TempCollectedBone = CollectedBone;
				TempCollectedBone.Initialize(Skeleton);
				if (TempCollectedBone.HasValidSetup())
				{
					BoneIndicesWithParents.AddUnique(TempCollectedBone.BoneIndex);
				}
			}
		}

		// Build separate index array with parent indices guaranteed to be present. Sort for EnsureParentsPresent.
		BoneIndicesWithParents.Sort();
		FAnimationRuntime::EnsureParentsPresent(BoneIndicesWithParents, Skeleton->GetReferenceSkeleton());
	}

	FBlendedCurve CurveValues;
	if (!CollectedCurves.IsEmpty())
	{
		const TBoundValueMap<FFloatAnimationAttribute>* BoundCurves = Input.FindFloatCurves();
		const TUnboundValueMap<FFloatAnimationAttribute>* UnboundCurves = Input.GetUnboundValueMaps().Find<FFloatAnimationAttribute>();

		const auto GetNameFromIndex = [this](int32 CurveIndex)
			{
				return CollectedCurves[CurveIndex];
			};

		const auto GetValueFromIndex = [this, BoundCurves, UnboundCurves](int32 CurveIndex)
			{
				const FName& CurveName = CollectedCurves[CurveIndex];

				if (BoundCurves != nullptr)
				{
					const FTypedSetSchema& CurvesTypedSet = BoundCurves->GetTypedSet();
					if (const FAttributeBindingIndex CurveBindingIndex = CurvesTypedSet.FindBindingIndex(CurveName))
					{
						// This is a known, bound curve
						if (const FAttributeSetIndex CurveSetIndex = CurvesTypedSet.GetIndex(CurveBindingIndex))
						{
							return BoundCurves->GetValue(CurveSetIndex).Value;
						}
						else
						{
							// This curve is stripped by the named set, use a default value
							return 0.0f;
						}
					}
				}

				// This is an unknown, unbound curve
				const FFloatAnimationAttribute* UnboundCurveValue = UnboundCurves != nullptr ? UnboundCurves->Find(CurveName) : nullptr;
				if (UnboundCurveValue != nullptr)
				{
					return UnboundCurveValue->Value;
				}
				else
				{
					// This curve wasn't found, use a default value
					return 0.0f;
				}
			};

		UE::Anim::FCurveUtils::BuildSorted(CurveValues, CollectedCurves.Num(), GetNameFromIndex, GetValueFromIndex);
	}

	FUAFComponentSpacePoseProvider ComponentSpacePoseProvider(Input, Skeleton);
	PoseHistory->EvaluateComponentSpace_AnyThread(DeltaTime, ComponentSpacePoseProvider, bStoreScales,
		RootBoneRecoveryTime, RootBoneTranslationRecoveryRatio, RootBoneRotationRecoveryRatio,
		bNeedsReset, bCacheBones, BoneIndicesWithParents, CurveValues, CollectedCurves
#if WITH_EDITORONLY_DATA
		, Evaluator.GetHostObject() != nullptr ? UE::PoseSearch::GetContextTransform(Evaluator.GetHostObject(), false) : FTransform::Identity
#endif //WITH_EDITORONLY_DATA
	);

	// Pop and discard
	(void)Evaluator.GetOrCreateStack<FPoseHistoryEvaluationHelper>(POSE_HISTORY_STACK_NAME).Pop();
}
	
FUAFPoseHistoryNode::FUAFPoseHistoryNode(FUAFAnimGraphUpdateContext& Context, const FUAFPoseHistoryNodeDesc& InData)
	: FUAFModifierAnimNode(Context)
	, Data(&InData)
{
	InitializeAs<FUAFPoseHistoryNode>(Context);
	InitializeModifier(Context, InData);

	PoseHistory = MakeShared<UE::PoseSearch::FGenerateTrajectoryPoseHistory>();

	PreAnimOp.PoseHistory = PoseHistory;
	PreAnimOp.SetDebugOwner(this);

	PostAnimOp.PoseHistory = PoseHistory;
	PostAnimOp.CollectedBones = InData.Settings.CollectedBones;
	PostAnimOp.CollectedCurves = InData.Settings.CollectedCurves;
	PostAnimOp.bStoreScales = InData.Settings.bStoreScales;
	PostAnimOp.PoseCount = InData.Settings.PoseCount;
	PostAnimOp.SamplingInterval = InData.Settings.SamplingInterval;
	PostAnimOp.SetDebugOwner(this);

	// Sort collected curves
	PostAnimOp.CollectedCurves.Sort(FNameFastLess());

	InitializeAnimOps();
}

void FUAFPoseHistoryNode::InitializeAnimOps()
{
	check(PoseHistory.IsValid());

	PreAnimOp.PoseHistory = PoseHistory;
	PreAnimOp.SetDebugOwner(this);

	PostAnimOp.PoseHistory = PoseHistory;
	PostAnimOp.SetDebugOwner(this);

	SetPreAnimOp(&PreAnimOp);
	SetPostAnimOp(&PostAnimOp);
}

void FUAFPoseHistoryNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	SCOPED_NAMED_EVENT(AnimNode_Update_PoseHistory, FColor::Blue);

	if (ensure(Data.IsInitialized()))
	{
		if (Data->Trajectory.IsValid())
		{
			FTransformTrajectory TransformTrajectory;
			// probably need a way to get a pointer to trajectory to avoid array copies
			Context.GetVariablesOwner()->GetVariable(Data->Trajectory, TransformTrajectory);
			PoseHistory->SetTrajectory(TransformTrajectory);
		}

		if (Data->PoseHistory.HasBinding())
		{
			FPoseHistoryReference Reference;
			Reference.PoseHistory = PoseHistory;
			Data->PoseHistory.SetValue(Context.GetVariablesOwner(), Reference);
		}
	}

	PostAnimOp.DeltaTime = Context.GetDeltaTime();
}

void* FUAFPoseHistoryNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
{
	if (Id == IUAFAnimNodePoseHistory::InterfaceId)
	{
		return static_cast<IUAFAnimNodePoseHistory*>(this);
	}

	return FUAFModifierAnimNode::GetInterface(Id, VisitorStack);
}

FUAFAnimNodePtr FUAFPoseHistoryNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FUAFPoseHistoryNode>(Context, *this);
}

#if UAF_TRACE_ENABLED
	FString FUAFPoseHistoryNode::GetDebugName() const
	{
		static FString Name("Pose History");
		return Name;
	}

	UStruct* FUAFPoseHistoryNode::GetDebugStruct() const
	{
		return FUAFPoseHistoryNodeDesc::StaticStruct();
	}
#endif	
	void FUAFPoseHistoryNode::NetSerialize(FUAFNetArchive& NetAr)
	{
		FUAFModifierAnimNode::NetSerialize(NetAr);

		NetAr.SerializeDescriptor(Data);

		FUAFMemoryArchive& Ar = NetAr;

		bool bHasPoseHistory = PoseHistory.IsValid();
		Ar << bHasPoseHistory;

		if (Ar.IsLoading())
		{
			if (bHasPoseHistory && !PoseHistory.IsValid())
			{
				// A clone gets its own history holding a copy of the collected poses, not a second reference to
				// the captured node's. PostNetSerialize points the ops at it.
				PoseHistory = MakeShared<UE::PoseSearch::FGenerateTrajectoryPoseHistory>();
			}
			else if (!bHasPoseHistory && PoseHistory.IsValid())
			{
				// A live collector always has a history, and its ops dereference it, so a record without one
				// does not describe this node. Refused rather than leaving the ops dangling.
				Ar.SetError();
				return;
			}

			// Otherwise a restore onto a live tree reads into the history the node already has. Nothing runs
			// PostNetSerialize on that path, so replacing it would leave both ops and every reader holding the
			// old one while the restored poses sat in an object nothing collects into.
		}

		if (bHasPoseHistory)
		{
			// FGenerateTrajectoryPoseHistory's own members only matter once bGenerateTrajectory is set, and
			// this node never sets it: it feeds the trajectory in from a variable every PreUpdate instead
			Ar << PoseHistory->EditPoseSearchHistory();
		}

		PostAnimOp.NetSerialize(Ar);

		// The reselect record a motion matching node keeps in the history is keyed by FObjectKey, which only
		// names an object in this process. It is empty unless something searches against this collector.
		const UE::PoseSearch::FPoseIndicesHistory* PoseIndicesHistory = PoseHistory.IsValid() ? PoseHistory->GetPoseIndicesHistory() : nullptr;
		if (PoseIndicesHistory != nullptr && !PoseIndicesHistory->IndexToTime.IsEmpty())
		{
			UAF_ANIMNODE_STATE_NOT_PORTABLE(FUAFPoseHistoryNode);
		}
	}

	void FUAFPoseHistoryNode::NetCollectDescriptors(FUAFNetArchive& NetAr) const
	{
		FUAFModifierAnimNode::NetCollectDescriptors(NetAr);

		if (Data.IsInitialized())
		{
			NetAr.CollectDescriptor(*Data);
		}
	}

	void FUAFPoseHistoryNode::PostNetSerialize(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFModifierAnimNode::PostNetSerialize(Context);

		InitializeAs<FUAFPoseHistoryNode>(Context);

		if (PoseHistory.IsValid())
		{
			InitializeAnimOps();
		}
	}

}
