// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/AnimNode_PoseSearchHistoryCollector.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeMessages.h"
#include "Animation/AnimStats.h"
#include "Engine/SkinnedAsset.h"
#include "PoseSearch/PoseSearchInteractionValidator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_PoseSearchHistoryCollector)

#define LOCTEXT_NAMESPACE "AnimNode_PoseSearchHistoryCollector"

/////////////////////////////////////////////////////
// FAnimNode_PoseSearchHistoryCollector_Base

// UE::PoseSearch::IPoseHistory interface
bool FAnimNode_PoseSearchHistoryCollector_Base::GetTransformAtTime(float Time, FTransform& OutBoneTransform, const USkeleton* BoneIndexSkeleton, FBoneIndexType BoneIndexType, FBoneIndexType ReferenceBoneIndexType, bool bExtrapolate) const
{
	return PoseHistory.GetTransformAtTime(Time, OutBoneTransform, BoneIndexSkeleton, BoneIndexType, ReferenceBoneIndexType, bExtrapolate);
}

bool FAnimNode_PoseSearchHistoryCollector_Base::GetCurveValueAtTime(float Time, const FName& CurveName, float& OutCurveValue, bool bExtrapolate) const
{
	return PoseHistory.GetCurveValueAtTime(Time, CurveName, OutCurveValue, bExtrapolate);
}

const FPoseSearchQueryTrajectory& FAnimNode_PoseSearchHistoryCollector_Base::GetTrajectory() const
{
	return PoseHistory.GetTrajectory();
}

void FAnimNode_PoseSearchHistoryCollector_Base::SetTrajectory(const FPoseSearchQueryTrajectory& InTrajectory, float InTrajectorySpeedMultiplier)
{
	PoseHistory.SetTrajectory(InTrajectory, InTrajectorySpeedMultiplier);
}

float FAnimNode_PoseSearchHistoryCollector_Base::GetTrajectorySpeedMultiplier() const
{
	return PoseHistory.GetTrajectorySpeedMultiplier();
}

bool FAnimNode_PoseSearchHistoryCollector_Base::IsEmpty() const
{
	return PoseHistory.IsEmpty();
}

const UE::PoseSearch::FBoneToTransformMap& FAnimNode_PoseSearchHistoryCollector_Base::GetBoneToTransformMap() const
{
	return PoseHistory.GetBoneToTransformMap();
}

const TConstArrayView<FName> FAnimNode_PoseSearchHistoryCollector_Base::GetCollectedCurves() const
{
	return PoseHistory.GetCollectedCurves();
}

int32 FAnimNode_PoseSearchHistoryCollector_Base::GetNumEntries() const
{
	return PoseHistory.GetNumEntries();
}

const UE::PoseSearch::FPoseHistoryEntry& FAnimNode_PoseSearchHistoryCollector_Base::GetEntry(int32 EntryIndex) const
{
	return PoseHistory.GetEntry(EntryIndex);
}

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
void FAnimNode_PoseSearchHistoryCollector_Base::DebugDraw(const UWorld* World, FColor Color) const
{
	PoseHistory.DebugDraw(World, Color);
}

void FAnimNode_PoseSearchHistoryCollector_Base::DebugDraw(FAnimInstanceProxy& AnimInstanceProxy, FColor Color) const
{
	PoseHistory.DebugDraw(AnimInstanceProxy, Color);
}
#endif
// End of UE::PoseSearch::IPoseHistory interface

void FAnimNode_PoseSearchHistoryCollector_Base::GenerateTrajectory(const UAnimInstance* InAnimInstance)
{
	GenerateTrajectory(InAnimInstance, InAnimInstance->GetDeltaSeconds());
}

void FAnimNode_PoseSearchHistoryCollector_Base::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	Super::Initialize_AnyThread(Context);

	PoseHistory.Initialize_AnyThread(PoseCount, SamplingInterval);

	FMemMark Mark(FMemStack::Get());
	UE::PoseSearch::FAIPComponentSpacePoseProvider ComponentSpacePoseProvider(Context.AnimInstanceProxy);
	if (ComponentSpacePoseProvider.GetSkeletonAsset())
	{
		PoseHistory.EvaluateComponentSpace_AnyThread(0.f, ComponentSpacePoseProvider, bStoreScales,
			RootBoneRecoveryTime, RootBoneTranslationRecoveryRatio, RootBoneRotationRecoveryRatio, true, true,
			GetRequiredBones(Context.AnimInstanceProxy), FBlendedCurve(), MakeConstArrayView(CollectedCurves));
	}
}

