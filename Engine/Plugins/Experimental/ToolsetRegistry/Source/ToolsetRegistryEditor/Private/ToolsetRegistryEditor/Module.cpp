// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistryEditor/Module.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Delegates/IDelegateInstance.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/MessageLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "SourceControlHelpers.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetManifestSeed.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryEditorModule"

namespace UE::ToolsetRegistry::Private
{
	static FDelegateHandle GModifyCookHandle;
	static TSet<FName> GRuntimeEnabledPlugins;

	static void OnEnableCookedRuntimeSupport(FName PluginName)
	{
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
		if (!ensureMsgf(Plugin.IsValid(),
			TEXT("EnableCookedRuntimeSupport called with unknown plugin name '%ls'. "
				 "Call this only from the named plugin's own StartupModule so the plugin is guaranteed loaded."),
			*PluginName.ToString()))
		{
			return;
		}

		GRuntimeEnabledPlugins.Add(PluginName);

		const FString SeedPackageName = UE::ToolsetRegistry::GetSeedPackageName(PluginName);
		if (FPackageName::DoesPackageExist(SeedPackageName))
		{
			return; // seed exists so we're done
		}

		if (IsRunningCommandlet() || !GIsEditor)
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Plugin '%ls' has cooked-runtime toolsets but no ToolsetManifestSeed at '%ls'. "
				"Cooked builds will fail to register the plugin's toolsets. Open the editor "
				"interactively on a developer machine; ToolsetRegistryEditor will auto-create "
				"the missing seed (unsaved) so it can be saved and committed.",
				*PluginName.ToString(), *SeedPackageName);
			return;
		}

		//we're in an interactive editor, so just make the seed for the user and notify them of it
		UPackage* Package = CreatePackage(*SeedPackageName);
		if (!Package)
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Failed to CreatePackage for auto-generated ToolsetManifestSeed at '%ls'.",
				*SeedPackageName);
			return;
		}
		Package->MarkAsFullyLoaded();

		UToolsetManifestSeed* Seed = NewObject<UToolsetManifestSeed>(
			Package, UE::ToolsetRegistry::SeedAssetName, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Seed);
		Package->MarkPackageDirty();

		const FString FilePath = FPackageName::LongPackageNameToFilename(
			SeedPackageName, FPackageName::GetAssetPackageExtension());

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		const bool bSaved = UPackage::SavePackage(Package, Seed, *FilePath, SaveArgs);
		if (!bSaved)
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Failed to save auto-generated ToolsetManifestSeed to '%ls'; leaving it dirty "
				"in the Content Browser so the developer can save it manually.",
				*FilePath);
			// Fall through to notify anyway; the user can save + add manually.
		}
		else if (USourceControlHelpers::IsAvailable())
		{
			USourceControlHelpers::MarkFileForAdd(FilePath, /*bSilent=*/true);
		}

		FString StatusFragment;
		if (bSaved)
		{
			StatusFragment = USourceControlHelpers::IsAvailable()
				? TEXT("saved to disk and opened for add in source control. Submit the pending changelist to complete the setup.")
				: TEXT("saved to disk. Add it to source control and submit to complete the setup.");
		}
		else
		{
			StatusFragment = TEXT("but could not be saved to disk (see the preceding LogToolsetRegistry error). "
								  "Save it manually from the Content Browser and add it to source control to complete the setup.");
		}

		const FText Message = FText::FromString(FString::Printf(
			TEXT("Plugin '%s' has cooked-runtime toolsets but no ToolsetManifestSeed asset. "
				 "One has been auto-created at '%s' -- %s"),
			*PluginName.ToString(),
			*SeedPackageName,
			*StatusFragment));

		FMessageLog MessageLog(TEXT("LoadErrors"));
		MessageLog.Warning(Message);
		MessageLog.Notify(
			FText::FromString(FString::Printf(
				TEXT("Auto-created ToolsetManifestSeed for plugin '%s' -- save + commit it"),
				*PluginName.ToString())),
			EMessageSeverity::Warning,
			/*bForce=*/true);

		UE_LOGF(LogToolsetRegistry, Warning, "%ls", *Message.ToString());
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
		if (const FConfigSection* Section = GConfig->GetSection(StaleSection, /*Force=*/false, GEditorPerProjectIni))
		{
			if (Section->Num() > 0)
			{
				UE_LOGF(LogToolsetRegistry, Warning,
					"Found stale [%ls] section in %ls. UToolsetRegistrySettings now uses "
					"config=Game -- move this section to Config/DefaultGame.ini or the values will be ignored.",
					StaleSection, *GEditorPerProjectIni);
			}
		}
	}
}


/*virtual*/ void FToolsetRegistryEditorModule::StartupModule()
{
	UE::ToolsetRegistry::Private::WarnOnStaleUserSettingsSection();

	UE::ToolsetRegistry::SetEnableCookedRuntimeSupportCallback(&UE::ToolsetRegistry::Private::OnEnableCookedRuntimeSupport);

	//add each runtime plugin's seed to the cook
	UE::ToolsetRegistry::Private::GModifyCookHandle = UE::Cook::FDelegates::ModifyCook.AddLambda(
		[](UE::Cook::ICookInfo& CookInfo, TArray<UE::Cook::FPackageCookRule>& InOutRules)
		{
			for (const FName& PluginName : UE::ToolsetRegistry::Private::GRuntimeEnabledPlugins)
			{
				const FString SeedPackageName = UE::ToolsetRegistry::GetSeedPackageName(PluginName);
				if (!FPackageName::DoesPackageExist(SeedPackageName))
				{
					UE_LOGF(LogToolsetRegistry, Warning,
						"Plugin '%ls' opted into cooked-runtime toolset support but has no committed "
						"ToolsetManifestSeed at '%ls'. The cook will not emit a manifest for this "
						"plugin -- its toolsets will fail to register at cooked runtime." ,
						*PluginName.ToString(), *SeedPackageName);
					continue;
				}
				UE::Cook::FPackageCookRule Rule;
				Rule.PackageName = FName(*SeedPackageName);
				Rule.InstigatorName = TEXT("ToolsetRegistry");
				Rule.CookRule = UE::Cook::EPackageCookRule::AddToCook;
				InOutRules.Add(MoveTemp(Rule));
			}
		});
}


/*virtual*/ void FToolsetRegistryEditorModule::ShutdownModule()
{
	UE::Cook::FDelegates::ModifyCook.Remove(UE::ToolsetRegistry::Private::GModifyCookHandle);
	UE::ToolsetRegistry::Private::GModifyCookHandle.Reset();

	UE::ToolsetRegistry::SetEnableCookedRuntimeSupportCallback({});
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryEditorModule, ToolsetRegistryEditor);
DEFINE_LOG_CATEGORY(LogToolsetRegistryEditor);
