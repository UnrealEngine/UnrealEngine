// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveLinkHubLauncherUtils.h"
#include "LiveLinkHubEditorSettings.h"

#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "LauncherPlatformModule.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/AsyncTaskNotification.h"
#include "Misc/DateTime.h"
#include "Misc/MessageDialog.h"
#include "Serialization/JsonTypes.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"


DECLARE_LOG_CATEGORY_CLASS(LogLiveLinkHubLauncher, Log, Log)

#define LOCTEXT_NAMESPACE "LiveLinkHubLauncher"


namespace UE::LiveLinkHubLauncherUtils::Private
{
	/**
	 * Check whether an installation record points to a usable LiveLinkHub install.
	 * @param InstalledApp	The installation record to validate.
	 * @return True if the install folder exists and the version matches the configured target version (if any).
	 */
	bool IsUsableInstallation(const FInstalledApp& InstalledApp)
	{
		if (InstalledApp.InstallLocation.IsEmpty() || !IFileManager::Get().DirectoryExists(*InstalledApp.InstallLocation))
		{
			return false;
		}

		const FString& TargetVersion = GetDefault<ULiveLinkHubEditorSettings>()->LiveLinkHubTargetVersion;
		return TargetVersion.IsEmpty() || InstalledApp.AppVersion == TargetVersion;
	}

	/**
	 * Find LiveLinkHub in the Epic Games Launcher v2 installation log.
	 * The file is append-only JSON lines: the last line for an installationId is its current state.
	 * @param AppName				The LiveLinkHub artifact id to look for.
	 * @param OutLiveLinkHubInfo	Filled with the most recently written complete installation.
	 * @return True if a usable installation was found.
	 */
	bool FindInLauncherV2Installations(const FString& AppName, FInstalledApp& OutLiveLinkHubInfo)
	{
#if PLATFORM_WINDOWS
		const FString InstallationsFile = FString(FPlatformProcess::UserSettingsDir()) / TEXT("com.epicgames.eglv2/installations.jsonl");

		TArray<FString> Lines;
		if (!FFileHelper::LoadFileToStringArray(Lines, *InstallationsFile))
		{
			return false;
		}

		TMap<FString, TSharedPtr<FJsonObject>> LatestRecordByInstallationId;
		for (const FString& Line : Lines)
		{
			TSharedPtr<FJsonObject> Record;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
			FString InstallationId;
			if (FJsonSerializer::Deserialize(Reader, Record) && Record.IsValid() && Record->TryGetStringField(TEXT("installationId"), InstallationId))
			{
				LatestRecordByInstallationId.Add(MoveTemp(InstallationId), Record);
			}
		}

		bool bFound = false;
		FDateTime LatestWrittenAt;
		for (const TPair<FString, TSharedPtr<FJsonObject>>& Pair : LatestRecordByInstallationId)
		{
			const FJsonObject& Record = *Pair.Value;

			bool bDeleted = false;
			bool bComplete = false;
			FString ArtifactId;
			if ((Record.TryGetBoolField(TEXT("deleted"), bDeleted) && bDeleted)
				|| !Record.TryGetBoolField(TEXT("complete"), bComplete) || !bComplete
				|| !Record.TryGetStringField(TEXT("artifactId"), ArtifactId) || ArtifactId != AppName)
			{
				continue;
			}

			FInstalledApp InstalledApp;
			InstalledApp.AppName = ArtifactId;
			InstalledApp.ArtifactId = MoveTemp(ArtifactId);
			Record.TryGetStringField(TEXT("dir"), InstalledApp.InstallLocation);
			Record.TryGetStringField(TEXT("namespace"), InstalledApp.NamespaceId);
			Record.TryGetStringField(TEXT("itemId"), InstalledApp.ItemId);
			Record.TryGetStringField(TEXT("version"), InstalledApp.AppVersion);

			if (!IsUsableInstallation(InstalledApp))
			{
				continue;
			}

			FString WrittenAtString;
			FDateTime WrittenAt;
			Record.TryGetStringField(TEXT("writtenAt"), WrittenAtString);
			FDateTime::ParseIso8601(*WrittenAtString, WrittenAt);

			if (!bFound || WrittenAt > LatestWrittenAt)
			{
				bFound = true;
				LatestWrittenAt = WrittenAt;
				OutLiveLinkHubInfo = MoveTemp(InstalledApp);
			}
		}

		return bFound;
#else
		return false;
#endif
	}

