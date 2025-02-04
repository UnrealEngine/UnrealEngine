// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerSettingsModule.h"

#include "ISettingsModule.h"
#include "Settings/CaptureManagerSettings.h"
#include "Misc/CoreDelegates.h"

#define LOCTEXT_NAMESPACE "CaptureManagerSettings"

void FCaptureManagerSettingsModule::StartupModule()
{
	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FCaptureManagerSettingsModule::PostEngineInit);
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FCaptureManagerSettingsModule::EnginePreExit);
}

void FCaptureManagerSettingsModule::ShutdownModule()
{
}

void FCaptureManagerSettingsModule::PostEngineInit()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		UCaptureManagerSettings* Settings = GetMutableDefault<UCaptureManagerSettings>();
		Settings->Initialize();

		SettingsModule->RegisterSettings("Project", "Plugins", "Capture Manager",
			LOCTEXT("CaptureManagerSettingsName", "Capture Manager"),
			LOCTEXT("CaptureManagerDescription", "Configure Capture Manager."),
			Settings
		);
	}
}

void FCaptureManagerSettingsModule::EnginePreExit()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Project", "Plugins", "Capture Manager");
	}
}

IMPLEMENT_MODULE(FCaptureManagerSettingsModule, CaptureManagerSettings)

#undef LOCTEXT_NAMESPACE