// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceEditorModule.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

#include "MetaHumanNetworkLiveLinkSourceCustomization.h"

#include "MetaHumanNetworkDiscovery.h"
#include "MetaHumanNetworkLiveLinkSourceSettings.h"

void FMetaHumanNetworkLiveLinkSourceEditorModule::StartupModule()
{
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

IMPLEMENT_MODULE(FMetaHumanNetworkLiveLinkSourceEditorModule, MetaHumanNetworkLiveLinkSourceEditor)
