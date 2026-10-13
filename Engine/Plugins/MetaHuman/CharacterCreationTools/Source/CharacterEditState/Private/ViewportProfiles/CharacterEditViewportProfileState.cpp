// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportProfiles/CharacterEditViewportProfileState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditViewportProfileState)

bool FCharacterEditViewportProfileState::IsValid() const
{
	return !ActiveProfileName.IsNone();
}

FString FCharacterEditViewportProfileState::ToString() const
{
	return FString::Format(TEXT("Profile='{0}'"), { ActiveProfileName.ToString() });
}
