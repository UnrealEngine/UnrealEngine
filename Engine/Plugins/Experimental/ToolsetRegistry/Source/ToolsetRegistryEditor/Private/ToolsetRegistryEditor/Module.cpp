// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistryEditor/Module.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "JsonObjectConverter.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/PluginManifestBaker.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryEditorModule"

namespace UE::ToolsetRegistry::Private
{
	static FDelegateHandle GModifyCookHandle;
	static FDelegateHandle GCookFinishedHandle;
	static TSet<FName> GRuntimeEnabledPlugins;
	static bool bRuntimeEnabledPluginsSnapshotTaken = false;

	TArray<FName> SnapshotRuntimeEnabledPluginsForCook()
	{
		bRuntimeEnabledPluginsSnapshotTaken = true;
		TArray<FName> PluginNames = GRuntimeEnabledPlugins.Array();
		PluginNames.Sort(FNameLexicalLess());
		return PluginNames;
	}

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// Absolute so the logged path can be passed to a client as -ToolsetDevManifestDir, which
	// resolves relative paths against its own working directory.
	static FString GetDevManifestDir()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ToolsetDevManifests")));
	}

	// Writes PluginName's baked manifest to the dev manifest dir for -ToolsetDevManifestDir.
	static void ExportDevManifestForPlugin(FName PluginName)
	{
		// Skip during cook and other headless runs: the dev manifest is an iteration aid for
		// an interactive developer, and writing during a cook would race the cooker's file I/O.
		if (IsRunningCommandlet() || !GIsEditor)
		{
			return;
		}

		UToolsetRegistryManifest* Manifest =
			UE::ToolsetRegistry::BakeManifestForPlugin(PluginName, GetTransientPackage());
		if (!Manifest)
		{
			return;
		}

		const FString FilePath = FPaths::Combine(GetDevManifestDir(), PluginName.ToString() + TEXT(".json"));
		FString JsonText;
		FJsonObjectConverter::UStructToJsonObjectString(UToolsetRegistryManifest::StaticClass(), Manifest, JsonText);
		const int32 ToolsetCount = Manifest->Toolsets.Num();
		// The baker marks its result standalone for the cooker; this copy is only serialized.
		Manifest->ClearFlags(RF_Standalone | RF_Public);
		if (!FFileHelper::SaveStringToFile(JsonText, *FilePath))
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"Failed to write dev manifest for '%ls' to '%ls'", *PluginName.ToString(), *FilePath);
			return;
		}

		UE_LOGF(LogToolsetRegistry, Display,
			"Wrote dev manifest for '%ls' to '%ls' (%d toolsets)",
			*PluginName.ToString(), *FilePath, ToolsetCount);
	}

	static TSet<FName> GPendingDevManifestPlugins;
	static FTSTicker::FDelegateHandle GDevManifestExportHandle;

	// A plugin registers its toolsets one at a time, usually from one StartupModule, so the export
	// waits a tick to bake each plugin once with all of its toolsets.
	static void QueueDevManifestExport(FName PluginName)
	{
		if (IsRunningCommandlet() || !GIsEditor)
		{
			return;
		}

		GPendingDevManifestPlugins.Add(PluginName);
		if (GDevManifestExportHandle.IsValid())
		{
			return;
		}

		GDevManifestExportHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("ToolsetDevManifestExport"), 0.0f,
			[](float)
			{
				GDevManifestExportHandle.Reset();
				TSet<FName> PluginNames;
				Swap(PluginNames, GPendingDevManifestPlugins);
				for (const FName PendingPluginName : PluginNames)
				{
					ExportDevManifestForPlugin(PendingPluginName);
				}
				return false;
			});
	}

	static void CancelDevManifestExports()
	{
		if (GDevManifestExportHandle.IsValid())
		{
			FTSTicker::RemoveTicker(GDevManifestExportHandle);
			GDevManifestExportHandle.Reset();
		}
		GPendingDevManifestPlugins.Reset();
	}

	// Files from an earlier session may describe stale code, so each plugin rewrites its own
	// when it registers a runtime toolset this session.
	static void DeleteDevManifests()
	{
		if (IsRunningCommandlet() || !GIsEditor)
		{
			return;
		}
		IFileManager::Get().DeleteDirectory(*GetDevManifestDir(), /*RequireExists=*/false, /*Tree=*/true);
	}
