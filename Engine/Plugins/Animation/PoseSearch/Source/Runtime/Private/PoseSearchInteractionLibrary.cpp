// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "Animation/AnimMontage.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchInteractionSubsystem.h"
#include "PoseSearch/PoseSearchInteractionUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PoseSearchInteractionLibrary)

FPoseSearchBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction_Pure(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities)
{
	FPoseSearchBlueprintResult Result;
	MotionMatchInteraction(Result, Availabilities, AnimContext, PoseHistoryName, nullptr, bValidateResultAgainstAvailabilities);
	return Result;
}

FPoseSearchBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities)
{
	FPoseSearchBlueprintResult Result;
	MotionMatchInteraction(Result, Availabilities, AnimContext, PoseHistoryName, nullptr, bValidateResultAgainstAvailabilities);
	return Result;
}

void UPoseSearchInteractionLibrary::MotionMatchInteraction(FPoseSearchBlueprintResult& Result, const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory, bool bValidateResultAgainstAvailabilities)
{
	if (UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext))
	{
		InteractionSubsystem->Query_AnyThread(Availabilities, AnimContext, Result, PoseHistoryName, PoseHistory, bValidateResultAgainstAvailabilities);
	}
	else
	{
		Result = FPoseSearchBlueprintResult();
	}
}

bool UPoseSearchInteractionLibrary::MotionMatchInteraction(FPoseSearchBlueprintResult& InOutResult, const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FName PoseHistoryName, const UE::PoseSearch::IPoseHistory* PoseHistory, bool bValidateResultAgainstAvailabilities, bool bKeepInteractionAlive, float BlendTime)
{
	using namespace UE::PoseSearch;
	
	bool bIsInteraction = false;
	if (!Availabilities.IsEmpty())
	{
		CheckInteractionThreadSafety(AnimContext);

		FPoseSearchBlueprintResult SearchResult;
		UPoseSearchInteractionLibrary::MotionMatchInteraction(SearchResult, Availabilities, AnimContext, PoseHistoryName, PoseHistory, bValidateResultAgainstAvailabilities);
		check(SearchResult.ActorRootTransforms.Num() == SearchResult.ActorRootBoneTransforms.Num());

		if (SearchResult.SelectedAnim)
		{
			bIsInteraction = true;
			InOutResult = SearchResult;
		}
	}

	// performing the regular single character motion matching search in case there's no MM interaction
	if (!bIsInteraction)
	{
		if (!InOutResult.bIsInteraction)
		{
			// do nothing
		}
		else if (bKeepInteractionAlive)
		{
			// checking if the kept alive interaction has reached the end of animation
			if (!InOutResult.SelectedDatabase || INDEX_NONE == InOutResult.SelectedDatabase->GetPoseIndex(InOutResult.SelectedAnim.Get(), InOutResult.SelectedTime, InOutResult.bIsMirrored, InOutResult.BlendParameters))
			{
				InOutResult = FPoseSearchBlueprintResult();
			}
			else
			{
				// letting the interaction animation run until its length minus blend time
				// (to avoid having to blend from a frozen animation that reached its end for the entire duration of the blend)
				const UAnimationAsset* AnimationAssetForRole = InOutResult.GetAnimationAssetForRole();
				if (!AnimationAssetForRole || InOutResult.SelectedTime >= (AnimationAssetForRole->GetPlayLength() - BlendTime))
				{
					InOutResult = FPoseSearchBlueprintResult();
				}
				else
				{
					// we're keeping alive only the animation part of the search result
					InOutResult.ActorRootTransforms.Reset();
					InOutResult.ActorRootBoneTransforms.Reset();
					InOutResult.AnimContexts.Reset();
				}
			}
		}
		else
		{
			InOutResult = FPoseSearchBlueprintResult();
		}
	}

	return bIsInteraction;
}

void UPoseSearchInteractionLibrary::CalculateFullAlignedTransforms(const FPoseSearchBlueprintResult& Result, float TimeOffset, bool bWarpUsingRootBone, TArray<FTransform>& OutFullAlignedTransforms)
{
	if (!Result.AnimContexts.IsEmpty() && Result.SelectedAnim && Result.SelectedAnim->IsA<UMultiAnimAsset>())
	{
		OutFullAlignedTransforms.SetNum(Result.AnimContexts.Num());
		UE::PoseSearch::CalculateFullAlignedTransforms(Result, Result.SelectedTime, TimeOffset, bWarpUsingRootBone, OutFullAlignedTransforms);
	}
	else
	{
		UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionLibrary::CalculateFullAlignedTransforms failed!"));
		OutFullAlignedTransforms.Reset();
	}
}

