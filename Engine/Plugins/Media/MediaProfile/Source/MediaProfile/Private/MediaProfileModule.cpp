// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaProfileModule.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Engine.h"
#include "MediaAssets/ProxyMediaOutput.h"
#include "MediaAssets/ProxyMediaSource.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfilePlaybackManager.h"
#include "Profile/MediaProfileSettings.h"

#if WITH_EDITOR
#include "ISettingsModule.h"
#endif //WITH_EDITOR

#define LOCTEXT_NAMESPACE "FMediaProfileModule"

DEFINE_LOG_CATEGORY(LogMediaProfile);

static TAutoConsoleVariable<FString> CVarMediaUtilsStartupProfile(
	TEXT("MediaUtils.StartupProfile"),
	TEXT(""),
	TEXT("Startup Media Profile\n"),
	ECVF_ReadOnly
);

static FAutoConsoleCommand MediaProfileSetCmd(
	TEXT("MediaProfile.Set"),
	TEXT("Set the current Media Profile. Usage: MediaProfile.Set /Game/Path/To/MediaProfile.MediaProfile (or no argument to clear)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() == 0)
		{
			// Clear the media profile when called with no arguments
			if (IMediaProfileModule* Module = FModuleManager::GetModulePtr<IMediaProfileModule>("MediaProfile"))
			{
				Module->GetProfileManager().SetCurrentMediaProfile(nullptr);
				UE_LOGF(LogMediaProfile, Display, "Cleared Media Profile");
			}
			return;
		}

		const FString& ProfilePath = Args[0];

		if (UObject* Object = StaticLoadObject(UMediaProfile::StaticClass(), nullptr, *ProfilePath))
		{
			if (UMediaProfile* MediaProfile = Cast<UMediaProfile>(Object))
			{
				if (IMediaProfileModule* Module = FModuleManager::GetModulePtr<IMediaProfileModule>("MediaProfile"))
				{
					Module->GetProfileManager().SetCurrentMediaProfile(MediaProfile);
					UE_LOGF(LogMediaProfile, Display, "Applied Media Profile: %ls", *ProfilePath);
				}
			}
			else
			{
				UE_LOGF(LogMediaProfile, Error, "Object at path '%ls' is not a Media Profile", *ProfilePath);
			}
		}
		else
		{
			UE_LOGF(LogMediaProfile, Error, "Failed to load Media Profile from path: %ls", *ProfilePath);
		}
	})
);

static FAutoConsoleCommand MediaProfileClearCmd(
	TEXT("MediaProfile.Clear"),
	TEXT("Clear the current Media Profile"),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (IMediaProfileModule* Module = FModuleManager::GetModulePtr<IMediaProfileModule>("MediaProfile"))
		{
			Module->GetProfileManager().SetCurrentMediaProfile(nullptr);
			UE_LOGF(LogMediaProfile, Display, "Cleared Media Profile");
		}
	})
);

namespace UE::MediaProfile::Private
{
	const FName LegacyPackageName = "/Script/MediaFrameworkUtilities";

	/**
	 * Copy every key under OldSectionName into the section whose name matches the current class
	 * path in the in-memory merged config. UObject::LoadConfig only reads GetPathName()'s section
	 * and does not consult FCoreRedirects, so legacy project configs that still reference
	 * /Script/MediaFrameworkUtilities.* would otherwise be ignored.
	 */
	void FixupConfig(const UClass* InConfigClass, const FName& InOldPackageName)
	{
		if (!GConfig)
		{
			return;
		}

		const FString ConfigFilename = InConfigClass->GetConfigName();
		if (ConfigFilename.IsEmpty())
		{
			return;
		}

		const FString OldSectionName = InOldPackageName.ToString() + TEXT(".") + InConfigClass->GetName();
		const FConfigSection* LegacySection = GConfig->GetSection(*OldSectionName, false, ConfigFilename);
		if (!LegacySection)
		{
			return;
		}

		const FString NewSectionName = InConfigClass->GetPathName();
		for (FConfigSection::TConstIterator It(*LegacySection); It; ++It)
		{
			GConfig->AddUniqueToSection(*NewSectionName, It.Key(), It.Value().GetSavedValue(), ConfigFilename);
		}
	}
	
	/**
	 * Finds all assets of the specifed class that have been saved under the specified legacy package name and force loads the asset to invoke
	 * and class redirects defined in ini files to run
	 */
	void FixupAssets(const UClass* InClass, const FName& InOldPackageName)
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();

		// Find all assets of the specified class that are still saved under the legacy package
		FARFilter Filter;
		Filter.ClassPaths.Add(FTopLevelAssetPath(InOldPackageName, InClass->GetFName()));
		Filter.bRecursiveClasses = true;

		TArray<FAssetData> AssetList;
		AssetRegistry.GetAssets(Filter, AssetList);

		if (AssetList.Num() > 0)
		{
			// For all found assets, force the asset to be loaded. This causes the engine to invoke any class redirects specified in the ini files.
			// Packages will be marked as dirty to ensure the editor notifies the user that an asset must be resaved
			for (const FAssetData& Asset : AssetList)
			{
				if (UObject* LoadedAsset = Asset.GetAsset())
				{
					LoadedAsset->MarkPackageDirty();
				}
			}
		}
	}
}

