// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaFrameworkUtilitiesModule.h"

#include "Engine/Engine.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfileManager.h"
#include "Profile/MediaProfileSettings.h"

#if WITH_EDITOR
#include "ISettingsModule.h"
#endif //WITH_EDITOR


DEFINE_LOG_CATEGORY(LogMediaFrameworkUtilities);

#define LOCTEXT_NAMESPACE "MediaFrameworkUtilities"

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
			if (IMediaFrameworkUtilitiesModule* Module = FModuleManager::GetModulePtr<IMediaFrameworkUtilitiesModule>("MediaFrameworkUtilities"))
			{
				Module->GetProfileManager().SetCurrentMediaProfile(nullptr);
				UE_LOG(LogMediaFrameworkUtilities, Display, TEXT("Cleared Media Profile"));
			}
			return;
		}

		const FString& ProfilePath = Args[0];

		if (UObject* Object = StaticLoadObject(UMediaProfile::StaticClass(), nullptr, *ProfilePath))
		{
			if (UMediaProfile* MediaProfile = Cast<UMediaProfile>(Object))
			{
				if (IMediaFrameworkUtilitiesModule* Module = FModuleManager::GetModulePtr<IMediaFrameworkUtilitiesModule>("MediaFrameworkUtilities"))
				{
					Module->GetProfileManager().SetCurrentMediaProfile(MediaProfile);
					UE_LOG(LogMediaFrameworkUtilities, Display, TEXT("Applied Media Profile: %s"), *ProfilePath);
				}
			}
			else
			{
				UE_LOG(LogMediaFrameworkUtilities, Error, TEXT("Object at path '%s' is not a Media Profile"), *ProfilePath);
			}
		}
		else
		{
			UE_LOG(LogMediaFrameworkUtilities, Error, TEXT("Failed to load Media Profile from path: %s"), *ProfilePath);
		}
	})
);

static FAutoConsoleCommand MediaProfileClearCmd(
	TEXT("MediaProfile.Clear"),
	TEXT("Clear the current Media Profile"),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (IMediaFrameworkUtilitiesModule* Module = FModuleManager::GetModulePtr<IMediaFrameworkUtilitiesModule>("MediaFrameworkUtilities"))
		{
			Module->GetProfileManager().SetCurrentMediaProfile(nullptr);
			UE_LOG(LogMediaFrameworkUtilities, Display, TEXT("Cleared Media Profile"));
		}
	})
);

/**
 * Implements the MediaFrameworkUtilitiesModule module.
 */
class FMediaFrameworkUtilitiesModule : public IMediaFrameworkUtilitiesModule
{
	FMediaProfileManager MediaProfileManager;
	FDelegateHandle InitHandle;

	virtual void StartupModule() override
	{
		RegisterSettings();
		ApplyStartupMediaProfile();
	}

	virtual void ShutdownModule() override
	{
		RemoveStartupMediaProfile();
		UnregisterSettings();
	}

	virtual IMediaProfileManager& GetProfileManager() override
	{
		return MediaProfileManager;
	}

	void RegisterSettings()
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

	void UnregisterSettings()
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

	void ApplyStartupMediaProfile()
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
						UE_LOG(LogMediaFrameworkUtilities, Display,
							TEXT("Loading Media Profile specified in CVar MediaUtils.StartupProfile: '%s'"), *MediaProfileName);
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

			MediaProfileManager.SetCurrentMediaProfile(MediaProfile);
		};

		if (FApp::CanEverRender() || GetDefault<UMediaProfileSettings>()->bApplyInCommandlet)
		{
			check(!(GEngine && GEngine->IsInitialized()));
			InitHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda(ApplyMediaProfile);
		}
	}

	void RemoveStartupMediaProfile()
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
};

IMPLEMENT_MODULE(FMediaFrameworkUtilitiesModule, MediaFrameworkUtilities);

#undef LOCTEXT_NAMESPACE
