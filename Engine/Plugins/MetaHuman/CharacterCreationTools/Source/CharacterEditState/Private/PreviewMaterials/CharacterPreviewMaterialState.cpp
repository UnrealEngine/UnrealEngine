// Copyright Epic Games, Inc. All Rights Reserved.

#include "PreviewMaterials/CharacterPreviewMaterialState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterPreviewMaterialState)

bool FCharacterPreviewMaterialState::IsValid() const
{
	return !ActiveAppearanceName.IsNone();
}

FString FCharacterPreviewMaterialState::ToString() const
{
	return FString::Format(TEXT("Appearance='{0}'"), { ActiveAppearanceName.ToString() });
}
