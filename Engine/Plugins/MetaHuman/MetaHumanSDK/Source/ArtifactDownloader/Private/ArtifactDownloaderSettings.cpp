// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactDownloaderSettings.h"

#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/IConsoleManager.h"
#include "ISettingsModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"

#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ArtifactDownloaderSettings)

#if !UE_BUILD_SHIPPING
namespace UE::ArtifactDownloader::Private
{
/** https with a host. */
bool IsUsableServiceUrl(const FString& Url)
{
	return IsHttpsUrl(Url) && !FGenericPlatformHttp::GetUrlDomain(Url).IsEmpty();
}
} // namespace UE::ArtifactDownloader::Private
#endif

bool UArtifactDownloaderSettings::GetServiceUrl(FString& OutUrl) const
{
#if UE_BUILD_SHIPPING
	OutUrl = ProductionUrl;
	return true;
#else
	// Internal hosts come from a restricted ini, not from code.
	const TCHAR* HostKey = nullptr;
	switch (Environment)
	{
	case EArtifactServiceEnvironment::Gamedev:
		HostKey = TEXT("Gamedev");
		break;
	case EArtifactServiceEnvironment::CI:
		HostKey = TEXT("CI");
		break;
	case EArtifactServiceEnvironment::CustomUrl:
		break;
	default:
		OutUrl = ProductionUrl;
		return true;
	}

	if (HostKey != nullptr)
	{
		if (!GConfig->GetString(HostsSection, HostKey, OutUrl, GEditorIni))
		{
			UE_LOGF(LogArtifactDownloader, Error, "Service '%ls' is not available in this build.", HostKey);
			OutUrl.Reset();
			return false;
		}
		OutUrl.TrimStartAndEndInline();
		OutUrl.RemoveFromEnd(TEXT("/"));
		if (!UE::ArtifactDownloader::Private::IsUsableServiceUrl(OutUrl))
		{
			// The value is not logged.
			UE_LOGF(LogArtifactDownloader, Error, "Service '%ls' has a bad URL in the Editor ini.", HostKey);
			OutUrl.Reset();
			return false;
		}
		return true;
	}

	OutUrl = CustomUrl.TrimStartAndEnd();
	OutUrl.RemoveFromEnd(TEXT("/"));
	if (!UE::ArtifactDownloader::Private::IsUsableServiceUrl(OutUrl))
	{
		// The value is not logged, it may hold credentials.
		UE_LOGF(LogArtifactDownloader, Error, "The custom service URL must start with https:// and name a server.");
		OutUrl.Reset();
		return false;
	}
	return true;
#endif
}

FName UArtifactDownloaderSettings::GetContainerName() const
{
	return TEXT("Editor");
}

FName UArtifactDownloaderSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

bool UArtifactDownloaderSettings::SupportsAutoRegistration() const
{
	return false;
}

#if !UE_BUILD_SHIPPING
namespace UE::ArtifactDownloader::Private
{
bool bShowSettingsPage = false;

void OnShowSettingsPageChanged(IConsoleVariable* Variable)
{
	// The module is not ready while its DLL loads.
	if (FModuleManager::Get().IsModuleLoaded(TEXT("ArtifactDownloader")))
	{
		UArtifactDownloaderSettings::UpdateSettingsPage(true);
	}
}

FAutoConsoleVariableRef CVarShowSettingsPage(
    TEXT("ArtifactDownloader.ShowSettings"),
    bShowSettingsPage,
    TEXT("Show the Artifact Downloader page in Editor Preferences."),
    FConsoleVariableDelegate::CreateStatic(&OnShowSettingsPageChanged)
);
} // namespace UE::ArtifactDownloader::Private

void UArtifactDownloaderSettings::UpdateSettingsPage(const bool bModuleRunning)
{
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (SettingsModule == nullptr)
	{
		return;
	}

	UArtifactDownloaderSettings* Settings = GetMutableDefault<UArtifactDownloaderSettings>();
	const FName Container = Settings->GetContainerName();
	const FName Category = Settings->GetCategoryName();
	const FName Section = Settings->GetSectionName();
	if (bModuleRunning && UE::ArtifactDownloader::Private::bShowSettingsPage)
	{
		SettingsModule->RegisterSettings(Container, Category, Section, Settings->GetSectionText(), Settings->GetSectionDescription(), Settings);
	}
	else
	{
		SettingsModule->UnregisterSettings(Container, Category, Section);
	}
}

bool UArtifactDownloaderSettings::SetEnvironmentFromArgs(const TArray<FString>& Args)
{
	const FString Name = Args.IsEmpty() ? FString() : Args[0];
	EArtifactServiceEnvironment NewEnvironment = EArtifactServiceEnvironment::Production;
	if (Name == TEXT("gamedev"))
	{
		NewEnvironment = EArtifactServiceEnvironment::Gamedev;
	}
	else if (Name == TEXT("ci"))
	{
		NewEnvironment = EArtifactServiceEnvironment::CI;
	}
	else if (Name == TEXT("custom"))
	{
		NewEnvironment = EArtifactServiceEnvironment::CustomUrl;
	}
	else if (Name != TEXT("prod"))
	{
		// The argument is not logged, it may be a URL with credentials.
		UE_LOGF(LogArtifactDownloader, Error, "Unknown environment. Use prod, gamedev, ci or custom.");
		return false;
	}

	const int32 MaxArgs = NewEnvironment == EArtifactServiceEnvironment::CustomUrl ? 2 : 1;
	if (Args.Num() > MaxArgs)
	{
		UE_LOGF(LogArtifactDownloader, Error, "Too many arguments. Only custom takes a URL.");
		return false;
	}

	if (Args.Num() == 2)
	{
		CustomUrl = Args[1];
	}
	Environment = NewEnvironment;
	return true;
}

static FAutoConsoleCommand GArtifactDownloaderSetEnvironmentCommand(
    TEXT("ArtifactDownloader.SetEnvironment"),
    TEXT("Switch the hosted content service: prod, gamedev, ci, or custom with an optional URL."),
    FConsoleCommandWithArgsDelegate::CreateLambda(
        [](const TArray<FString>& Args)
        {
	        UArtifactDownloaderSettings* Settings = GetMutableDefault<UArtifactDownloaderSettings>();
	        if (!Settings->SetEnvironmentFromArgs(Args))
	        {
		        return;
	        }
	        Settings->SaveConfig();
	        UE_LOGF(LogArtifactDownloader, Display, "Service environment set to %ls.", *UEnum::GetDisplayValueAsText(Settings->Environment).ToString());

	        // Report a bad custom URL now, not on the first request.
	        FString Url;
	        if (Settings->GetServiceUrl(Url))
	        {
		        // Scheme, host and port only: the rest may hold a secret.
		        UE_LOGF(LogArtifactDownloader, Display, "Hosted content service: %ls.", *UE::ArtifactDownloader::GetUrlOriginForLog(Url));
	        }
        }
    )
);
#endif
