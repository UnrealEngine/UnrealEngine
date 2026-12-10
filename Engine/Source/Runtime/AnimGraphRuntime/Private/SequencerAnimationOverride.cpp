// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
