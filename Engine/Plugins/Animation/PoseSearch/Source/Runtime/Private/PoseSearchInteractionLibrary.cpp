// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "Animation/AnimMontage.h"
#include "GameFramework/Pawn.h"
#include "PoseSearch/PoseSearchInteractionSubsystem.h"
#include "Engine/World.h"

FPoseSearchInteractionBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction_Pure(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FPoseSearchContinuingProperties ContinuingProperties, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities)
{
	FPoseSearchInteractionBlueprintResult Result;
	if (UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext))
	{
		InteractionSubsystem->Query_AnyThread(Availabilities, AnimContext, ContinuingProperties, Result, PoseHistoryName, nullptr, bValidateResultAgainstAvailabilities);
	}
	return Result;
}

FPoseSearchInteractionBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction(TArray<FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, FPoseSearchContinuingProperties ContinuingProperties, FName PoseHistoryName, bool bValidateResultAgainstAvailabilities)
{
	return MotionMatchInteraction_Pure(Availabilities, AnimContext, ContinuingProperties, PoseHistoryName, bValidateResultAgainstAvailabilities);
}

FPoseSearchInteractionBlueprintResult UPoseSearchInteractionLibrary::MotionMatchInteraction(const TArrayView<const FPoseSearchInteractionAvailability> Availabilities, const UObject* AnimContext, const FPoseSearchContinuingProperties& ContinuingProperties, const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector, bool bValidateResultAgainstAvailabilities)
{
	FPoseSearchInteractionBlueprintResult Result;
	if (UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimContext))
	{
		InteractionSubsystem->Query_AnyThread(Availabilities, AnimContext, ContinuingProperties, Result, FName(), HistoryCollector, bValidateResultAgainstAvailabilities);
	}
	return Result;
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

TArray<APawn*> UPoseSearchInteractionLibrary::GetInteractingPawns(APawn* Pawn)
{
	using namespace UE::PoseSearch;

	TArray<APawn*> InteractingPawns;
	if (const USkeletalMeshComponent* SkeletalMeshComponent = Pawn->GetComponentByClass<USkeletalMeshComponent>())
	{
		if (const UAnimInstance* AnimInstance = SkeletalMeshComponent->GetAnimInstance())
		{
			if (const UPoseSearchInteractionSubsystem* InteractionSubsystem = UPoseSearchInteractionSubsystem::GetSubsystem_AnyThread(AnimInstance))
			{
				for (const UObject* InteractingAnimContext : InteractionSubsystem->GetInteractingAnimContextsWith(AnimInstance))
				{
					check(InteractingAnimContext);
					if (const UAnimInstance* InteractingAnimInstance = Cast<UAnimInstance>(InteractingAnimContext))
					{
						if (APawn* InteractingPawn = Cast<APawn>(InteractingAnimInstance->GetOwningActor()))
						{
							InteractingPawns.Add(InteractingPawn);
						}
					}
					else
					{
						unimplemented();
					}
				}
			}
		}
	}
	return InteractingPawns;
}
