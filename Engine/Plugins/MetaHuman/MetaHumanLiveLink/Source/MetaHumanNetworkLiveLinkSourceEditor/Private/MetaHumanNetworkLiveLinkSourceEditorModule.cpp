// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceEditorModule.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ISettingsModule.h"

#include "MetaHumanNetworkLiveLinkSourceCustomization.h"

#include "MetaHumanNetworkDiscovery.h"
#include "MetaHumanNetworkLiveLinkSourceSettings.h"
#include "MetaHumanNetworkLiveLinkSettings.h"

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceEditor"

void FMetaHumanNetworkLiveLinkSourceEditorModule::StartupModule()
{
	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FMetaHumanNetworkLiveLinkSourceEditorModule::PostEngineInit);
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FMetaHumanNetworkLiveLinkSourceEditorModule::EnginePreExit);

	const FName& SettingsName = UMetaHumanNetworkLiveLinkSourceSettings::StaticClass()->GetFName();
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyEditorModule.RegisterCustomClassLayout(SettingsName, FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanNetworkLiveLinkSourceCustomization::MakeInstance));
	ClassesToUnregisterOnShutdown.Add(SettingsName);

	FCoreDelegates::OnPostEngineInit.AddLambda([this]()
		{
			Discovery = MakeShared<FMetaHumanNetworkDiscovery>();
			Discovery->Start();
		});
	FCoreDelegates::OnEnginePreExit.AddLambda([this]()
		{
			Discovery->Stop();
		});
};

void FMetaHumanNetworkLiveLinkSourceEditorModule::ShutdownModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	for (const FName& ClassToUnregisterOnShutdown : ClassesToUnregisterOnShutdown)
	{
		PropertyEditorModule.UnregisterCustomClassLayout(ClassToUnregisterOnShutdown);
	}
}

TSharedRef<FMetaHumanNetworkDiscovery> FMetaHumanNetworkLiveLinkSourceEditorModule::GetDiscovery()
{
	return Discovery.ToSharedRef();
}

void FMetaHumanNetworkLiveLinkSourceEditorModule::PostEngineInit()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		UMetaHumanNetworkLiveLinkSettings* Settings = GetMutableDefault<UMetaHumanNetworkLiveLinkSettings>();
		check(Settings);

		SettingsModule->RegisterSettings("Project", "Plugins", "MetaHuman LiveLink Network",
			LOCTEXT("MetaHumanSettingsName", "MetaHuman LiveLink (Network)"),
			LOCTEXT("MetaHumanDescription", "Configure MetaHuman Network LiveLink."),
			Settings
		);
	}
}

void FMetaHumanNetworkLiveLinkSourceEditorModule::EnginePreExit()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Project", "Plugins", "MetaHuman LiveLink Network");
	}
}

IMPLEMENT_MODULE(FMetaHumanNetworkLiveLinkSourceEditorModule, MetaHumanNetworkLiveLinkSourceEditor)

#undef LOCTEXT_NAMESPACE
