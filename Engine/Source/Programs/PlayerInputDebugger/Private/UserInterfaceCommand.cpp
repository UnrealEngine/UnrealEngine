// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserInterfaceCommand.h"

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/LayoutService.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "ITargetDeviceServicesModule.h"
#include "InputDebugUIExtensions.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "SDeviceOutputLog.h"
#include "SPlayerInputDebuggerPanel.h"
#include "StandaloneRenderer.h"
#include "Stats/StatsSystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"

#define LOCTEXT_NAMESPACE "PlayerInputDebuggerProgram"

namespace UserInterfaceCommand
{
	TSharedPtr<FTabManager::FLayout> ApplicationLayout;
	static const FName PlayerInputDebuggerTabName = FName(TEXT("PlayerInputDebuggerTab"));
	static const float IdealFrameRate = 60.f;
}

void FUserInterfaceCommand::Run()
{
	// The target platform manager must be created on the main thread (see
	// UnrealFrontend); it performs the SDK-side devkit enumeration behind the
	// connection bar's Add Device dropdown.
	FModuleManager::Get().LoadModuleChecked(TEXT("DesktopPlatform"));
	GetTargetPlatformManager();

	// Crank up a normal Slate application using the platform's standalone renderer.
	FSlateApplication::InitializeAsStandaloneApplication(GetStandardStandaloneRenderer());

	// Start collecting log history before the messaging/plugin startup below so
	// the log panel, created later, replays it from here on.
	FModuleManager::Get().LoadModuleChecked(TEXT("OutputLog"));

	const FString LayoutIni = FPaths::GetPath(GEngineIni) + TEXT("/Layout.ini");

	// Load plugin modules for every phase the PlayerInputDebugger plugin uses.
	// Already-loaded phases are skipped.
	IPluginManager::Get().LoadModulesForEnabledPlugins(ELoadingPhase::PreDefault);
	IPluginManager::Get().LoadModulesForEnabledPlugins(ELoadingPhase::Default);
	IPluginManager::Get().LoadModulesForEnabledPlugins(ELoadingPhase::PostDefault);
	IPluginManager::Get().LoadModulesForEnabledPlugins(ELoadingPhase::PostEngineInit);

	// Run local target-device discovery so devkits appear in the Add Device
	// dropdown even when no editor is running on this machine. The proxy
	// manager consumes the services over the in-process message bus; starting
	// both here gives the list time to populate before the menu first opens.
	ITargetDeviceServicesModule& DeviceServices = FModuleManager::LoadModuleChecked<ITargetDeviceServicesModule>(TEXT("TargetDeviceServices"));
	DeviceServices.GetDeviceServiceManager();
	DeviceServices.GetDeviceProxyManager();

	InitializeSlateApplication(LayoutIni);

	// enter main loop
	double DeltaTime = 0.0;
	double LastTime = FPlatformTime::Seconds();
	const float IdealFrameTime = 1.0f / UserInterfaceCommand::IdealFrameRate;

	while (!IsEngineExitRequested())
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);

		FSlateApplication::Get().PumpMessages();
		FSlateApplication::Get().Tick();
		FTSTicker::GetCoreTicker().Tick(DeltaTime);

		// throttle frame rate
		FPlatformProcess::Sleep(FMath::Max<float>(0.0f, IdealFrameTime - (FPlatformTime::Seconds() - LastTime)));

		double CurrentTime = FPlatformTime::Seconds();
		DeltaTime = CurrentTime - LastTime;
		LastTime = CurrentTime;

		UE::Stats::FStats::AdvanceFrame(false);

		GLog->FlushThreadedLogs();
	}

	ShutdownSlateApplication(LayoutIni);
}

static TSharedRef<SDockTab> SpawnPlayerInputDebuggerTab(const FSpawnTabArgs& Args, FString LayoutIni)
{
	TSharedRef<SDockTab> Tab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.Label(LOCTEXT("DebuggerTabTitle", "Player Input Debugger"));

	// No editor-only extensions in the standalone app: asset hyperlinks render
	// as plain text and there are no PIE settings controls.
	FInputDebugUIExtensions Extensions;
	Extensions.LayoutIniFileName = LayoutIni;

	Tab->SetContent(
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SPlayerInputDebuggerPanel)
			.ParentTab(Tab)
			.Extensions(Extensions)
			.bAutoConnectToLocalInstance(false)
		]

		// Streams the selected target device's own console output (the running
		// client's log), like NintendoInputSender. SDeviceOutputLog has its own
		// device picker and auto-selects the first device found.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SExpandableArea)
			.InitiallyCollapsed(true)
			.AreaTitle(LOCTEXT("LogAreaTitle", "Device Log"))
			.BodyContent()
			[
				SNew(SBox)
				.HeightOverride(260.f)
				[
					SNew(SDeviceOutputLog)
					.AutoSelectDevice(true)
				]
			]
		]
	);

	return Tab;
}

void FUserInterfaceCommand::InitializeSlateApplication(const FString& LayoutIni)
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(UserInterfaceCommand::PlayerInputDebuggerTabName,
		FOnSpawnTab::CreateStatic(&SpawnPlayerInputDebuggerTab, LayoutIni))
		.SetDisplayName(LOCTEXT("DebuggerTabDisplayName", "Player Input Debugger"))
		.SetTooltipText(LOCTEXT("DebuggerTabTooltip", "Open the Player Input Debugger tab."))
		.SetAutoGenerateMenuEntry(false);

	FSlateApplication::InitHighDPI(true);

	FGlobalTabmanager::Get()->SetApplicationTitle(LOCTEXT("AppTitle", "Player Input Debugger"));

	const float DPIScaleFactor = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(10.0f, 10.0f);

	// restore application layout
	TSharedRef<FTabManager::FLayout> NewLayout = FTabManager::NewLayout("PlayerInputDebuggerLayout")
		->AddArea
		(
			FTabManager::NewArea(1280.0f * DPIScaleFactor, 800.0f * DPIScaleFactor)
				->Split
				(
					FTabManager::NewStack()
						->AddTab(UserInterfaceCommand::PlayerInputDebuggerTabName, ETabState::OpenedTab)
				)
		);

	UserInterfaceCommand::ApplicationLayout = FLayoutSaveRestore::LoadFromConfig(LayoutIni, NewLayout);
	FGlobalTabmanager::Get()->RestoreFrom(UserInterfaceCommand::ApplicationLayout.ToSharedRef(), TSharedPtr<SWindow>());
}

void FUserInterfaceCommand::ShutdownSlateApplication(const FString& LayoutIni)
{
	check(UserInterfaceCommand::ApplicationLayout.IsValid());

	// save application layout
	FLayoutSaveRestore::SaveToConfig(LayoutIni, UserInterfaceCommand::ApplicationLayout.ToSharedRef());
	GConfig->Flush(false, LayoutIni);

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(UserInterfaceCommand::PlayerInputDebuggerTabName);

	// shut down application
	FSlateApplication::Shutdown();
}

#undef LOCTEXT_NAMESPACE
