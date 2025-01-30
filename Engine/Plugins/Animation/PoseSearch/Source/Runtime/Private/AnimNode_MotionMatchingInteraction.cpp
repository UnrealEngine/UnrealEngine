// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/AnimNode_MotionMatchingInteraction.h"
#include "Animation/AnimInertializationSyncScope.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimRootMotionProvider.h"
#include "HAL/IConsoleManager.h"
#include "PoseSearch/PoseHistoryProvider.h"
#include "PoseSearch/PoseSearchAnimNotifies.h"
#include "PoseSearch/PoseSearchAssetSamplerLibrary.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchInteractionAsset.h"
#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchMirrorDataCache.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::PoseSearch
{

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
static bool GVarAnimNodeMotionMatchingInteractionDrawFullAlignedPose = false;
static FAutoConsoleVariableRef CVarAnimNodeMotionMatchingInteractionDrawFullAlignedPose(TEXT("a.AnimNode.MotionMatchingInteraction.DrawFullAlignedPose"), GVarAnimNodeMotionMatchingInteractionDrawFullAlignedPose, TEXT("Draw Full Aligned Pose"));
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG

// Taken from https://theorangeduck.com/page/spring-roll-call#implicitspringdamper
static float DamperImplicit(float Halflife, float DeltaTime, float Epsilon = 1e-8f)
{
	// Halflife values very close to 0 approach infinity, and result in big motion spikes when Halflife < DeltaTime
	// This is a hack, and adds some degree of frame-rate dependency, but it holds up even at lower frame-rates.
	Halflife = FMath::Max(Halflife, DeltaTime);
	return FMath::Clamp((1.0f - FMath::InvExpApprox((0.69314718056f * DeltaTime) / (Halflife + Epsilon))), 0.0f, 1.0f);
}

static FRoleToIndex MakeRoleToIndex(const UMultiAnimAsset* MultiAnimAsset)
{
	check(MultiAnimAsset);
	const int32 NumRoles = MultiAnimAsset->GetNumRoles();

	FRoleToIndex RoleToIndex;
	RoleToIndex.Reserve(NumRoles);
	for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
	{
		RoleToIndex.Add(MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex)) = MultiAnimAssetRoleIndex;
	}
	return RoleToIndex;
}

typedef TArray<bool, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> FRelevantRoleIndexes;
static FRelevantRoleIndexes GetRelevantRoleIndexes(const UMultiAnimAsset* MultiAnimAsset, const UPoseSearchSchema* Schema)
{
	check(Schema && MultiAnimAsset);

	const FRoleToIndex RoleToIndex = MakeRoleToIndex(MultiAnimAsset);
	const int32 NumRoles = MultiAnimAsset->GetNumRoles();

	FRelevantRoleIndexes RelevantRoleIndexes;
	RelevantRoleIndexes.SetNum(NumRoles);
	for (const FPoseSearchRoledSkeleton& RoledSkeleton : Schema->GetRoledSkeletons())
	{
		RelevantRoleIndexes[RoleToIndex[RoledSkeleton.Role]] = true;
	}
	return RelevantRoleIndexes;
}

} // UE::PoseSearch

void FAnimNode_MotionMatchingInteraction::Reset()
{
	Super::Reset();
	CurrentResult = FPoseSearchInteractionBlueprintResult();
	CachedDeltaTime = 0.f;
}

bool FAnimNode_MotionMatchingInteraction::NeedsReset(const FAnimationUpdateContext& Context) const
{
	const bool bNeedsReset =
		bResetOnBecomingRelevant &&
		UpdateCounter.HasEverBeenUpdated() &&
		!UpdateCounter.WasSynchronizedCounter(Context.AnimInstanceProxy->GetUpdateCounter());
	return bNeedsReset;
}