#endif

	void OnRuntimeToolsetPluginRegistered(FName PluginName)
	{
		if (bRuntimeEnabledPluginsSnapshotTaken && !GRuntimeEnabledPlugins.Contains(PluginName))
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Plugin '%ls' registered a toolset with AIRuntimeCallable tools after this cook generated its toolset "
				"manifests, so its toolsets will not register at cooked runtime. Load the plugin before the cook starts.",
				*PluginName.ToString());
		}
		GRuntimeEnabledPlugins.Add(PluginName);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		QueueDevManifestExport(PluginName);
#endif
	}
}


namespace UE::ToolsetRegistry::Private
{
	// UToolsetRegistrySettings used to declare config=EditorPerProjectUserSettings. It now uses config=Game
	// so the settings are checked in and honored at cooked runtime. Any existing values in the old file
	// are silently ignored -- warn once at startup so downstream projects know to migrate.
	static void WarnOnStaleUserSettingsSection()
	{
		static const TCHAR* StaleSection = TEXT("/Script/ToolsetRegistry.ToolsetRegistrySettings");
		bool bHasEntries = false;
		GConfig->ForEachValueInSection(StaleSection, GEditorPerProjectIni,
			[&bHasEntries](FName /*Key*/, const FString& /*Value*/)
			{
				bHasEntries = true;
			});

		if (bHasEntries)
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"Found stale [%ls] section in %ls. UToolsetRegistrySettings now uses "
				"config=Game -- move this section to Config/DefaultGame.ini or the values will be ignored.",
				StaleSection, *GEditorPerProjectIni);
		}
	}
}


/*virtual*/ void FToolsetRegistryEditorModule::StartupModule()
{
	UE::ToolsetRegistry::Private::WarnOnStaleUserSettingsSection();

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// Runs before SetRuntimeToolsetPluginCallback, which replays plugins that registered runtime
	// toolsets earlier and so writes their dev manifests.
	UE::ToolsetRegistry::Private::DeleteDevManifests();
#endif

	UE::ToolsetRegistry::SetRuntimeToolsetPluginCallback(&UE::ToolsetRegistry::Private::OnRuntimeToolsetPluginRegistered);

	// The shared seed's splitter emits a manifest for every runtime-enabled plugin.
	UE::ToolsetRegistry::Private::GModifyCookHandle = UE::Cook::FDelegates::ModifyCook.AddLambda(
		[](UE::Cook::ICookInfo& CookInfo, TArray<UE::Cook::FPackageCookRule>& InOutRules)
		{
			UE::Cook::FPackageCookRule Rule;
			Rule.PackageName = FName(UE::ToolsetRegistry::SeedPackageName);
			Rule.InstigatorName = TEXT("ToolsetRegistry");
			Rule.CookRule = UE::Cook::EPackageCookRule::AddToCook;
			InOutRules.Add(MoveTemp(Rule));
		});

	// Cooks can run inside an editor session, which keeps loading plugins afterwards.
	UE::ToolsetRegistry::Private::GCookFinishedHandle = UE::Cook::FDelegates::CookFinished.AddLambda(
		[](UE::Cook::ICookInfo& CookInfo)
		{
			UE::ToolsetRegistry::Private::bRuntimeEnabledPluginsSnapshotTaken = false;
		});
}


/*virtual*/ void FToolsetRegistryEditorModule::ShutdownModule()
{
	UE::Cook::FDelegates::ModifyCook.Remove(UE::ToolsetRegistry::Private::GModifyCookHandle);
	UE::ToolsetRegistry::Private::GModifyCookHandle.Reset();
	UE::Cook::FDelegates::CookFinished.Remove(UE::ToolsetRegistry::Private::GCookFinishedHandle);
	UE::ToolsetRegistry::Private::GCookFinishedHandle.Reset();

	UE::ToolsetRegistry::SetRuntimeToolsetPluginCallback({});
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	UE::ToolsetRegistry::Private::CancelDevManifestExports();
#endif
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryEditorModule, ToolsetRegistryEditor);
DEFINE_LOG_CATEGORY(LogToolsetRegistryEditor);
