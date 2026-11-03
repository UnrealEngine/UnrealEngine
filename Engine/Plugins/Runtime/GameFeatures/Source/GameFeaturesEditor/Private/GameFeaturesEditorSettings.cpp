// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFeaturesEditorSettings.h"

#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameFeaturesEditorSettings)

void UGameFeaturesEditorSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	if (PropertyThatWasLoaded == nullptr || PropertyThatWasLoaded->GetFName() == GET_MEMBER_NAME_CHECKED(UGameFeaturesEditorSettings, PluginTemplates))
	{
		OnPluginTemplatesReloaded.Broadcast();
	}
}