void FAnimNode_MotionMatchingInteraction::UpdateAssetPlayer(const FAnimationUpdateContext& Context)
{
	using namespace UE::PoseSearch;

	check(Context.AnimInstanceProxy);
	CheckInteractionThreadSafety(Context.AnimInstanceProxy->GetAnimInstanceObject());

	if (NeedsReset(Context))
	{
		Reset();
	}

	UpdateCounter.SynchronizeWith(Context.AnimInstanceProxy->GetUpdateCounter());
	CachedDeltaTime = Context.GetDeltaTime();

	GetEvaluateGraphExposedInputs().Execute(Context);

	bool bBlendToExecuted = false;
	const float DeltaTime = Context.GetDeltaTime();
	if (FPoseHistoryProvider* PoseHistoryProvider = Context.GetMessage<FPoseHistoryProvider>())
	{
		// we're NOT providing the UMultiAnimAsset here, relying on the interaction subsystem to resolve the ContinuingProperties properly
		FPoseSearchContinuingProperties ContinuingProperties;
		ContinuingProperties.PlayingAsset = CurrentResult.SelectedAnimation; // GetAnimAsset();
		ContinuingProperties.PlayingAssetAccumulatedTime = GetAccumulatedTime();

		CurrentResult = UPoseSearchInteractionLibrary::MotionMatchInteraction(Availabilities, Context.AnimInstanceProxy->GetAnimInstanceObject(), ContinuingProperties, &PoseHistoryProvider->GetPoseHistory(), bValidateResultAgainstAvailabilities);
		check(CurrentResult.ActorRootTransforms.Num() == CurrentResult.ActorRootBoneTransforms.Num());

		UAnimationAsset* RoledAnimAsset = nullptr;
		if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(CurrentResult.SelectedAnimation))
		{
			RoledAnimAsset = MultiAnimAsset->GetAnimationAsset(CurrentResult.Role);
		}
		else if (UAnimationAsset* SingleAnimAsset = Cast<UAnimationAsset>(CurrentResult.SelectedAnimation))
		{
			RoledAnimAsset = SingleAnimAsset;
		}

		if (RoledAnimAsset && (AnimPlayers.IsEmpty() || !CurrentResult.bIsContinuingPoseSearch))
		{
			const FPoseSearchRoledSkeleton* RoledSkeleton = CurrentResult.SelectedDatabase->Schema->GetRoledSkeleton(CurrentResult.Role);
			check(RoledSkeleton);

			BlendTo(Context, RoledAnimAsset, CurrentResult.SelectedTime, CurrentResult.bLoop, CurrentResult.bIsMirrored, RoledSkeleton->MirrorDataTable.Get(),
				BlendTime, BlendProfile, BlendOption, bUseInertialBlend, NAME_None, CurrentResult.BlendParameters, CurrentResult.WantedPlayRate);

			bBlendToExecuted = true;
		}
	}
	else
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Update_AnyThread couldn't find the FPoseHistoryProvider"));
	}

	const bool bDidBlendToRequestAnInertialBlend = bBlendToExecuted && bUseInertialBlend;
	UE::Anim::TOptionalScopedGraphMessage<UE::Anim::FAnimInertializationSyncScope> InertializationSync(bDidBlendToRequestAnInertialBlend, Context);
	
	UpdatePlayRate(CurrentResult.WantedPlayRate);
	UpdateBlendspaceParameters(BlendspaceUpdateMode, CurrentResult.BlendParameters);

#if ENABLE_ANIM_DEBUG
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimationChannel))
	{
		TRACE_ANIM_NODE_VALUE(Context, *FString("WarpingRotationRatio"), WarpingRotationRatio);
		TRACE_ANIM_NODE_VALUE(Context, *FString("WarpingTranslationRatio"), WarpingTranslationRatio);
	}
#endif // ENABLE_ANIM_DEBUG

	Super::UpdateAssetPlayer(Context);
}

void FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread(FPoseContext& Output)
{
	using namespace UE::PoseSearch;

	check(Output.AnimInstanceProxy);
	CheckInteractionThreadSafety(Output.AnimInstanceProxy->GetAnimInstanceObject());

	Super::Evaluate_AnyThread(Output);

	// calculating the animation time we want the full alignment transforms from
	const float AccumulatedTime = GetAccumulatedTime();
				
	// warping alignment times in seconds
	float WarpingAlignmentExtractionTime = AccumulatedTime;

	UAnimInstance* AnimInstance = Cast<UAnimInstance>(Output.AnimInstanceProxy->GetAnimInstanceObject());
	if (!AnimInstance)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread couldn't find the AnimInstance!?"));
		return;
	}

	const UE::Anim::IAnimRootMotionProvider* RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get();

	if (!RootMotionProvider)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread couldn't find the IAnimRootMotionProvider"));
		return;
	}

	const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(CurrentResult.SelectedAnimation);
	if (!MultiAnimAsset)
	{
		return;
	}

	const int32 NumRoles = MultiAnimAsset->GetNumRoles();
	if (CurrentResult.ActorRootTransforms.Num() != NumRoles)
	{
		// warping is supported only for UMultiAnimAsset(s)
		return;
	}

	int32 CurrentResultRoleIndex = INDEX_NONE;
	for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
	{
		if (MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex) == CurrentResult.Role)
		{
			CurrentResultRoleIndex = MultiAnimAssetRoleIndex;
			break;
		}
	}
	if (CurrentResultRoleIndex == INDEX_NONE)
	{
		return;
	}

	const UAnimationAsset* AnimationAsset = MultiAnimAsset->GetAnimationAsset(CurrentResult.Role);
	if (!AnimationAsset)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread MultiAnimAsset %s for Role %s is invalid!"), *GetNameSafe(MultiAnimAsset), *CurrentResult.Role.ToString());
		return;
	}

	FMemMark Mark(FMemStack::Get());

	// @todo: predicting ActorRootTransforms TimeToFullAlignment in the future! Maybe by using the trajectories..
	const TArrayView<FTransform> ActorRootTransforms = CurrentResult.ActorRootTransforms;
	const TArrayView<FTransform> ActorRootBoneTransforms = CurrentResult.ActorRootBoneTransforms;

	// NoTe: applying the previous frame historical root bone orientation to the ActorRootTransforms (array of ComponentTransform(s)), instead of applying the translation as well via
	// ActorRootBoneTransforms[i] * ActorRootTransforms[i], to get the ActorTransforms[i] where the animation wants it to be without being affected by OffsetRootBone trnaslations,
	// so we'll be able to warp into full aligment and blend back once the aligment is no longer required, ultimately converging back where the capsule is located 
	// (calculated below in AlignmentTransformNoWarpAdjustment, and adjusted by any RootMotionTransform)
	TArray<FTransform, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> ActorTransforms;
	ActorTransforms.SetNum(NumRoles);
	for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
	{
		ActorTransforms[MultiAnimAssetRoleIndex] = FTransform(
			ActorRootTransforms[MultiAnimAssetRoleIndex].GetRotation() * ActorRootBoneTransforms[MultiAnimAssetRoleIndex].GetRotation(),
			ActorRootTransforms[MultiAnimAssetRoleIndex].GetTranslation(),
			ActorRootTransforms[MultiAnimAssetRoleIndex].GetScale3D());
	}

	const FAnimationAssetSampler Sampler(AnimationAsset, FTransform::Identity, CurrentResult.BlendParameters, FAnimationAssetSampler::DefaultRootTransformSamplingRate, false);

	if (bUsePoseSearchWarpingNotifyStates)
	{
		// using UAnimNotifyState_PoseSearchWarping to change the WarpingAlignmentExtractionTime (time we sample the full alignment transforms at)
		for (const FAnimNotifyEvent& NotifyEvent : Sampler.GetAllAnimNotifyEvents())
		{
			if (NotifyEvent.NotifyStateClass && NotifyEvent.NotifyStateClass->GetClass()->IsChildOf<UAnimNotifyState_PoseSearchWarping>())
			{
				const UAnimNotifyState_PoseSearchWarping* NotifyStatePoseSearchWarping = Cast<UAnimNotifyState_PoseSearchWarping>(NotifyEvent.NotifyStateClass);
				check(NotifyStatePoseSearchWarping);

				WarpingAlignmentExtractionTime = FMath::Max(NotifyEvent.GetTime(), AccumulatedTime);
				break;
			}
		}
	}
	
	TSet<FName, DefaultKeyFuncs<FName>, TInlineSetAllocator<16, TMemStackSetAllocator<>>> GoalNames;
	if (bUsePoseSearchIKWindowNotifyStates)
	{
		FAnimNotifyContext PreAllocatedNotifyContext;
		Sampler.ExtractAnimNotifyStates(AccumulatedTime, PreAllocatedNotifyContext, [&GoalNames](const UAnimNotifyState* AnimNotifyState)
			{
				if (const UAnimNotifyState_PoseSearchIKWindow* PoseSearchIKWindow = Cast<const UAnimNotifyState_PoseSearchIKWindow>(AnimNotifyState))
				{
					for (FName GoalName : PoseSearchIKWindow->GoalNames)
					{
						GoalNames.Add(GoalName);
					}
				}
				// continue for other notify states
				return true;
			});
	}

	const bool bNeedCalculatingWarping = WarpingTranslationRatio > UE_KINDA_SMALL_NUMBER || WarpingRotationRatio > UE_KINDA_SMALL_NUMBER;
	if (!bNeedCalculatingWarping && GoalNames.IsEmpty())
	{
		// no warping nor IK necessary. we're done
		return;
	}

	// calculating the world space warp tranform to have the character in its "original" no reference frame (where no warping associated to MultiAnimAsset is impacting its transform)
	FTransform RootMotionTransform;
	RootMotionProvider->ExtractRootMotion(Output.CustomAttributes, RootMotionTransform);

	// NoTe that ActorRootTransforms[CurrentResultRoleIndex] is Output.AnimInstanceProxy->GetSkelMeshComponent()->GetComponentTransform();
	const FTransform AlignmentTransformNoWarpAdjustment = RootMotionTransform * ActorRootTransforms[CurrentResultRoleIndex];
					
	check(CurrentResult.SelectedDatabase != nullptr && CurrentResult.SelectedDatabase->Schema != nullptr);
	const FRelevantRoleIndexes RelevantRoleIndexes = GetRelevantRoleIndexes(MultiAnimAsset, CurrentResult.SelectedDatabase->Schema);

	TArray<const UMirrorDataTable*, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> MirrorDataTables;
	if (CurrentResult.bIsMirrored)
	{
		MirrorDataTables.SetNum(NumRoles);
		for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < NumRoles; ++MultiAnimAssetRoleIndex)
		{
			const FRole Role = MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex);
			const FPoseSearchRoledSkeleton* RoledSkeleton = CurrentResult.SelectedDatabase->Schema->GetRoledSkeleton(Role);
			check(RoledSkeleton);
			MirrorDataTables[MultiAnimAssetRoleIndex] = RoledSkeleton->MirrorDataTable;
		}
	}

	// calculating the world space warp tranform to have the character fully aligned to what MultiAnimAsset wants.
	// using ActorTransforms instead of ActorRootTransforms, since we want the previous frame root bone offset rotation to be embedded into the calculation
	TArray<FTransform, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> FullAlignedActorRootBoneTransformsAtExtractionTime;
	FullAlignedActorRootBoneTransformsAtExtractionTime.SetNum(NumRoles);
	MultiAnimAsset->CalculateWarpTransforms(WarpingAlignmentExtractionTime, ActorTransforms, FullAlignedActorRootBoneTransformsAtExtractionTime, MirrorDataTables, RelevantRoleIndexes);
	const FTransform AlignmentTransformFullWarpAdjustment = FullAlignedActorRootBoneTransformsAtExtractionTime[CurrentResultRoleIndex];
					
	// @todo: compensating AlignmentTransformFullWarpAdjustment by the delta time between AccumulatedTime and WarpingAlignmentExtractionTime?				
	// @todo: optimize me! we can skip some math if (!bNeedCalculatingWarping)
	
	// calculating the world space blended warp aligment transform
	const FTransform AlignmentTransform(
		FMath::Lerp(AlignmentTransformNoWarpAdjustment.GetRotation(), AlignmentTransformFullWarpAdjustment.GetRotation(), WarpingRotationRatio),
		FMath::Lerp(AlignmentTransformNoWarpAdjustment.GetTranslation(), AlignmentTransformFullWarpAdjustment.GetTranslation(), WarpingTranslationRatio),
		FVector::OneVector);

	// calculating WarpRootMotionTransform as AlignmentTransform in root bone space
	const FTransform RootBoneTransform = Output.AnimInstanceProxy->GetSkelMeshComponent()->GetBoneTransform(RootBoneIndexType);
	FTransform WarpRootMotionTransform = AlignmentTransform.GetRelativeTransform(RootBoneTransform);
	check(WarpRootMotionTransform.IsRotationNormalized());

	// apply some damping to WarpRootMotionTransform in root bone space
	const float DampenWarpingTranslation = WarpingTranslationHalflife > 0.f ? DamperImplicit(WarpingTranslationHalflife, CachedDeltaTime) : 1.f;
	const float DampenWarpingRotation = WarpingRotationHalfLife > 0.f ? DamperImplicit(WarpingRotationHalfLife, CachedDeltaTime) : 1.f;
	WarpRootMotionTransform.SetTranslation(WarpRootMotionTransform.GetTranslation() * DampenWarpingTranslation);
	WarpRootMotionTransform.SetRotation(FQuat::Slerp(FQuat::Identity, WarpRootMotionTransform.GetRotation(), DampenWarpingRotation));

