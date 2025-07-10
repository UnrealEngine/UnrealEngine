// Copyright Epic Games, Inc. All Rights Reserved.

#include "MorphTargetEditingToolProperties.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MorphTargetEditingToolProperties)

TArray<FName> UMorphTargetEditingToolProperties::GetMorphTargetNames()
{
	return MorphTargetNames;
}

FName UMorphTargetEditingToolProperties::GetEditingMorphTargetName()
{
	return Operation == EMorphTargetEditorOperation::New ? NewMorphTargetName : EditMorphTargetName;
}
