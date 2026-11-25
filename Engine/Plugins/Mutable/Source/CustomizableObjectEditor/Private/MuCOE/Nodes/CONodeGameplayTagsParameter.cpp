// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeGameplayTagsParameter.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeGameplayTagsParameter)


FName UCONodeGameplayTagsParameter::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_GameplayTags;
}
