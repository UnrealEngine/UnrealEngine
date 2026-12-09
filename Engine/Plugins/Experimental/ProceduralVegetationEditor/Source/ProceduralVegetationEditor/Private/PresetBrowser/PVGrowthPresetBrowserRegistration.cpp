// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PresetBrowser/PVGrowthPresetBrowserRegistration.h"

#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "PresetBrowser/PVGrowthPresetPreviewBuilder.h"
#include "PresetBrowser/PVGrowthPresetThumbnailRenderer.h"
#include "PresetBrowser/SPVGrowthPresetBrowser.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "PVGrowthPresetBrowser"

namespace PV::PresetBrowser
{
	static const FName TabId(TEXT("PVGrowthPresetBrowser"));

	static bool GEnableGrowthPresetBrowser = false;
	static bool bFeaturesRegistered = false;
	static TWeakPtr<SPVGrowthPresetBrowser> ActiveBrowser;

	static TSharedRef<SDockTab> SpawnBrowserTab(const FSpawnTabArgs& Args)
	{
		TSharedRef<SPVGrowthPresetBrowser> Browser = SNew(SPVGrowthPresetBrowser);
		ActiveBrowser = Browser;

		return SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			[
				Browser
			];
	}

	static void ApplyRegistrationState()
	{
		const bool bShouldRegister = GEnableGrowthPresetBrowser;
		if (bShouldRegister == bFeaturesRegistered)
		{
			return;
		}

		if (bShouldRegister)
		{
			// The CVar delegate can fire while its ini value is applied at registration time, which is
			// before the module's StartupModule() and before Slate exists. Leave the state unapplied;
			// Register() re-applies it once the module is up.
			if (!FSlateApplication::IsInitialized() || !UObjectInitialized())
			{
				return;
			}

			FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateStatic(&SpawnBrowserTab))
				.SetDisplayName(LOCTEXT("TabTitle", "Growth Preset Browser"))
				.SetTooltipText(LOCTEXT("TabTooltip", "Browse every Procedural Vegetation growth preset as a grid of live previews, and inspect a selected preset's parameters."))
				.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
				.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.DataAsset"));

			UThumbnailManager::Get().RegisterCustomRenderer(UProceduralVegetationGrowerPreset::StaticClass(), UPVGrowthPresetThumbnailRenderer::StaticClass());
		}
		else
		{
			if (FSlateApplication::IsInitialized())
			{
				// UnregisterNomadTabSpawner only drops the spawner entry: a live tab keeps running unreachable,
				// and re-registering then docks a second browser instead of finding the first.
				if (TSharedPtr<SDockTab> LiveTab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(TabId)))
				{
					LiveTab->RequestCloseTab();
				}

				FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
			}

			if (UObjectInitialized() && !IsEngineExitRequested())
			{
				if (UThumbnailManager* ThumbnailManager = UThumbnailManager::TryGet())
				{
					ThumbnailManager->UnregisterCustomRenderer(UProceduralVegetationGrowerPreset::StaticClass());
				}
			}

			// The cached collections are only reachable through the browser; nothing should survive it.
			FPVGrowthPresetPreview::ClearCache();
		}

		bFeaturesRegistered = bShouldRegister;
	}

	static FAutoConsoleVariableRef CVarEnableGrowthPresetBrowser(
		TEXT("pv.EnableGrowthPresetBrowser"),
		GEnableGrowthPresetBrowser,
		TEXT("Enables the experimental Growth Preset Browser: a Tools-menu tab (also opened by double-clicking a Grower Preset asset) that shows every growth preset as a live-grown preview with a parameter inspector."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			ApplyRegistrationState();
		}),
		ECVF_Default);

	void Register()
	{
		// Applies the initial state; covers the CVar being set from config/command line before module startup.
		ApplyRegistrationState();
	}

	void Unregister()
	{
		GEnableGrowthPresetBrowser = false;
		ApplyRegistrationState();
	}

	bool IsEnabled()
	{
		return GEnableGrowthPresetBrowser;
	}

	void OpenAndSelect(const UProceduralVegetationGrowerPreset* Preset)
	{
		if (!GEnableGrowthPresetBrowser || !Preset)
		{
			return;
		}

		if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(TabId))
		{
			// Spawning (or focusing) the tab updates ActiveBrowser via SpawnBrowserTab.
			if (TSharedPtr<SPVGrowthPresetBrowser> Browser = ActiveBrowser.Pin())
			{
				Browser->SelectPreset(FSoftObjectPath(Preset));
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
