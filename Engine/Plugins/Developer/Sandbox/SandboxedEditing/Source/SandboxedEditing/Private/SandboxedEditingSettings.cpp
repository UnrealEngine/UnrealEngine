// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedEditingSettings.h"

USandboxedEditingSettings::FOnCustomDirectoryChanged USandboxedEditingSettings::OnCustomDirectoryChanged;

void USandboxedEditingSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(USandboxedEditingSettings, CustomSandboxStorageDirectory))
	{
		OnCustomDirectoryChanged.Broadcast();
	}
}