	/**
	 * Find LiveLinkHub in the Epic Games Launcher v1 per-install .item manifests.
	 * @param AppName				The LiveLinkHub app name to look for.
	 * @param OutLiveLinkHubInfo	Filled with the first complete installation found.
	 * @return True if a usable installation was found.
	 */
	bool FindInLauncherItemManifests(const FString& AppName, FInstalledApp& OutLiveLinkHubInfo)
	{
		const FString ManifestsDir = FString(FPlatformProcess::ApplicationSettingsDir()) / TEXT("EpicGamesLauncher/Data/Manifests");

		TArray<FString> ItemFiles;
		IFileManager::Get().FindFiles(ItemFiles, *(ManifestsDir / TEXT("*.item")), true, false);

		for (const FString& ItemFile : ItemFiles)
		{
			FString ItemText;
			if (!FFileHelper::LoadFileToString(ItemText, *(ManifestsDir / ItemFile)))
			{
				continue;
			}

			TSharedPtr<FJsonObject> Item;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ItemText);
			if (!FJsonSerializer::Deserialize(Reader, Item) || !Item.IsValid())
			{
				continue;
			}

			FInstalledApp InstalledApp;
			bool bIsIncompleteInstall = false;
			if (!Item->TryGetStringField(TEXT("AppName"), InstalledApp.AppName) || InstalledApp.AppName != AppName
				|| (Item->TryGetBoolField(TEXT("bIsIncompleteInstall"), bIsIncompleteInstall) && bIsIncompleteInstall))
			{
				continue;
			}

			InstalledApp.ArtifactId = InstalledApp.AppName;
			Item->TryGetStringField(TEXT("InstallLocation"), InstalledApp.InstallLocation);
			Item->TryGetStringField(TEXT("CatalogNamespace"), InstalledApp.NamespaceId);
			Item->TryGetStringField(TEXT("CatalogItemId"), InstalledApp.ItemId);
			Item->TryGetStringField(TEXT("AppVersionString"), InstalledApp.AppVersion);

			if (IsUsableInstallation(InstalledApp))
			{
				OutLiveLinkHubInfo = MoveTemp(InstalledApp);
				return true;
			}
		}

		return false;
	}

	/**
	 * Find LiveLinkHub in the legacy LauncherInstalled.dat list. Recent launchers no longer keep it up to date.
	 * @param AppName				The LiveLinkHub app name to look for.
	 * @param OutLiveLinkHubInfo	Filled with the first matching installation found.
	 * @return True if a usable installation was found.
	 */
	bool FindInLegacyInstalledList(const FString& AppName, FInstalledApp& OutLiveLinkHubInfo)
	{
		const FString InstalledListFile = FString(FPlatformProcess::ApplicationSettingsDir()) / TEXT("UnrealEngineLauncher/LauncherInstalled.dat");

		FString InstalledText;
		if (!FFileHelper::LoadFileToString(InstalledText, *InstalledListFile))
		{
			return false;
		}

		TSharedPtr<FJsonObject> RootObject;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(InstalledText);
		const TArray<TSharedPtr<FJsonValue>>* InstallationList = nullptr;
		if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid() || !RootObject->TryGetArrayField(TEXT("InstallationList"), InstallationList))
		{
			return false;
		}

		for (const TSharedPtr<FJsonValue>& InstallationValue : *InstallationList)
		{
			const TSharedPtr<FJsonObject>* InstallationItem = nullptr;
			FInstalledApp InstalledApp;
			if (!InstallationValue.IsValid() || !InstallationValue->TryGetObject(InstallationItem)
				|| !(*InstallationItem)->TryGetStringField(TEXT("AppName"), InstalledApp.AppName) || InstalledApp.AppName != AppName)
			{
				continue;
			}

			(*InstallationItem)->TryGetStringField(TEXT("InstallLocation"), InstalledApp.InstallLocation);
			(*InstallationItem)->TryGetStringField(TEXT("AppVersion"), InstalledApp.AppVersion);
			(*InstallationItem)->TryGetStringField(TEXT("NamespaceId"), InstalledApp.NamespaceId);
			(*InstallationItem)->TryGetStringField(TEXT("ItemId"), InstalledApp.ItemId);
			(*InstallationItem)->TryGetStringField(TEXT("ArtifactId"), InstalledApp.ArtifactId);

			if (IsUsableInstallation(InstalledApp))
			{
				OutLiveLinkHubInfo = MoveTemp(InstalledApp);
				return true;
			}
		}

		return false;
	}
}