TArray<FBoneIndexType> FAnimNode_PoseSearchHistoryCollector_Base::GetRequiredBones(const FAnimInstanceProxy* AnimInstanceProxy) const
{
	check(AnimInstanceProxy);

	TArray<FBoneIndexType> RequiredBones;
	if (!CollectedBones.IsEmpty())
	{
		if (const USkeletalMeshComponent* SkeletalMeshComponent = AnimInstanceProxy->GetSkelMeshComponent())
		{
			if (const USkinnedAsset* SkinnedAsset = SkeletalMeshComponent->GetSkinnedAsset())
			{
				if (const USkeleton* Skeleton = SkinnedAsset->GetSkeleton())
				{
					RequiredBones.Reserve(CollectedBones.Num());
					for (const FBoneReference& BoneReference : CollectedBones)
					{
						FBoneReference BoneReferenceCopy = BoneReference;
						if (BoneReferenceCopy.Initialize(Skeleton))
						{
							RequiredBones.AddUnique(BoneReferenceCopy.BoneIndex);
						}
					}
				}
			}
		}
	}

	return RequiredBones;
}

void FAnimNode_PoseSearchHistoryCollector_Base::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread);
	check(Context.AnimInstanceProxy);

	Super::CacheBones_AnyThread(Context);

	bCacheBones = true;
}

void FAnimNode_PoseSearchHistoryCollector_Base::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	using namespace UE::PoseSearch;

	check(Context.AnimInstanceProxy);
	CheckInteractionThreadSafety(Context.AnimInstanceProxy->GetAnimInstanceObject());

	GetEvaluateGraphExposedInputs().Execute(Context);
	
	if (bGenerateTrajectory)
	{
		GenerateTrajectory(Context.AnimInstanceProxy->GetAnimInstanceObject(), Context.GetDeltaTime());
	}
	else
	{
		PoseHistory.SetTrajectory(Trajectory, TrajectorySpeedMultiplier);
	}

	bIsTrajectoryGeneratedBeforePreUpdate = false;
	UpdateCounter.SynchronizeWith(Context.AnimInstanceProxy->GetUpdateCounter());
}

void FAnimNode_PoseSearchHistoryCollector_Base::GenerateTrajectory(const UObject* AnimContext, float DeltaTime)
{
	if (bGenerateTrajectory && !bIsTrajectoryGeneratedBeforePreUpdate)
	{
		FPoseSearchTrajectoryData::FSampling TrajectoryDataSampling;
		TrajectoryDataSampling.NumHistorySamples = FMath::Max(PoseCount, TrajectoryHistoryCount);
		TrajectoryDataSampling.SecondsPerHistorySample = SamplingInterval;
		TrajectoryDataSampling.NumPredictionSamples = TrajectoryPredictionCount;
		TrajectoryDataSampling.SecondsPerPredictionSample = PredictionSamplingInterval;

		PoseHistory.GenerateTrajectory(AnimContext, DeltaTime, TrajectoryData, TrajectoryDataSampling);

		bIsTrajectoryGeneratedBeforePreUpdate = true;
	}
}
/////////////////////////////////////////////////////
// FAnimNode_PoseSearchHistoryCollector

void FAnimNode_PoseSearchHistoryCollector::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread);
	Super::Initialize_AnyThread(Context);
	Source.Initialize(Context);
}

void FAnimNode_PoseSearchHistoryCollector::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread)
	Super::CacheBones_AnyThread(Context);
	Source.CacheBones(Context);
}

void FAnimNode_PoseSearchHistoryCollector::Evaluate_AnyThread(FPoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Evaluate_AnyThread);
	ANIM_MT_SCOPE_CYCLE_COUNTER_VERBOSE(PoseSearchHistoryCollector, !IsInGameThread());

	using namespace UE::PoseSearch;

	Super::Evaluate_AnyThread(Output);
	Source.Evaluate(Output);

	check(Output.AnimInstanceProxy);
	CheckInteractionThreadSafety(Output.AnimInstanceProxy->GetAnimInstanceObject());

	const bool bNeedsReset = bResetOnBecomingRelevant && UpdateCounter.HasEverBeenUpdated() && !UpdateCounter.WasSynchronizedCounter(Output.AnimInstanceProxy->GetUpdateCounter());

	FCSPose<FCompactPose> ComponentSpacePose;
	ComponentSpacePose.InitPose(Output.Pose);

	TArray<FBoneIndexType> RequiredBones;
	if (bCacheBones)
	{
		// array of skeleton bone indexes (encoded as FBoneIndexType)
		RequiredBones = GetRequiredBones(Output.AnimInstanceProxy);
	}

	UE::PoseSearch::FComponentSpacePoseProvider ComponentSpacePoseProvider(ComponentSpacePose);
	PoseHistory.EvaluateComponentSpace_AnyThread(Output.AnimInstanceProxy->GetDeltaSeconds(), ComponentSpacePoseProvider, bStoreScales,
		RootBoneRecoveryTime, RootBoneTranslationRecoveryRatio, RootBoneRotationRecoveryRatio, bNeedsReset, bCacheBones, 
		RequiredBones, Output.Curve, MakeConstArrayView(CollectedCurves));

	bCacheBones = false;

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	FColor Color;
#if WITH_EDITORONLY_DATA
	Color = DebugColor.ToFColor(true);
