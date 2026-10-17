// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerAnimationOverride.h"
#include "Components/SkeletalMeshComponent.h"

TScriptInterface<ISequencerAnimationOverride> ISequencerAnimationOverride::GetSequencerAnimOverride(USkeletalMeshComponent* SkeletalMeshComponent)
{
	if (TSubclassOf<UAnimInstance> AnimInstanceClass = SkeletalMeshComponent->GetAnimClass())
	{
		if (UAnimInstance* AnimInstance = AnimInstanceClass->GetDefaultObject<UAnimInstance>())
		{
			if (AnimInstance->Implements<USequencerAnimationOverride>())
			{
				TScriptInterface<ISequencerAnimationOverride> AnimOverride = AnimInstance;
				if (AnimOverride.GetObject())
				{
					return AnimOverride;
				}
			}
		}
	}
	return nullptr;
}