bool UE::LiveLinkHubLauncherUtils::FindLiveLinkHubInstallation(FInstalledApp& OutLiveLinkHubInfo)
{
	const FString& AppName = GetDefault<ULiveLinkHubEditorSettings>()->LiveLinkHubAppName;
	if (AppName.IsEmpty())
	{
		return false;
	}

	// Launcher v2 does not write the v1 files, and v1 no longer keeps LauncherInstalled.dat up to date, so check the authoritative sources first.
	if (Private::FindInLauncherV2Installations(AppName, OutLiveLinkHubInfo))
	{
		UE_LOGF(LogLiveLinkHubLauncher, Log, "Found Live Link Hub %ls in the Epic Games Launcher v2 installations at %ls.", *OutLiveLinkHubInfo.AppVersion, *OutLiveLinkHubInfo.InstallLocation);
		return true;
	}

	if (Private::FindInLauncherItemManifests(AppName, OutLiveLinkHubInfo))
	{
		UE_LOGF(LogLiveLinkHubLauncher, Log, "Found Live Link Hub %ls in the Epic Games Launcher manifests at %ls.", *OutLiveLinkHubInfo.AppVersion, *OutLiveLinkHubInfo.InstallLocation);
		return true;
	}

	if (Private::FindInLegacyInstalledList(AppName, OutLiveLinkHubInfo))
	{
		UE_LOGF(LogLiveLinkHubLauncher, Log, "Found Live Link Hub %ls in LauncherInstalled.dat at %ls.", *OutLiveLinkHubInfo.AppVersion, *OutLiveLinkHubInfo.InstallLocation);
		return true;
	}

	return false;
}

