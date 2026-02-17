// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxEditingModule.h"

#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CoreDelegates.h"
#include "SandboxedEditingStyle.h"
#include "FileSandboxCoreSettings.h"
#include "Features/Browser/Commands/BrowserCommands.h"
#include "Features/Browser/Commands/FileStateActions/FileStateCommands.h"

#if WITH_EDITOR
	#include "ISettingsModule.h"
	#include "ISettingsSection.h"
#endif	

#define LOCTEXT_NAMESPACE "SandboxEditing"

namespace UE::SandboxedEditing
{
void RegisterSettings()
{
#if WITH_EDITOR
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (SettingsModule != nullptr)
	{
		// TODO: make only one section for both settings objects
		ISettingsSectionPtr SettingsSection = SettingsModule->RegisterSettings(
			"Project", "Plugins", "Sandbox",
			LOCTEXT("SandboxFileEditingSettings", "Sandbox Editing"),
			LOCTEXT("SandboxFileEditingSettingsDescription", "Configure the sandboxed editing settings."),
			GetMutableDefault<UFileSandboxCoreSettings>());
	}
#endif
}
void UnregisterSettings()
{
#if WITH_EDITOR
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	
	if (SettingsModule != nullptr)
	{
		SettingsModule->UnregisterSettings("Project", "Plugins", "Sandbox");
	}
#endif
}


void FSandboxEditingModule::StartupModule()
{
	FSandboxedEditingStyle::Get();
	
	FBrowserCommands::Register();
	FFileStateCommands::Register();
	
	FCoreDelegates::OnPostEngineInit.AddLambda([this]
	{
		if (FSlateApplication::IsInitialized() && GIsEditor)
		{
			EditingApp = MakeUnique<FSandboxedEditingApp>();
			RegisterSettings();
		}
	});
}

	
void FSandboxEditingModule::ShutdownModule()
{
	EditingApp.Reset();
	UnregisterSettings();
	
	FBrowserCommands::Unregister();
	FFileStateCommands::Unregister();
}
} // namespace UE::SandboxedEditing

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::SandboxedEditing::FSandboxEditingModule, SandboxedEditing);
