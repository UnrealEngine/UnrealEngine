// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LightingEnvironments/CharacterLightingEnvironmentState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterLightingEnvironmentState)

bool FCharacterLightingEnvironmentState::IsValid() const
{
	return !ActiveEnvironmentName.IsNone();
}

FString FCharacterLightingEnvironmentState::ToString() const
{
	return FString::Format(TEXT("Environment='{0}', LightRotation={1}, Background={2}"),
		{ ActiveEnvironmentName.ToString(), LightRotation, BackgroundColor.ToString() });
}
