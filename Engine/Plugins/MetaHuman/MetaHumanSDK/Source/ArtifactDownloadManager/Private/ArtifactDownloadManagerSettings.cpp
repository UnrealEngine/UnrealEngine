// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactDownloadManagerSettings.h"

#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/IConsoleManager.h"
#include "ISettingsModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"

#include "ArtifactDownloadManagerCommon.h"
#include "ArtifactDownloadManagerLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ArtifactDownloadManagerSettings)

#if !UE_BUILD_SHIPPING
namespace UE::ArtifactDownloadManager::Private
{
/** https with a host. */
bool IsUsableServiceUrl(const FString& Url)
{
	return IsHttpsUrl(Url) && !FGenericPlatformHttp::GetUrlDomain(Url).IsEmpty();
}
} // namespace UE::ArtifactDownloadManager::Private
#endif

bool UArtifactDownloadManagerSettings::GetServiceUrl(FString& OutUrl) const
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
			UE_LOGF(LogArtifactDownloadManager, Error, "Service '%ls' is not available in this build.", HostKey);
			OutUrl.Reset();
			return false;
		}
		OutUrl.TrimStartAndEndInline();
		OutUrl.RemoveFromEnd(TEXT("/"));
		if (!UE::ArtifactDownloadManager::Private::IsUsableServiceUrl(OutUrl))
		{
			// The value is not logged.
			UE_LOGF(LogArtifactDownloadManager, Error, "Service '%ls' has a bad URL in the Editor ini.", HostKey);
			OutUrl.Reset();
			return false;
		}
		return true;
	}

	OutUrl = CustomUrl.TrimStartAndEnd();
	OutUrl.RemoveFromEnd(TEXT("/"));
	if (!UE::ArtifactDownloadManager::Private::IsUsableServiceUrl(OutUrl))
	{
		// The value is not logged, it may hold credentials.
		UE_LOGF(LogArtifactDownloadManager, Error, "The custom service URL must start with https:// and name a server.");
		OutUrl.Reset();
		return false;
	}
	return true;
#endif
}

FName UArtifactDownloadManagerSettings::GetContainerName() const
{
	return TEXT("Editor");
}

FName UArtifactDownloadManagerSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

bool UArtifactDownloadManagerSettings::SupportsAutoRegistration() const
{
	return false;
}

#if !UE_BUILD_SHIPPING
namespace UE::ArtifactDownloadManager::Private
{
bool bShowSettingsPage = false;

void OnShowSettingsPageChanged(IConsoleVariable* Variable)
{
	// The module is not ready while its DLL loads.
	if (FModuleManager::Get().IsModuleLoaded(TEXT("ArtifactDownloadManager")))
	{
		UArtifactDownloadManagerSettings::UpdateSettingsPage(true);
	}
}

FAutoConsoleVariableRef CVarShowSettingsPage(
    TEXT("ArtifactDownloadManager.ShowSettings"),
    bShowSettingsPage,
    TEXT("Show the Artifact Download Manager page in Editor Preferences."),
    FConsoleVariableDelegate::CreateStatic(&OnShowSettingsPageChanged)
);
} // namespace UE::ArtifactDownloadManager::Private

void UArtifactDownloadManagerSettings::UpdateSettingsPage(const bool bModuleRunning)
{
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (SettingsModule == nullptr)
	{
		return;
	}

	UArtifactDownloadManagerSettings* Settings = GetMutableDefault<UArtifactDownloadManagerSettings>();
	const FName Container = Settings->GetContainerName();
	const FName Category = Settings->GetCategoryName();
	const FName Section = Settings->GetSectionName();
	if (bModuleRunning && UE::ArtifactDownloadManager::Private::bShowSettingsPage)
	{
		SettingsModule->RegisterSettings(Container, Category, Section, Settings->GetSectionText(), Settings->GetSectionDescription(), Settings);
	}
	else
	{
		SettingsModule->UnregisterSettings(Container, Category, Section);
	}
}

bool UArtifactDownloadManagerSettings::SetEnvironmentFromArgs(const TArray<FString>& Args)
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
		UE_LOGF(LogArtifactDownloadManager, Error, "Unknown environment. Use prod, gamedev, ci or custom.");
		return false;
	}

	const int32 MaxArgs = NewEnvironment == EArtifactServiceEnvironment::CustomUrl ? 2 : 1;
	if (Args.Num() > MaxArgs)
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Too many arguments. Only custom takes a URL.");
		return false;
	}

	if (Args.Num() == 2)
	{
		CustomUrl = Args[1];
	}
	Environment = NewEnvironment;
	return true;
}

static FAutoConsoleCommand GArtifactDownloadManagerSetEnvironmentCommand(
    TEXT("ArtifactDownloadManager.SetEnvironment"),
    TEXT("Switch the hosted content service: prod, gamedev, ci, or custom with an optional URL."),
    FConsoleCommandWithArgsDelegate::CreateLambda(
        [](const TArray<FString>& Args)
        {
	        UArtifactDownloadManagerSettings* Settings = GetMutableDefault<UArtifactDownloadManagerSettings>();
	        if (!Settings->SetEnvironmentFromArgs(Args))
	        {
		        return;
	        }
	        Settings->SaveConfig();
	        UE_LOGF(
	            LogArtifactDownloadManager, Display, "Service environment set to %ls.", *UEnum::GetDisplayValueAsText(Settings->Environment).ToString()
	        );

	        // Report a bad custom URL now, not on the first request.
	        FString Url;
	        if (Settings->GetServiceUrl(Url))
	        {
		        // Scheme, host and port only: the rest may hold a secret.
		        UE_LOGF(LogArtifactDownloadManager, Display, "Hosted content service: %ls.", *UE::ArtifactDownloadManager::GetUrlOriginForLog(Url));
	        }
        }
    )
);
#endif
