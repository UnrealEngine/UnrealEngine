// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubWorkerManagerModule.h"

#include "LiveLinkHubExportServerModule.h"

#include "ISettingsModule.h"
#include "Settings/CaptureManagerEditorSettings.h"
#include "Misc/CoreDelegates.h"

#define LOCTEXT_NAMESPACE "CaptureManagerEditorSettings"

void FLiveLinkHubWorkerManagerModule::StartupModule()
{
	Manager = MakeShared<FLiveLinkHubWorkerManager>();

	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FLiveLinkHubWorkerManagerModule::PostEngineInit);
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FLiveLinkHubWorkerManagerModule::EnginePreExit);

	static constexpr float DisconnectAfterDelaySeconds = 1.0f;
	FTSTicker::GetCoreTicker()
		.AddTicker(FTickerDelegate::CreateRaw(this, &FLiveLinkHubWorkerManagerModule::CheckExportServerAvailability), DisconnectAfterDelaySeconds);
}

void FLiveLinkHubWorkerManagerModule::ShutdownModule()
{
	Manager->Disconnect();
	Manager = nullptr;
}

TSharedRef<FLiveLinkHubWorkerManager> FLiveLinkHubWorkerManagerModule::GetManager()
{
	return Manager.ToSharedRef();
}

void FLiveLinkHubWorkerManagerModule::PostEngineInit()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		UCaptureManagerEditorSettings* Settings = GetMutableDefault<UCaptureManagerEditorSettings>();
		Settings->Initialize();

		SettingsModule->RegisterSettings("Project", "Plugins", "Capture Manager",
			LOCTEXT("CaptureManagerSettingsName", "Capture Manager"),
			LOCTEXT("CaptureManagerDescription", "Configure Capture Manager."),
			Settings
		);
	}
}

void FLiveLinkHubWorkerManagerModule::EnginePreExit()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Project", "Plugins", "Capture Manager");
	}
}

bool FLiveLinkHubWorkerManagerModule::CheckExportServerAvailability(float InDelay)
{
	FLiveLinkHubExportServerModule& LiveLinkHubExportServerModule = 
		FModuleManager::LoadModuleChecked<FLiveLinkHubExportServerModule>("LiveLinkHubExportServer");

	if (!LiveLinkHubExportServerModule.IsExportServerRunning())
	{
		if (Manager && Manager->IsConnected())
		{
			Manager->Disconnect();
		}
	}

	return true;
}

IMPLEMENT_MODULE(FLiveLinkHubWorkerManagerModule, LiveLinkHubWorkerManager);

#undef LOCTEXT_NAMESPACE