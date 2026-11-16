// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactDownloadManagerSettings.h"

#include "CoreGlobals.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/IConsoleManager.h"
#include "ISettingsModule.h"
#include "Logging/MessageLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "UObject/UnrealType.h"

#include "ArtifactDownloadManagerLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ArtifactDownloadManagerSettings)

#define LOCTEXT_NAMESPACE "ArtifactDownloadManagerSettings"

#if !UE_BUILD_SHIPPING
namespace UE::ArtifactDownloadManager::Private
{
bool IsIpv6Char(const TCHAR C)
{
	return FChar::IsHexDigit(C) || C == TEXT(':') || C == TEXT('.');
}

/** True for an ASCII https URL with a server, a valid port if any, and no credentials or query. */
bool IsUsableServiceUrl(const FString& Url)
{
	if (!Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) || !FCString::IsPureAnsi(*Url) || Algo::AnyOf(Url, &FChar::IsWhitespace))
	{
		return false;
	}

	// The URL never needs a secret.
	int32 Index = INDEX_NONE;
	if (Url.FindChar(TEXT('?'), Index) || Url.FindChar(TEXT('#'), Index))
	{
		return false;
	}
	FStringView Authority = FStringView(Url).RightChop(8);
	if (Authority.FindChar(TEXT('/'), Index))
	{
		Authority.LeftInline(Index);
	}
	if (Authority.FindChar(TEXT('@'), Index))
	{
		return false;
	}

	// Split the host from an optional ":port". An IPv6 host is in brackets.
	FStringView Host = Authority;
	FStringView PortText;
	if (Authority.StartsWith(TEXT("[")))
	{
		if (!Authority.FindChar(TEXT(']'), Index))
		{
			return false;
		}
		Host = Authority.Left(Index + 1);
		PortText = Authority.RightChop(Index + 1);
		const FStringView Address = Host.Mid(1, Host.Len() - 2);
		if (Address.IsEmpty() || !Algo::AllOf(Address, &IsIpv6Char))
		{
			return false;
		}
	}
	else
	{
		if (Authority.FindChar(TEXT(':'), Index))
		{
			Host = Authority.Left(Index);
			PortText = Authority.RightChop(Index);
		}
		if (Host.IsEmpty() || Host.FindChar(TEXT('['), Index) || Host.FindChar(TEXT(']'), Index))
		{
			return false;
		}
	}

	if (PortText.IsEmpty())
	{
		return true;
	}
	const FStringView Port = PortText.RightChop(1);
	if (!PortText.StartsWith(TEXT(":")) || Port.IsEmpty() || Port.Len() > 5 || !Algo::AllOf(Port, &FChar::IsDigit))
	{
		return false;
	}
	const int32 PortNumber = FCString::Atoi(*FString(Port));
	return PortNumber >= 1 && PortNumber <= 65535;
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
		UE_LOGF(
		    LogArtifactDownloadManager, Error, "The custom service URL must start with https:// and name a server, with no credentials, query, fragment or bad port."
		);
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

void UArtifactDownloadManagerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName Name = PropertyChangedEvent.GetMemberPropertyName();
	if (Name == GET_MEMBER_NAME_CHECKED(UArtifactDownloadManagerSettings, Environment)
	    || Name == GET_MEMBER_NAME_CHECKED(UArtifactDownloadManagerSettings, CustomUrl))
	{
		FString Url;
		if (!GetServiceUrl(Url))
		{
			// The value is not shown, it may hold credentials.
			FMessageLog Log(TEXT("EditorErrors"));
			if (Environment == EArtifactServiceEnvironment::CustomUrl)
			{
				Log.Error(LOCTEXT(
				    "BadCustomUrl",
				    "Artifact Download Manager: the custom service URL must start with https:// and name a server, with no credentials, query, "
				    "fragment or bad port."
				));
			}
			else
			{
				Log.Error(LOCTEXT("ServiceNotAvailable", "Artifact Download Manager: the chosen service is not available in this build."));
			}
			Log.Notify();
		}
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
		        // Server only, a path may hold a secret.
		        UE_LOGF(LogArtifactDownloadManager, Display, "Hosted content service: %ls.", *FGenericPlatformHttp::GetUrlBase(Url));
	        }
        }
    )
);
#endif

#undef LOCTEXT_NAMESPACE
