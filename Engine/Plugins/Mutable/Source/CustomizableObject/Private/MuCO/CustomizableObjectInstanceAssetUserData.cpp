// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCO/CustomizableObjectInstanceAssetUserData.h"

#if WITH_EDITOR
#include "Logging/MessageLog.h"
#endif


const FGameplayTagContainer& UCustomizableObjectInstanceUserData::GetAnimationGameplayTags() const
{
	return AnimationGameplayTag;
}


void UCustomizableObjectInstanceUserData::SetAnimationGameplayTags(const FGameplayTagContainer& InstanceTags)
{
	AnimationGameplayTag = InstanceTags;
}