#if ENABLE_VISUAL_LOG
	if (FVisualLogger::IsRecording())
	{
		static const TCHAR* LogName = TEXT("MotionMatchingInteraction");

		const FTransform WorldWarpRootMotionTransform = WarpRootMotionTransform * RootBoneTransform;
		UE_VLOG_ARROW(AnimInstance, LogName, Display, WorldWarpRootMotionTransform.GetLocation(), WorldWarpRootMotionTransform.GetLocation() + WorldWarpRootMotionTransform.GetRotation().GetForwardVector() * 100, FColor::Green, TEXT(""));
		UE_VLOG_ARROW(AnimInstance, LogName, Display, AlignmentTransform.GetLocation(), AlignmentTransform.GetLocation() + AlignmentTransform.GetRotation().GetForwardVector() * 100, FColor::Blue, TEXT(""));
		UE_VLOG_ARROW(AnimInstance, LogName, Display, RootBoneTransform.GetLocation(), RootBoneTransform.GetLocation() + RootBoneTransform.GetRotation().GetForwardVector() * 100, FColor::Orange, TEXT(""));
	}
#endif
	RootMotionProvider->OverrideRootMotion(WarpRootMotionTransform, Output.CustomAttributes);

	if (GoalNames.IsEmpty())
	{
		return;
	}

	FTransform FullAlignedPoseRootTransform;
	if (FMath::IsNearlyEqual(WarpingAlignmentExtractionTime, AccumulatedTime))
	{
		FullAlignedPoseRootTransform = FullAlignedActorRootBoneTransformsAtExtractionTime[CurrentResultRoleIndex];
	}
	else
	{
		// if the we extracted the full alignment transforms NOT at AccumulatedTime (usually to make aligment calculation more stable - closer to the interaction time)
		// we need to reextract them. This could happen only if users want to align the IK before aligning the character, things that I think should never happen, 
		// but just in case the code supports it
		// using ActorTransforms instead of ActorRootTransforms, since we want the previous frame root bone offset rotation to be embedded into the calculation
		TArray<FTransform, TInlineAllocator<PreallocatedRolesNum, TMemStackAllocator<>>> FullAlignedActorRootBoneTransformsAtAccumulatedTime;
		FullAlignedActorRootBoneTransformsAtAccumulatedTime.SetNum(NumRoles);
		MultiAnimAsset->CalculateWarpTransforms(AccumulatedTime, ActorTransforms, FullAlignedActorRootBoneTransformsAtAccumulatedTime, MirrorDataTables, RelevantRoleIndexes);
		FullAlignedPoseRootTransform = FullAlignedActorRootBoneTransformsAtAccumulatedTime[CurrentResultRoleIndex];
	}
								
	// solving the IK constraints for this character, knowing where its FullAlignedPose should be
	const FBoneContainer& BoneContainer = AnimInstance->GetRequiredBonesOnAnyThread();
	const USkeleton* Skeleton = BoneContainer.GetSkeletonAsset();
	check(Skeleton);

	FCompactPose FullAlignedPose;
	FullAlignedPose.SetBoneContainer(&BoneContainer);
	Sampler.ExtractPose(AccumulatedTime, FullAlignedPose);
	FCSPose<FCompactPose> ComponentSpaceFullAlignedPose;
	ComponentSpaceFullAlignedPose.InitPose(FullAlignedPose);

	FCSPose<FCompactPose> ComponentSpacePose;
	ComponentSpacePose.InitPose(Output.Pose);
	const FTransform WorldWarpRootMotionTransform = WarpRootMotionTransform * RootBoneTransform;

	for (FName GoalName : GoalNames)
	{
		FBoneReference BoneReference;
		BoneReference.BoneName = GoalName;
		BoneReference.Initialize(Skeleton);
		if (!BoneReference.HasValidSetup())
		{
			UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread invalid GoalName %s for Skeleton %s"), *GoalName.ToString(), *GetNameSafe(Skeleton));
		}
		else
		{
			const FCompactPoseBoneIndex CompactBoneIdx = BoneContainer.GetCompactPoseIndexFromSkeletonPoseIndex(FSkeletonPoseBoneIndex(BoneReference.BoneIndex));
			if (!CompactBoneIdx.IsValid())
			{
				UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread invalid CompactPoseBoneIndex for GoalName %s for Skeleton %s with BoneIndex %d"), *GoalName.ToString(), *GetNameSafe(Skeleton), BoneReference.BoneIndex);
			}
			else
			{
				const FTransform GoalWorldTransform = ComponentSpaceFullAlignedPose.GetComponentSpaceTransform(CompactBoneIdx) * FullAlignedPoseRootTransform;
				const FCompactPoseBoneIndex CompactParentBoneIdx = BoneContainer.GetParentBoneIndex(CompactBoneIdx);
				const FTransform WorldPoseParentBone = ComponentSpacePose.GetComponentSpaceTransform(CompactParentBoneIdx) * WorldWarpRootMotionTransform;
				const FTransform GoalLocalTransform = GoalWorldTransform.GetRelativeTransform(WorldPoseParentBone);
				Output.Pose[CompactBoneIdx] = GoalLocalTransform;
#if ENABLE_VISUAL_LOG
				if (FVisualLogger::IsRecording())
				{
					static const TCHAR* LogName = TEXT("MotionMatchingInteraction");
					UE_VLOG_ARROW(AnimInstance, LogName, Display, FullAlignedPoseRootTransform.GetLocation(), GoalWorldTransform.GetLocation(), FColor::Black, TEXT(""));
					UE_VLOG_ARROW(AnimInstance, LogName, Display, ActorRootTransforms[CurrentResultRoleIndex].GetLocation(), WorldPoseParentBone.GetLocation(), FColor::Red, TEXT(""));
					const FTransform WorldPoseBone = ComponentSpacePose.GetComponentSpaceTransform(CompactBoneIdx) * WorldWarpRootMotionTransform;
					UE_VLOG_ARROW(AnimInstance, LogName, Display, WorldPoseParentBone.GetLocation(), WorldPoseBone.GetLocation(), FColor::Green, TEXT(""));
				}
#endif
			}
		}
	}

#if ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG
	if (GVarAnimNodeMotionMatchingInteractionDrawFullAlignedPose)
	{
		UPoseSearchAssetSamplerLibrary::Draw(AnimInstance->GetWorld(), ComponentSpaceFullAlignedPose, FullAlignedPoseRootTransform);
	}
#endif // ENABLE_DRAW_DEBUG && ENABLE_ANIM_DEBUG

}
