// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/AnimNode_MotionMatchingInteraction.h"
#include "Animation/AnimInertializationSyncScope.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimRootMotionProvider.h"
#include "HAL/IConsoleManager.h"
#include "PoseSearch/PoseSearchAnimNotifies.h"
#include "PoseSearch/PoseSearchInteractionAsset.h"
#include "PoseSearch/PoseSearchInteractionIsland.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "PoseSearch/PoseHistoryProvider.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::PoseSearch
{
	// Taken from https://theorangeduck.com/page/spring-roll-call#implicitspringdamper
	static float DamperImplicit(float Halflife, float DeltaTime, float Epsilon = 1e-8f)
	{
		// Halflife values very close to 0 approach infinity, and result in big motion spikes when Halflife < DeltaTime
		// This is a hack, and adds some degree of frame-rate dependency, but it holds up even at lower frame-rates.
		Halflife = FMath::Max(Halflife, DeltaTime);
		return FMath::Clamp((1.0f - FMath::InvExpApprox((0.69314718056f * DeltaTime) / (Halflife + Epsilon))), 0.0f, 1.0f);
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

		check(Context.AnimInstanceProxy);
		CurrentResult = UPoseSearchInteractionLibrary::MotionMatchInteraction(Availabilities, Context.AnimInstanceProxy->GetAnimInstanceObject(), ContinuingProperties, PoseHistoryProvider->GetHistoryCollector(), bValidateResultAgainstAvailabilities);

		UAnimationAsset* RoledAnimAsset = nullptr;
		if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(CurrentResult.SelectedAnimation))
		{
			RoledAnimAsset = MultiAnimAsset->GetAnimationAsset(CurrentResult.Role);
		}
		else if (UAnimationAsset* SingleAnimAsset = Cast<UAnimationAsset>(CurrentResult.SelectedAnimation))
		{
			RoledAnimAsset = SingleAnimAsset;
		}

		if (RoledAnimAsset)
		{
			if (AnimPlayers.IsEmpty() || !CurrentResult.bIsContinuingPoseSearch)
			{
				const FPoseSearchRoledSkeleton* RoledSkeleton = CurrentResult.SelectedDatabase->Schema->GetRoledSkeleton(CurrentResult.Role);
				check(RoledSkeleton);

				BlendTo(Context, RoledAnimAsset, CurrentResult.SelectedTime, CurrentResult.bLoop, CurrentResult.bIsMirrored, RoledSkeleton->MirrorDataTable.Get(),
					BlendTime, BlendProfile, BlendOption, bUseInertialBlend, CurrentResult.BlendParameters, CurrentResult.WantedPlayRate);

				bBlendToExecuted = true;
			}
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

	// bypassing FAnimNode_BlendStack::UpdateAssetPlayer, since we overridden its behaviour
	FAnimNode_BlendStack_Standalone::UpdateAssetPlayer(Context);
}

void FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread(FPoseContext& Output)
{
	using namespace UE::PoseSearch;

	check(Output.AnimInstanceProxy);

	Super::Evaluate_AnyThread(Output);

	// calculating the animation time we want the full alignment transforms from
	const float AccumulatedTime = GetAccumulatedTime();
				
	// warping alignment times in seconds
	float WarpingAlignmentExtractionTime = AccumulatedTime;

	const UE::Anim::IAnimRootMotionProvider* RootMotionProvider = UE::Anim::IAnimRootMotionProvider::Get();

	if (!RootMotionProvider)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("FAnimNode_MotionMatchingInteraction::Evaluate_AnyThread couldn't find the IAnimRootMotionProvider"));
	}
	else if (WarpingTranslationRatio <= UE_KINDA_SMALL_NUMBER && WarpingRotationRatio <= UE_KINDA_SMALL_NUMBER)
	{
		// nothing to warp about...
	}
	else if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(CurrentResult.SelectedAnimation))
	{
		const FInteractionSearchContext InteractionSearchContext = UPoseSearchInteractionLibrary::FindSearchContext_AnyThread(Output.AnimInstanceProxy->GetAnimInstanceObject());
		if (InteractionSearchContext.IsValid())
		{
			if (bUsePoseSearchWarpingNotifyStates)
			{
				// using UAnimNotifyState_PoseSearchWarping to change the WarpingAlignmentExtractionTime (time we sample the full alignment transforms at)
				if (const UAnimationAsset* AnimationAsset = MultiAnimAsset->GetAnimationAsset(CurrentResult.Role))
				{
					const FAnimationAssetSampler SequenceBaseSampler(AnimationAsset, FTransform::Identity, CurrentResult.BlendParameters, FAnimationAssetSampler::DefaultRootTransformSamplingRate, false);
					for (const FAnimNotifyEvent& NotifyEvent : SequenceBaseSampler.GetAllAnimNotifyEvents())
					{
						if (NotifyEvent.NotifyStateClass->GetClass()->IsChildOf<UAnimNotifyState_PoseSearchWarping>())
						{
							const UAnimNotifyState_PoseSearchWarping* NotifyStatePoseSearchWarping = Cast<UAnimNotifyState_PoseSearchWarping>(NotifyEvent.NotifyStateClass);
							check(NotifyStatePoseSearchWarping);

							WarpingAlignmentExtractionTime = FMath::Max(NotifyEvent.GetTime(), AccumulatedTime);
							break;
						}
					}
				}
			}

			int32 CurrentResultRoleIndex = INDEX_NONE;
			for (int32 MultiAnimAssetRoleIndex = 0; MultiAnimAssetRoleIndex < MultiAnimAsset->GetNumRoles(); ++MultiAnimAssetRoleIndex)
			{
				if (MultiAnimAsset->GetRole(MultiAnimAssetRoleIndex) == CurrentResult.Role)
				{
					CurrentResultRoleIndex = MultiAnimAssetRoleIndex;
					break;
				}
			}

			check(InteractionSearchContext.CheckForConsistency());

			TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> ActorTransforms;
			ActorTransforms.SetNum(MultiAnimAsset->GetNumRoles());
			// @todo: predicting ActorTransforms TimeToFullAlignment in the future! Maybe by using the trajectories..
			if (CurrentResultRoleIndex != INDEX_NONE && InteractionSearchContext.GetActorTransforms(ActorTransforms, MultiAnimAsset))
			{
				// calculating the world space warp tranform to have the character in its "original" no reference frame (where no warping associated to MultiAnimAsset is impacting its transform)
				FTransform RootMotionTransform;
				RootMotionProvider->ExtractRootMotion(Output.CustomAttributes, RootMotionTransform);
				// NoTe that ActorTransforms[CurrentResultRoleIndex] is Output.AnimInstanceProxy->GetSkelMeshComponent()->GetComponentTransform();
				const FTransform AlignmentTransformNoWarpAdjustment = RootMotionTransform * ActorTransforms[CurrentResultRoleIndex];
					
				// calculating the world space warp tranform to have the character fully aligned to what MultiAnimAsset wants
				TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> FullAlignedActorRootBoneTransforms;
				FullAlignedActorRootBoneTransforms.SetNum(MultiAnimAsset->GetNumRoles());
				MultiAnimAsset->CalculateWarpTransforms(WarpingAlignmentExtractionTime, ActorTransforms, FullAlignedActorRootBoneTransforms);
				const FTransform AlignmentTransformFullWarpAdjustment = FullAlignedActorRootBoneTransforms[CurrentResultRoleIndex];
					
				// @todo: compensating AlignmentTransformFullWarpAdjustment by the delta time between AccumulatedTime and WarpingAlignmentExtractionTime?				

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

					UObject* LogOwner = Output.AnimInstanceProxy->GetAnimInstanceObject();
					const FTransform WorldWarpRootMotionTransform = WarpRootMotionTransform * RootBoneTransform;
					UE_VLOG_ARROW(LogOwner, LogName, Display, WorldWarpRootMotionTransform.GetLocation(), WorldWarpRootMotionTransform.GetLocation() + WorldWarpRootMotionTransform.GetRotation().GetForwardVector() * 100, FColor::Green, TEXT(""));
					UE_VLOG_ARROW(LogOwner, LogName, Display, AlignmentTransform.GetLocation(), AlignmentTransform.GetLocation() + AlignmentTransform.GetRotation().GetForwardVector() * 100, FColor::Blue, TEXT(""));
					UE_VLOG_ARROW(LogOwner, LogName, Display, RootBoneTransform.GetLocation(), RootBoneTransform.GetLocation() + RootBoneTransform.GetRotation().GetForwardVector() * 100, FColor::Orange, TEXT(""));
				}
#endif
				RootMotionProvider->OverrideRootMotion(WarpRootMotionTransform, Output.CustomAttributes);
			}
		}
	}
}
