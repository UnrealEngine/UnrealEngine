// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaInteractiveToolsSettings.h"

#include "ISettingsModule.h"
#include "Modules/ModuleManager.h"

UAvaInteractiveToolsSettings* UAvaInteractiveToolsSettings::Get()
{
	return GetMutableDefault<UAvaInteractiveToolsSettings>();
}

UAvaInteractiveToolsSettings::UAvaInteractiveToolsSettings()
{
	CategoryName = TEXT("Motion Design");
	SectionName = TEXT("Interactive Tools");
}

void UAvaInteractiveToolsSettings::OpenEditorSettingsWindow() const
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
	{
		SettingsModule->ShowViewer(GetContainerName(), GetCategoryName(), GetSectionName());
	}
}