void FMediaProfileModule::StartupModule()
{	
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FMediaProfileModule::FixupRedirectedAssets);

	RegisterSettings();
	ApplyStartupMediaProfile();
}

void FMediaProfileModule::ShutdownModule()
{
	UnregisterSettings();
	RemoveStartupMediaProfile();
	
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
}

void FMediaProfileModule::RegisterSettings()
{
#if WITH_EDITOR
	if (GIsEditor)
	{
		// register settings
		ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
		if (SettingsModule != nullptr)
		{
			SettingsModule->RegisterSettings("Project", "Plugins", "MediaProfile",
				LOCTEXT("MediaProfilesSettingsName", "Media Profile"),
				LOCTEXT("MediaProfilesDescription", "Configure the Media Profile."),
				GetMutableDefault<UMediaProfileSettings>()
			);

			SettingsModule->RegisterSettings("Editor", "General", "MediaProfile",
				LOCTEXT("MediaProfilesSettingsName", "Media Profile"),
				LOCTEXT("MediaProfilesDescription", "Configure the Media Profile."),
				GetMutableDefault<UMediaProfileEditorSettings>()
			);
		}
	}
#endif //WITH_EDITOR
}

void FMediaProfileModule::UnregisterSettings()
{
#if WITH_EDITOR
	if (GIsEditor)
	{
		// unregister settings
		ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
		if (SettingsModule != nullptr)
		{
			SettingsModule->UnregisterSettings("Project", "Media", "MediaProfile");
			SettingsModule->UnregisterSettings("Editor", "Media", "MediaProfile");
		}
	}
#endif //WITH_EDITOR
}

void FMediaProfileModule::ApplyStartupMediaProfile()
{
	auto ApplyMediaProfile = [this]()
	{
		UMediaProfile* MediaProfile = nullptr;

		// Try to load from CVar
		{
			const FString MediaProfileName = CVarMediaUtilsStartupProfile.GetValueOnGameThread();

			if (MediaProfileName.Len())
			{
				if (UObject* Object = StaticLoadObject(UMediaProfile::StaticClass(), nullptr, *MediaProfileName))
				{
					MediaProfile = CastChecked<UMediaProfile>(Object);
				}

				if (MediaProfile)
				{
					UE_LOGF(LogMediaProfile, Display,
						"Loading Media Profile specified in CVar MediaUtils.StartupProfile: '%ls'", *MediaProfileName);
				}
			}
		}

#if WITH_EDITOR
		// Try to load from User Settings
		if (MediaProfile == nullptr)
		{
			MediaProfile = GetDefault<UMediaProfileEditorSettings>()->GetUserMediaProfile();
		}
#endif

		// Try to load from Game Settings
		if (MediaProfile == nullptr)
		{
			MediaProfile = GetDefault<UMediaProfileSettings>()->GetStartupMediaProfile();
		}

#if WITH_EDITOR
		if (MediaProfile)
		{
			GetMutableDefault<UMediaProfileSettings>()->FillDefaultMediaSourceProxies(MediaProfile->NumMediaSources(), true);
			GetMutableDefault<UMediaProfileSettings>()->FillDefaultMediaOutputProxies(MediaProfile->NumMediaOutputs(), false);
		}
#endif
		MediaProfileManager.SetCurrentMediaProfile(MediaProfile);
	};

	if (FApp::CanEverRender() || GetDefault<UMediaProfileSettings>()->bApplyInCommandlet)
	{
		check(!(GEngine && GEngine->IsInitialized()));
		InitHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda(ApplyMediaProfile);
	}
}

void FMediaProfileModule::RemoveStartupMediaProfile()
{
	if (InitHandle.IsValid())
	{
		FCoreDelegates::OnFEngineLoopInitComplete.Remove(InitHandle);
	}

	if (!IsEngineExitRequested())
	{
		MediaProfileManager.SetCurrentMediaProfile(nullptr);
	}
}

void FMediaProfileModule::FixupRedirectedConfigs()
{
	static const TArray<UClass*> ConfigClassesToRedirect = 
	{
		UMediaProfileSettings::StaticClass(),
		UMediaProfileEditorSettings::StaticClass()
	};

	for (const UClass* Class : ConfigClassesToRedirect)
	{
		UE::MediaProfile::Private::FixupConfig(Class, UE::MediaProfile::Private::LegacyPackageName);
	}
}

void FMediaProfileModule::FixupRedirectedAssets()
{
	static const TArray<UClass*> AssetClassesToRedirect = 
	{
		UMediaProfile::StaticClass(),
		UProxyMediaSource::StaticClass(),
		UProxyMediaOutput::StaticClass()
	};

	for (const UClass* Class : AssetClassesToRedirect)
	{
		UE::MediaProfile::Private::FixupAssets(Class, UE::MediaProfile::Private::LegacyPackageName);
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FMediaProfileModule, MediaProfile)