void UPoseSearchInteractionLibrary::CalculateFullAlignedTransform(const FPoseSearchBlueprintResult& Result, float TimeOffset, bool bWarpUsingRootBone, FTransform& OutFullAlignedTransform)
{
	if (Result.AnimContexts.IsValidIndex(Result.RoleIndex) && Result.SelectedAnim && Result.SelectedAnim->IsA<UMultiAnimAsset>())
	{
		TArray<FTransform, TInlineAllocator<UE::PoseSearch::PreallocatedRolesNum>> FullAlignedTransforms;
		FullAlignedTransforms.SetNum(Result.AnimContexts.Num());
		UE::PoseSearch::CalculateFullAlignedTransforms(Result, Result.SelectedTime, TimeOffset, bWarpUsingRootBone, FullAlignedTransforms);
		OutFullAlignedTransform = FullAlignedTransforms[Result.RoleIndex];
	}
	else
	{
		UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionLibrary::CalculateFullAlignedTransform failed!"));
		OutFullAlignedTransform.SetIdentity();
	}
}

void UPoseSearchInteractionLibrary::CalculateNoAlignedTransform(const FPoseSearchBlueprintResult& Result, float TimeOffset, bool bWarpUsingRootBone, FTransform& OutNoAlignedTransform)
{
	using namespace UE::PoseSearch;

	if (!Result.ActorRootTransforms.IsValidIndex(Result.RoleIndex))
	{
		UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionLibrary::CalculateNoAlignedTransform failed!"));
		OutNoAlignedTransform.SetIdentity();
		return;
	}

	const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(Result.SelectedAnim);
	if (!MultiAnimAsset)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionLibrary::CalculateNoAlignedTransform failed!"));
		OutNoAlignedTransform.SetIdentity();
		return;
	}

	const UAnimationAsset* AnimationAsset = MultiAnimAsset->GetAnimationAsset(Result.Role);
	if (!AnimationAsset)
	{
		UE_LOG(LogPoseSearch, Error, TEXT("UPoseSearchInteractionLibrary::CalculateNoAlignedTransform failed!"));
		OutNoAlignedTransform.SetIdentity();
		return;
	}

	check(Result.ActorRootBoneTransforms.Num() == Result.ActorRootTransforms.Num());

	const FAnimationAssetSampler Sampler(AnimationAsset, FTransform::Identity, Result.BlendParameters);
	const FTransform SelectedTimeRootTransform = Sampler.ExtractRootTransform(Result.SelectedTime);
	const FTransform OffsettedTimeRootTransform = Sampler.ExtractRootTransform(Result.SelectedTime + TimeOffset);

	const FTransform DeltaRootTransform = OffsettedTimeRootTransform.GetRelativeTransform(SelectedTimeRootTransform);
	const FTransform ActorRootTransform = bWarpUsingRootBone ? Result.ActorRootBoneTransforms[Result.RoleIndex] * Result.ActorRootTransforms[Result.RoleIndex] : Result.ActorRootTransforms[Result.RoleIndex];

	OutNoAlignedTransform = DeltaRootTransform * ActorRootTransform;
}

FPoseSearchContinuingProperties UPoseSearchInteractionLibrary::GetMontageContinuingProperties(UAnimInstance* AnimInstance)
{
	FPoseSearchContinuingProperties ContinuingProperties;
	if (const FAnimMontageInstance* AnimMontageInstance = AnimInstance->GetActiveMontageInstance())
	{
		ContinuingProperties.PlayingAsset = AnimMontageInstance->Montage;
		ContinuingProperties.PlayingAssetAccumulatedTime = AnimMontageInstance->DeltaTimeRecord.GetPrevious();
	}
	return ContinuingProperties;
}

void UPoseSearchInteractionLibrary::GetMotionMatchInteractionConstraint(const UObject* AnimContext, FName SocketName, float& OutDesiredReach, FTransform& OutTransform, bool& OutIsValid, bool bCompareOwningActors)
{
	if (UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext))
	{
		OutIsValid = InteractionSubsystem->GetConstraint(AnimContext, SocketName, OutDesiredReach, OutTransform, bCompareOwningActors);
	}
	else
	{
		OutDesiredReach = 0.f;
		OutTransform = FTransform::Identity;
		OutIsValid = false;
	}
}