// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintMovementModifierLogic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlueprintMovementModifierLogic)

void UBlueprintMovementModifierLogic::GetGameplayTags(const FMovementModifierInstancedData& InstanceData, FGameplayTagContainer& InOutTags) const
{
	InOutTags.AppendTags(GameplayTags);
}