#else // WITH_EDITORONLY_DATA
	Color = FLinearColor::Red.ToFColor(true);
#endif // WITH_EDITORONLY_DATA
	PoseHistory.DebugDraw(*Output.AnimInstanceProxy, Color);
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
}

void FAnimNode_PoseSearchHistoryCollector::GatherDebugData(FNodeDebugData& DebugData)
{
	Super::GatherDebugData(DebugData);
	Source.GatherDebugData(DebugData);
}

/////////////////////////////////////////////////////
// FAnimNode_PoseSearchComponentSpaceHistoryCollector

void FAnimNode_PoseSearchComponentSpaceHistoryCollector::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Initialize_AnyThread);
	Super::Initialize_AnyThread(Context);
	Source.Initialize(Context);
}

void FAnimNode_PoseSearchComponentSpaceHistoryCollector::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(CacheBones_AnyThread)
	Super::CacheBones_AnyThread(Context);
	Source.CacheBones(Context);
}

void FAnimNode_PoseSearchComponentSpaceHistoryCollector::EvaluateComponentSpace_AnyThread(FComponentSpacePoseContext& Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(EvaluateComponentSpace_AnyThread);
	ANIM_MT_SCOPE_CYCLE_COUNTER_VERBOSE(PoseSearchComponentSpaceHistoryCollector, !IsInGameThread());

	using namespace UE::PoseSearch;

	Super::EvaluateComponentSpace_AnyThread(Output);
	Source.EvaluateComponentSpace(Output);

	check(Output.AnimInstanceProxy);
	CheckInteractionThreadSafety(Output.AnimInstanceProxy->GetAnimInstanceObject());

	const bool bNeedsReset = bResetOnBecomingRelevant && UpdateCounter.HasEverBeenUpdated() && !UpdateCounter.WasSynchronizedCounter(Output.AnimInstanceProxy->GetUpdateCounter());

	TArray<FBoneIndexType> RequiredBones;
	if (bCacheBones)
	{
		// array of skeleton bone indexes (encoded as FBoneIndexType)
		RequiredBones = GetRequiredBones(Output.AnimInstanceProxy);
	}

	UE::PoseSearch::FComponentSpacePoseProvider ComponentSpacePoseProvider(Output.Pose);
	PoseHistory.EvaluateComponentSpace_AnyThread(Output.AnimInstanceProxy->GetDeltaSeconds(), ComponentSpacePoseProvider, bStoreScales, 
		RootBoneRecoveryTime, RootBoneTranslationRecoveryRatio, RootBoneRotationRecoveryRatio, bNeedsReset, bCacheBones,
		RequiredBones, Output.Curve, MakeConstArrayView(CollectedCurves));
	
	bCacheBones = false;

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	FColor Color;
#if WITH_EDITORONLY_DATA
	Color = DebugColor.ToFColor(true);
#else // WITH_EDITORONLY_DATA
	Color = FLinearColor::Red.ToFColor(true);
#endif // WITH_EDITORONLY_DATA
	PoseHistory.DebugDraw(*Output.AnimInstanceProxy, Color);
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
}

void FAnimNode_PoseSearchHistoryCollector::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread);

	Super::Update_AnyThread(Context);
	UE::Anim::TScopedGraphMessage<UE::PoseSearch::FPoseHistoryProvider> ScopedMessage(Context, this);
	Source.Update(Context);
}

void FAnimNode_PoseSearchComponentSpaceHistoryCollector::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_ANIMNODE(Update_AnyThread);

	Super::Update_AnyThread(Context);
	UE::Anim::TScopedGraphMessage<UE::PoseSearch::FPoseHistoryProvider> ScopedMessage(Context, this);
	Source.Update(Context);
}

void FAnimNode_PoseSearchComponentSpaceHistoryCollector::GatherDebugData(FNodeDebugData& DebugData)
{
	Super::GatherDebugData(DebugData);
	Source.GatherDebugData(DebugData);
}

#undef LOCTEXT_NAMESPACE