void UE::LiveLinkHubLauncherUtils::OpenLiveLinkHub()
{
	FAsyncTaskNotificationConfig NotificationConfig;
	NotificationConfig.bKeepOpenOnFailure = true;
	NotificationConfig.TitleText = LOCTEXT("LaunchingLiveLinkHub", "Launching Live Link Hub...");
	NotificationConfig.LogCategory = &LogLiveLinkHubLauncher;

	FAsyncTaskNotification Notification(NotificationConfig);
	const FText LaunchLiveLinkHubErrorTitle = LOCTEXT("LaunchLiveLinkHubErrorTitle", "Failed to Launch LiveLinkhub.");

	// Try getting the livelinkhub app location by reading a registry key.
	if (GetDefault<ULiveLinkHubEditorSettings>()->bDetectLiveLinkHubExecutable)
	{
		ILauncherPlatform* LauncherPlatform = FLauncherPlatformModule::Get();

		UE::LiveLinkHubLauncherUtils::FInstalledApp LiveLinkHubApp;
		if (UE::LiveLinkHubLauncherUtils::FindLiveLinkHubInstallation(LiveLinkHubApp))
		{
			// Found a LiveLinkHub installation from the launcher, so launch it that way.

			const FString LaunchLink = TEXT("apps") / LiveLinkHubApp.NamespaceId + TEXT("%3A") + LiveLinkHubApp.ItemId + TEXT("%3A") + LiveLinkHubApp.AppName + TEXT("?action=launch&silent=true");
			FOpenLauncherOptions OpenOptions(LaunchLink);
			if (!LauncherPlatform->OpenLauncher(OpenOptions))
			{
				Notification.SetComplete(
					LaunchLiveLinkHubErrorTitle,
					LOCTEXT("LaunchLiveLinkHubError_CouldNotOpenLauncher", "Could not launch Live Link Hub through the Epic Games Store."),
					false
				);

			}
			else
			{
				Notification.SetComplete(
					LOCTEXT("LiveLinkHubLaunchSuccessTitle", "Launched Live Link Hub."),
					LOCTEXT("LaunchLiveLinkHubError_LaunchSuccess", "Launching Liv Link Hub through the Epic Games Store."),
					true
				);
			}
		}
		else
		{
			const EAppReturnType::Type Choice = FMessageDialog::Open(EAppMsgType::YesNo, LOCTEXT("InstallThroughEGS", "Live Link Hub is not currently installed, do you want to install it through the Epic Games Store?"));

			if (Choice == EAppReturnType::Yes)
			{
				// Could not find LiveLinkHub from the launcher. Prompt the user to open the EGS and install it.
				if (!GetDefault<ULiveLinkHubEditorSettings>()->LiveLinkHubStorePage.IsEmpty())
				{
					FOpenLauncherOptions OpenOptions(GetDefault<ULiveLinkHubEditorSettings>()->LiveLinkHubStorePage);
					if (!LauncherPlatform->OpenLauncher(OpenOptions))
					{
						Notification.SetComplete(
							LaunchLiveLinkHubErrorTitle,
							LOCTEXT("LaunchLiveLinkHubError_CouldNotFindHubStorePage", "Could not find the Live Link Hub page on the Epic Games Store."),
							false
						);
					}
					else
					{
						Notification.SetComplete(
							LaunchLiveLinkHubErrorTitle,
							LOCTEXT("LaunchLiveLinkHub_LaunchFromStore", "Opening Epic Games Store to the Live Link Hub page."),
							true
						);
					}

				}
				else
				{
					Notification.SetComplete(
						LaunchLiveLinkHubErrorTitle,
						LOCTEXT("LaunchLiveLinkHubError_EmptyConfig", "Could not find the Live Link Hub page on the Epic Games Store, missing configuration for the store page."),
						false
					);

				}
			}
			else
			{
				Notification.SetComplete(
					LaunchLiveLinkHubErrorTitle,
					LOCTEXT("LaunchLiveLinkHub_DidNotLaunchFromStore", "Live Link Hub could not be launched since it wasn't installed."),
					false
				);
			}

		}

		return;
	}

	// Find livelink hub executable location for our build configuration
	FString LiveLinkHubPath = FPlatformProcess::GenerateApplicationPath(TEXT("LiveLinkHub"), FApp::GetBuildConfiguration());

	// Validate it exists and fall back to development if it doesn't.
	if (!IFileManager::Get().FileExists(*LiveLinkHubPath))
	{
		LiveLinkHubPath = FPlatformProcess::GenerateApplicationPath(TEXT("LiveLinkHub"), EBuildConfiguration::Development);

		// If it still doesn't exist, fall back to the shipping executable.
		if (!IFileManager::Get().FileExists(*LiveLinkHubPath))
		{
			LiveLinkHubPath = FPlatformProcess::GenerateApplicationPath(TEXT("LiveLinkHub"), EBuildConfiguration::Shipping);
		}
	}

	if (!IFileManager::Get().FileExists(*LiveLinkHubPath))
	{
		Notification.SetComplete(
			LaunchLiveLinkHubErrorTitle,
			LOCTEXT("LaunchLiveLinkHubError_ExecutableMissing", "Could not find the executable. Have you compiled the Live Link Hub app?"),
			false
		);

		return;
	}

	// Validate we do not have it running locally
	const FString AppName = FPaths::GetCleanFilename(LiveLinkHubPath);
	if (FPlatformProcess::IsApplicationRunning(*AppName))
	{
		Notification.SetComplete(
			LaunchLiveLinkHubErrorTitle,
			LOCTEXT("LaunchLiveLinkHubError_AlreadyRunning", "A Live Link Hub instance is already running."),
			false
		);
		return;
	}

	constexpr bool bLaunchDetached = true;
	constexpr bool bLaunchHidden = false;
	constexpr bool bLaunchReallyHidden = false;

	const FProcHandle ProcHandle = FPlatformProcess::CreateProc(*LiveLinkHubPath, TEXT(""), bLaunchDetached, bLaunchHidden, bLaunchReallyHidden, nullptr, 0, nullptr, nullptr, nullptr);
	if (ProcHandle.IsValid())
	{
		Notification.SetComplete(
			LOCTEXT("LaunchedLiveLinkHub", "Launched Live Link Hub"), FText(), true);

		return;
	}
	else // Very unlikely in practice, but possible in theory.
	{
		Notification.SetComplete(
			LaunchLiveLinkHubErrorTitle,
			LOCTEXT("LaunchLiveLinkHubError_InvalidHandle", "Failed to create the Live Link Hub process."),
			false);
	}
}

#undef LOCTEXT_NAMESPACE /*LiveLinkHubLauncher*/ 
