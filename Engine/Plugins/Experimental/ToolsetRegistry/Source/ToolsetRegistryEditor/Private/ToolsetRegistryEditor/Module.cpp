// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistryEditor/Module.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "CoreGlobals.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "JsonObjectConverter.h"
#include "Logging/MessageLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "SourceControlHelpers.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/PluginManifestBaker.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetManifestSeed.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryEditorModule"

namespace UE::ToolsetRegistry::Private
{
	static FDelegateHandle GModifyCookHandle;
	static TSet<FName> GRuntimeEnabledPlugins;
#if WITH_TOOLSET_SEED_AUTOCREATE
	static TArray<FDelegateHandle> GDeferredAutoCreateHandles;

	static void DoAutoCreateSeed(FName PluginName, const FString& SeedPackageName);
#endif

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
		if (!FFileHelper::SaveStringToFile(JsonText, *FilePath))
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"Failed to write dev manifest for '%ls' to '%ls'", *PluginName.ToString(), *FilePath);
			return;
		}

		UE_LOGF(LogToolsetRegistry, Display,
			"Wrote dev manifest for '%ls' to '%ls' (%d toolsets)",
			*PluginName.ToString(), *FilePath, Manifest->Toolsets.Num());
	}

	// Files from an earlier session may describe stale code, so each plugin rewrites its own
	// when it opts in this session.
	static void DeleteDevManifests()
	{
		if (IsRunningCommandlet() || !GIsEditor)
		{
			return;
		}
		IFileManager::Get().DeleteDirectory(*GetDevManifestDir(), /*RequireExists=*/false, /*Tree=*/true);
	}
#endif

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

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
		ExportDevManifestForPlugin(PluginName);
#endif

		const FString SeedPackageName = UE::ToolsetRegistry::GetSeedPackageName(PluginName);
		if (FPackageName::DoesPackageExist(SeedPackageName))
		{
			return; // seed exists so we're done
		}

#if !WITH_TOOLSET_SEED_AUTOCREATE
		UE_LOGF(LogToolsetRegistry, Error,
			"Plugin '%ls' has cooked-runtime toolsets but no ToolsetManifestSeed at '%ls'. "
			"Run a Development editor to create the seed, submit it, and rebuild.",
			*PluginName.ToString(), *SeedPackageName);
#else
		if (IsRunningCommandlet() || !GIsEditor)
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Plugin '%ls' has cooked-runtime toolsets but no ToolsetManifestSeed at '%ls'. "
				"Open the editor interactively on a developer machine; ToolsetRegistryEditor will "
				"create the seed, save it to disk, and open it for add in source control.",
				*PluginName.ToString(), *SeedPackageName);
			return;
		}

		if (IsEngineStartupModuleLoadingComplete())
		{
			DoAutoCreateSeed(PluginName, SeedPackageName);
		}
		else
		{
			FDelegateHandle Handle = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([PluginName, SeedPackageName]() { DoAutoCreateSeed(PluginName, SeedPackageName); });
			GDeferredAutoCreateHandles.Add(Handle);
		}
#endif
	}

#if WITH_TOOLSET_SEED_AUTOCREATE
	static void DoAutoCreateSeed(FName PluginName, const FString& SeedPackageName)
	{
		// Re-check existence: the OnEnableCookedRuntimeSupport gate ran at plugin StartupModule,
		// before all mounts and the asset registry scan are guaranteed complete. Skipping this
		// would clobber a committed seed with an empty one.
		if (FPackageName::DoesPackageExist(SeedPackageName))
		{
			return;
		}

		// Resolve the filename before mutating any in-memory state: plugins with no Content
		// directory have no mount point, and LongPackageNameToFilename fatal-logs in that case.
		FString FilePath;
		if (!FPackageName::TryConvertLongPackageNameToFilename(
			SeedPackageName, FilePath, FPackageName::GetAssetPackageExtension()))
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Plugin '%ls' opted into cooked-runtime toolsets but has no mounted content root "
				"(is the plugin missing a Content directory?). Cannot auto-create ToolsetManifestSeed "
				"at '%ls'. Add a Content directory to the plugin, or drop the "
				"EnableCookedRuntimeSupport call.",
				*PluginName.ToString(), *SeedPackageName);
			return;
		}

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

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;

		// In non-shipping, punch through Valkyrie's writable-folder sandbox for our seed only,
		// scoped to this SavePackage call.
		bool bSaved = false;
		{
			const TSharedRef<bool> bPolicyActive = MakeShared<bool>(true);
			FCoreUObjectDelegates::FIsPackageOKToSaveDelegate PreviousIsPackageOKToSaveDelegate = FCoreUObjectDelegates::IsPackageOKToSaveDelegate;
			FCoreUObjectDelegates::IsPackageOKToSaveDelegate.BindLambda([SeedPackageName, PreviousIsPackageOKToSaveDelegate, PolicyActiveWeak = TWeakPtr<bool>(bPolicyActive)](UPackage* InPackage, const FString& InFilename, FOutputDevice* Error) -> bool
				{
					if (PolicyActiveWeak.IsValid() && InPackage && InPackage->GetName() == SeedPackageName)
					{
						return true;
					}
					return PreviousIsPackageOKToSaveDelegate.IsBound() ? PreviousIsPackageOKToSaveDelegate.Execute(InPackage, InFilename, Error) : true;
				});
			const FDelegateHandle OurBindingHandle = FCoreUObjectDelegates::IsPackageOKToSaveDelegate.GetHandle();
			ON_SCOPE_EXIT
			{
				if (FCoreUObjectDelegates::IsPackageOKToSaveDelegate.GetHandle() == OurBindingHandle)
				{
					FCoreUObjectDelegates::IsPackageOKToSaveDelegate = PreviousIsPackageOKToSaveDelegate;
				}
			};

			bSaved = UPackage::SavePackage(Package, Seed, *FilePath, SaveArgs);
		}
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
#endif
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
	// Runs before SetEnableCookedRuntimeSupportCallback, which replays plugins that opted in
	// earlier and so writes their dev manifests.
	UE::ToolsetRegistry::Private::DeleteDevManifests();
#endif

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

#if WITH_TOOLSET_SEED_AUTOCREATE
	for (const FDelegateHandle& Handle : UE::ToolsetRegistry::Private::GDeferredAutoCreateHandles)
	{
		FCoreDelegates::OnFEngineLoopInitComplete.Remove(Handle);
	}
	UE::ToolsetRegistry::Private::GDeferredAutoCreateHandles.Empty();
#endif

	UE::ToolsetRegistry::SetEnableCookedRuntimeSupportCallback({});
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryEditorModule, ToolsetRegistryEditor);
DEFINE_LOG_CATEGORY(LogToolsetRegistryEditor);
