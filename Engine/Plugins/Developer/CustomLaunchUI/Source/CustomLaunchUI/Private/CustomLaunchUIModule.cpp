// Copyright Epic Games, Inc. All Rights Reserved.

#include "CustomLaunchUIModule.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SCustomLaunchUI.h"
#include "Styling/CustomLaunchUIStyle.h"
#include "ILauncherServicesModule.h"
#include "ITargetDeviceServicesModule.h"
#include "Marshalling/ILaunchProfileMarshaller.h"
#include "Marshalling/BasicProfileMarshaller.h"
#include "Marshalling/CustomProfileMarshaller.h"
#include "Model/CustomLaunchUIModel.h"

#define LOCTEXT_NAMESPACE "FCustomLaunchUIModule"

static const FName TabName("CustomLaunchUI");

namespace CustomLaunchUI
{
	extern void RegisterMarshallerFactory( TSharedRef<ILaunchProfileMarshallerFactory> MarshallerFactory );
	extern void UnregisterMarshallerFactory( TSharedRef<ILaunchProfileMarshallerFactory> MarshallerFactory );

	extern void RegisterExtension( TSharedRef<FLaunchExtension> Extension );
	extern void UnregisterExtension( TSharedRef<FLaunchExtension> Extension );
}


class FCustomLaunchUIModule : public ICustomLaunchUIModule
{
public:

	virtual void StartupModule() override
	{
		// register default marshalls
		RegisterMarshaller( MakeShared<CustomLaunchUI::FBasicProfileMarshallerFactory>() );
		RegisterMarshaller( MakeShared<CustomLaunchUI::FCustomProfileMarshallerFactory>() );

		// register custom styles
		FCustomLaunchUIStyle::Initialize();

		// register main tab
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateRaw(this, &FCustomLaunchUIModule::HandleSpawnTab))
			.SetDisplayName(LOCTEXT("SpawnTabLabel", "Custom Launch Profiles"))
			.SetTooltipText(LOCTEXT("SpawnTabToolTip", "Configure custom launch profiles for advanced packaging, deploying and launching of your projects"))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Launcher.TabIcon"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsPlatformsCategory())
			.SetMenuType(ETabSpawnerMenuType::Hidden); // hide it for now - it will be invoked by TurnkeySupportModule
	}

	virtual void ShutdownModule() override
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
		FCustomLaunchUIStyle::Shutdown();
	}

	virtual void RegisterMarshaller( TSharedRef<CustomLaunchUI::ILaunchProfileMarshallerFactory> MarshallerFactory ) override
	{
		CustomLaunchUI::RegisterMarshallerFactory(MarshallerFactory);
	}

	virtual void UnregisterMarshaller( TSharedRef<CustomLaunchUI::ILaunchProfileMarshallerFactory> MarshallerFactory ) override
	{
		CustomLaunchUI::UnregisterMarshallerFactory(MarshallerFactory);
	}


	virtual void RegisterExtension( TSharedRef<CustomLaunchUI::FLaunchExtension> Extension ) override
	{
		CustomLaunchUI::RegisterExtension(Extension);
	}

	virtual void UnregisterExtension( TSharedRef<CustomLaunchUI::FLaunchExtension> Extension ) override
	{
		CustomLaunchUI::UnregisterExtension(Extension);
	}




private:

	TSharedRef<SDockTab> HandleSpawnTab(const FSpawnTabArgs& SpawnTabArgs)
	{
		ILauncherServicesModule& LauncherServicesModule = FModuleManager::LoadModuleChecked<ILauncherServicesModule>("LauncherServices");
		ITargetDeviceServicesModule& TargetDeviceServicesModule = FModuleManager::LoadModuleChecked<ITargetDeviceServicesModule>("TargetDeviceServices");

		TSharedRef<CustomLaunchUI::FModel> Model = MakeShared<CustomLaunchUI::FModel>(TargetDeviceServicesModule.GetDeviceProxyManager(), LauncherServicesModule.CreateLauncher(), LauncherServicesModule.GetProfileManager() );
		
		return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SCustomLaunchUI, Model)
		];
	}
};


IMPLEMENT_MODULE(FCustomLaunchUIModule, CustomLaunchUI);

#undef LOCTEXT_NAMESPACE
