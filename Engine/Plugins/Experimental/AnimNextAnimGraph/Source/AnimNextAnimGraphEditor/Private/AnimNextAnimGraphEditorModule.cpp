// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ISettingsModule.h"
#include "AnimNextAnimGraphSettings.h"

#define LOCTEXT_NAMESPACE "FAnimNextAnimGraphEditorModule"

namespace UE::AnimNext::Editor
{

class FAnimNextAnimGraphEditorModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		// Register settings
		ISettingsModule& SettingsModule = FModuleManager::LoadModuleChecked<ISettingsModule>("Settings");
		SettingsModule.RegisterSettings("Project", "Plugins", "AnimNextAnimGraph",
			LOCTEXT("SettingsName", "AnimNext Anim Graph"),
			LOCTEXT("SettingsDescription", "Configure options for AnimNext animation graphs."),
			GetMutableDefault<UAnimNextAnimGraphSettings>());
	}

	virtual void ShutdownModule() override
	{
		ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
		if (SettingsModule)
		{
			SettingsModule->UnregisterSettings("Project", "Plugins", "AnimNextAnimGraph");
		}
	}
};

}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::AnimNext::Editor::FAnimNextAnimGraphEditorModule, AnimNextAnimGraphEditor);

