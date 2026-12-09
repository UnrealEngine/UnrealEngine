// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
