// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Experimental/ZenServerInterface.h"

#include "ZenBackendUtils.h"
#include "ZenSerialization.h"
#include "ZenServerHttp.h"
#include "ZenVerbCommand.h"
#include "ZenVersion.h"

#include "AnalyticsEventAttribute.h"
#include "Async/Async.h"
#include "Async/UniqueLock.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/Platform.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Logging/StructuredLog.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/Parse.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryValidation.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "String/Find.h"
#include "String/LexFromString.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

#if PLATFORM_WINDOWS
#	include "Windows/AllowWindowsPlatformTypes.h"
#	include <Windows.h>
#	include "Windows/HideWindowsPlatformTypes.h"
#	include <accctrl.h>
#	include <AclAPI.h>
#endif

#if PLATFORM_MAC
#	include "Mac/MacSystemIncludes.h"
#endif

#define ALLOW_SETTINGS_OVERRIDE_FROM_COMMANDLINE			(UE_SERVER || !(UE_BUILD_SHIPPING))

namespace UE::Zen
{

FZenServiceEndpoint::FZenServiceEndpoint(FStringView InName, uint16 InPort)
: Name(InName)
, Port(InPort)
{
	if (InName.EndsWith(TEXT(".sock")))
	{
		checkf(Port == 0, TEXT("Host name appears to be a Unix socket path (contains slashes) and therefore port should be 0"));
		SocketType = ESocketType::Unix;
	}
}

FStringView FZenServiceEndpoint::GetHostName() const
{
	return (GetSocketType() == ESocketType::Tcp) ? Name : TEXTVIEW("localhost");
}

FString FZenServiceEndpoint::GetURL() const
{
	TStringBuilder<128> Builder;
	Builder << TEXTVIEW("http://");
	Builder << GetHostName();
	// Written for an unresolved TCP endpoint too: an omitted port would turn it into the HTTP default.
	if (GetSocketType() == ESocketType::Tcp)
	{
		Builder << TEXT(":") << Port;
	}
	return FString(Builder);
}

struct FZenServiceLink
{
	FString ServicePath;
	FString UtilityPath;
	FZenVersion Version;

	operator bool() const
	{
		return !ServicePath.IsEmpty() && !UtilityPath.IsEmpty() && Version;
	}

	static FZenServiceLink Read(const FString& Filename)
	{
		FString JsonText;
		if (FFileHelper::LoadFileToString(JsonText, *Filename))
		{
			TSharedPtr<FJsonObject> JsonObject;
			TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(JsonText);
			if (FJsonSerializer::Deserialize(Reader, JsonObject) && JsonObject.IsValid())
			{
				FString ServicePath = JsonObject->GetFieldUntyped(TEXT("ServicePath"))->AsString();
				FString UtilityPath = JsonObject->GetFieldUntyped(TEXT("UtilityPath"))->AsString();
				auto VersionObject = JsonObject->GetFieldUntyped(TEXT("Version"))->AsObject();
				if (VersionObject)
				{
					uint32_t MajorVersion = static_cast<uint32_t>(VersionObject->TryGetField(TEXT("Major"))->AsNumber());
					uint32_t MinorVersion = static_cast<uint32_t>(VersionObject->TryGetField(TEXT("Minor"))->AsNumber());
					uint32_t PatchVersion = static_cast<uint32_t>(VersionObject->TryGetField(TEXT("Patch"))->AsNumber());
					FString Details = VersionObject->TryGetField(TEXT("Details"))->AsString();
					return FZenServiceLink{
						.ServicePath = ServicePath,
						.UtilityPath = UtilityPath,
						.Version = FZenVersion{
							.MajorVersion = MajorVersion,
							.MinorVersion = MinorVersion,
							.PatchVersion = PatchVersion,
							.Details = Details}
					};
				}
			}
		}
		return {};
	}

	static bool Write(const FZenServiceLink& Link, const FString& Filename)
	{
		FString JsonTcharText;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonTcharText);
		Writer->WriteObjectStart();

		Writer->WriteValue(TEXT("ServicePath"), Link.ServicePath);
		Writer->WriteValue(TEXT("UtilityPath"), Link.UtilityPath);

		Writer->WriteObjectStart(TEXT("Version"));
		Writer->WriteValue(TEXT("Major"), Link.Version.MajorVersion);
		Writer->WriteValue(TEXT("Minor"), Link.Version.MinorVersion);
		Writer->WriteValue(TEXT("Patch"), Link.Version.PatchVersion);
		Writer->WriteValue(TEXT("Details"), Link.Version.Details);
		Writer->WriteObjectEnd();

		Writer->WriteObjectEnd();
		Writer->Close();

		return FFileHelper::SaveStringToFile(JsonTcharText, *Filename);
	}
};

static FString
GetLocalZenRootPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::UserSettingsDir(), *FApp::GetEpicProductIdentifier(), TEXT("Common")) + TEXT("/"));
}

static FString
GetServiceExecutableName()
{
	return
#if PLATFORM_WINDOWS
		TEXT("zenserver.exe")
#else
		TEXT("zenserver")
#endif
		;
}

static FString
GetUtilityExecutableName()
{
	return
#if PLATFORM_WINDOWS
		TEXT("zen.exe")
#else
		TEXT("zen")
#endif
		;
}

static FString
GetOidcTokenExecutableName()
{
	return
#if PLATFORM_WINDOWS
		TEXT("OidcToken.exe")
#else
		TEXT("OidcToken")
#endif
		;
}

static FString
GetSystemInstallPath(const FSystemServiceSettings& InSettings)
{
	FString InstallPath = InSettings.InstallPath.IsEmpty() ? FPaths::Combine(FPlatformProcess::ApplicationSettingsDir(), TEXT("Zen/")) : InSettings.InstallPath;
	return FPaths::ConvertRelativePathToFull(InstallPath);
}

static FString
GetSystemServiceInstallPath(const FSystemServiceSettings& InSettings)
{
	return FPaths::ConvertRelativePathToFull(GetSystemInstallPath(InSettings), GetServiceExecutableName());
}

static FString
GetSystemUtilityInstallPath(const FSystemServiceSettings& InSettings)
{
	return FPaths::ConvertRelativePathToFull(GetSystemInstallPath(InSettings), GetUtilityExecutableName());
}

static FString
GetSystemServiceVersionCachePath(const FSystemServiceSettings& InSettings)
{
	FString InstallUtilityPath = GetSystemUtilityInstallPath(InSettings);
	FString InstallVersionCache = FPaths::SetExtension(InstallUtilityPath, TEXT("version"));
	return InstallVersionCache;
}

namespace Private
{
static FString LocalInstallPathOverride;
#if WITH_LOW_LEVEL_TESTS
static bool bUseInstalledBinariesForTesting = false;

void
SetUseInstalledBinariesForTesting(bool bEnabled)
{
	bUseInstalledBinariesForTesting = bEnabled;
}
#endif

void
SetLocalInstallPathOverride(const FString& Path)
{
	checkf(LocalInstallPathOverride.IsEmpty() || Path.IsEmpty(), TEXT("Local Zen install path override already set to %s"), *LocalInstallPathOverride);
	UE_LOGF(LogZenServiceInstance, Display, "Setting local install path override to %ls", *Path);
	LocalInstallPathOverride = Path;
}

FString
GetLocalInstallPathOverride()
{
	return LocalInstallPathOverride;
}

static std::atomic<bool> bMigrateOffSystemServiceForTesting{false};
static std::atomic<bool> bDiscardNextZenUpResultForTesting{false};

#if WITH_LOW_LEVEL_TESTS
void
SetSystemServiceMigrationForTesting(bool bEnabled)
{
	bMigrateOffSystemServiceForTesting.store(bEnabled);
}

void
DiscardNextZenUpResultForTesting()
{
	bDiscardNextZenUpResultForTesting.store(true);
}
#endif

}

static FString
GetLocalInstallPath()
{
	return Private::GetLocalInstallPathOverride().IsEmpty() ? FPaths::ConvertRelativePathToFull(FPaths::Combine(GetLocalZenRootPath(), TEXT("Zen\\Install"))) : Private::GetLocalInstallPathOverride();
}

static FString
GetServiceLinkPath()
{
	return FPaths::Combine(GetLocalInstallPath(), TEXT("zen.link"));
}

static FString
GetServicePluginsConfigPath()
{
	const int PluginsConfigVersion = 1;
	return FPaths::Combine(GetLocalInstallPath(), FString::Printf(TEXT("zen_plugins_v%d.json"), PluginsConfigVersion));
}

static FString
GetServicePluginsVersionInfoPath()
{
	return FPaths::Combine(GetLocalInstallPath(), TEXT("zen_plugin_versions.json"));
}

static FString
GetSecurityConfigPath(const FString& InstallPath)
{
	return FPaths::Combine(InstallPath, TEXT("security-config.json"));
}

static FString
BuildSecurityConfigJson(const TSharedPtr<FJsonObject>& AuthObject)
{
	FString Json;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteObjectStart(TEXT("http"));
	Writer->WriteObjectStart(TEXT("root"));
	Writer->WriteObjectStart(TEXT("filter"));

	FString AuthType;
	if (AuthObject->TryGetStringField(TEXT("type"), AuthType) && AuthType == TEXT("password"))
	{
		FString Username;
		FString Password;
		AuthObject->TryGetStringField(TEXT("username"), Username);
		AuthObject->TryGetStringField(TEXT("password"), Password);

		Writer->WriteValue(TEXT("type"), TEXT("password"));
		Writer->WriteObjectStart(TEXT("config"));
		Writer->WriteObjectStart(TEXT("basic"));
		Writer->WriteValue(TEXT("username"), Username);
		Writer->WriteValue(TEXT("password"), Password);
		Writer->WriteObjectEnd();
		Writer->WriteValue(TEXT("protect-machine-local-requests"), false);
		Writer->WriteObjectEnd();
	}

	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Json;
}

#if WITH_LOW_LEVEL_TESTS
static FString StoredValueSectionForTesting;

void
SetStoredValueSectionForTesting(const FString& Section)
{
	StoredValueSectionForTesting = Section;
}

static TFunction<void(FZenUpResult&)> ZenUpResultFilterForTesting;

void
SetZenUpResultFilterForTesting(TFunction<void(FZenUpResult&)> Filter)
{
	ZenUpResultFilterForTesting = MoveTemp(Filter);
}
#endif

static const TCHAR*
GetStoredValueSection()
{
#if WITH_LOW_LEVEL_TESTS
	if (!StoredValueSectionForTesting.IsEmpty())
	{
		return *StoredValueSectionForTesting;
	}
#endif
	return TEXT("Zen");
}

bool
GetLocalServiceHostAuth(FString& OutAuthJson)
{
	return FPlatformMisc::GetStoredValue(TEXT("Epic Games"), GetStoredValueSection(), TEXT("HostAuth"), OutAuthJson)
		&& !OutAuthJson.IsEmpty();
}

static void
SetLocalServiceHostAuth(const FString& AuthJson)
{
	FPlatformMisc::SetStoredValue(TEXT("Epic Games"), GetStoredValueSection(), TEXT("HostAuth"), AuthJson);
}

static void
ClearLocalServiceHostAuth()
{
	FPlatformMisc::DeleteStoredValue(TEXT("Epic Games"), GetStoredValueSection(), TEXT("HostAuth"));
}

static bool
GetGeneratedStaticKey(FString& OutKey)
{
	return FPlatformMisc::GetStoredValue(TEXT("Epic Games"), GetStoredValueSection(), TEXT("GeneratedStaticKey"), OutKey)
		&& !OutKey.IsEmpty();
}

static void
SetGeneratedStaticKey(const FString& Key)
{
	FPlatformMisc::SetStoredValue(TEXT("Epic Games"), GetStoredValueSection(), TEXT("GeneratedStaticKey"), Key);
}

enum class ESecurityConfigUpdate : uint8
{
	Unchanged,
	Changed,
	Failed
};

static ESecurityConfigUpdate
RefuseSecurityConfigChange(const FString& SecurityConfigPath)
{
	UE_LOGF(LogZenServiceInstance, Warning,
		"Not changing the zen security configuration '%ls': this process overrides its zen settings, and the configuration is shared", *SecurityConfigPath);
	return ESecurityConfigUpdate::Failed;
}

// Caller holds the launch lifecycle lock. PrepareForChange stops process-mode readers or records a pending
// service restart before writing or publishing credentials. Without bAllowChange, as outside the default shared run
// context, missing credentials and configuration are still created, but existing ones that need changing fail instead.
static ESecurityConfigUpdate
ConditionalUpdateSecurityConfig(ERemoteNetworkService RemoteNetworkService, const FString& InstallPath, TFunctionRef<bool()> PrepareForChange, bool bAllowChange = true)
{
	const bool bEnabled = (RemoteNetworkService == ERemoteNetworkService::GeneratedStaticKey);
	const FString SecurityConfigPath = GetSecurityConfigPath(InstallPath);
	const bool bFileExists = IFileManager::Get().FileExists(*SecurityConfigPath);

	if (!bEnabled)
	{
		if (bFileExists)
		{
			if (!bAllowChange)
			{
				return RefuseSecurityConfigChange(SecurityConfigPath);
			}
			if (!PrepareForChange())
			{
				return ESecurityConfigUpdate::Failed;
			}
			if (!IFileManager::Get().Delete(*SecurityConfigPath, false /*RequireExists*/, false /*EvenReadOnly*/, true /*Quiet*/))
			{
				UE_LOGF(LogZenServiceInstance, Display, "Failed to delete security configuration '%ls'", *SecurityConfigPath);
				return ESecurityConfigUpdate::Failed;
			}
		}
		// Wipe HostAuth so consumers don't write stale auth data to ue.projectstore.
		// Keep GeneratedStaticKeyAuth so mode switches reuse the same key.
		if (bAllowChange)
		{
			ClearLocalServiceHostAuth();
		}
		return bFileExists ? ESecurityConfigUpdate::Changed : ESecurityConfigUpdate::Unchanged;
	}

	FString GeneratedStaticKey;
	if (!GetGeneratedStaticKey(GeneratedStaticKey))
	{
		uint8 KeyBytes[16];
		FPlatformMisc::GetSecureRandomBytes(KeyBytes, sizeof(KeyBytes));
		FString NewKey = BytesToHex(KeyBytes, sizeof(KeyBytes));
		SetGeneratedStaticKey(NewKey);
		GeneratedStaticKey = NewKey;
	}

	FString NewAuthJson;
	TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&NewAuthJson);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("type"), TEXT("password"));
	Writer->WriteValue(TEXT("username"), TEXT("ue"));
	Writer->WriteValue(TEXT("password"), GeneratedStaticKey);
	Writer->WriteObjectEnd();
	Writer->Close();

	TSharedPtr<FJsonObject> AuthObject;
	TSharedRef<TJsonReader<>> AuthReader = TJsonReaderFactory<>::Create(NewAuthJson);
	if (!FJsonSerializer::Deserialize(AuthReader, AuthObject) || !AuthObject.IsValid())
	{
		return ESecurityConfigUpdate::Failed;
	}

	FString ExpectedJson = BuildSecurityConfigJson(AuthObject);
	FString ExistingJson;
	const bool bFileCurrent = FFileHelper::LoadFileToString(ExistingJson, *SecurityConfigPath) && ExistingJson == ExpectedJson;
	if (!bFileCurrent)
	{
		if (!bAllowChange && bFileExists)
		{
			return RefuseSecurityConfigChange(SecurityConfigPath);
		}
		if (!PrepareForChange())
		{
			return ESecurityConfigUpdate::Failed;
		}
		UE_LOGF(LogZenServiceInstance, Display, "Writing security configuration to '%ls'", *SecurityConfigPath);
		if (!FFileHelper::SaveStringToFile(ExpectedJson, *SecurityConfigPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogZenServiceInstance, Display, "Failed to write security configuration to '%ls'", *SecurityConfigPath);
			return ESecurityConfigUpdate::Failed;
		}
	}

	FString AuthJson;
	const bool bHasHostAuth = GetLocalServiceHostAuth(AuthJson);
	if (!bHasHostAuth || (bAllowChange && AuthJson != NewAuthJson))
	{
		SetLocalServiceHostAuth(NewAuthJson);
	}
	return bFileCurrent ? ESecurityConfigUpdate::Unchanged : ESecurityConfigUpdate::Changed;
}

static FString
GetServiceCopyInstallPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(GetLocalInstallPath(), GetServiceExecutableName()));
}

static FString
GetUtilityCopyInstallPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(GetLocalInstallPath(), GetUtilityExecutableName()));
}

static FString
GetInstallVersionCachePath()
{
	FString InstallUtilityPath = GetUtilityCopyInstallPath();
	FString InstallVersionCache = FPaths::SetExtension(InstallUtilityPath, TEXT("version"));
	return InstallVersionCache;
}

static FString
GetServiceRunContextPath()
{
	return FPaths::SetExtension(GetServiceCopyInstallPath(), TEXT(".runcontext"));
}

// UE_ZEN_BINARY_PATH names a zen CLI; its sibling zenserver comes with it, since the two ship as one
// build and the CLI drives the server's lifecycle. Empty when unset.
static FString
GetZenBinaryPathOverride(const TCHAR* Executable, [[maybe_unused]] bool bForInstalledPath = false)
{
#if WITH_LOW_LEVEL_TESTS
	if (bForInstalledPath && Private::bUseInstalledBinariesForTesting)
	{
		return FString();
	}
#endif
	const FString ZenEnvPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_ZEN_BINARY_PATH"));
	if (ZenEnvPath.IsEmpty())
	{
		return FString();
	}
	static bool bOnce = [&ZenEnvPath] {
		UE_LOGF(LogZenServiceInstance, Display, "Using zen binaries from UE_ZEN_BINARY_PATH: '%ls'", *ZenEnvPath);
		return true;
	}();
	return FPaths::GetPath(ZenEnvPath) / (Executable + FPaths::GetExtension(ZenEnvPath, /*bIncludeDot*/ true));
}

static FString
GetInTreeVersionCache()
{
	// The cache is validated by timestamp only, so each binary source needs its own file.
	FString CacheName = TEXT("zen.version");
	if (FString Override = GetZenBinaryPathOverride(TEXT("zen")); !Override.IsEmpty())
	{
		CacheName = FString::Printf(TEXT("zen-%08x.version"), FCrc::StrCrc32(*Override));
	}
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineSavedDir(), TEXT("Zen"), CacheName));
}

static FString
GetInTreeUtilityPath()
{
	if (FString Override = GetZenBinaryPathOverride(TEXT("zen")); !Override.IsEmpty())
	{
		return Override;
	}
	return FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zen"), EBuildConfiguration::Development));
}

static FString
GetInTreeServicePath()
{
	if (FString Override = GetZenBinaryPathOverride(TEXT("zenserver")); !Override.IsEmpty())
	{
		return Override;
	}
	return FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("zenserver"), EBuildConfiguration::Development));
}

static FString
GetInTreeCrashpadHandlerFilePath()
{
	return FPaths::ConvertRelativePathToFull(FPlatformProcess::GenerateApplicationPath(TEXT("crashpad_handler"), EBuildConfiguration::Development));
}

static FString
GetInstallCrashpadHandlerFilePath(const FString& InTreePath)
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(GetLocalInstallPath(), FString(FPathViews::GetCleanFilename(InTreePath))));
}

static FString
GetInTreeOidcTokenPath()
{
	const FString PlatformDir =
#if PLATFORM_WINDOWS
		TEXT("win-x64")
#elif PLATFORM_MAC
		TEXT("osx-x64")
#else	
		TEXT("linux-x64")
#endif
	;

	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), TEXT("DotNET"), TEXT("OidcToken"), PlatformDir, GetOidcTokenExecutableName()));
}

static FString
GetInstallOidcTokenPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(GetLocalInstallPath(), GetOidcTokenExecutableName()));
}

static bool GetZenVersion(const FString& UtilityPath, FZenVersion& OutVersion)
{
	FString TempOutputFilePath = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("zenversion"));
	FPaths::MakePlatformFilename(TempOutputFilePath);

	ON_SCOPE_EXIT
	{
		IFileManager& FileManager = IFileManager::Get();
		bool DeleteResult = FileManager.Delete(*TempOutputFilePath, false, false, true);
	};

	FZenVerbCommand Command(TEXTVIEW("version"), EZenCrashHandler::Disabled);
	Command.Flag(TEXTVIEW("--detailed"));
	Command.PathOption(TEXTVIEW("--output-path"), TempOutputFilePath);
	if (RefuseInvalidPath(Command))
	{
		return false;
	}
	const FString CommandLine = Command.ToString();

	FString Output;
	int ReturnCode = -1;
	if (!RunZenUtility(UtilityPath, CommandLine, Output, ReturnCode) || ReturnCode != 0)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process completed but failed with error code %d", ReturnCode);
		return false;
	}

	if (!FPaths::FileExists(TempOutputFilePath))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process completed successfully but failed to produce an output file to '%ls'", *TempOutputFilePath);
		return false;
	}

	FString VersionString;
	if (!FFileHelper::LoadFileToString(VersionString, *TempOutputFilePath))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process completed successfully but failed to read output file at '%ls'", *TempOutputFilePath);
		return false;
	}

	FString VersionOutputString = VersionString.TrimStartAndEnd();

	if (!OutVersion.TryParse(*VersionOutputString))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Zen utility process completed successfully but output file is malformed : '%ls'", *VersionString);
		return false;
	}

	UE_LOGF(LogZenServiceInstance, Display, "Zen utility process completed successfully, version: '%ls'", *VersionString);
	return true;
}

static FZenVersion
GetZenVersion(const FString& UtilityPath, const FString& ServicePath, const FString& VersionCachePath)
{
	IFileManager& FileManager = IFileManager::Get();
	FDateTime UtilityExecutableModificationTime = FileManager.GetTimeStamp(*UtilityPath);
	FDateTime ServiceExecutableModificationTime = FileManager.GetTimeStamp(*ServicePath);

	FDateTime VersionCacheModificationTime = FileManager.GetTimeStamp(*VersionCachePath);
	bool VersionCacheIsOlderThanUtilityExecutable = VersionCacheModificationTime < UtilityExecutableModificationTime;
	bool VersionCacheIsOlderThanServerExecutable = VersionCacheModificationTime < ServiceExecutableModificationTime;
	bool VersionCacheIsUpToDate = (!VersionCacheIsOlderThanUtilityExecutable) && (!VersionCacheIsOlderThanServerExecutable);
	if (VersionCacheIsUpToDate)
	{
		FString VersionFileContents;
		if (FFileHelper::LoadFileToString(VersionFileContents, *VersionCachePath))
		{
			FZenVersion CachedVersion;
			if (CachedVersion.TryParse(*VersionFileContents))
			{
				UE_LOGF(LogZenServiceInstance, Display, "Read zen version cache file from '%ls', version: '%ls'", *VersionCachePath, *VersionFileContents);
				return CachedVersion;
			}
		}
	}
	FZenVersion Version;
	if (!GetZenVersion(UtilityPath, Version))
	{
		// Leave failed version probes uncached so the next query retries.
		UE_LOGF(LogZenServiceInstance, Warning, "Unable to determine version using zen utility executable path: '%ls'", *UtilityPath);
		return Version;
	}
	FFileHelper::SaveStringToFile(Version.ToString(), *VersionCachePath);
	return Version;
}
// Defer failure dialogs until lifecycle locks are released so user input cannot block other launches.
class FDeferredZenPrompts
{
public:
	FDeferredZenPrompts()
		: Outer(Current)
	{
		Current = this;
	}
	FDeferredZenPrompts(const FDeferredZenPrompts&) = delete;
	FDeferredZenPrompts& operator=(const FDeferredZenPrompts&) = delete;

	~FDeferredZenPrompts()
	{
		Current = Outer;
		for (TPair<FText, FText>& Prompt : Prompts)
		{
			Show(MoveTemp(Prompt.Key), MoveTemp(Prompt.Value));
		}
	}

	static void Show(FText Text, FText Title)
	{
		if (Current != nullptr)
		{
			Current->Prompts.Emplace(MoveTemp(Text), MoveTemp(Title));
			return;
		}
		FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *Text.ToString(), *Title.ToString());
	}

private:
	static thread_local FDeferredZenPrompts* Current;
	FDeferredZenPrompts*					 Outer;
	TArray<TPair<FText, FText>>				 Prompts;
};
thread_local FDeferredZenPrompts* FDeferredZenPrompts::Current = nullptr;

static void
PromptUserToSyncInTreeVersion(const FString& ServerFilePath)
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FText ZenSyncSourcePromptTitle = NSLOCTEXT("Zen", "Zen_SyncSourcePromptTitle", "Failed to launch");
		FText ZenSyncSourcePromptText = FText::Format(NSLOCTEXT("Zen", "Zen_SyncSourcePromptText", "Unreal Zen Storage Server can not verify installation. Please make sure your source installation in properly synced at '{0}'"), FText::FromString(FPaths::GetPath(ServerFilePath)));
		FDeferredZenPrompts::Show(MoveTemp(ZenSyncSourcePromptText), MoveTemp(ZenSyncSourcePromptTitle));
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Display, "Unreal Zen Storage Server can not verify installation. Please make sure your source installation in properly synced at '%ls'", *FPaths::GetPath(ServerFilePath));
	}
}

// Unset when the in-tree binaries are missing or report no version: a broken workspace, installed or
// launched from by nobody.
static TOptional<bool>
IsInstallVersionOutOfDate(const FString& InTreeUtilityPath, const FString& InstallUtilityPath, const FString& InTreeServicePath, const FString& InstallServicePath, const FString& InTreeVersionCache, const FString& InstallVersionCache, FZenVersion* OutWantedVersion = nullptr)
{
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.FileExists(*InTreeUtilityPath) || !FileManager.FileExists(*InTreeServicePath))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "InTree version at '%ls' is invalid", *InTreeServicePath);
		PromptUserToSyncInTreeVersion(InTreeServicePath);
		return {};
	}

	// The in-tree utility determines whether cached install-version data is current.
	FZenVersion InTreeVersion = GetZenVersion(InTreeUtilityPath, InTreeServicePath, InTreeVersionCache);
	if (!InTreeVersion)
	{
		if (!IsEngineExitRequested())
		{
			PromptUserToSyncInTreeVersion(InTreeServicePath);
		}
		return {};
	}
	UE_LOGF(LogZenServiceInstance, Log, "InTree version at '%ls' is '%ls'", *InTreeServicePath, *InTreeVersion.ToString());

	if (!FileManager.FileExists(*InstallUtilityPath) || !FileManager.FileExists(*InstallServicePath))
	{
		UE_LOGF(LogZenServiceInstance, Log, "No installation found at '%ls'", *InstallServicePath);
		if (OutWantedVersion != nullptr)
		{
			*OutWantedVersion = InTreeVersion;
		}
		return true;
	}
	FZenVersion InstallVersion = GetZenVersion(InstallUtilityPath, InstallServicePath, InstallVersionCache);
	UE_LOGF(LogZenServiceInstance, Log, "Installed version at '%ls' is '%ls'", *InstallServicePath, *InstallVersion.ToString());

	// An installed version that cannot be read is old.
	if (!InstallVersion || InstallVersion < InTreeVersion)
	{
		UE_LOGF(LogZenServiceInstance, Log, "Installed version at '%ls' (%ls) is older than '%ls' (%ls)", *InstallServicePath, *InstallVersion.ToString(), *InTreeServicePath, *InTreeVersion.ToString());
		if (OutWantedVersion != nullptr)
		{
			*OutWantedVersion = InTreeVersion;
		}
		return true;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("ForceZenInstall")))
	{
		UE_LOGF(LogZenServiceInstance, Display, "Forcing install from '%ls' (%ls) over '%ls' (%ls)", *InTreeServicePath, *InTreeVersion.ToString(), *InstallServicePath, *InstallVersion.ToString());
		if (OutWantedVersion != nullptr)
		{
			*OutWantedVersion = InTreeVersion;
		}
		return true;
	}
	return false;
}

static bool
AttemptFileCopyWithRetries(const TCHAR* Dst, const TCHAR* Src, double RetryDurationSeconds)
{
	IFileManager& FileManager = IFileManager::Get();
	uint32 CopyResult = FileManager.Copy(Dst, Src, true, true, false);
	uint64 CopyWaitStartTime = FPlatformTime::Cycles64();
	while (CopyResult != COPY_OK)
	{
		double CopyWaitDuration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - CopyWaitStartTime);
		if (CopyWaitDuration < RetryDurationSeconds)
		{
			FPlatformProcess::Sleep(0.01f);
		}
		else
		{
			break;
		}
		CopyResult = FileManager.Copy(Dst, Src, true, true, false);
	}
	if (CopyResult == COPY_OK)
	{
		return true;
	}
	UE_LOGF(LogZenServiceInstance, Warning, "copy from '%ls' to '%ls', '%ls'", Src, Dst, CopyResult == COPY_Fail ? TEXT("Failed to copy file") : TEXT("Cancelled file copy"));
	return false;
}

static bool
AttemptFileDeleteWithRetries(const TCHAR* Path, double RetryDurationSeconds)
{
	IFileManager& FileManager = IFileManager::Get();
	bool DeleteResult = FileManager.Delete(Path, false, false, true);
	uint64 DeleteWaitStartTime = FPlatformTime::Cycles64();
	while (!DeleteResult)
	{
		double DeleteWaitDuration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - DeleteWaitStartTime);
		if (DeleteWaitDuration < RetryDurationSeconds)
		{
			FPlatformProcess::Sleep(0.01f);
		}
		else
		{
			break;
		}
		DeleteResult = FileManager.Delete(Path, false, false, true);
	}
	return DeleteResult;
}

static void EnsureEditorSettingsConfigLoaded()
{
#if !WITH_EDITOR
	if (GEditorSettingsIni.IsEmpty())
	{
		FConfigContext Context = FConfigContext::ReadIntoGConfig();
		Context.GeneratedConfigDir = FPaths::EngineEditorSettingsDir();
		Context.Load(TEXT("EditorSettings"), GEditorSettingsIni);
	}
#endif
}

static void
DetermineLocalDataCachePath(const TCHAR* ConfigSection, FString& DataPath)
{
	FString DataPathEnvOverride;
	if (GConfig->GetString(ConfigSection, TEXT("LocalDataCachePathEnvOverride"), DataPathEnvOverride, GEngineIni))
	{
		FString DataPathEnvOverrideValue = FPlatformMisc::GetEnvironmentVariable(*DataPathEnvOverride);
		if (!DataPathEnvOverrideValue.IsEmpty())
		{
			DataPath = DataPathEnvOverrideValue;
			UE_LOGF(LogZenServiceInstance, Log, "Found environment variable %ls=%ls", *DataPathEnvOverride, *DataPathEnvOverrideValue);
		}

		if (FPlatformMisc::GetStoredValue(TEXT("Epic Games"), TEXT("GlobalDataCachePath"), *DataPathEnvOverride, DataPathEnvOverrideValue))
		{
			if (!DataPathEnvOverrideValue.IsEmpty())
			{
				DataPath = DataPathEnvOverrideValue;
				UE_LOGF(LogZenServiceInstance, Log, "Found registry key GlobalDataCachePath %ls=%ls", *DataPathEnvOverride, *DataPath);
			}
		}
	}

	FString DataPathCommandLineOverride;
	if (GConfig->GetString(ConfigSection, TEXT("LocalDataCachePathCommandLineOverride"), DataPathCommandLineOverride, GEngineIni))
	{
		FString DataPathCommandLineOverrideValue;
		if (FParse::Value(FCommandLine::Get(), *(DataPathCommandLineOverride + TEXT("=")), DataPathCommandLineOverrideValue))
		{
			DataPath = DataPathCommandLineOverrideValue;
			UE_LOGF(LogZenServiceInstance, Log, "Found command line override %ls=%ls", *DataPathCommandLineOverride, *DataPath);
		}
	}

	// Paths starting with a '?' are looked up from config
	if (DataPath.StartsWith(TEXT("?")) && !GConfig->GetString(TEXT("DerivedDataCacheSettings"), *DataPath + 1, DataPath, GEngineIni))
	{
		DataPath.Empty();
	}

	FString DataPathEditorOverrideSetting;
	if (GConfig->GetString(ConfigSection, TEXT("LocalDataCachePathEditorOverrideSetting"), DataPathEditorOverrideSetting, GEngineIni))
	{
		EnsureEditorSettingsConfigLoaded();
		FString Setting = GConfig->GetStr(TEXT("/Script/UnrealEd.EditorSettings"), *DataPathEditorOverrideSetting, GEditorSettingsIni);
		if (!Setting.IsEmpty())
		{
			FString SettingPath;
			if (FParse::Value(*Setting, TEXT("Path="), SettingPath))
			{
				SettingPath.TrimQuotesInline();
				SettingPath.ReplaceEscapedCharWithCharInline();
				if (!SettingPath.IsEmpty())
				{
					DataPath = SettingPath;
					UE_LOGF(LogZenServiceInstance, Log, "Found editor setting /Script/UnrealEd.EditorSettings.Path=%ls", *DataPath);
				}
			}
		}
	}
}

static bool
DetermineDataPath(const TCHAR* ConfigSection, FString& DataPath, bool& bHasInvalidPathConfigurations, bool& bIsDefaultDataPath, bool bQuiet = false)
{
	auto ValidateDataPath = [](const FString& InDataPath)
	{
		if (InDataPath.IsEmpty())
		{
			return FString{};
		}
		IFileManager& FileManager = IFileManager::Get();
		FString FinalPath = FPaths::ConvertRelativePathToFull(InDataPath);
		FPaths::NormalizeDirectoryName(FinalPath);
		FFileStatData StatData = FileManager.GetStatData(*InDataPath);
		if (StatData.bIsValid && StatData.bIsDirectory)
		{
			FString TestFilePath = FinalPath / FString::Printf(TEXT(".zen-startup-test-file-%d"), FPlatformProcess::GetCurrentProcessId());
			FArchive* TestFile = FileManager.CreateFileWriter(*TestFilePath, FILEWRITE_Silent);
			if (!TestFile)
			{
				return FString{};
			}
			TestFile->Close();
			delete TestFile;
			FileManager.Delete(*TestFilePath);
			return FinalPath;
		}
		if (FileManager.MakeDirectory(*InDataPath, true))
		{
			return FinalPath;
		}
		return FString{};
	};

	FString CommandLineOverrideValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("ZenDataPath="), CommandLineOverrideValue) && !CommandLineOverrideValue.IsEmpty())
	{
		if (FString Path = ValidateDataPath(CommandLineOverrideValue); !Path.IsEmpty())
		{
			DataPath = Path;
			UE_LOGF(LogZenServiceInstance, Log, "Found command line override ZenDataPath=%ls", *CommandLineOverrideValue);
			return true;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Skipping command line override ZenDataPath=%ls due to an invalid path", *CommandLineOverrideValue);
		bHasInvalidPathConfigurations = true;
	}

	if (FString SubprocessDataPathEnvOverrideValue = FPlatformMisc::GetEnvironmentVariable(TEXT("UE-ZenSubprocessDataPath")); !SubprocessDataPathEnvOverrideValue.IsEmpty())
	{
		if (FString Path = ValidateDataPath(SubprocessDataPathEnvOverrideValue); !Path.IsEmpty())
		{
			DataPath = Path;
			UE_LOGF(LogZenServiceInstance, Log, "Found subprocess environment variable UE-ZenSubprocessDataPath=%ls", *SubprocessDataPathEnvOverrideValue);
			return true;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Skipping subprocess environment variable UE-ZenSubprocessDataPath=%ls due to an invalid path", *SubprocessDataPathEnvOverrideValue);
		bHasInvalidPathConfigurations = true;
	}

	FString DataPathEnvOverrideValue;
	if (FPlatformMisc::GetStoredValue(TEXT("Epic Games"), TEXT("Zen"), TEXT("DataPath"), DataPathEnvOverrideValue) && !DataPathEnvOverrideValue.IsEmpty())
	{
		if (FString Path = ValidateDataPath(DataPathEnvOverrideValue); !Path.IsEmpty())
		{
			DataPath = Path;
			UE_LOGF(LogZenServiceInstance, Log, "Found registry key Zen DataPath=%ls", *DataPathEnvOverrideValue);
			return true;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Skipping registry key Zen DataPath=%ls due to an invalid path", *DataPathEnvOverrideValue);
		bHasInvalidPathConfigurations = true;
	}

	if (FString ZenDataPathEnvOverrideValue = FPlatformMisc::GetEnvironmentVariable(TEXT("UE-ZenDataPath")); !ZenDataPathEnvOverrideValue.IsEmpty())
	{
		if (FString Path = ValidateDataPath(ZenDataPathEnvOverrideValue); !Path.IsEmpty())
		{
			DataPath = Path;
			UE_LOGF(LogZenServiceInstance, Log, "Found environment variable UE-ZenDataPath=%ls", *ZenDataPathEnvOverrideValue);
			return true;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Skipping environment variable UE-ZenDataPath=%ls due to an invalid path", *ZenDataPathEnvOverrideValue);
		bHasInvalidPathConfigurations = true;
	}

	FString LocalDataCachePath;
	DetermineLocalDataCachePath(ConfigSection, LocalDataCachePath);
	if (!LocalDataCachePath.IsEmpty() && (LocalDataCachePath != TEXT("None")) && !FPaths::IsUnderDirectory(LocalDataCachePath, FPaths::RootDir()))
	{
		FString ZenLocalDataCachePath = FPaths::Combine(LocalDataCachePath, TEXT("Zen"));
		if (FString Path = ValidateDataPath(ZenLocalDataCachePath); !Path.IsEmpty())
		{
			DataPath = Path;
			UE_LOGF(LogZenServiceInstance, Log, "Found local data cache path=%ls", *LocalDataCachePath);
			return true;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Skipping local data cache path=%ls due to an invalid path", *LocalDataCachePath);
		bHasInvalidPathConfigurations = true;
	}

	FString ConfigDefaultPath;
	GConfig->GetString(ConfigSection, TEXT("DataPath"), ConfigDefaultPath, GEngineIni);
	if (!ConfigDefaultPath.IsEmpty())
	{
		ConfigDefaultPath.ReplaceInline(TEXT("%ENGINEVERSIONAGNOSTICINSTALLEDUSERDIR%"), *GetLocalZenRootPath());
		if (FString Path = ValidateDataPath(ConfigDefaultPath); !Path.IsEmpty())
		{
			DataPath = Path;
			bIsDefaultDataPath = true;
			UE_LOGF(LogZenServiceInstance, Log, "Found Zen config default=%ls", *ConfigDefaultPath);
			return true;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Skipping Zen config default=%ls due to an invalid path", *ConfigDefaultPath);
		bHasInvalidPathConfigurations = true;
	}

	if (!bQuiet)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unable to determine a valid Zen data path");
	}

	return false;
}

static void
ReadUInt16FromConfig(const TCHAR* Section, const TCHAR* Key, uint16& Value, const FString& ConfigFile)
{
	int32 ValueInt32 = Value;
	GConfig->GetInt(Section, Key, ValueInt32, ConfigFile);
	Value = (uint16)ValueInt32;
}

static bool
IsLocalHost(const FString& Host)
{
	if (Host.Compare(FString(TEXT("localhost")), ESearchCase::IgnoreCase) == 0)
	{
		return true;
	}

	if (Host.Compare(FString(TEXT("127.0.0.1"))) == 0)
	{
		return true;
	}

	if (Host.Compare(FString(TEXT("[::1]"))) == 0)
	{
		return true;
	}

	return false;
}

static void
ApplyProcessLifetimeOverride(bool& bLimitProcessLifetime)
{
	FString LimitProcessLifetime = FPlatformMisc::GetEnvironmentVariable(TEXT("UE-ZenLimitProcessLifetime"));
	if (!LimitProcessLifetime.IsEmpty())
	{
		bLimitProcessLifetime = LimitProcessLifetime.ToBool();
	}
}

static bool
IsSystemServiceDisabledByEnvironment()
{
	FString DisableServiceMode = FPlatformMisc::GetEnvironmentVariable(TEXT("UE-ZenDisableServiceMode"));
	if (!DisableServiceMode.IsEmpty() && DisableServiceMode.ToBool())
	{
		return true;
	}

	return false;
}

static void
PromptUserUnableToDetermineValidDataPath()
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FString LogDirPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir());
		FText ZenInvalidDataPathPromptTitle = NSLOCTEXT("Zen", "Zen_InvalidDataPathPromptTitle", "No Valid Data Path Configuration");
		FText ZenInvalidDataPathPromptText = FText::Format(NSLOCTEXT("Zen", "Zen_InvalidDataPathPromptText", "Unreal Zen Storage Server can not determine a valid data path.\nPlease check the log in '{0}' for details.\nUpdate your configuration and restart."), FText::FromString(LogDirPath));
		FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *ZenInvalidDataPathPromptText.ToString(), *ZenInvalidDataPathPromptTitle.ToString());
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server is unable to determine a valid data path");
	}
}

static void
PromptUserInvalidSystemServiceDataPath()
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FString LogDirPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir());
		FText ZenInvalidDataPathPromptTitle = NSLOCTEXT("Zen", "Zen_InvalidDataPathPromptTitle", "No Valid Data Path Configuration");
		FText ZenInvalidDataPathPromptText = FText::Format(NSLOCTEXT("Zen", "Zen_InvalidSystemServiceDataPathPromptText", "Unreal Zen Storage Server can not determine a valid data path.\nPlease check the log in '{0}' for details.\nFalling back to Zen AutoLaunch or ConnectExisting settings."), FText::FromString(LogDirPath));
		FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *ZenInvalidDataPathPromptText.ToString(), *ZenInvalidDataPathPromptTitle.ToString());
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server is unable to determine a valid data path for the system service.");
	}
}

static void
PromptUserAboutInvalidValidDataPathConfiguration(const FString& UsedDataPath)
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FString LogDirPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir());
		FText ZenInvalidValidDataPathConfigurationPromptTitle = NSLOCTEXT("Zen", "Zen_InvalidValidDataPathConfigurationPromptTitle", "Invalid Data Paths");
		FText ZenInvalidValidDataPathConfigurationPromptText = FText::Format(NSLOCTEXT("Zen", "Zen_InvalidValidDataPathConfigurationPromptText", "Unreal Zen Storage Server has detected invalid data path configuration.\nPlease check the log in '{0}' for details.\n\nFalling back to using '{1}' as data path."), FText::FromString(LogDirPath), FText::FromString(UsedDataPath));
		FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *ZenInvalidValidDataPathConfigurationPromptText.ToString(), *ZenInvalidValidDataPathConfigurationPromptTitle.ToString());
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server has detected invalid data path configuration. Falling back to '%ls'", *UsedDataPath);
	}
}

#if PLATFORM_WINDOWS
static void
PromptUserIsUsingGoogleDriveAsDataPath(const FString& BadDataPath)
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FString LogDirPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir());
		FText ZenInvalidDataPathPromptTitle = NSLOCTEXT("Zen", "Zen_GoogleDriveDataPathPromptTitle", "Using Google Drive as a data path");
		FText ZenInvalidDataPathPromptText = FText::Format(NSLOCTEXT("Zen", "Zen_GoogleDriveDataPathPromptText", "Unreal Zen Storage Server is configured to use Google Drive '{0}' as a data path, this is highly inadvisable.\nPlease use a data path on a local physical drive.\nCheck the log in '{1}' for details.\nUpdate your configuration and restart."), FText::FromString(BadDataPath), FText::FromString(LogDirPath));
		FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *ZenInvalidDataPathPromptText.ToString(), *ZenInvalidDataPathPromptTitle.ToString());
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server is configured to use Google Drive as a data path '%ls', this is highly inadvisable. Please use a path on a local physical drive.", *BadDataPath);
	}
}

static void
PromptUserIsUsingNetworkDriveAsDataPath(const FString& BadDataPath)
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FString LogDirPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir());
		FText ZenInvalidDataPathPromptTitle = NSLOCTEXT("Zen", "Zen_NetworkDriveDataPathPromptTitle", "Using Network Drive as a data path");
		FText ZenInvalidDataPathPromptText = FText::Format(NSLOCTEXT("Zen", "Zen_NetworkDriveDataPathPromptText", "Unreal Zen Storage Server is configured to a network path '{0}' as a data path, this is highly inadvisable.\nPlease use a data path on a local physical drive.\nCheck the log in '{1}' for details.\nUpdate your configuration and restart."), FText::FromString(BadDataPath), FText::FromString(LogDirPath));
		FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *ZenInvalidDataPathPromptText.ToString(), *ZenInvalidDataPathPromptTitle.ToString());
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server is configured to use Network Drive as a data path '%ls', this is highly inadvisable. Please use a path on a local physical drive.", *BadDataPath);
	}
}
#endif

static void ReadCbField(FCbFieldView Field, UE::Zen::FZenSizeStats& OutValue)
{
	FCbObjectView ObjectView = Field.AsObjectView();
	OutValue.Disk = ObjectView["disk"].AsDouble();
	OutValue.Memory = ObjectView["memory"].AsDouble();
}

static void ReadCbField(FCbFieldView Field, UE::Zen::FZenCIDSizeStats& OutValue)
{
	FCbObjectView ObjectView = Field.AsObjectView();
	OutValue.Tiny = ObjectView["tiny"].AsInt64();
	OutValue.Small = ObjectView["small"].AsInt64();
	OutValue.Large = ObjectView["large"].AsInt64();
	OutValue.Total = ObjectView["total"].AsInt64();
}

static void ReadCbField(FCbFieldView Field, UE::Zen::FZenCIDStats& OutValue)
{
	FCbObjectView ObjectView = Field.AsObjectView();
	ReadCbField(ObjectView["size"], OutValue.Size);
}

static FServiceAutoLaunchSettings::EInstallMode ZenGetInstallModeFromString(const FString& InstallMode)
{
	if (InstallMode.IsEmpty() || FCString::Stricmp(*InstallMode, TEXT("auto")) == 0)
	{
		return FApp::IsEngineInstalled() ? FServiceAutoLaunchSettings::EInstallMode::Link : FServiceAutoLaunchSettings::EInstallMode::Copy;
	}
	else if (FCString::Stricmp(*InstallMode, TEXT("copy")) == 0)
	{
		return FServiceAutoLaunchSettings::EInstallMode::Copy;
	}
	else if (FCString::Stricmp(*InstallMode, TEXT("link")) == 0)
	{
		return FServiceAutoLaunchSettings::EInstallMode::Link;
	}
	else
	{
		checkf(false, TEXT("Invalid zenserver install mode: {%s}"), *InstallMode);
		return FServiceAutoLaunchSettings::EInstallMode::Copy;
	}
}

static FString ZenGetInstallModeToString(FServiceAutoLaunchSettings::EInstallMode InstallMode)
{
	switch (InstallMode)
	{
	case FServiceAutoLaunchSettings::EInstallMode::Copy:
		return TEXT("copy");
	case FServiceAutoLaunchSettings::EInstallMode::Link:
		return TEXT("link");
	}
	checkf(false, TEXT("Invalid zenserver install mode: {%d}"), static_cast<int>(InstallMode));
	return "";
}

static ERemoteNetworkService ZenGetRemoteNetworkServiceFromString(const FString& Value)
{
	if (Value.IsEmpty() || FCString::Stricmp(*Value, TEXT("None")) == 0)
	{
		return ERemoteNetworkService::None;
	}
	else if (FCString::Stricmp(*Value, TEXT("Unsecured")) == 0)
	{
		return ERemoteNetworkService::Unsecured;
	}
	else if (FCString::Stricmp(*Value, TEXT("GeneratedStaticKey")) == 0)
	{
		return ERemoteNetworkService::GeneratedStaticKey;
	}
	else
	{
		checkf(false, TEXT("Unrecognized remote network service type: {%s}"), *Value);
		return ERemoteNetworkService::None;
	}
}

static FString ZenGetRemoteNetworkServiceToString(ERemoteNetworkService Value)
{
	switch (Value)
	{
	case ERemoteNetworkService::None:          return TEXT("None");
	case ERemoteNetworkService::Unsecured:     return TEXT("Unsecured");
	case ERemoteNetworkService::GeneratedStaticKey: return TEXT("GeneratedStaticKey");
	}
	checkf(false, TEXT("Unrecognized remote network service type: %d"), static_cast<int>(Value));
	return TEXT("");
}

bool FServicePluginSettings::ReadFromConfig(const FString& InPluginName)
{
	const FString PluginSectionName = FString::Format(TEXT("Zen.Plugin.{0}"), {*InPluginName});

	bool bHasName = false;
	bool bMissingPluginFile = false;
	if (!GConfig->ForEachValueInSection(*PluginSectionName, GEngineIni,
			[this, &bHasName, &bMissingPluginFile](FName EntryName, const FString& EntryValue)
			{
				if (bMissingPluginFile)
				{
					return;
				}

				if (EntryName == TEXT("Name"))
				{
					Name = EntryValue;
					FString AbsPathRoot = FPaths::ConvertRelativePathToFull(FPaths::Combine(*FPaths::RootDir(), *Name));
					if (IFileManager::Get().FileExists(*AbsPathRoot))
					{
						AbsPath = AbsPathRoot;
					}
					else
					{
						UE_LOGF(LogZenServiceInstance, Display, "Can't find file for plugin '%ls', tried '%ls'", *Name, *AbsPathRoot);
						bMissingPluginFile = true;
						return;
					}

					Name = FPaths::GetBaseFilename(Name);
					bHasName = true;
				}
				else
				{
					Options.Add(EntryName, EntryValue);
				}
			}))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unable to find config section '%ls'", *PluginSectionName);
		return false;
	}

	if (bMissingPluginFile)
	{
		return false;
	}

	if (!bHasName)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Settings for plugin defined in section '%ls' are missing 'Name' value", *PluginSectionName);
	}

	return bHasName;
}

bool FServicePluginSettings::ReadFromCompactBinary(FCbFieldView Field)
{
	if (!Field.IsObject())
	{
		return false;
	}

	bool bValid = true;

	Name = FString(Field["Name"].AsString());
	bValid &= !Name.IsEmpty();

	AbsPath = FString(Field["AbsPath"].AsString());
	bValid &= !AbsPath.IsEmpty();

	if (FCbObjectView OptionsObject = Field["Options"].AsObjectView())
	{
		for (FCbFieldViewIterator It = OptionsObject.CreateViewIterator(); It;)
		{
			if (!It->IsString())
			{
				bValid = false;
				break;
			}
			FString OptionName = FString(It->AsString());
			++It;
			if (!It->IsString())
			{
				bValid = false;
				break;
			}
			FString OptionValue = FString(It->AsString());
			Options.Add(FName(OptionName), OptionValue);
		}
	}

	return bValid;
}

void FServicePluginSettings::WriteToCompactBinary(FCbWriter& Writer) const
{
	Writer.BeginObject();
	Writer << "Name" << Name;
	Writer << "AbsPath" << AbsPath;
	if (!Options.IsEmpty())
	{
		Writer.BeginObject("Options");
		for (const TPair<FName, FString>& Option: Options)
		{
			Writer << Option.Key << Option.Value;
		}
		Writer.EndObject();
	}
	Writer.EndObject();
}

static void
LogProcessZenOverride(const TCHAR* Override)
{
	UE_LOGF(LogZenServiceInstance, Display, "This process overrides %ls; it will not migrate, stop or reconfigure the shared zen server", Override);
}

// True when this process overrides its zen data path, port or launch mode on the command line (which includes
// UE-CmdLineArgs) or in its environment, or inherits that from a parent. Such a process is not the default shared run
// context: it may use the installed system service but never migrates off, stops or reconfigures it.
static bool
HasProcessZenOverride()
{
	if (IsSystemServiceDisabledByEnvironment())
	{
		LogProcessZenOverride(TEXT("UE-ZenDisableServiceMode"));
		return true;
	}
	if (FPlatformMisc::GetEnvironmentVariable(TEXT("UE-ZenSubprocessIsDefaultSharedRunContext")) == TEXT("0"))
	{
		LogProcessZenOverride(TEXT("its zen settings through its parent process (UE-ZenSubprocessIsDefaultSharedRunContext)"));
		return true;
	}
	if (!FPlatformMisc::GetEnvironmentVariable(TEXT("UE-ZenDataPath")).IsEmpty())
	{
		LogProcessZenOverride(TEXT("UE-ZenDataPath"));
		return true;
	}

	const FStringView CommandLine = FCommandLine::Get();
	TArray<FString, TInlineAllocator<8>> Overrides = { TEXT("-ZenDataPath="), TEXT("[Zen]:SystemService="), TEXT("[Zen]:AutoLaunch="),
		TEXT("[Zen.AutoLaunch]:DesiredPort="), TEXT("[Zen.AutoLaunch]:DataPath="), TEXT("[Zen.SystemService]:DataPath=") };
	for (const TCHAR* ConfigSection : { TEXT("Zen.SystemService"), TEXT("Zen.AutoLaunch") })
	{
		FString DataPathCommandLineOverride;
		if (GConfig->GetString(ConfigSection, TEXT("LocalDataCachePathCommandLineOverride"), DataPathCommandLineOverride, GEngineIni) && !DataPathCommandLineOverride.IsEmpty())
		{
			Overrides.AddUnique(TEXT("-") + DataPathCommandLineOverride + TEXT("="));
		}
	}
	for (const FString& Override : Overrides)
	{
		if (UE::String::FindFirst(CommandLine, Override, ESearchCase::IgnoreCase) != INDEX_NONE)
		{
			LogProcessZenOverride(*Override);
			return true;
		}
	}
	return false;
}

static TOptional<FSystemServiceSettings> ReadSystemServiceSettingsFromConfig()
{
	const TCHAR* SystemServiceConfigSection = TEXT("Zen.SystemService");
	const TCHAR* AutoLaunchConfigSection = TEXT("Zen.AutoLaunch");
	FSystemServiceSettings SystemServiceSettings;
	bool bHasInvalidPathConfigurations = false;
	bool bIsDefaultDataPath = false;

	// Missing SystemService paths may fall back to AutoLaunch; suppress that first diagnostic.
	if (!DetermineDataPath(SystemServiceConfigSection, SystemServiceSettings.DataPath, bHasInvalidPathConfigurations, bIsDefaultDataPath, true)
		&& !DetermineDataPath(AutoLaunchConfigSection, SystemServiceSettings.DataPath, bHasInvalidPathConfigurations, bIsDefaultDataPath))
	{
		PromptUserInvalidSystemServiceDataPath();
		return {};
	}
	else if (bHasInvalidPathConfigurations)
	{
		PromptUserAboutInvalidValidDataPathConfiguration(SystemServiceSettings.DataPath);
	}

	GConfig->GetString(SystemServiceConfigSection, TEXT("InstallPath"), SystemServiceSettings.InstallPath, GEngineIni);
	
	if (!GConfig->GetString(SystemServiceConfigSection, TEXT("ExtraArgs"), SystemServiceSettings.ExtraArgs, GEngineIni))
	{
		GConfig->GetString(AutoLaunchConfigSection, TEXT("ExtraArgs"), SystemServiceSettings.ExtraArgs, GEngineIni);
	}

	FString RemoteNetworkServiceStr;
	if (GConfig->GetString(SystemServiceConfigSection, TEXT("RemoteNetworkService"), RemoteNetworkServiceStr, GEngineIni)
		|| GConfig->GetString(AutoLaunchConfigSection, TEXT("RemoteNetworkService"), RemoteNetworkServiceStr, GEngineIni))
	{
		SystemServiceSettings.RemoteNetworkService = ZenGetRemoteNetworkServiceFromString(RemoteNetworkServiceStr);
	}

	EnsureEditorSettingsConfigLoaded();
	GConfig->GetBool(TEXT("/Script/UnrealEd.CrashReportsPrivacySettings"), TEXT("bSendUnattendedBugReports"), SystemServiceSettings.bSendUnattendedBugReports, GEditorSettingsIni);
	SystemServiceSettings.bIsDefaultSharedRunContext = !HasProcessZenOverride();

	return TOptional<FSystemServiceSettings>(SystemServiceSettings);
}

bool
FServiceSettings::ReadFromConfig()
{
	check(GConfig && GConfig->IsReadyForUse());
	const TCHAR* ConfigSection = TEXT("Zen");
	bool bAutoLaunch = true;
	GConfig->GetBool(ConfigSection, TEXT("AutoLaunch"), bAutoLaunch, GEngineIni);
	GConfig->GetBool(ConfigSection, TEXT("SystemService"), bSystemService, GEngineIni);

	bSystemService = bSystemService && !IsSystemServiceDisabledByEnvironment();

	if (bSystemService)
	{
		TOptional<FSystemServiceSettings> Settings = ReadSystemServiceSettingsFromConfig();
		if (Settings)
		{
			SystemServiceSettings = *Settings;
		}
		else
		{
			// Clear service mode on config failure; default settings could stop an unrelated server.
			bSystemService = false;
		}
	}

	if (bAutoLaunch)
	{
		if (!TryApplyAutoLaunchOverride())
		{
			const TCHAR* AutoLaunchConfigSection = TEXT("Zen.AutoLaunch");
			SettingsVariant.Emplace<FServiceAutoLaunchSettings>();
			FServiceAutoLaunchSettings& AutoLaunchSettings = SettingsVariant.Get<FServiceAutoLaunchSettings>();

			bool bHasInvalidPathConfigurations = false;
			if (!DetermineDataPath(AutoLaunchConfigSection, AutoLaunchSettings.DataPath, bHasInvalidPathConfigurations, AutoLaunchSettings.bIsDefaultDataPath))
			{
				PromptUserUnableToDetermineValidDataPath();
				return false;
			}
			else if (bHasInvalidPathConfigurations)
			{
				PromptUserAboutInvalidValidDataPathConfiguration(AutoLaunchSettings.DataPath);
			}

#if PLATFORM_WINDOWS
			{
				int32 DriveEnd = 0;
				if (AutoLaunchSettings.DataPath.FindChar(':', DriveEnd))
				{
					FString DrivePath = AutoLaunchSettings.DataPath.Left(DriveEnd + 2);

					UINT DriveType = GetDriveType(*DrivePath);
					if (DriveType == DRIVE_REMOTE)
					{
						PromptUserIsUsingNetworkDriveAsDataPath(AutoLaunchSettings.DataPath);
					}
					else
					{
						TCHAR VolumeName[128];

						BOOL OK = GetVolumeInformation(
							*DrivePath,
							VolumeName,
							127,
							NULL,
							NULL,
							NULL,
							NULL,
							NULL);

						if (OK)
						{
							VolumeName[127] = 0;
							if (FString(VolumeName) == TEXT("Google Drive"))
							{
								PromptUserIsUsingGoogleDriveAsDataPath(AutoLaunchSettings.DataPath);
							}
						}
					}
				}
				else if (AutoLaunchSettings.DataPath.StartsWith("\\\\") || AutoLaunchSettings.DataPath.StartsWith("//"))
				{
					PromptUserIsUsingNetworkDriveAsDataPath(AutoLaunchSettings.DataPath);
				}
			}
#endif

			GConfig->GetString(AutoLaunchConfigSection, TEXT("ExtraArgs"), AutoLaunchSettings.ExtraArgs, GEngineIni);

			ReadUInt16FromConfig(AutoLaunchConfigSection, TEXT("DesiredPort"), AutoLaunchSettings.DesiredPort, GEngineIni);
			AutoLaunchSettings.Plugins.Empty();
			TArray<FString> PluginNames;
			GConfig->GetArray(AutoLaunchConfigSection, TEXT("Plugins"), PluginNames, GEngineIni);
			for (FString PluginName : PluginNames)
			{
				FServicePluginSettings PluginSettings = {};
				if (PluginSettings.ReadFromConfig(PluginName))
				{
					AutoLaunchSettings.Plugins.Add(PluginSettings);
				}
			}
			GConfig->GetBool(AutoLaunchConfigSection, TEXT("ShowConsole"), AutoLaunchSettings.bShowConsole, GEngineIni);
			GConfig->GetBool(AutoLaunchConfigSection, TEXT("LimitProcessLifetime"), AutoLaunchSettings.bLimitProcessLifetime, GEngineIni);
			AutoLaunchSettings.bIsDefaultSharedRunContext = !HasProcessZenOverride();
			AutoLaunchSettings.bIsDefaultInstance = true;
			// A server launched for an overridden configuration lives only as long as the processes using it
			if (!AutoLaunchSettings.bIsDefaultSharedRunContext)
			{
				AutoLaunchSettings.bLimitProcessLifetime = true;
			}
			ApplyProcessLifetimeOverride(AutoLaunchSettings.bLimitProcessLifetime);
			FString RemoteNetworkServiceStr;
			if (GConfig->GetString(AutoLaunchConfigSection, TEXT("RemoteNetworkService"), RemoteNetworkServiceStr, GEngineIni))
			{
				AutoLaunchSettings.RemoteNetworkService = ZenGetRemoteNetworkServiceFromString(RemoteNetworkServiceStr);
			}
			FString InstallMode;
			if (GConfig->GetString(AutoLaunchConfigSection, TEXT("InstallMode"), InstallMode, GEngineIni))
			{
				AutoLaunchSettings.InstallMode = ZenGetInstallModeFromString(InstallMode);
			}
			EnsureEditorSettingsConfigLoaded();
			GConfig->GetBool(TEXT("/Script/UnrealEd.CrashReportsPrivacySettings"), TEXT("bSendUnattendedBugReports"), AutoLaunchSettings.bSendUnattendedBugReports, GEditorSettingsIni);
		}
	}
	else
	{
		const TCHAR* ConnectExistingConfigSection = TEXT("Zen.ConnectExisting");
		SettingsVariant.Emplace<FServiceConnectSettings>();
		FServiceConnectSettings& ConnectExistingSettings = SettingsVariant.Get<FServiceConnectSettings>();

		GConfig->GetString(ConnectExistingConfigSection, TEXT("HostName"), ConnectExistingSettings.HostName, GEngineIni);
		ReadUInt16FromConfig(ConnectExistingConfigSection, TEXT("Port"), ConnectExistingSettings.Port, GEngineIni);
	}
	return true;
}

bool
FServiceSettings::ReadFromCompactBinary(FCbFieldView Field)
{
	if (Field.IsObject())
	{
		if (bool bSystemServiceValue = Field["bSystemService"].AsBool())
		{
			bSystemService = true;

			if (FCbObjectView SystemSettingsObject = Field["SystemServiceSettings"].AsObjectView())
			{
				SystemServiceSettings.DataPath = FString(SystemSettingsObject["DataPath"].AsString());
				SystemServiceSettings.ExtraArgs = FString(SystemSettingsObject["ExtraArgs"].AsString());
				SystemServiceSettings.DesiredPort = SystemSettingsObject["DesiredPort"].AsUInt16();
				SystemServiceSettings.InstallPath = FString(SystemSettingsObject["InstallPath"].AsString());
				SystemServiceSettings.RemoteNetworkService = ZenGetRemoteNetworkServiceFromString(FString(SystemSettingsObject["RemoteNetworkService"].AsString()));
				SystemServiceSettings.bSendUnattendedBugReports = SystemSettingsObject["SendUnattendedBugReports"].AsBool();
				SystemServiceSettings.bIsDefaultSharedRunContext = SystemSettingsObject["IsDefaultSharedRunContext"].AsBool(SystemServiceSettings.bIsDefaultSharedRunContext);
			}
		}

		if (bool bAutoLaunchValue = Field["bAutoLaunch"].AsBool())
		{
			if (!TryApplyAutoLaunchOverride())
			{
				SettingsVariant.Emplace<FServiceAutoLaunchSettings>();
				FServiceAutoLaunchSettings& AutoLaunchSettings = SettingsVariant.Get<FServiceAutoLaunchSettings>();

				if (FCbObjectView AutoLaunchSettingsObject = Field["AutoLaunchSettings"].AsObjectView())
				{
					AutoLaunchSettings.DataPath = FString(AutoLaunchSettingsObject["DataPath"].AsString());
					AutoLaunchSettings.ExtraArgs = FString(AutoLaunchSettingsObject["ExtraArgs"].AsString());
					AutoLaunchSettings.DesiredPort = AutoLaunchSettingsObject["DesiredPort"].AsUInt16();
					if (FCbArrayView PluginsView = AutoLaunchSettingsObject["Plugins"].AsArrayView())
					{
						AutoLaunchSettings.Plugins.Empty();
						for (FCbFieldView& PluginView : PluginsView)
						{
							FServicePluginSettings PluginSettings = {};
							if (PluginSettings.ReadFromCompactBinary(PluginView))
							{
								AutoLaunchSettings.Plugins.Add(PluginSettings);
							}
						}
					}
					AutoLaunchSettings.bShowConsole = AutoLaunchSettingsObject["ShowConsole"].AsBool();
					AutoLaunchSettings.bIsDefaultDataPath = AutoLaunchSettingsObject["IsDefaultDataPath"].AsBool();
					AutoLaunchSettings.bLimitProcessLifetime = AutoLaunchSettingsObject["LimitProcessLifetime"].AsBool();
					ApplyProcessLifetimeOverride(AutoLaunchSettings.bLimitProcessLifetime);
					AutoLaunchSettings.RemoteNetworkService = ZenGetRemoteNetworkServiceFromString(FString(AutoLaunchSettingsObject["RemoteNetworkService"].AsString()));
					AutoLaunchSettings.bSendUnattendedBugReports = AutoLaunchSettingsObject["SendUnattendedBugReports"].AsBool();
					AutoLaunchSettings.bIsDefaultSharedRunContext = AutoLaunchSettingsObject["IsDefaultSharedRunContext"].AsBool(AutoLaunchSettings.bIsDefaultSharedRunContext);
					AutoLaunchSettings.InstallMode = ZenGetInstallModeFromString(FString(AutoLaunchSettingsObject["InstallMode"].AsString()));
				}
			}
		}
		else
		{
			SettingsVariant.Emplace<FServiceConnectSettings>();
			FServiceConnectSettings& ConnectExistingSettings = SettingsVariant.Get<FServiceConnectSettings>();

			if (FCbObjectView ConnectExistingSettingsObject = Field["ConnectExistingSettings"].AsObjectView())
			{
				ConnectExistingSettings.HostName = FString(ConnectExistingSettingsObject["HostName"].AsString());
				ConnectExistingSettings.Port = ConnectExistingSettingsObject["Port"].AsUInt16();
			}
		}
		return true;
	}
	return false;
}

bool
FServiceSettings::ReadFromURL(FStringView InstanceURL)
{
	SettingsVariant.Emplace<FServiceConnectSettings>();
	FServiceConnectSettings& ConnectExistingSettings = SettingsVariant.Get<FServiceConnectSettings>();

	if (InstanceURL.StartsWith(TEXT("http://")))
	{
		InstanceURL.RightChopInline(7);
	}

	if (InstanceURL.EndsWith(TEXT(".sock")))
	{
		ConnectExistingSettings.HostName = InstanceURL;
		ConnectExistingSettings.Port = 0;
		return true;
	}

	int32 PortDelimIndex = INDEX_NONE;
	InstanceURL.FindLastChar(TEXT(':'), PortDelimIndex);
	if (PortDelimIndex != INDEX_NONE)
	{
		ConnectExistingSettings.HostName = InstanceURL.Left(PortDelimIndex);
		LexFromString(ConnectExistingSettings.Port, InstanceURL.RightChop(PortDelimIndex + 1));
	}
	else
	{
		ConnectExistingSettings.HostName = InstanceURL;
		ConnectExistingSettings.Port = 8558;
	}
	return true;
}

void
FServiceSettings::WriteToCompactBinary(FCbWriter& Writer) const
{
	bool bAutoLaunch = IsAutoLaunch();
	Writer << "bAutoLaunch" << bAutoLaunch;
	Writer << "bSystemService" << IsSystemService();

	if (bSystemService)
	{
		Writer.BeginObject("SystemServiceSettings");
		Writer << "DataPath" << SystemServiceSettings.DataPath;
		Writer << "ExtraArgs" << SystemServiceSettings.ExtraArgs;
		Writer << "DesiredPort" << SystemServiceSettings.DesiredPort;
		Writer << "InstallPath" << SystemServiceSettings.InstallPath;
		Writer << "SendUnattendedBugReports" << SystemServiceSettings.bSendUnattendedBugReports;
		Writer << "RemoteNetworkService" << ZenGetRemoteNetworkServiceToString(SystemServiceSettings.RemoteNetworkService);
		Writer << "IsDefaultSharedRunContext" << SystemServiceSettings.bIsDefaultSharedRunContext;
		Writer.EndObject();
	}

	if (bAutoLaunch)
	{
		const FServiceAutoLaunchSettings& AutoLaunchSettings = SettingsVariant.Get<FServiceAutoLaunchSettings>();
		Writer.BeginObject("AutoLaunchSettings");
		Writer << "DataPath" << AutoLaunchSettings.DataPath;
		Writer << "ExtraArgs" <<AutoLaunchSettings.ExtraArgs;
		Writer << "DesiredPort" << AutoLaunchSettings.DesiredPort;

		if (!AutoLaunchSettings.Plugins.IsEmpty())
		{
			Writer.BeginArray("Plugins");
			for (const FServicePluginSettings& PluginSettings : AutoLaunchSettings.Plugins)
			{
				PluginSettings.WriteToCompactBinary(Writer);
			}
			Writer.EndArray();
		}
		Writer << "ShowConsole" << AutoLaunchSettings.bShowConsole;
		Writer << "IsDefaultDataPath" << AutoLaunchSettings.bIsDefaultDataPath;
		Writer << "LimitProcessLifetime" << AutoLaunchSettings.bLimitProcessLifetime;
		Writer << "RemoteNetworkService" << ZenGetRemoteNetworkServiceToString(AutoLaunchSettings.RemoteNetworkService);
		Writer << "SendUnattendedBugReports" << AutoLaunchSettings.bSendUnattendedBugReports;
		Writer << "IsDefaultSharedRunContext" << AutoLaunchSettings.bIsDefaultSharedRunContext;
		Writer << "InstallMode" << ZenGetInstallModeToString(AutoLaunchSettings.InstallMode);
		Writer.EndObject();
	}
	else
	{
		const FServiceConnectSettings& ConnectExistingSettings = SettingsVariant.Get<FServiceConnectSettings>();
		Writer.BeginObject("ConnectExistingSettings");
		Writer << "HostName" << ConnectExistingSettings.HostName;
		Writer << "Port" << ConnectExistingSettings.Port;
		Writer.EndObject();
	}
}

bool
FServiceSettings::TryApplyAutoLaunchOverride()
{
#if ALLOW_SETTINGS_OVERRIDE_FROM_COMMANDLINE
	if (FParse::Param(FCommandLine::Get(), TEXT("NoZenAutoLaunch")))
	{
		SettingsVariant.Emplace<FServiceConnectSettings>();
		FServiceConnectSettings& ConnectExistingSettings = SettingsVariant.Get<FServiceConnectSettings>();
		ConnectExistingSettings.HostName = TEXT("[::1]");
		ConnectExistingSettings.Port = 8558;
		return true;
	}

	FString Host;
	if  (FParse::Value(FCommandLine::Get(), TEXT("-NoZenAutoLaunch="), Host))
	{
		SettingsVariant.Emplace<FServiceConnectSettings>();
		FServiceConnectSettings& ConnectExistingSettings = SettingsVariant.Get<FServiceConnectSettings>();

		int32 PortDelimIndex = INDEX_NONE;
		if (Host.FindChar(TEXT(':'), PortDelimIndex))
		{
			ConnectExistingSettings.HostName = Host.Left(PortDelimIndex);
			LexFromString(ConnectExistingSettings.Port, Host.RightChop(PortDelimIndex + 1));
		}
		else
		{
			ConnectExistingSettings.HostName = Host;
			ConnectExistingSettings.Port = 8558;
		}

		return true;
	}
#endif
	return false;
}

uint16 FZenServiceInstance::AutoLaunchedPort = 0;
const uint32 FZenServiceInstance::DefaultSmallOperationConnectTimeoutMS = 500;
const uint32 FZenServiceInstance::DefaultSmallOperationTimeoutMS = 60000;

// zen owns holder resolution and shutdown escalation. One slice is as long as a stop normally
// takes; past it the wait is reported every slice.
static constexpr double DefaultShutdownWaitSeconds = 10.0;
// A draining server is flushing state a kill would discard (index snapshots, cache buckets); it is
// terminated only once this much time has passed since the first request. One still starting may
// be in post-crash maintenance, the slowest phase, and gets twice that before it is treated as hung.
static constexpr double DefaultForceShutdownAfterSeconds	 = 60.0;
static constexpr double DefaultForceInitializingAfterSeconds = 120.0;

#if WITH_LOW_LEVEL_TESTS
static double ShutdownWaitSecondsForTesting = DefaultShutdownWaitSeconds;
static double ForceShutdownAfterSecondsForTesting = DefaultForceShutdownAfterSeconds;
static TFunction<EZenStopOutcome(const FZenVerbCommand&, FCbObject&)> ZenDownSliceForTesting;

void SetShutdownBudgetsForTesting(TOptional<double> SliceSeconds, TOptional<double> ForceAfterSeconds)
{
	ShutdownWaitSecondsForTesting = SliceSeconds.Get(DefaultShutdownWaitSeconds);
	ForceShutdownAfterSecondsForTesting = ForceAfterSeconds.Get(DefaultForceShutdownAfterSeconds);
}

void SetZenDownSliceForTesting(TFunction<EZenStopOutcome(const FZenVerbCommand&, FCbObject&)> Slice)
{
	ZenDownSliceForTesting = MoveTemp(Slice);
}
#endif

static EZenStopOutcome
RunZenDownSlice(FZenVerbCommand& Command, double TimeoutSeconds, const FString& Subject, FCbObject* OutResult)
{
	const int32 TimeoutWholeSeconds = FMath::Max(1, int32(TimeoutSeconds));
	Command.Option(TEXTVIEW("--timeout"), *FString::Printf(TEXT("%ds"), TimeoutWholeSeconds));
	// Outlast zen's own shutdown timeout.
	Command.SetBudgetSeconds(TimeoutWholeSeconds + 15.0);
#if WITH_LOW_LEVEL_TESTS
	if (ZenDownSliceForTesting)
	{
		FCbObject Result;
		const EZenStopOutcome Outcome = ZenDownSliceForTesting(Command, Result);
		if (OutResult != nullptr)
		{
			*OutResult = Result;
		}
		return Outcome;
	}
#endif
	const FZenVerbOutcome Outcome = OutResult != nullptr ? RunZenVerbForResult(GetInTreeUtilityPath(), Command) : RunZenVerbForExitCode(GetInTreeUtilityPath(), Command);
	if (OutResult != nullptr && Outcome.HasResult())
	{
		*OutResult = Outcome.Result;
	}
	if (Outcome.Succeeded())
	{
		return EZenStopOutcome::Stopped;
	}
	if (Outcome.IsInTransition())
	{
		return EZenStopOutcome::StillRunning;
	}
	UE_LOGF(LogZenServiceInstance,
			Warning,
			"Failed to shut down %ls (zen exit %d). %ls",
			*Subject,
			Outcome.ReturnCode,
			Outcome.ConsoleOutput.IsEmpty() ? TEXT("") : *Outcome.ConsoleOutput);
	return EZenStopOutcome::Failed;
}

// Graceful slices until the holder is down. ForcePolicy, consulted before each slice with the
// previous slice's result in *OutResult, decides which ceiling allows --force; a cancelled wait
// forces at once. Exit between slices leaves the holder draining.
static bool
RunZenDownUntilStopped(TFunctionRef<void(FZenVerbCommand&)> Configure, TFunctionRef<EZenTerminatePolicy(int32 SlicesDone)> ForcePolicy,
	const FString& Subject, double StartSeconds, FCbObject* OutResult = nullptr)
{
	double SliceSeconds		 = DefaultShutdownWaitSeconds;
	double ForceAfterSeconds = DefaultForceShutdownAfterSeconds;
	double ForceInitializingAfterSeconds = DefaultForceInitializingAfterSeconds;
#if WITH_LOW_LEVEL_TESTS
	SliceSeconds	  = ShutdownWaitSecondsForTesting;
	ForceAfterSeconds = ForceShutdownAfterSecondsForTesting;
	ForceInitializingAfterSeconds = 2.0 * ForceShutdownAfterSecondsForTesting;
#endif
	TOptional<FScopedSlowTask> SlowTask;
	for (int32 SlicesDone = 0;; ++SlicesDone)
	{
		const EZenTerminatePolicy Policy = ForcePolicy(SlicesDone);
		if (Policy == EZenTerminatePolicy::Abandon)
		{
			UE_LOGF(LogZenServiceInstance, Display, "Leaving %ls running: its identity could not be established, so a termination could hit a replacement", *Subject);
			return false;
		}
		const double Waited = FPlatformTime::Seconds() - StartSeconds;
		const bool			bForce	= Waited >= (Policy == EZenTerminatePolicy::AfterStartupBudget ? ForceInitializingAfterSeconds : ForceAfterSeconds)
						  || (SlowTask && SlowTask->ShouldCancel());
		FZenVerbCommand Command(TEXTVIEW("down"), EZenCrashHandler::Enabled);
		Command.KeepWaitingAtEngineExit();
		Configure(Command);
		if (bForce)
		{
			Command.Flag(TEXTVIEW("--force"));
			if (SlicesDone > 0)
			{
				UE_LOGF(LogZenServiceInstance, Display, "Terminating %ls after %.0f seconds: it did not finish %ls", *Subject, Waited,
					Policy == EZenTerminatePolicy::AfterStartupBudget ? TEXT("starting") : TEXT("shutting down"));
			}
		}
		const EZenStopOutcome Outcome = RunZenDownSlice(Command, SliceSeconds, Subject, OutResult);
		if (Outcome != EZenStopOutcome::StillRunning || bForce)
		{
			return Outcome == EZenStopOutcome::Stopped;
		}
		if (IsEngineExitRequested())
		{
			UE_LOGF(LogZenServiceInstance, Display, "Leaving %ls to finish shutting down: engine exit requested", *Subject);
			return false;
		}
		UE_LOGF(LogZenServiceInstance, Display, "Still waiting for %ls to shut down after %.0f seconds", *Subject, FPlatformTime::Seconds() - StartSeconds);
		if (IsInGameThread() && !SlowTask)
		{
			SlowTask.Emplace(0.0f, NSLOCTEXT("Zen", "Zen_WaitingForShutdown", "Waiting for ZenServer to shut down"));
			SlowTask->MakeDialog(true, false);
		}
	}
}

// Occupancy alone is not readiness: a starting holder is not the hung server a stop may terminate.
static FLocalServiceStatus QueryLocalServiceStatus(const TCHAR* DataPath, TOptional<FTimespan> MaxWait = {})
{
	FZenVerbCommand Command(TEXTVIEW("status"), EZenCrashHandler::Disabled);
	Command.PathOption(TEXTVIEW("--data-dir"), DataPath);
	Command.SetQuietLogging();
	if (MaxWait)
	{
		Command.SetBudgetSeconds(MaxWait->GetTotalSeconds());
	}

	// Status has no inner wait budget to outlast.
	const FZenVerbOutcome Outcome = RunZenVerbForResult(GetInTreeUtilityPath(), Command);
	if (!Outcome.Succeeded() || !Outcome.HasResult())
	{
		// A failed run can leave an empty result; it must not authorize deletion or another launch.
		UE_LOGF(LogZenServiceInstance,
			Warning,
			"Could not determine whether a zen server holds '%ls' (exit code %d); assuming one does. %ls",
			DataPath,
			Outcome.ReturnCode,
			Outcome.ConsoleOutput.IsEmpty() ? TEXT("") : *Outcome.ConsoleOutput);
		return FLocalServiceStatus{.bDataDirInUse = true, .bQueryFailed = true};
	}

	const FZenStatusReport Report = ParseZenStatusReport(Outcome.Result);

	// An unreadable held lock still proves occupancy.
	if (!Report.LockError.IsEmpty())
	{
		return FLocalServiceStatus{.bDataDirInUse = true, .bLockUnreadable = true};
	}
	// For --data-dir, the lock is authoritative; state-table failure alone does not imply occupancy.
	if (Report.Instances.IsEmpty())
	{
		return FLocalServiceStatus{};
	}

	const FZenInstance& Instance = Report.Instances[0];
	return FLocalServiceStatus{
		.bDataDirInUse = true, .bReady = Instance.bReady, .bStarting = !Instance.bReady, .Pid = Instance.Pid, .Port = Instance.bReady ? Instance.Port : uint16(0)};
}

// A pid is reused once its process exits; only its state entry's session makes a second request safe.
static bool ShutdownZenServerProcess(uint32 Pid, const FCbObjectId* Session = nullptr)
{
	UE_LOGF(LogZenServiceInstance, Display, "Requesting shut down of zenserver process %u", Pid);

	const FString SessionId = Session != nullptr && *Session != FCbObjectId() ? FString(WriteToString<32>(*Session)) : FString();
	return RunZenDownUntilStopped(
		[Pid, &SessionId](FZenVerbCommand& Command)
		{
			Command.Option(TEXTVIEW("--pid"), Pid);
			if (!SessionId.IsEmpty())
			{
				Command.Option(TEXTVIEW("--session-id"), SessionId);
			}
		},
		[&SessionId](int32 SlicesDone) { return SlicesDone > 0 && SessionId.IsEmpty() ? EZenTerminatePolicy::Abandon : EZenTerminatePolicy::AfterStopBudget; },
		FString::Printf(TEXT("zenserver process %u"), Pid),
		FPlatformTime::Seconds());
}

static bool ShutDownZenServerProcessExecutable(const FString& ExecutablePath, TOptional<double> StartSeconds = {})
{
	UE_LOGF(LogZenServiceInstance, Display, "Requesting shut down of zenserver processes running from '%ls'", *ExecutablePath);

	// Only reachable processes can be stopped; zen warns about inaccessible holders.
	return RunZenDownUntilStopped(
		[&ExecutablePath](FZenVerbCommand& Command)
		{
			Command.PathOption(TEXTVIEW("--executable"), ExecutablePath);
			Command.Flag(TEXTVIEW("--ignore-inaccessible"));
		},
		[](int32) { return EZenTerminatePolicy::AfterStopBudget; },
		FString::Printf(TEXT("the zenserver processes running from '%s'"), *ExecutablePath),
		StartSeconds.Get(FPlatformTime::Seconds()));
}

// Every request after the first names the holder's session, so a server that replaced it in the
// directory is never addressed; ExpectedSession extends that to the first request. Without a
// session no further request is safe: only the first result can name the original.
static bool ShutDownZenServerProcessLockingDataDir(const FString& DataPath, const FCbObjectId* ExpectedSession = nullptr)
{
	UE_LOGF(LogZenServiceInstance, Display, "Requesting shut down of the zenserver holding '%ls'", *DataPath);

	const double StartSeconds = FPlatformTime::Seconds();
	FCbObject Holder;
	FString	  SessionId = ExpectedSession != nullptr && *ExpectedSession != FCbObjectId() ? FString(WriteToString<32>(*ExpectedSession)) : FString();
	auto	  Configure = [&DataPath, &Holder, &SessionId](FZenVerbCommand& Command)
	{
		Command.PathOption(TEXTVIEW("--data-dir"), DataPath);
		if (SessionId.IsEmpty() && Holder["session_id"].IsObjectId())
		{
			SessionId = WriteToString<32>(Holder["session_id"].AsObjectId());
		}
		if (!SessionId.IsEmpty())
		{
			Command.Option(TEXTVIEW("--session-id"), SessionId);
		}
	};
	// A running holder that never acknowledged, a drain that outlasts the ceiling, or a lock too old
	// to say are terminated at the ceiling; one still initializing gets the longer allowance.
	auto ForcePolicy = [&Holder, &SessionId](int32 SlicesDone)
	{
		if (SlicesDone == 0)
		{
			return EZenTerminatePolicy::AfterStopBudget;
		}
		if (SessionId.IsEmpty() && !Holder["session_id"].IsObjectId())
		{
			return EZenTerminatePolicy::Abandon;
		}
		return ParseZenHolderPhase(Holder["state"].AsString()) == EZenHolderPhase::Initializing ? EZenTerminatePolicy::AfterStartupBudget
																								: EZenTerminatePolicy::AfterStopBudget;
	};
	if (RunZenDownUntilStopped(Configure, ForcePolicy, FString::Printf(TEXT("the zenserver holding '%s'"), *DataPath), StartSeconds, &Holder))
	{
		return true;
	}

	// Escalate by executable only for an unreadable held lock; other failures do not justify stopping bystanders.
	const FLocalServiceStatus HolderStatus = QueryLocalServiceStatus(*DataPath);
	if (!HolderStatus.bDataDirInUse)
	{
		return true;
	}
	if (!HolderStatus.bLockUnreadable)
	{
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"Not escalating the shut down of the holder of '%ls': the holder %ls, so a shut down by executable would not resolve it",
				*DataPath,
				HolderStatus.bQueryFailed ? TEXT("could not be queried") : TEXT("is identified but would not shut down"));
		return false;
	}
	// Once a holder was identified, an unreadable lock may belong to its replacement; by-executable has
	// no session guard. The first slice can identify one without a later slice ever naming it.
	if (SessionId.IsEmpty() && Holder["session_id"].IsObjectId())
	{
		SessionId = WriteToString<32>(Holder["session_id"].AsObjectId());
	}
	if (!SessionId.IsEmpty())
	{
		UE_LOGF(LogZenServiceInstance,
				Display,
				"Not escalating the shut down of the holder of '%ls': session %ls was identified but the lock can no longer be read, and a shut down by executable could stop a replacement",
				*DataPath,
				*SessionId);
		return false;
	}
	// Escalation shares the force ceiling; surrounding status queries have separate budgets.
	UE_LOGF(LogZenServiceInstance,
			Display,
			"Escalating to shut down by executable, since the holder of '%ls' could not be resolved",
			*DataPath);
	if (!ShutDownZenServerProcessExecutable(GetLocalServiceInstallPath(), StartSeconds))
	{
		return false;
	}
	// --ignore-inaccessible can skip the holder; verify the directory before allowing deletion or launch.
	if (IsLocalServiceDataDirInUse(*DataPath))
	{
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"'%ls' is still held after escalating the shut down by executable; its holder is not reachable from this context",
				*DataPath);
		return false;
	}
	return true;
}

static FString
DetermineCmdLineWithoutTransientComponents(const FString& DataPath, const FString& ExtraArgs, const TArray<FServicePluginSettings>& Plugins, bool bSendUnattendedBugReports, ERemoteNetworkService RemoteNetworkService, uint16 OverrideDesiredPort, const FString& SecurityConfigPath)
{
	FString PlatformDataPath(DataPath);
	FPaths::MakePlatformFilename(PlatformDataPath);

	int32 SpaceIndex = INDEX_NONE;
	if (PlatformDataPath.FindChar(' ', SpaceIndex))
	{
		PlatformDataPath = TEXT("\"") + PlatformDataPath + TEXT("\"");
	}

	FString Parms;
	Parms.Appendf(TEXT("--port %u --data-dir %s"),
		OverrideDesiredPort,
		*PlatformDataPath);

	if (!ExtraArgs.IsEmpty())
	{
		Parms.AppendChar(TEXT(' '));
		Parms.Append(ExtraArgs);
	}

	if (!Plugins.IsEmpty())
	{
		Parms.AppendChar(TEXT(' '));
		Parms.Appendf(TEXT("--plugins-config \"%s\""),
			*GetServicePluginsConfigPath());
	}

	FString LogCommandLineOverrideValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("ZenLogPath="), LogCommandLineOverrideValue))
	{
		if (!LogCommandLineOverrideValue.IsEmpty())
		{
			Parms.Appendf(TEXT(" --abslog \"%s\""),
				*FPaths::ConvertRelativePathToFull(LogCommandLineOverrideValue));
		}
	}

	FString CfgCommandLineOverrideValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("ZenCfgPath="), CfgCommandLineOverrideValue))
	{
		if (!CfgCommandLineOverrideValue.IsEmpty())
		{
			Parms.Appendf(TEXT(" --config \"%s\""),
				*FPaths::ConvertRelativePathToFull(CfgCommandLineOverrideValue));
		}
	}

	if (!bSendUnattendedBugReports)
	{
		Parms.Append(TEXT(" --no-sentry"));
	}

	switch (RemoteNetworkService)
	{
	case ERemoteNetworkService::None:
		Parms.Append(TEXT(" --http-forceloopback"));
		break;
	case ERemoteNetworkService::Unsecured:
		break;
	case ERemoteNetworkService::GeneratedStaticKey:
		if (!SecurityConfigPath.IsEmpty())
		{
			Parms.Appendf(TEXT(" --security-config-path \"%s\""), *SecurityConfigPath);
		}
		break;
	default:
		checkf(false, TEXT("Unrecognized remote network service type: %d"), static_cast<int>(RemoteNetworkService));
		break;
	}

	return Parms;
}

// Swaps the first --port value, the one UAT reads, and leaves the rest of the arguments as they are.
static void
ReplaceLaunchPort(FString& Arguments, uint16 Port)
{
	const FStringView PortSwitch = TEXTVIEW("--port ");
	const int32 SwitchIndex = UE::String::FindFirst(Arguments, PortSwitch);
	if (SwitchIndex == INDEX_NONE)
	{
		return;
	}
	const int32 PortStart = SwitchIndex + PortSwitch.Len();
	int32 PortEnd = PortStart;
	while (PortEnd < Arguments.Len() && FChar::IsDigit(Arguments[PortEnd]))
	{
		++PortEnd;
	}
	if (PortEnd > PortStart)
	{
		Arguments = Arguments.Left(PortStart) + FString::Printf(TEXT("%u"), Port) + Arguments.RightChop(PortEnd);
	}
}

bool
Private::IsLocalAutoLaunched(FStringView InstanceURL)
{
	if (!InstanceURL.IsEmpty() && !InstanceURL.Equals(TEXT("<DefaultInstance>")))
	{
		FString TempURL(InstanceURL);
		return IsLocalHost(TempURL);
	}
	return true;
}

bool
Private::GetLocalDataCachePathOverride(FString& OutDataPath)
{
	const TCHAR* AutoLaunchConfigSection = TEXT("Zen.AutoLaunch");
	FString DataPath;
	DetermineLocalDataCachePath(AutoLaunchConfigSection, DataPath);
	if (DataPath.IsEmpty())
	{
		return false;
	}
	OutDataPath = DataPath;
	return true;
}

bool
TryGetLocalServiceRunContext(FZenLocalServiceRunContext& OutContext)
{
	return OutContext.ReadFromJsonFile(*GetServiceRunContextPath());
}

bool
FZenLocalServiceRunContext::ReadFromJson(FJsonObject& JsonObject)
{
	Executable = JsonObject.GetFieldUntyped(TEXT("Executable"))->AsString();
	CommandlineArguments = JsonObject.GetFieldUntyped(TEXT("CommandlineArguments"))->AsString();
	WorkingDirectory = JsonObject.GetFieldUntyped(TEXT("WorkingDirectory"))->AsString();
	// A stored working directory may name an executable; zen up requires a directory.
	if (IFileManager::Get().FileExists(*WorkingDirectory))
	{
		WorkingDirectory = FPaths::GetPath(WorkingDirectory);
	}
	DataPath = JsonObject.GetFieldUntyped(TEXT("DataPath"))->AsString();
	bShowConsole = JsonObject.GetFieldUntyped(TEXT("ShowConsole"))->AsBool();
	if (!JsonObject.TryGetBoolField(UE::FSharedString(TEXT("LimitProcessLifetime")), bLimitProcessLifetime))
	{
		bLimitProcessLifetime = false;
	}
	if (!JsonObject.TryGetBoolField(UE::FSharedString(TEXT("SystemService")), bSystemService))
	{
		bSystemService = false;
	}
	return true;
}

void
FZenLocalServiceRunContext::WriteToJson(TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>& Writer) const
{
	Writer.WriteValue(TEXT("Executable"), Executable);
	Writer.WriteValue(TEXT("CommandlineArguments"), CommandlineArguments);
	Writer.WriteValue(TEXT("WorkingDirectory"), WorkingDirectory);
	Writer.WriteValue(TEXT("DataPath"), DataPath);
	Writer.WriteValue(TEXT("ShowConsole"), bShowConsole);
	Writer.WriteValue(TEXT("LimitProcessLifetime"), bLimitProcessLifetime);
	Writer.WriteValue(TEXT("SystemService"), bSystemService);
}

bool
FZenLocalServiceRunContext::ReadFromJsonFile(const TCHAR* Filename)
{
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, Filename))
	{
		return false;
	}

	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
	{
		return false;
	}

	return ReadFromJson(*JsonObject);
}

bool
FZenLocalServiceRunContext::WriteToJsonFile(const TCHAR* Filename) const
{
	FString JsonTcharText;
	TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonTcharText);
	Writer->WriteObjectStart();
	WriteToJson(*Writer);
	Writer->WriteObjectEnd();
	Writer->Close();

	if (!FFileHelper::SaveStringToFile(JsonTcharText, Filename))
	{
		return false;
	}

	return true;
}

bool
IsLocalServiceDataDirInUse(const TCHAR* DataPath)
{
	return QueryLocalServiceStatus(DataPath).bDataDirInUse;
}

FZenLocalServiceState
QueryLocalServiceState(const TCHAR* DataPath)
{
	const FLocalServiceStatus Status = QueryLocalServiceStatus(DataPath);
	return FZenLocalServiceState{.bIsInUse = Status.bDataDirInUse, .bIsReady = Status.bReady, .Port = Status.bReady ? Status.Port : uint16(0)};
}

bool
TryGetLocalServicePort(const TCHAR* DataPath, uint16& OutPort, TOptional<FTimespan> MaxWait)
{
	const FLocalServiceStatus Status = QueryLocalServiceStatus(DataPath, MaxWait);
	if (!Status.bReady || Status.Port == 0)
	{
		// Preserve the caller's fallback port on failure.
		return false;
	}
	OutPort = Status.Port;
	return true;
}

EZenPortQuery InterpretZenPortQuery(const FZenStatusReport& Report, bool bQuerySucceeded, FZenInstance& OutInstance)
{
	OutInstance = FZenInstance();
	if (!bQuerySucceeded)
	{
		return EZenPortQuery::QueryFailed;
	}
	// No state table means no server has registered: zen reports it as a state error because it cannot
	// rule out one it never saw, which is also what an empty answer cannot rule out. A table that was
	// there but could not be probed is a partial view.
	const bool bNoStateTable = Report.StateError.StartsWith(TEXT("no zen state table found"));
	if ((!Report.StateError.IsEmpty() && !bNoStateTable) || !Report.LockError.IsEmpty() || Report.Inaccessible != 0)
	{
		return EZenPortQuery::QueryFailed;
	}
	if (Report.Instances.IsEmpty())
	{
		return EZenPortQuery::Absent;
	}
	OutInstance = Report.Instances[0];
	return OutInstance.Pid != 0 ? EZenPortQuery::Found : EZenPortQuery::QueryFailed;
}

static EZenPortQuery TryGetLocalServiceOnPort(uint16 Port, FZenInstance& OutInstance)
{
	FZenVerbCommand Command(TEXTVIEW("status"), EZenCrashHandler::Disabled);
	Command.Option(TEXTVIEW("-p"), int32(Port));
	const FZenVerbOutcome Outcome = RunZenVerbForResult(GetInTreeUtilityPath(), Command);
	const EZenPortQuery Query = InterpretZenPortQuery(Outcome.HasResult() ? ParseZenStatusReport(Outcome.Result) : FZenStatusReport(),
		Outcome.Succeeded() && Outcome.HasResult() && Outcome.Result["instances"].IsArray(), OutInstance);
	if (Query == EZenPortQuery::QueryFailed)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Could not establish zen occupancy on port %u (zen exit %d)", Port, Outcome.ReturnCode);
	}
	return Query;
}

// Unidentifiable processes still occupy the image; a by-name scan could miss them.
struct FImageOccupancy
{
	bool		bHaveIdentifiedMatch = false;
	uint32		Pid					 = 0;
	int32		Inaccessible		 = 0;
	FString		DataPath;
	FCbObjectId SessionId;

	bool IsImageInUse() const { return bHaveIdentifiedMatch || Inaccessible > 0; }
};

static FImageOccupancy
QueryImageOccupancy(const FString& ExecutablePath)
{
	FImageOccupancy Occupancy;

	FZenVerbCommand Command(TEXTVIEW("status"), EZenCrashHandler::Disabled);
	Command.PathOption(TEXTVIEW("--executable"), ExecutablePath);

	const FZenVerbOutcome Outcome = RunZenVerbForResult(GetInTreeUtilityPath(), Command);
	if (!Outcome.Succeeded() || !Outcome.HasResult())
	{
		// Query failure cannot prove the image safe to replace.
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"Could not determine which processes run from '%ls' (zen exit %d); assuming the install is in use",
				*ExecutablePath,
				Outcome.ReturnCode);
		Occupancy.Inaccessible = 1;
		return Occupancy;
	}

	const FZenStatusReport Report = ParseZenStatusReport(Outcome.Result);
	Occupancy.Inaccessible        = Report.Inaccessible;
	if (!Report.StateError.IsEmpty() && Report.Instances.IsEmpty() && Occupancy.Inaccessible == 0)
	{
		// state_error is not evidence of a free image.
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"The process scan for '%ls' failed (%ls); assuming the install is in use",
				*ExecutablePath,
				*Report.StateError);
		Occupancy.Inaccessible = 1;
		return Occupancy;
	}
	// PID zero means missing identity, not a stoppable process.
	if (!Report.Instances.IsEmpty() && Report.Instances[0].Pid != 0)
	{
		// The first listed instance need not be the one served by the link.
		Occupancy.bHaveIdentifiedMatch = true;
		Occupancy.Pid                  = Report.Instances[0].Pid;
		Occupancy.DataPath			   = Report.Instances[0].DataPath;
		Occupancy.SessionId			   = Report.Instances[0].SessionId;
		if (Report.Instances.Num() > 1)
		{
			UE_LOGF(LogZenServiceInstance,
					Display,
					"%d processes run from '%ls'; acting on pid %u",
					Report.Instances.Num(),
					*ExecutablePath,
					Occupancy.Pid);
		}
	}
	else if (!Report.Instances.IsEmpty())
	{
		Occupancy.Inaccessible = 1;
	}
	return Occupancy;
}

// Attach failure does not invalidate an already-running server.
static bool
AttachSponsor(FZenVerbCommand& Command, uint32 SponsorPid, const FString& ServerLabel)
{
	Command.Option(TEXTVIEW("--owner-pid"), SponsorPid);

	const FZenVerbOutcome Outcome = RunZenVerbForExitCode(GetInTreeUtilityPath(), Command);
	if (!Outcome.Succeeded())
	{
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"Failed to attach process %u as a sponsor of %ls (zen exit %d). %ls",
				SponsorPid,
				*ServerLabel,
				Outcome.ReturnCode,
				Outcome.ConsoleOutput.IsEmpty() ? TEXT("") : *Outcome.ConsoleOutput);
	}
	return Outcome.Succeeded();
}

// zen attach -p uses the desired port, not the effective bound port.
static bool
AttachSponsorToPort(uint16 Port, uint32 SponsorPid)
{
	FZenVerbCommand Command(TEXTVIEW("attach"), EZenCrashHandler::Enabled);
	Command.Option(TEXTVIEW("-p"), int32(Port));
	return AttachSponsor(Command, SponsorPid, FString::Printf(TEXT("the zenserver on port %u"), Port));
}

static bool
AttachSponsorToDataDir(const FString& DataPath, uint32 SponsorPid)
{
	FZenVerbCommand Command(TEXTVIEW("attach"), EZenCrashHandler::Enabled);
	Command.PathOption(TEXTVIEW("--data-dir"), DataPath);
	return AttachSponsor(Command, SponsorPid, FString::Printf(TEXT("the zenserver holding '%s'"), *DataPath));
}

bool
TryGetLocalServiceProcessId(const TCHAR* DataPath, uint32& OutPid)
{
	const FLocalServiceStatus Status = QueryLocalServiceStatus(DataPath);
	if (Status.Pid == 0)
	{
		return false;
	}
	OutPid = Status.Pid;
	return true;
}

// Normalize textual directory keys; filesystem aliases remain distinct.
static FString NormalizeDataPathKey(const TCHAR* DataPath)
{
	FString Key = FPaths::ConvertRelativePathToFull(DataPath);
	FPaths::NormalizeDirectoryName(Key);
	// NormalizeDirectoryName deliberately keeps a doubled trailing separator.
	while (Key.Len() > 1 && Key[Key.Len() - 1] == TEXT('/'))
	{
		Key.LeftChopInline(1);
	}
#if PLATFORM_WINDOWS || PLATFORM_MAC
	// Fold case on default case-insensitive platforms; case-sensitive volumes there still share folded keys.
	Key.ToLowerInline();
#endif
	return Key;
}

static FString GetExplicitStopMarkerPath(const TCHAR* DataPath)
{
	const uint32 DataPathHash = FCrc::StrCrc32(*NormalizeDataPathKey(DataPath));
	return FPaths::SetExtension(GetServiceCopyInstallPath(), FString::Printf(TEXT(".%08x.stopped"), DataPathHash));
}

static bool
MarkLocalServiceExplicitlyStopped(const TCHAR* DataPath)
{
	const FString MarkerPath = GetExplicitStopMarkerPath(DataPath);
	const FString Reason = FString::Printf(TEXT("'%s' stopped explicitly by %s at %s"), DataPath, FPlatformProcess::ExecutableName(), *FDateTime::Now().ToString());
	if (!FFileHelper::SaveStringToFile(Reason, *MarkerPath))
	{
		// Failed marker creation leaves soft recovery able to undo the user's stop.
		UE_LOGF(LogZenServiceInstance, Display, "Could not record the explicit stop at '%ls'; opportunistic auto-recovery may restart the server", *MarkerPath);
		return false;
	}
	UE_LOGF(LogZenServiceInstance, Display, "Recorded an explicit stop ('%ls'); opportunistic auto-recovery is disabled until the next deliberate launch", *MarkerPath);
	return true;
}

bool
WasLocalServiceExplicitlyStopped(const TCHAR* DataPath)
{
	return IFileManager::Get().FileExists(*GetExplicitStopMarkerPath(DataPath));
}

static void ClearExplicitStopMarker(const TCHAR* DataPath)
{
	const FString MarkerPath = GetExplicitStopMarkerPath(DataPath);
	if (!IFileManager::Get().Delete(*MarkerPath, /*RequireExists*/ false, /*EvenReadOnly*/ false, /*Quiet*/ true)
		&& IFileManager::Get().FileExists(*MarkerPath))
	{
		// A stale marker would suppress recovery after deliberate launch.
		UE_LOGF(LogZenServiceInstance, Display, "Could not clear the explicit-stop marker at '%ls'; opportunistic auto-recovery stays disabled", *MarkerPath);
	}
}

enum class EZenUpWait
{
	// Slate dialogs and extension prompts require the game thread.
	Interactive,

	// Exit 42 leaves a live holder for another readiness slice.
	Bounded
};
// A readiness timeout leaves the holder alive; another slice attaches to the same starting server.
static FZenUpResult
RunZenUp(const FZenLocalServiceRunContext& Context, EZenUpWait WaitPolicy, bool* bOutLeftRunningUnready = nullptr)
{
	if (bOutLeftRunningUnready != nullptr)
	{
		*bOutLeftRunningUnready = false;
	}
	checkf(WaitPolicy != EZenUpWait::Interactive || IsInGameThread(),
		TEXT("The interactive zen up wait prompts through Slate and belongs on the game thread"));
	// Reaching this launch attempt supersedes an explicit stop, including on initialization retries.
	ClearExplicitStopMarker(*Context.GetDataPath());
	// zen accepts one owner PID; preserve an existing owner and attach this process separately.
	FString	   PassthroughArgs		 = Context.GetCommandlineArguments();
	const bool bArgsCarryOwnerPid	 = (TEXT(" ") + PassthroughArgs + TEXT(" ")).Contains(TEXT(" --owner-pid "));
	const bool bTieThisProcess		 = Context.GetLimitProcessLifetime();
	if (bTieThisProcess && !bArgsCarryOwnerPid)
	{
		PassthroughArgs.Appendf(TEXT(" --owner-pid %u"), FPlatformProcess::GetCurrentProcessId());
	}
#if PLATFORM_MAC || PLATFORM_UNIX
	PassthroughArgs.Append(TEXT(" --detach"));
#endif

	const FString ServerBaseDir = FPaths::GetPath(Context.GetExecutable());

	// Keep the first slice short so a slow launch can display progress promptly.
	const bool		 bInteractive		  = WaitPolicy == EZenUpWait::Interactive;
	constexpr double SliceSeconds		  = 30.0;
	constexpr double WaitExtensionSeconds = 300.0;
	double			 SliceLengthSeconds	  = bInteractive ? 10.0 : SliceSeconds;
	double			 WaitDeadlineSeconds  = 120.0;
	double			 NextPromptSeconds	  = 20.0;
	bool			 bLaunchIsSlow		  = false;

	TOptional<FScopedSlowTask> WaitForZenReadySlowTask;
	if (bInteractive)
	{
		WaitForZenReadySlowTask.Emplace(0.0f, NSLOCTEXT("Zen", "Zen_WaitingForReady", "Waiting for ZenServer to be ready"));
	}
	const uint64 WaitStartTime = FPlatformTime::Cycles64();

	FZenUpResult Up;
	for (;;)
	{
		FZenVerbCommand Command(TEXTVIEW("up"), EZenCrashHandler::Enabled);
		Command.KeepWaitingAtEngineExit();
		Command.Option(TEXTVIEW("--ready-timeout"), *FString::Printf(TEXT("%ds"), int32(SliceLengthSeconds)));
		Command.PathOption(TEXTVIEW("--base-dir"), ServerBaseDir);
		if (Context.GetShowConsole())
		{
			Command.Flag(TEXTVIEW("--show-console"));
		}
		Command.Passthrough(PassthroughArgs);
		// Outlast zen's wait so aborting the CLI does not orphan an unreported server.
		Command.SetBudgetSeconds(SliceLengthSeconds + 15.0);
		if (!Context.GetWorkingDirectory().IsEmpty())
		{
			// The server needs its install directory, not the CLI's inherited working directory.
			Command.PathOption(TEXTVIEW("--working-dir"), Context.GetWorkingDirectory());
		}

		const FZenVerbOutcome Outcome	 = RunZenVerbForResult(GetInTreeUtilityPath(), Command);
		const bool			  bHasResult = Outcome.HasResult() && !Private::bDiscardNextZenUpResultForTesting.exchange(false);
		Up								 = bHasResult ? ParseZenUpResult(Outcome.Result) : FZenUpResult();

		if (Outcome.Succeeded() && !bHasResult)
		{
			// Exit 0 promises readiness; recover a missing report through the directory holder.
			const FLocalServiceStatus Status = QueryLocalServiceStatus(*Context.GetDataPath());
			if (Status.bReady)
			{
				Up.Outcome = TEXT("started");
				Up.Port	   = Status.Port;
				Up.Pid	   = Status.Pid;
			}
			else if (Status.bQueryFailed)
			{
				// Status uses the same result-file path mechanism and may fail for the same reason. Exit 0
				// says a server may be running; recording the context keeps a later launch from stopping it.
				UE_LOGF(LogZenServiceInstance,
						Warning,
						"zen up reported success for '%ls', but neither its result nor a status query could be read; recording the launch as unconfirmed",
						*Context.GetDataPath());
				if (bOutLeftRunningUnready != nullptr)
				{
					*bOutLeftRunningUnready = true;
				}
			}
			else
			{
				Up.Outcome = TEXT("starting");
				if (bOutLeftRunningUnready != nullptr)
				{
					*bOutLeftRunningUnready = true;
				}
			}
		}

		if (Outcome.Succeeded())
		{
			if (bTieThisProcess)
			{
				if (bArgsCarryOwnerPid)
				{
					// The explicit owner occupies zen's single owner slot; attach this process separately.
					FZenVerbCommand AttachCommand(TEXTVIEW("attach"), EZenCrashHandler::Enabled);
					AttachCommand.PathOption(TEXTVIEW("--data-dir"), Context.GetDataPath());
					AttachCommand.Option(TEXTVIEW("--owner-pid"), FPlatformProcess::GetCurrentProcessId());
					const FZenVerbOutcome AttachOutcome = RunZenVerbForExitCode(GetInTreeUtilityPath(), AttachCommand);
					if (!AttachOutcome.Succeeded())
					{
						UE_LOGF(LogZenServiceInstance,
								Warning,
								"Failed to attach as a sponsor of the zenserver holding '%ls' (zen exit %d); it may outlive this process",
								*Context.GetDataPath(),
								AttachOutcome.ReturnCode);
					}
				}
				else if (bHasResult && !Up.bSponsored)
				{
					// A reconstructed result cannot confirm sponsorship.
					UE_LOGF(LogZenServiceInstance,
							Warning,
							"The zenserver on port %u did not register this process as a sponsor yet; it may outlive it",
							Up.Port);
				}
			}
#if WITH_LOW_LEVEL_TESTS
			if (ZenUpResultFilterForTesting)
			{
				ZenUpResultFilterForTesting(Up);
			}
#endif
			return Up;
		}

		if (!Outcome.IsInTransition())
		{
			// Aborting zen can leave its server alive; retain a starting context for a later attach.
			// Failed launch or missing exit status does not prove a server exists.
			if (Outcome.bAbandoned && bOutLeftRunningUnready != nullptr)
			{
				*bOutLeftRunningUnready = true;
			}
			// Prefer the protocol's retryable flag; derive from exit code only without a result.
			Up.bRetryable = bHasResult ? Up.bRetryable : IsZenContentionExitCode(Outcome.ReturnCode);
			UE_LOGF(LogZenServiceInstance,
					Warning,
					"Failed to launch Unreal Zen Storage Server '%ls' (zen exit %d%ls)%ls. Check the ZenServer log in '%ls'%ls",
					*Context.GetExecutable(),
					Outcome.ReturnCode,
					Up.ExitReason.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(": %ls"), *Up.ExitReason),
					Up.bRetryable ? TEXT(", which another launch may resolve") : TEXT(""),
					*FPaths::Combine(Context.GetDataPath(), TEXT("logs")),
					// Before a server exists, CLI output may be the only failure diagnosis.
					Outcome.ConsoleOutput.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(". zen output: %ls"), *Outcome.ConsoleOutput));
			return Up;
		}

		// Exit 42 proves a live holder; readiness timeout does not authorize termination.
		if (!bInteractive)
		{
			break;
		}
		SliceLengthSeconds		  = SliceSeconds;
		const double WaitDuration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - WaitStartTime);

		if (!bLaunchIsSlow)
		{
			// Before dialogs are available, this still refreshes splash-screen progress.
			WaitForZenReadySlowTask->MakeDialog(true, false);
			UE_LOGF(LogZenServiceInstance, Display, "Waiting for ZenServer to be ready...");
			bLaunchIsSlow = true;
		}
#if !IS_PROGRAM
		else if (!(FApp::IsUnattended() || IsRunningCommandlet() || UE::IsRunningUnattendedScript()) && WaitDuration > NextPromptSeconds)
		{
			FText ZenLongWaitPromptTitle = NSLOCTEXT("Zen", "Zen_LongWaitPromptTitle", "Wait for ZenServer?");
			FText ZenLongWaitPromptText = NSLOCTEXT("Zen", "Zen_LongWaitPromptText", "Unreal Zen Storage Server is taking a long time to launch. It may be performing maintenance. Keep waiting?");
			if (FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *ZenLongWaitPromptText.ToString(), *ZenLongWaitPromptTitle.ToString()) == EAppReturnType::No)
			{
				break;
			}
			// Extend from the answer because the prompt itself may outlast the deadline.
			const double AnsweredAt = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - WaitStartTime);
			NextPromptSeconds	= AnsweredAt + WaitExtensionSeconds;
			WaitDeadlineSeconds = AnsweredAt + WaitExtensionSeconds;
		}
#endif

		if (WaitForZenReadySlowTask->ShouldCancel())
		{
			break;
		}

		if (WaitDuration >= WaitDeadlineSeconds)
		{
			UE_LOGF(LogZenServiceInstance,
					Error,
					"Gave up waiting for Unreal Zen Storage Server '%ls' to become ready after %.0f seconds. Check the ZenServer log in '%ls'",
					*Context.GetExecutable(),
					FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - WaitStartTime),
					*FPaths::Combine(Context.GetDataPath(), TEXT("logs")));
			break;
		}
	}
	// Giving up the wait does not authorize destroying a live holder.
	if (bOutLeftRunningUnready != nullptr)
	{
		*bOutLeftRunningUnready = true;
	}
	UE_LOGF(LogZenServiceInstance,
			Warning,
			"Leaving Unreal Zen Storage Server '%ls' running: it holds the lock on '%ls', so it is alive and may still be starting up",
			*Context.GetExecutable(),
			*Context.GetDataPath());
	return Up;
}

#if WITH_LOW_LEVEL_TESTS
static TFunction<void(FZenUpResult&)> ServiceUpResultFilterForTesting;
static TFunction<FZenUpResult(const FZenVerbCommand&)> ServiceUpInvocationForTesting;
static double ServiceUpWaitSecondsForTesting = 70.0;
static double ServiceUpCycleSecondsForTesting = 5.0;

void SetServiceUpInvocationForTesting(TFunction<FZenUpResult(const FZenVerbCommand&)> Invocation,
	double WaitSeconds, double CycleSeconds)
{
	ServiceUpInvocationForTesting = MoveTemp(Invocation);
	ServiceUpWaitSecondsForTesting = WaitSeconds;
	ServiceUpCycleSecondsForTesting = CycleSeconds;
}

void
SetServiceUpResultFilterForTesting(TFunction<void(FZenUpResult&)> Filter)
{
	ServiceUpResultFilterForTesting = MoveTemp(Filter);
}

static TFunction<EZenPortQuery(uint16, FZenInstance&)> ServicePortQueryForTesting;

void SetServicePortQueryForTesting(TFunction<EZenPortQuery(uint16, FZenInstance&)> Query)
{
	ServicePortQueryForTesting = MoveTemp(Query);
}
#endif

// A server serving another directory on the registered port keeps the registration from binding, whatever
// the service manager reports meanwhile; a holder reporting no directory proves nothing either way.
static TOptional<FZenInstance> FindOtherDirectoryOnServicePort(const FZenUpResult& Up, const FString& ServiceDataPath)
{
	if (!Up.Service || !Up.Service->bInstalled || Up.Service->Port == 0)
	{
		return {};
	}
	FZenInstance  Holder;
	EZenPortQuery Query;
#if WITH_LOW_LEVEL_TESTS
	if (ServicePortQueryForTesting)
	{
		Query = ServicePortQueryForTesting(Up.Service->Port, Holder);
	}
	else
#endif
	{
		Query = TryGetLocalServiceOnPort(Up.Service->Port, Holder);
	}
	if (Query != EZenPortQuery::Found || Holder.DataPath.IsEmpty()
		|| NormalizeDataPathKey(*Holder.DataPath) == NormalizeDataPathKey(*ServiceDataPath))
	{
		return {};
	}
	return Holder;
}
// A launcher killed at its budget may leave a start or an elevated helper running: no mutation may
// follow. Exit 42 without a result is still a start under way.
FZenUpResult
InterpretZenUpServiceOutcome(const FZenVerbOutcome& Outcome)
{
	FZenUpResult Up = Outcome.HasResult() ? ParseZenUpResult(Outcome.Result) : FZenUpResult();
	Up.bWaitAbandoned = Outcome.bAbandoned;
	if (!Outcome.HasResult() && Outcome.IsInTransition())
	{
		Up.Outcome = TEXT("starting");
	}
	return Up;
}

// Poll readiness without reinstalling or repeating elevation. Cancellation takes effect between CLI calls.
static FZenUpResult
RunZenUpService(const FString& DataPath, uint16 Port, bool bAllowElevation, TFunctionRef<bool()> ShouldAbandon)
{
	constexpr int32	 ReadyTimeoutSeconds = 10;
	constexpr double StartingPollSeconds = 60.0;
	// Allow time for the elevation prompt before aborting zen.
	constexpr double ElevationPromptSeconds = 300.0;

	bool bFirstSlice = true;

	TOptional<FScopedSlowTask> WaitForReadySlowTask;
	const double			   StartSeconds = FPlatformTime::Seconds();
	double WaitSeconds = ReadyTimeoutSeconds + StartingPollSeconds;
	double CycleSeconds = 5.0;
#if WITH_LOW_LEVEL_TESTS
	WaitSeconds = ServiceUpWaitSecondsForTesting;
	CycleSeconds = ServiceUpCycleSecondsForTesting;
#endif
	TOptional<FZenServiceStatusResult> StartedRegistration;
	FZenUpResult			   Up;
	auto Finish = [&Up, &StartedRegistration]()
	{
		Up.bServiceStarted = StartedRegistration && Up.Service && Up.Service->bInstalled
			&& !StartedRegistration->Executable.IsEmpty() && !Up.Service->Executable.IsEmpty()
			&& FPaths::IsSamePath(StartedRegistration->Executable, Up.Service->Executable)
			&& IsSameServiceCommandLine(StartedRegistration->CommandLine, Up.Service->CommandLine);
		return Up;
	};
	for (;;)
	{
		if (IsEngineExitRequested() || ShouldAbandon() || (WaitForReadySlowTask && WaitForReadySlowTask->ShouldCancel()))
		{
			Up.bWaitAbandoned = true;
			return Finish();
		}
		if (!Up.Outcome.IsEmpty() && FPlatformTime::Seconds() - StartSeconds >= WaitSeconds)
		{
			return Finish();
		}
		FZenVerbCommand Command(TEXTVIEW("up"), EZenCrashHandler::Disabled);
		Command.KeepWaitingAtEngineExit();
		Command.Flag(TEXTVIEW("--service"));
		if (bFirstSlice && bAllowElevation)
		{
			Command.Flag(TEXTVIEW("--allow-elevation"));
		}
		Command.Option(TEXTVIEW("--ready-timeout"), TEXT("10s"));
		Command.PassthroughPathOption(TEXTVIEW("--data-dir"), DataPath);
		if (Port != 0)
		{
			Command.Passthrough(*FString::Printf(TEXT("--port %u"), Port));
		}
		Command.SetBudgetSeconds(ReadyTimeoutSeconds + (bFirstSlice && bAllowElevation ? ElevationPromptSeconds : 15.0));
		bFirstSlice = false;
		const double SliceStartSeconds = FPlatformTime::Seconds();
#if WITH_LOW_LEVEL_TESTS
		if (ServiceUpInvocationForTesting)
		{
			Up = ServiceUpInvocationForTesting(Command);
		}
		else
#endif
		{
			Up = InterpretZenUpServiceOutcome(RunZenVerbForResult(GetInTreeUtilityPath(), Command));
		}
		if (Up.bServiceStarted && Up.Service && Up.Service->bInstalled)
		{
			StartedRegistration = Up.Service;
		}
		const double Waited			  = FPlatformTime::Seconds() - StartSeconds;
		// Only a service that is not up pays for the port query.
		if (!Up.IsUp())
		{
			Up.ServicePortHolder = FindOtherDirectoryOnServicePort(Up, DataPath);
			if (Up.ServicePortHolder)
			{
				UE_LOGF(LogZenServiceInstance,
						Display,
						"The zen system service cannot bind port %u: the zenserver serving '%ls' (pid %u) holds it",
						Up.Service->Port,
						*Up.ServicePortHolder->DataPath,
						Up.ServicePortHolder->Pid);
				return Finish();
			}
		}
		if (!Up.IsStarting() || Waited >= WaitSeconds)
		{
			return Finish();
		}
		UE_LOGF(LogZenServiceInstance, Display, "Waiting for the zen system service to become ready, waited %.1lf seconds", Waited);

		if (IsInGameThread())
		{
			if (!WaitForReadySlowTask)
			{
				WaitForReadySlowTask.Emplace(0.0f, NSLOCTEXT("Zen", "Zen_WaitingForReady", "Waiting for ZenServer to be ready"));
				WaitForReadySlowTask->MakeDialog(true, false);
			}
			if (WaitForReadySlowTask->ShouldCancel())
			{
				Up.bWaitAbandoned = true;
				return Finish();
			}
		}
		while (FPlatformTime::Seconds() < FMath::Min(SliceStartSeconds + CycleSeconds, StartSeconds + WaitSeconds))
		{
			if (IsEngineExitRequested() || ShouldAbandon() || (WaitForReadySlowTask && WaitForReadySlowTask->ShouldCancel()))
			{
				Up.bWaitAbandoned = true;
				return Finish();
			}
			FPlatformProcess::Sleep(0.01f);
		}
	}
}

#if WITH_LOW_LEVEL_TESTS
FZenUpResult RunZenUpServiceForTesting(bool bAllowElevation, TFunctionRef<bool()> ShouldAbandon)
{
	return RunZenUpService(TEXT("ZenServiceWaitTest"), 0, bAllowElevation, ShouldAbandon);
}
#endif

// Port reuse can return another directory's server; only AutoLaunch decides whether to evict it.
EZenIdentityVerdict InterpretZenDataDirIdentity(const FLocalServiceStatus& Holder, uint16 EndpointPort)
{
	if (Holder.bQueryFailed || Holder.bLockUnreadable || Holder.bStarting)
	{
		return EZenIdentityVerdict::Unverified;
	}
	if (!Holder.bDataDirInUse)
	{
		return EZenIdentityVerdict::Different;
	}
	if (!Holder.bReady || Holder.Pid == 0 || Holder.Port == 0)
	{
		return EZenIdentityVerdict::Unverified;
	}
	return Holder.Port == EndpointPort ? EZenIdentityVerdict::Same : EZenIdentityVerdict::Different;
}

static EZenIdentityVerdict ConfirmSameDataDir(const FString& Served, const FString& Expected, const FZenServiceEndpoint& Endpoint)
{
	if (Served.IsEmpty())
	{
		return EZenIdentityVerdict::Different;
	}
	if (FPaths::IsSamePath(Served, Expected))
	{
		return EZenIdentityVerdict::Same;
	}
	if (!IsLocalHost(FString(Endpoint.GetHostName())))
	{
		return EZenIdentityVerdict::Different;
	}
	const FLocalServiceStatus Holder = QueryLocalServiceStatus(*Expected);
	return InterpretZenDataDirIdentity(Holder, Endpoint.GetPort());
}

static bool IsReuseOfAnotherDataDir(const FZenUpResult& Up, const FZenLocalServiceRunContext& Context)
{
	if (!Up.WasReused() || (Up.bHasDataPath
		&& ConfirmSameDataDir(Up.DataPath, Context.GetDataPath(), FZenServiceEndpoint(TEXTVIEW("localhost"), Up.Port)) == EZenIdentityVerdict::Same))
	{
		return false;
	}
	UE_LOGF(LogZenServiceInstance,
			Display,
			"Could not verify the reused zenserver on port %u (reported %ls) for '%ls'; not using it",
			Up.Port,
			Up.bHasDataPath ? *FString::Printf(TEXT("'%ls'"), *Up.DataPath) : TEXT("an unidentified data directory"),
			*Context.GetDataPath());
	return true;
}

#if WITH_LOW_LEVEL_TESTS
static TOptional<double> LifecycleLockBudgetForTesting;

void SetLifecycleLockBudgetForTesting(TOptional<double> BudgetSeconds)
{
	LifecycleLockBudgetForTesting = BudgetSeconds;
}
#endif

// P -> L -> I prevents preparation, launches and installs from undoing each other's changes.
// Explicit Stop records intent before stopping to suppress soft recovery; launch attempts and hard recovery can clear it.
// AutoLaunch settles migration under L before publishing its endpoint. If migration stopped a service,
// any preceding launch result is discarded and the launch redone.
static TUniquePtr<FSystemWideCriticalSection> AcquireLifecycleLock(const TCHAR* Name, double BudgetSeconds,
	TFunctionRef<bool()> ShouldAbandon, ELifecycleLockOutcome* OutOutcome = nullptr,
	TFunctionRef<bool()> ShouldExit = []() { return IsEngineExitRequested(); })
{
#if WITH_LOW_LEVEL_TESTS
	BudgetSeconds = LifecycleLockBudgetForTesting.Get(BudgetSeconds);
#endif
	IFileManager::Get().MakeDirectory(FPlatformProcess::ApplicationSettingsDir(), true);
	const double StartSeconds = FPlatformTime::Seconds();
	const double DeadlineSeconds = StartSeconds + BudgetSeconds;
	TOptional<FScopedSlowTask> SlowTask;
	auto Finish = [OutOutcome, Name, StartSeconds](ELifecycleLockOutcome Outcome, TUniquePtr<FSystemWideCriticalSection> Lock = nullptr)
	{
		if (OutOutcome)
		{
			*OutOutcome = Outcome;
		}
		if (Outcome == ELifecycleLockOutcome::WaitExpired)
		{
			UE_LOGF(LogZenServiceInstance, Display,
				"Could not acquire %ls after %.1f seconds; the operation was not performed. The lock API cannot distinguish contention from an acquisition error",
				Name, FPlatformTime::Seconds() - StartSeconds);
		}
		else if (Outcome != ELifecycleLockOutcome::Acquired)
		{
			const TCHAR* Reason = Outcome == ELifecycleLockOutcome::EngineExit ? TEXT("engine exit requested")
				: Outcome == ELifecycleLockOutcome::CallerGaveUp ? TEXT("caller gave up") : TEXT("user cancelled");
			UE_LOGF(LogZenServiceInstance, Display, "Stopped waiting for %ls after %.1f seconds: %ls",
				Name, FPlatformTime::Seconds() - StartSeconds, Reason);
		}
		return Lock;
	};
	for (;;)
	{
		const double AttemptStartSeconds = FPlatformTime::Seconds();
		// Windows skips acquisition of an existing mutex when the timeout is exactly zero.
		const double SliceSeconds = FMath::Clamp(DeadlineSeconds - AttemptStartSeconds, 0.001, 1.0);
		TUniquePtr<FSystemWideCriticalSection> Lock = MakeUnique<FSystemWideCriticalSection>(Name, FTimespan::FromSeconds(SliceSeconds));
		if (SlowTask && SlowTask->ShouldCancel())
		{
			return Finish(ELifecycleLockOutcome::UserCancelled);
		}
		// A shutdown Stop must still take a free lock before considering its unlocked escape.
		if (Lock->IsValid())
		{
			return Finish(ELifecycleLockOutcome::Acquired, MoveTemp(Lock));
		}
		if (ShouldExit())
		{
			return Finish(ELifecycleLockOutcome::EngineExit);
		}
		if (ShouldAbandon())
		{
			return Finish(ELifecycleLockOutcome::CallerGaveUp);
		}
		if (FPlatformTime::Seconds() >= DeadlineSeconds)
		{
			return Finish(ELifecycleLockOutcome::WaitExpired);
		}
		if (IsInGameThread() && !FApp::IsUnattended() && !SlowTask)
		{
			SlowTask.Emplace(0.0f, NSLOCTEXT("Zen", "Zen_WaitingForLock", "Waiting for another Zen operation"));
			SlowTask->MakeDialog(true, false);
		}
		while (FPlatformTime::Seconds() < FMath::Min(AttemptStartSeconds + 0.5, DeadlineSeconds))
		{
			if (ShouldExit())
			{
				return Finish(ELifecycleLockOutcome::EngineExit);
			}
			if (ShouldAbandon())
			{
				return Finish(ELifecycleLockOutcome::CallerGaveUp);
			}
			if (SlowTask && SlowTask->ShouldCancel())
			{
				return Finish(ELifecycleLockOutcome::UserCancelled);
			}
			FPlatformProcess::Sleep(0.01f);
		}
	}
}

#if WITH_LOW_LEVEL_TESTS
ELifecycleLockOutcome AcquireLifecycleLockForTesting(const TCHAR* Name, double BudgetSeconds,
	TFunctionRef<bool()> ShouldExit, TFunctionRef<bool()> ShouldAbandon)
{
	ELifecycleLockOutcome Outcome;
	const auto Lock = AcquireLifecycleLock(Name, BudgetSeconds, ShouldAbandon, &Outcome, ShouldExit);
	return Outcome;
}
#endif

bool
EnsureLocalServiceRunning(const FZenLocalServiceRunContext& Context, uint16& OutPort)
{
	return EnsureLocalServiceRunning(Context, OutPort, []() { return false; });
}

bool
EnsureLocalServiceRunning(const FZenLocalServiceRunContext& Context, uint16& OutPort, TFunctionRef<bool()> ShouldAbandon)
{
	constexpr double WaitDeadlineSeconds = 120.0;
	const double	 DeadlineSeconds	 = FPlatformTime::Seconds() + WaitDeadlineSeconds;
	// Pace immediate results so lost-result recovery cannot spawn CLI processes continuously.
	constexpr double MinimumSliceSeconds = 5.0;
	if (Context.IsSystemService())
	{
		TUniquePtr<FSystemWideCriticalSection> LaunchLock = AcquireLifecycleLock(TEXT("ZenServerLaunch"), 30.0, ShouldAbandon);
		if (!LaunchLock || IsEngineExitRequested() || ShouldAbandon())
		{
			return false;
		}
		ClearExplicitStopMarker(*Context.GetDataPath());
		const FZenUpResult Up = RunZenUpService(Context.GetDataPath(), 0, /*bAllowElevation*/ true, ShouldAbandon);
		if (!Up.IsUp() || Up.bWaitAbandoned || Up.Port == 0 || IsEngineExitRequested() || ShouldAbandon())
		{
			return false;
		}
		OutPort = Up.Port;
		return true;
	}
	bool bFirstAttempt = true;
	for (;;)
	{
		if (FPlatformTime::Seconds() >= DeadlineSeconds)
		{
			return false;
		}
		const double SliceStartSeconds	 = FPlatformTime::Seconds();
		bool		 bLeftRunningUnready = false;
		FZenUpResult Up;
		bool		 bStopUncleared = false;
		{
			// Release the launch lock before throttling readiness retries.
			TUniquePtr<FSystemWideCriticalSection> LaunchLock = AcquireLifecycleLock(TEXT("ZenServerLaunch"),
				FMath::Min(30.0, DeadlineSeconds - FPlatformTime::Seconds()), ShouldAbandon);
			if (!LaunchLock || IsEngineExitRequested() || ShouldAbandon())
			{
				return false;
			}
			// The first attempt is the deliberate launch that clears a stop; a stop recorded between
			// attempts is newer than this request and stands.
			if (!bFirstAttempt && WasLocalServiceExplicitlyStopped(*Context.GetDataPath()))
			{
				return false;
			}
			Up = RunZenUp(Context, EZenUpWait::Bounded, &bLeftRunningUnready);
			// Stops take this lock, so a marker still present is the one the launch could not clear.
			bStopUncleared = bFirstAttempt && WasLocalServiceExplicitlyStopped(*Context.GetDataPath());
			bFirstAttempt = false;
		}
		if (Up.IsUp() && Up.Port != 0)
		{
			// A caller abandoning its result does not authorize stopping the server.
			if (IsReuseOfAnotherDataDir(Up, Context) || IsEngineExitRequested() || ShouldAbandon())
			{
				return false;
			}
			OutPort = Up.Port;
			return true;
		}
		// An uncleared marker cannot be told apart from a stop recorded between attempts, so none follows.
		if (bStopUncleared)
		{
			UE_LOGF(LogZenServiceInstance, Display, "Not retrying the launch for '%ls': its explicit-stop marker could not be cleared", *Context.GetDataPath());
			return false;
		}
		if ((!Up.IsStarting() && !bLeftRunningUnready && !Up.bRetryable) || FPlatformTime::Seconds() >= DeadlineSeconds)
		{
			return false;
		}
		// Retrying abandonment would keep a draining worker alive by respawning zen.
		if (IsEngineExitRequested() || ShouldAbandon())
		{
			return false;
		}
		// Short sleeps keep exit and caller cancellation responsive.
		while (FPlatformTime::Seconds() - SliceStartSeconds < MinimumSliceSeconds)
		{
			FPlatformProcess::Sleep(0.1f);
			if (IsEngineExitRequested() || ShouldAbandon())
			{
				return false;
			}
		}
	}
}

bool
StartLocalService(const FZenLocalServiceRunContext& Context)
{
	return StartLocalService(Context, []() { return false; });
}

bool
StartLocalService(const FZenLocalServiceRunContext& Context, TFunctionRef<bool()> ShouldAbandon)
{
	// Worker tasks cannot display the interactive Slate wait.
	const EZenUpWait WaitPolicy = IsInGameThread() ? EZenUpWait::Interactive : EZenUpWait::Bounded;
	TUniquePtr<FSystemWideCriticalSection> LaunchLock = AcquireLifecycleLock(TEXT("ZenServerLaunch"), 30.0, ShouldAbandon);
	if (!LaunchLock)
	{
		return false;
	}
	if (IsEngineExitRequested() || ShouldAbandon())
	{
		UE_LOGF(LogZenServiceInstance, Display, "Not starting the server for '%ls': engine exit requested or the caller gave up", *Context.GetDataPath());
		return false;
	}
	if (Context.IsSystemService())
	{
		ClearExplicitStopMarker(*Context.GetDataPath());
		const FZenUpResult Up = RunZenUpService(Context.GetDataPath(), 0, /*bAllowElevation*/ true, ShouldAbandon);
		return Up.IsUp() && !Up.bWaitAbandoned && !IsEngineExitRequested() && !ShouldAbandon();
	}
	const FZenUpResult Up = RunZenUp(Context, WaitPolicy);
	return Up.IsUp() && !IsReuseOfAnotherDataDir(Up, Context) && !IsEngineExitRequested() && !ShouldAbandon();
}

bool
StopLocalService(const TCHAR* DataPath)
{
	// zen down succeeds on a free directory, so no preflight query is needed.
	return ShutDownZenServerProcessLockingDataDir(DataPath);
}

bool
StopLocalServiceExplicitly(const TCHAR* DataPath, const std::atomic<bool>* bAbandonWait)
{
	ELifecycleLockOutcome Outcome;
	TUniquePtr<FSystemWideCriticalSection> LaunchLock = AcquireLifecycleLock(TEXT("ZenServerLaunch"), 150.0,
		[bAbandonWait]() { return bAbandonWait != nullptr && bAbandonWait->load(); }, &Outcome);
	if (!LaunchLock)
	{
		if (Outcome != ELifecycleLockOutcome::EngineExit && Outcome != ELifecycleLockOutcome::CallerGaveUp)
		{
			UE_LOGF(LogZenServiceInstance, Display, "Explicit Stop was not performed for '%ls': the launch lock was not acquired", DataPath);
			return false;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Stopping '%ls' without the launch lock: %ls", DataPath,
			Outcome == ELifecycleLockOutcome::EngineExit ? TEXT("engine exit requested") : TEXT("module shutdown requested"));
	}
	// Persist intent before stopping; caller exit must not let another process's recovery undo it. The
	// stop runs either way; an unrecorded stop is reported as a failed one, since recovery may undo it.
	const bool bRecorded = MarkLocalServiceExplicitlyStopped(DataPath);
	return StopLocalService(DataPath) && bRecorded;
}

bool
StopLocalServiceAndDeleteData(const TCHAR* DataPath)
{
	// Hold the launch lock through rename to prevent deletion of a newly launched store.
	TUniquePtr<FSystemWideCriticalSection> LaunchLock = AcquireLifecycleLock(TEXT("ZenServerLaunch"), 150.0, []() { return false; });
	if (!LaunchLock)
	{
		UE_LOGF(LogZenServiceInstance, Display, "Delete was not performed for '%ls': the launch lock was not acquired", DataPath);
		return false;
	}

	// Occupancy only determines settle time; a free-directory stop already succeeds.
	const bool bWasInUse = IsLocalServiceDataDirInUse(DataPath);
	if (!StopLocalService(DataPath))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Not deleting '%ls': the server holding it could not be stopped", DataPath);
		return false;
	}
	// A populated wipe can take minutes; skip it during exit after stopping.
	if (IsEngineExitRequested())
	{
		UE_LOGF(LogZenServiceInstance, Display, "Not deleting '%ls': engine exit requested", DataPath);
		return false;
	}
	if (bWasInUse)
	{
		FPlatformProcess::Sleep(10.0f);
	}
	// Recheck after settling because external launchers may not honor this lock.
	if (!StopLocalService(DataPath))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Not deleting '%ls': a server took it during the settle and could not be stopped", DataPath);
		return false;
	}
	// Rename under the lock, delete outside it; never delete in place if rename fails. MoveFile is a
	// same-volume rename on every platform and moves directories; the aside path is a sibling.
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.DirectoryExists(DataPath))
	{
		return true;
	}
	FString AsidePath = DataPath;
	FPaths::NormalizeDirectoryName(AsidePath);
	// NormalizeDirectoryName keeps a doubled trailing separator, which would put the aside path inside the directory.
	while (AsidePath.Len() > 1 && AsidePath[AsidePath.Len() - 1] == TEXT('/'))
	{
		AsidePath.LeftChopInline(1);
	}
	AsidePath += TEXT(".deleting-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!PlatformFile.MoveFile(*AsidePath, DataPath))
	{
		UE_LOGF(LogZenServiceInstance, Display, "Not deleting '%ls': it could not be moved aside (still open, not permitted, or a mount point)", DataPath);
		return false;
	}
	LaunchLock.Reset();
	if (!PlatformFile.DeleteDirectoryRecursively(*AsidePath))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Could not fully delete '%ls' (moved aside from '%ls')", *AsidePath, DataPath);
		return false;
	}
	return true;
}

FString
GetLocalServiceInstallPath()
{
	if (FString Override = GetZenBinaryPathOverride(TEXT("zenserver"), /*bForInstalledPath*/ true); !Override.IsEmpty())
	{
		return Override;
	}

	if (FZenServiceLink Link = FZenServiceLink::Read(GetServiceLinkPath()); Link)
	{
		return Link.ServicePath;
	}
	else
	{
		return GetServiceCopyInstallPath();
	}
}

FString
GetLocalInstallUtilityPath()
{
	if (FString Override = GetZenBinaryPathOverride(TEXT("zen"), /*bForInstalledPath*/ true); !Override.IsEmpty())
	{
		return Override;
	}

	if (FZenServiceLink Link = FZenServiceLink::Read(GetServiceLinkPath()); Link)
	{
		return Link.UtilityPath;
	}
	else
	{
		return GetUtilityCopyInstallPath();
	}
}

FString
GetLocalServiceInstallVersion(bool bDetailed)
{
	// Version probes can spawn zen; cache asynchronously for widget callers, returning zero until the first result.
	check(IsInGameThread());
	static FZenVersion			MemoVersion;
	static TFuture<FZenVersion> PendingProbe;
	static double				LastProbeSeconds	 = 0.0;
	constexpr double			ProbeIntervalSeconds = 15.0;

	if (PendingProbe.IsValid() && PendingProbe.IsReady())
	{
		MemoVersion = PendingProbe.Get();
		PendingProbe.Reset();
	}
	const double NowSeconds = FPlatformTime::Seconds();
	if (!PendingProbe.IsValid() && (LastProbeSeconds == 0.0 || (NowSeconds - LastProbeSeconds) >= ProbeIntervalSeconds))
	{
		LastProbeSeconds = NowSeconds;
		PendingProbe	 = Async(EAsyncExecution::ThreadPool,
			[]() -> FZenVersion
			{
				IFileManager& FileManager = IFileManager::Get();
				if (FZenServiceLink Link = FZenServiceLink::Read(GetServiceLinkPath()); Link)
				{
					if (FileManager.FileExists(*Link.ServicePath))
					{
						return Link.Version;
					}
					return FZenVersion();
				}
				const FString ServicePath = GetServiceCopyInstallPath();
				if (!FileManager.FileExists(*ServicePath))
				{
					return FZenVersion();
				}
				return GetZenVersion(GetUtilityCopyInstallPath(), ServicePath, GetInstallVersionCachePath());
			});
	}
	return MemoVersion.ToString(bDetailed);
}

static bool GIsDefaultServicePresent = false;

FZenServiceInstance& GetDefaultServiceInstance()
{
	static FZenServiceInstance DefaultServiceInstance;
	GIsDefaultServicePresent = true;
	return DefaultServiceInstance;
}

bool IsDefaultServicePresent()
{
	return GIsDefaultServicePresent;
}

FScopeZenService::FScopeZenService()
	: FScopeZenService(FStringView())
{
}

FScopeZenService::FScopeZenService(FStringView InstanceURL)
{
	if (!InstanceURL.IsEmpty() && !InstanceURL.Equals(TEXT("<DefaultInstance>")))
	{
		UniqueNonDefaultInstance = MakeUnique<FZenServiceInstance>(InstanceURL);
		ServiceInstance = UniqueNonDefaultInstance.Get();
	}
	else
	{
		ServiceInstance = &GetDefaultServiceInstance();
	}
}

FScopeZenService::FScopeZenService(FServiceSettings&& InSettings)
{
	UniqueNonDefaultInstance = MakeUnique<FZenServiceInstance>(MoveTemp(InSettings));
	ServiceInstance = UniqueNonDefaultInstance.Get();
}

FScopeZenService::~FScopeZenService()
{}

FZenServiceInstance::FZenServiceInstance()
: FZenServiceInstance(FStringView())
{
}

FZenServiceInstance::FZenServiceInstance(FStringView InstanceURL)
{
	if (InstanceURL.IsEmpty())
	{
		Settings.ReadFromConfig();
		bool bIsDefaultSharedRunContext = true;
		if (Settings.IsSystemService())
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("UE-ZenSubprocessDataPath"), *Settings.SystemServiceSettings.DataPath);
			bIsDefaultSharedRunContext = Settings.SystemServiceSettings.bIsDefaultSharedRunContext;
		}
		else if (Settings.IsAutoLaunch())
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("UE-ZenSubprocessDataPath"), *Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().DataPath);
			bIsDefaultSharedRunContext = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().bIsDefaultSharedRunContext;
		}
		// Children inherit the data path above, so they also inherit not being the default shared run context.
		if (!bIsDefaultSharedRunContext)
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("UE-ZenSubprocessIsDefaultSharedRunContext"), TEXT("0"));
		}
	}
	else
	{
		Settings.ReadFromURL(InstanceURL);
	}

	Initialize();
}

FZenServiceInstance::FZenServiceInstance(FServiceSettings&& InSettings)
: Settings(MoveTemp(InSettings))
{
	Initialize();
}

FZenServiceInstance::~FZenServiceInstance()
{
}

FString FZenServiceInstance::GetPath() const
{
	// Service mode takes precedence over either variant's process/connect settings.
	if (Settings.IsSystemService())
	{
		return Settings.SystemServiceSettings.DataPath;
	}
	if (Settings.IsAutoLaunch())
	{
		return Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().DataPath;
	}
	return GetEndpoint().GetURL();
}

bool
FZenServiceInstance::IsServiceRunning()
{
	// An initializer that left the service starting has no usable endpoint.
	if (Settings.IsSystemService())
	{
		return bHasLaunchedSystemService;
	}
	return !Settings.IsAutoLaunch() || bHasLaunchedLocal || bHasLaunchedSystemService;
}

bool
FZenServiceInstance::IsServiceReady()
{
	return PingService(2, /*Silent*/ false);
}

EZenServiceHealth
FZenServiceInstance::GetServiceHealth() const
{
	const EZenIdentityVerdict Identity = HealthState->GetIdentityVerdict();
	if (Identity == EZenIdentityVerdict::Different || Identity == EZenIdentityVerdict::Unverified)
	{
		return EZenServiceHealth::Unresponsive;
	}
	const uint64 SuccessCycles = HealthState->LastSuccessCycles.load(std::memory_order_relaxed);
	const uint64 FailureCycles = HealthState->LastFailureCycles.load(std::memory_order_relaxed);
	if (SuccessCycles == 0 && FailureCycles == 0)
	{
		return EZenServiceHealth::Unknown;
	}
	return FailureCycles > SuccessCycles ? EZenServiceHealth::Unresponsive : EZenServiceHealth::Responsive;
}

static void NoteZenRequestOutcome(const TSharedRef<FZenServiceHealthState>& Health, bool bSuccess)
{
	(bSuccess ? Health->LastSuccessCycles : Health->LastFailureCycles).store(FPlatformTime::Cycles64(), std::memory_order_relaxed);
}

bool FZenServiceHealthState::PublishIdentity(uint64 Sequence, EZenIdentityVerdict Verdict)
{
	uint64 Previous = IdentitySnapshot.load(std::memory_order_relaxed);
	for (;;)
	{
		if ((Previous >> 3) >= Sequence)
		{
			return EZenIdentityVerdict(Previous & 3) == EZenIdentityVerdict::Same;
		}
		const bool bMismatch = Verdict == EZenIdentityVerdict::Different
			|| (Verdict == EZenIdentityVerdict::Unverified && (Previous & 4) != 0);
		const uint64 Next = (Sequence << 3) | uint64(Verdict) | (bMismatch ? 4ull : 0ull);
		if (IdentitySnapshot.compare_exchange_weak(Previous, Next, std::memory_order_relaxed))
		{
			return Verdict == EZenIdentityVerdict::Same;
		}
	}
}

bool FZenServiceHealthState::HandleIdentityTransportFailure(uint64 ReservedCycles)
{
	if (ReservedCycles != 0)
	{
		// An older failed probe must not release a newer probe's throttle reservation.
		LastIdentityProbeCycles.compare_exchange_strong(ReservedCycles, 0, std::memory_order_relaxed);
	}
	// A failed status request preserves the verdict: allow Unknown/Same, but not Different/Unverified.
	const EZenIdentityVerdict Verdict = GetIdentityVerdict();
	return Verdict == EZenIdentityVerdict::Unknown || Verdict == EZenIdentityVerdict::Same;
}

bool FZenServiceInstance::VerifyServedDataDir(const FZenServiceEndpoint& Endpoint, const FString& ExpectedDataDir,
	const TSharedRef<FZenServiceHealthState>& Health, bool bThrottled)
{
	if (ExpectedDataDir.IsEmpty())
	{
		return true;
	}
	const uint64 Now = FPlatformTime::Cycles64();
	if (bThrottled)
	{
		// Reuse the verdict for 30 seconds, including while a probe is in flight; only Same passes here.
		// Failed status requests release their reservation so a later call can retry.
		uint64 Last = Health->LastIdentityProbeCycles.load(std::memory_order_relaxed);
		for (;;)
		{
			if (Last != 0 && (Now <= Last || FPlatformTime::ToSeconds64(Now - Last) < 30.0))
			{
				return Health->GetIdentityVerdict() == EZenIdentityVerdict::Same;
			}
			if (Health->LastIdentityProbeCycles.compare_exchange_weak(Last, Now, std::memory_order_relaxed))
			{
				break;
			}
		}
	}
	const uint64 Sequence = Health->BeginIdentityProbe();
	Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);
	TArray64<uint8> Bytes;
	if (Request.PerformBlockingDownload(TEXTVIEW("/status/status"), &Bytes, Zen::EContentType::CbObject)
		!= Zen::FZenHttpRequest::Result::Success || Request.GetResponseCode() != 200 || Bytes.IsEmpty())
	{
		return Health->HandleIdentityTransportFailure(bThrottled ? Now : 0);
	}
	const FSharedBuffer Body = MakeSharedBufferFromArray(MoveTemp(Bytes));
	EZenIdentityVerdict Verdict;
	if (ValidateCompactBinary(Body, ECbValidateMode::Default) != ECbValidateError::None
		|| !FCbFieldView(Body.GetData()).IsObject())
	{
		Verdict = EZenIdentityVerdict::Different;
		UE_LOGFMT(LogZenServiceInstance, Warning, "The server at {Domain} returned an invalid zen status; treating it as unreachable", Endpoint.GetURL());
	}
	else
	{
		const FString Served = ZenResultString(FCbFieldView(Body.GetData()).AsObjectView()["dataDir"]);
		Verdict = ConfirmSameDataDir(Served, ExpectedDataDir, Endpoint);
		if (Verdict != EZenIdentityVerdict::Same)
		{
			UE_LOGFMT(LogZenServiceInstance, Display, "Could not validate zen at {Domain} for '{Expected}' (reported '{Served}')", Endpoint.GetURL(), ExpectedDataDir, Served);
		}
	}
	return Health->PublishIdentity(Sequence, Verdict);
}

bool
FZenServiceInstance::PingService(uint32_t AttemptCount, bool Silent, bool* bOutIdentityUnverified)
{
	if (bOutIdentityUnverified)
	{
		*bOutIdentityUnverified = false;
	}
	// Startup state wipes can delay readiness for minutes.
	const uint32 DefaultPingOperationTimeoutMS = 600000;
	uint32 Attempt = 0;
	while (IsServiceRunning())
	{
		Attempt++;

		Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultPingOperationTimeoutMS);
		Zen::FZenHttpRequest::Result Result = Request.PerformBlockingDownload(TEXTVIEW("health/ready"), nullptr, Zen::EContentType::Text);
		
		if (Result == Zen::FZenHttpRequest::Result::Success && Zen::IsSuccessCode(Request.GetResponseCode()))
		{
			// Readiness alone cannot detect another server reusing this port.
			if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, HealthState, /*bThrottled*/ false))
			{
				if (bOutIdentityUnverified)
				{
					*bOutIdentityUnverified = HealthState->GetIdentityVerdict() != EZenIdentityVerdict::Different;
				}
				return false;
			}
			if (!Silent)
			{
				UE_LOGFMT(LogZenServiceInstance, Display, "Unreal Zen Storage Server HTTP service at {Domain} status: {Response}.", Endpoint.GetURL(), Request.GetResponseAsString());
			}
			NoteZenRequestOutcome(HealthState, true);
			return true;
		}

		if (IsServiceRunningLocally())
		{
			if (Attempt == AttemptCount)
			{
				if (!Silent)
				{
					UE_LOGFMT(LogZenServiceInstance, Display, "Unable to reach Local Unreal Zen Storage Server HTTP service at {Domain}: {Result}", Endpoint.GetURL(), Request.GetDetailedResultString(Endpoint.GetURL()));
				}
				break;
			}
		}
		else
		{
			if (!Silent)
			{
				UE_LOGFMT(LogZenServiceInstance, Display, "Unable to reach Unreal Zen Storage Server HTTP service at {Domain}: {Result}", Endpoint.GetURL(), Request.GetDetailedResultString(Endpoint.GetURL()));
			}
			break;
		}
	}
	// Only a completed attempt is evidence; the loop can also exit without ever contacting anything.
	if (Attempt > 0)
	{
		NoteZenRequestOutcome(HealthState, false);
	}
	return false;
}

bool
FZenServiceInstance::TryRecovery(ERecoveryMode RecoveryMode)
{
	// Settings allow recovery after launch timeout; bHasLaunchedLocal would exclude it.
	// Process recovery must not replace an SCM-owned service, nor launch from an install
	// that initialization refused to use (which clears bIsRunningLocally).
	if (Settings.IsSystemService() || !Settings.IsAutoLaunch() || !bIsRunningLocally)
	{
		return false;
	}

	bool bIdentityUnverified = false;
	if (PingService(1, /*Silent*/ true, &bIdentityUnverified))
	{
		UE_LOGF(LogZenServiceInstance, Verbose, "Local ZenServer status: Healthy. Skipping recovery");
		return true;
	}

	if (bIdentityUnverified)
	{
		return false;
	}

	// Soft recovery must honor Stop; hard recovery serves callers that require Zen.
	if (RecoveryMode == ERecoveryMode::Soft && WasLocalServiceExplicitlyStopped(*Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().DataPath))
	{
		// Failed requests can be frequent; log Stop suppression once.
		static std::atomic<bool> bLoggedExplicitStopSkip{false};
		if (!bLoggedExplicitStopSkip.exchange(true))
		{
			UE_LOGF(LogZenServiceInstance,
					Display,
					"Local ZenServer was stopped explicitly; skipping auto-recovery until it is started again (dashboard, status bar, or an editor restart)");
		}
		return false;
	}

	// Directory-keyed state prevents one server's failures throttling another. Entries must remain pointer-stable.
	struct FRecoveryMemo
	{
		std::atomic<int64> LastRecoveryTicks{0};
		std::atomic<bool>  bLastResult{false};
		std::atomic<uint32> StartingPid{0};
		std::atomic<int64>	StartingSinceTicks{0};
	};
	static FCriticalSection				   RecoveryMemoLock;
	static TMap<FString, TUniquePtr<FRecoveryMemo>> RecoveryMemos;

	const FString& RecoveryDataPath = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().DataPath;
	FRecoveryMemo* Memo = nullptr;
	{
		FString MemoKey = NormalizeDataPathKey(*RecoveryDataPath);
		FScopeLock _(&RecoveryMemoLock);
		TUniquePtr<FRecoveryMemo>& Slot = RecoveryMemos.FindOrAdd(MoveTemp(MemoKey));
		if (!Slot)
		{
			Slot = MakeUnique<FRecoveryMemo>();
		}
		Memo = Slot.Get();
	}

	const FTimespan RecoveryCriticalSectionTimeout = FTimespan::FromSeconds(30);
	const FTimespan MinimumDurationSinceLastRecovery = FTimespan::FromMinutes(2);

	FTimespan TimespanSinceLastRecovery = FDateTime::UtcNow() - FDateTime(Memo->LastRecoveryTicks.load(std::memory_order_relaxed));

	if (RecoveryMode == ERecoveryMode::Hard || (TimespanSinceLastRecovery > MinimumDurationSinceLastRecovery))
	{
		const uint32_t MaxAttempts = RecoveryMode == ERecoveryMode::Hard ? 3 : 1;
		uint32_t Attempts = 0;
		FDeferredZenPrompts DeferredPrompts;
		for(;;)
		{
			Attempts++;
			FSystemWideCriticalSection RecoveryCriticalSection(TEXT("ZenServerLaunch"), RecoveryCriticalSectionTimeout);
			if (!RecoveryCriticalSection.IsValid())
			{
				// Do not block this caller indefinitely on another recovery attempt.
				if (PingService(1, /*Silent*/ true))
				{
					return true;
				}
				if (Attempts == MaxAttempts)
				{
					UE_LOGF(LogZenServiceInstance, Verbose, "Waiting for other process to complete recovery failed, abandonding recovery attempt");
					return false;
				}
				else
				{
					UE_LOGF(LogZenServiceInstance, Verbose, "Waiting for other process to complete recovery failed, retrying...");
					continue;
				}
			}

			// Clear Stop intent even when another process already restored health and no launch is needed.
			if (RecoveryMode == ERecoveryMode::Hard && WasLocalServiceExplicitlyStopped(*RecoveryDataPath))
			{
				UE_LOGF(LogZenServiceInstance, Display, "Local ZenServer was stopped explicitly, but this subsystem requires it; recovering and clearing the stop");
				ClearExplicitStopMarker(*RecoveryDataPath);
			}

			// Another process may have recovered while this caller waited.
			if (PingService(1, /*Silent*/ false, &bIdentityUnverified))
			{
				// Clear stale failure throttling so a subsequent death is not reported as recovered.
				Memo->bLastResult.store(true, std::memory_order_relaxed);
				Memo->LastRecoveryTicks.store(0, std::memory_order_relaxed);
			}
			else if (bIdentityUnverified)
			{
				return false;
			}
			else if (RecoveryMode == ERecoveryMode::Soft && WasLocalServiceExplicitlyStopped(*RecoveryDataPath))
			{
				// Recheck Stop under its write lock after waiting for acquisition.
				Memo->bLastResult.store(false, std::memory_order_relaxed);
			}
			else
			{
				Memo->bLastResult.store(false, std::memory_order_relaxed);
				const uint64_t RecoveryStartTime = FPlatformTime::Cycles64();

				TimespanSinceLastRecovery = FDateTime::UtcNow() - FDateTime(Memo->LastRecoveryTicks.load(std::memory_order_relaxed));
				if (RecoveryMode == ERecoveryMode::Hard || (TimespanSinceLastRecovery > MinimumDurationSinceLastRecovery))
				{
					UE_LOGF(LogZenServiceInstance, Display, "Local ZenServer is unreachable, initiating recovery...");

					// Defer zen.link reads until after recovery throttling.
					const FString ExecutablePath = GetLocalServiceInstallPath();
					const FString ExecutionContextFilePath = GetServiceRunContextPath();

					// A starting holder already owns recovery work; restarting it can prevent startup from completing.
					const FLocalServiceStatus HolderStatus = QueryLocalServiceStatus(*RecoveryDataPath);
					// A ready holder on another port is a replacement, not the failed endpoint's process.
					const bool bReadyElsewhere = HolderStatus.bReady && HolderStatus.Port != Endpoint.GetPort();
					// An instance that never launched cannot ping; its failure is not evidence against a ready holder.
					const bool bReadyUnprobed = HolderStatus.bReady && !bHasLaunchedLocal;
					// Allow startup maintenance a grace period before treating the same starting holder as hung.
					constexpr double MaximumStartingSeconds = 120.0;
					bool			 bStuckStarting			= false;
					if (!HolderStatus.bStarting)
					{
						// A later starting sighting needs a fresh grace period.
						Memo->StartingPid.store(0, std::memory_order_relaxed);
					}
					else if (HolderStatus.Pid != 0)
					{
						const int64 NowTicks = FDateTime::UtcNow().GetTicks();
						if (Memo->StartingPid.exchange(HolderStatus.Pid, std::memory_order_relaxed) != HolderStatus.Pid)
						{
							Memo->StartingSinceTicks.store(NowTicks, std::memory_order_relaxed);
						}
						else if (FTimespan(NowTicks - Memo->StartingSinceTicks.load(std::memory_order_relaxed)).GetTotalSeconds() > MaximumStartingSeconds)
						{
							bStuckStarting = true;
							UE_LOGF(LogZenServiceInstance,
									Warning,
									"The zenserver holding '%ls' (pid %u) has been starting for over %.0f seconds; shutting it down",
									*RecoveryDataPath,
									HolderStatus.Pid,
									MaximumStartingSeconds);
						}
					}
					if ((HolderStatus.bStarting && !bStuckStarting) || HolderStatus.bQueryFailed || bReadyElsewhere || bReadyUnprobed)
					{
						// Skip recovery's direct shutdown and let AutoLaunch attach or reconcile the shared run context.
						// A context mismatch can still stop this holder before zen up.
						UE_LOGF(LogZenServiceInstance,
								Display,
								"The zenserver holding '%ls' %ls; attaching instead of relaunching",
								*RecoveryDataPath,
								HolderStatus.bStarting ? TEXT("is still starting up")
								: HolderStatus.bReady  ? *FString::Printf(TEXT("is ready on port %u"), HolderStatus.Port)
													   : TEXT("could not be identified"));
					}
					else if (!ShutDownZenServerProcessLockingDataDir(RecoveryDataPath))
					{
						UE_LOGF(LogZenServiceInstance, Warning, "Local ZenServer recovery failed to shut down the instance holding '%ls'", *RecoveryDataPath);
						// Throttle unkillable holders to avoid repeating expensive shutdowns for every failed request.
						Memo->LastRecoveryTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
						return false;
					}

					// AutoLaunch establishes readiness; the following ping seeds health and rechecks identity.
					bool				bRecovered = false;
					FZenServiceEndpoint RecoveredEndpoint;
					if (AutoLaunch(Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>(), ExecutablePath, ExecutionContextFilePath, RecoveredEndpoint))
					{
						// Clients retain the original endpoint; recovery cannot move it safely.
						if (RecoveredEndpoint.GetPort() != Endpoint.GetPort())
						{
							UE_LOGF(LogZenServiceInstance,
									Display,
									"Local ZenServer for '%ls' is up on port %u, but this instance uses port %u; not following it",
									*RecoveryDataPath,
									RecoveredEndpoint.GetPort(),
									Endpoint.GetPort());
						}
						else
						{
							bHasLaunchedLocal = true;
							bIsRunningLocally = true;
							bRecovered = PingService(1, /*Silent*/ false);
						}
					}
					Memo->bLastResult.store(bRecovered, std::memory_order_relaxed);

					double ZenRecoveryDuration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - RecoveryStartTime);
					if (bRecovered)
					{
						UE_LOGF(LogZenServiceInstance, Display, "Local ZenServer at %ls post recovery finished in %.3lf seconds, status: Healthy", *Endpoint.GetURL(), ZenRecoveryDuration);
						Memo->LastRecoveryTicks.store(0, std::memory_order_relaxed);
					}
					else
					{
						UE_LOGF(LogZenServiceInstance, Display, "Local ZenServer at %ls post recovery finished in %.3lf seconds, status: NOT healthy", *Endpoint.GetURL(), ZenRecoveryDuration);
						Memo->LastRecoveryTicks.store(FDateTime::UtcNow().GetTicks(), std::memory_order_relaxed);
					}
				}
			}
			break;
		}
	}

	return Memo->bLastResult.load(std::memory_order_relaxed);
}

bool
FZenServiceInstance::AddSponsorProcessIDs(TArrayView<uint32> SponsorProcessIDs)
{
	bool bAttachByDataDir = Settings.IsSystemService() || Settings.IsAutoLaunch();
	if (!bAttachByDataDir && !ExpectedDataDir.IsEmpty() && IsLocalHost(FString(Endpoint.GetHostName())))
	{
		const FLocalServiceStatus Holder = QueryLocalServiceStatus(*ExpectedDataDir);
		if (InterpretZenDataDirIdentity(Holder, Endpoint.GetPort()) != EZenIdentityVerdict::Same)
		{
			UE_LOGF(LogZenServiceInstance, Display, "Not attaching sponsors to zen on port %u: the holder of '%ls' could not be confirmed", Endpoint.GetPort(), *ExpectedDataDir);
			return false;
		}
		bAttachByDataDir = true;
	}
	bool bAllAdded = true;
	for (uint32 SponsorProcessID : SponsorProcessIDs)
	{
		const bool bAdded = bAttachByDataDir
			? AttachSponsorToDataDir(ExpectedDataDir.IsEmpty() ? GetPath() : ExpectedDataDir, SponsorProcessID)
			: AttachSponsorToPort(GetEndpoint().GetPort(), SponsorProcessID);
		if (!bAdded)
		{
			bAllAdded = false;
		}
	}
	return bAllAdded;
}

uint16
FZenServiceInstance::GetAutoLaunchedPort()
{
	return AutoLaunchedPort;
}

static bool UninstallSystemService(FString UtilityPath, bool* bOutStoppedService);
static void PromptUserOfFailedSystemServiceUninstall();
static void PromptUserOfFailedShutDownOfExistingProcess(uint16 Port);

static bool IsDefaultInstanceSystemService()
{
	check(GConfig && GConfig->IsReadyForUse());
	const TCHAR* ConfigSection = TEXT("Zen");
	bool bSystemService = false;
	GConfig->GetBool(ConfigSection, TEXT("SystemService"), bSystemService, GEngineIni);

	return bSystemService && !IsSystemServiceDisabledByEnvironment();
}

static bool IsDefaultInstanceAutoLaunch()
{
	check(GConfig && GConfig->IsReadyForUse());
	const TCHAR* ConfigSection = TEXT("Zen");
	bool bAutoLaunch = false;
	GConfig->GetBool(ConfigSection, TEXT("AutoLaunch"), bAutoLaunch, GEngineIni);

	return bAutoLaunch;
}

// Only the editor may migrate an installed service. Transitions hold L; Complete is final.
enum class ESystemServiceMigrationState : uint8
{
	Unevaluated,
	Pending,
	Complete
};
static std::atomic<ESystemServiceMigrationState> SystemServiceMigrationState{IS_PROGRAM ? ESystemServiceMigrationState::Complete : ESystemServiceMigrationState::Unevaluated};

#if WITH_LOW_LEVEL_TESTS
static TOptional<bool> SystemServiceMigrationEligibilityForTesting;

void
ResetSystemServiceMigrationStateForTesting(TOptional<bool> bEligible)
{
	SystemServiceMigrationEligibilityForTesting = bEligible;
	SystemServiceMigrationState.store(bEligible.IsSet() ? ESystemServiceMigrationState::Unevaluated : ESystemServiceMigrationState::Complete);
}

bool
IsSystemServiceMigrationPendingForTesting()
{
	return SystemServiceMigrationState.load() == ESystemServiceMigrationState::Pending;
}
#endif

struct FSystemServiceMigration
{
	bool bForTesting = false;
	bool bPending	 = false;
	bool bSettled	 = false;
	bool bFailed	 = false;	// This initializer does not retry failure.

	void MarkSettled()
	{
		bPending = false;
		bSettled = true;
	}
};

// Another initializer may settle migration between this caller's attempts.
static void BeginSystemServiceMigrationLaunchLockHeld(FSystemServiceMigration& Migration)
{
	if (SystemServiceMigrationState.load() == ESystemServiceMigrationState::Unevaluated)
	{
		bool bEligible = !IsDefaultInstanceSystemService() && IsDefaultInstanceAutoLaunch();
#if WITH_LOW_LEVEL_TESTS
		bEligible = SystemServiceMigrationEligibilityForTesting.Get(bEligible);
#endif
		SystemServiceMigrationState.store(bEligible ? ESystemServiceMigrationState::Pending : ESystemServiceMigrationState::Complete);
	}
	Migration.bPending = !Migration.bSettled && (Migration.bForTesting || SystemServiceMigrationState.load() == ESystemServiceMigrationState::Pending);
}

// A failed migration stays pending for a later initializer; this one has given up on it.
static void EndSystemServiceMigrationLaunchLockHeld(const FSystemServiceMigration& Migration)
{
	if (Migration.bSettled)
	{
		SystemServiceMigrationState.store(ESystemServiceMigrationState::Complete);
	}
}

// Caller holds L; migration takes I. AutoLaunch callers treat failure as blocking launch and endpoint publication.
// A stopped service invalidates any previously observed endpoint, even if uninstall then fails.
static bool SettleSystemServiceMigrationLaunchLockHeld(FSystemServiceMigration* Migration, bool& bOutStoppedService)
{
	bOutStoppedService = false;
	if (Migration == nullptr)
	{
		return true;
	}
	if (Migration->bFailed)
	{
		return false;
	}
	if (!Migration->bPending)
	{
		return true;
	}

	const TUniquePtr<FSystemWideCriticalSection> InstallCriticalSection =
		AcquireLifecycleLock(TEXT("ZenServerInstall"), FApp::IsUnattended() ? 30.0 : 10.0, []() { return false; });
	// Exit may arrive during lock acquisition; leave migration pending.
	if (IsEngineExitRequested())
	{
		Migration->bFailed = true;
		return false;
	}
	if (!InstallCriticalSection)
	{
		UE_LOGF(LogZenServiceInstance, Display, "Not migrating off the zen system service: another process holds the install lock");
		PromptUserOfFailedSystemServiceUninstall();
		Migration->bFailed = true;
		return false;
	}
	if (!UninstallSystemService(GetInTreeUtilityPath(), &bOutStoppedService))
	{
		Migration->bFailed = true;
		return false;
	}
	Migration->MarkSettled();
	return true;
}

// Called without lifecycle locks; failure leaves migration pending.
static bool SettleSystemServiceMigration(FSystemServiceMigration& Migration)
{
	if (!Migration.bForTesting && SystemServiceMigrationState.load() == ESystemServiceMigrationState::Complete)
	{
		return true;
	}
	FDeferredZenPrompts		   DeferredPrompts;
	const TUniquePtr<FSystemWideCriticalSection> LaunchCriticalSection =
		AcquireLifecycleLock(TEXT("ZenServerLaunch"), FApp::IsUnattended() ? 30.0 : 10.0, []() { return false; });
	if (IsEngineExitRequested())
	{
		return false;
	}
	if (!LaunchCriticalSection)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Not migrating off the zen system service: another process holds the launch lock");
		return false;
	}
	BeginSystemServiceMigrationLaunchLockHeld(Migration);
	bool	   bStoppedService = false;
	const bool bSettled		   = SettleSystemServiceMigrationLaunchLockHeld(&Migration, bStoppedService);
	EndSystemServiceMigrationLaunchLockHeld(Migration);
	return bSettled;
}

void
FZenServiceInstance::Initialize()
{
	// Unix lifecycle locks require ApplicationSettingsDir to exist.
	IFileManager& FileManager = IFileManager::Get();
	FileManager.MakeDirectory(FPlatformProcess::ApplicationSettingsDir());

	if (Settings.IsSystemService())
	{
		// Port 0 answers nothing: an instance left without a confirmed service must not reach whatever
		// listens on the default port. The expected directory rejects a wrong server on any later probe.
		Endpoint		= FZenServiceEndpoint(TEXTVIEW("[::1]"), 0);
		ExpectedDataDir = Settings.SystemServiceSettings.DataPath;

		// Outside the default shared run context the installed service is used as it is, never stopped or reinstalled.
		if (!Settings.SystemServiceSettings.bIsDefaultSharedRunContext)
		{
			const FSystemServiceSettings& ServiceSettings = Settings.SystemServiceSettings;
			FZenInstance Existing;
			const EZenPortQuery PortQuery = TryGetLocalServiceOnPort(ServiceSettings.DesiredPort, Existing);
			const bool bServesDataPath = PortQuery == EZenPortQuery::Found && Existing.bReady
				&& ConfirmSameDataDir(Existing.DataPath, ServiceSettings.DataPath, FZenServiceEndpoint(TEXTVIEW("[::1]"), Existing.Port)) == EZenIdentityVerdict::Same;
			if (!bServesDataPath)
			{
				UE_LOGF(LogZenServiceInstance, Warning,
					"Not using the zen system service: this process requests data path '%ls' on port %u, but %ls. "
					"The installed service is left unchanged; give this process its own auto-launched zen server on a free port instead.",
					*ServiceSettings.DataPath, ServiceSettings.DesiredPort,
					PortQuery == EZenPortQuery::Found ? *FString::Printf(TEXT("the zenserver on that port (pid %u) serves '%s'"), Existing.Pid, *Existing.DataPath)
					: PortQuery == EZenPortQuery::Absent ? TEXT("no zenserver is running on that port")
					: TEXT("the zenserver on that port could not be queried"));
				bIsRunningLocally = false;
				return;
			}
			// Updating the service, its security configuration or the shared run context is the default context's job
			UE_LOGF(LogZenServiceInstance, Display, "Using the zen system service on port %u for '%ls' as it is", Existing.Port, *ServiceSettings.DataPath);
			Endpoint = FZenServiceEndpoint(TEXTVIEW("[::1]"), Existing.Port);
			// IsServiceRunning reports a confirmed service endpoint through this flag
			bHasLaunchedSystemService = true;
			return;
		}

		const ESystemServiceStart ServiceStart = ConditionalUpdateSystemServiceInstall(Settings.SystemServiceSettings);
		if (ServiceStart == ESystemServiceStart::Running)
		{
			return;
		}
		// Process fallback could conflict with a starting service or an install abandoned at exit.
		if (ServiceStart == ESystemServiceStart::NotReady || IsEngineExitRequested())
		{
			bIsRunningLocally = false;
			return;
		}

		// Keep SettingsVariant: it encodes the configured process fallback or connect-existing policy.
		Settings.bSystemService = false;
	}

	// Remove service ownership before any process-mode path can stop or replace its server.
	FSystemServiceMigration Migration;
	Migration.bForTesting = Private::bMigrateOffSystemServiceForTesting.load();

	if (Settings.IsAutoLaunch())
	{
		uint64 ZenAutoLaunchStartTime = FPlatformTime::Cycles64();
		FServiceAutoLaunchSettings& AutoLaunchSettings = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>();
		ExpectedDataDir = AutoLaunchSettings.DataPath;
		// Seed the endpoint before launch; recovery must retain this port after a timeout.
		Endpoint = FZenServiceEndpoint(TEXTVIEW("[::1]"), AutoLaunchSettings.DesiredPort);
		// Reset to configured plugins before re-merging other workspaces on retry.
		const TArray<FServicePluginSettings> ConfiguredPlugins = AutoLaunchSettings.Plugins;
		FDeferredZenPrompts					 DeferredPrompts;

		int LaunchAttempts = 0;
		const FTimespan MaximumWaitForHealth = FTimespan::FromSeconds(30);

		FDateTime StartedWaitingForHealth = FDateTime::UtcNow();
		while (true)
		{
			bool bGaveUp = false;
			{
				// Keep install and launch atomic against other initializers' plugin/config changes.
				FSystemWideCriticalSection LaunchCriticalSection(TEXT("ZenServerLaunch"), FTimespan::FromSeconds(FApp::IsUnattended() ? 15.0 : 5.0));
				if (!LaunchCriticalSection.IsValid())
				{
					FTimespan WaitForRecovery = FDateTime::UtcNow() - StartedWaitingForHealth;
					UE_LOGF(LogZenServiceInstance, Display, "Local ZenServer AutoLaunch initialization still waiting for other process to complete startup/recovery, waited %.3lf seconds", WaitForRecovery.GetTotalSeconds());
				}
				else if (IsEngineExitRequested())
				{
					bGaveUp = true;
				}
				else
				{
					AutoLaunchSettings.Plugins = ConfiguredPlugins;
					BeginSystemServiceMigrationLaunchLockHeld(Migration);
					// Only the default shared run context may migrate the machine off the system service.
					if (!AutoLaunchSettings.bIsDefaultSharedRunContext)
					{
						Migration.bPending = false;
					}
					if (!ConditionalUpdateLocalInstallLaunchLockHeld(AutoLaunchSettings.InstallMode) || IsEngineExitRequested())
					{
						bGaveUp = true;
					}
					else
					{
						const FString ExecutablePath = GetLocalServiceInstallPath();
						const FString ExecutionContextFilePath = GetServiceRunContextPath();
						const ESecurityConfigUpdate SecurityConfigUpdate = ConditionalUpdateSecurityConfig(AutoLaunchSettings.RemoteNetworkService, GetLocalInstallPath(),
							[&Migration, &AutoLaunchSettings]()
							{
								bool bStoppedService = false;
								if (!SettleSystemServiceMigrationLaunchLockHeld(&Migration, bStoppedService))
								{
									return false;
								}
								if (!ShutDownZenServerProcessLockingDataDir(AutoLaunchSettings.DataPath))
								{
									PromptUserOfFailedShutDownOfExistingProcess(AutoLaunchSettings.DesiredPort);
									return false;
								}
								return true;
							},
							/*bAllowChange*/ AutoLaunchSettings.bIsDefaultSharedRunContext);
						bool bRefused = false;
						if (!Migration.bFailed && SecurityConfigUpdate != ESecurityConfigUpdate::Failed)
						{
							bHasLaunchedLocal = AutoLaunch(AutoLaunchSettings, ExecutablePath, ExecutionContextFilePath, Endpoint, &Migration, &bRefused);
						}
						EndSystemServiceMigrationLaunchLockHeld(Migration);
						// Unsettled migration or stale security configuration forbids server reuse.
						bGaveUp = Migration.bFailed || SecurityConfigUpdate == ESecurityConfigUpdate::Failed || bRefused;
						if (bHasLaunchedLocal)
						{
							AutoLaunchedPort = GetEndpoint().GetPort();
							bIsRunningLocally = true;
							// zen up proved readiness; a failed identity ping belongs to recovery, not an immediate relaunch.
							if (!IsServiceReady())
							{
								UE_LOGF(LogZenServiceInstance, Display, "Local ZenServer AutoLaunch completed but unable to reach service at %ls", *Endpoint.GetURL());
							}
							break;
						}
					}
				}
			}
			if (bGaveUp)
			{
				// Nothing launched, and recovery must not launch from an install this declined to use.
				bIsRunningLocally = false;
				break;
			}

			++LaunchAttempts;
			FTimespan WaitForHealth = FDateTime::UtcNow() - StartedWaitingForHealth;
			if ((WaitForHealth > MaximumWaitForHealth) && (LaunchAttempts > 2))
			{
				// A timeout is recoverable: bIsRunningLocally stays set so the callers that gate recovery
				// on it can still relaunch, unlike the refusals above.
				UE_LOGF(LogZenServiceInstance, Warning, "Local ZenServer AutoLaunch initialization timed out waiting for service to become healthy, waited %.3lf seconds", WaitForHealth.GetTotalSeconds());
				break;
			}
			UE_LOGF(LogZenServiceInstance, Log, "Awaiting ZenServer readiness, waited for %.3lf seconds", WaitForHealth.GetTotalSeconds());
			FPlatformProcess::Sleep(0.5f);
		}
		double ZenAutoLaunchDuration = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - ZenAutoLaunchStartTime);
		UE_LOGF(LogZenServiceInstance, Log, "Local ZenServer AutoLaunch initialization completed in %.3lf seconds", ZenAutoLaunchDuration);
	}
	else
	{
		const FServiceConnectSettings& ConnectExistingSettings = Settings.SettingsVariant.Get<FServiceConnectSettings>();
		// Only a local endpoint can be owned by the service a pending migration removes; a service an
		// unsettled migration left installed may still own that local server.
		// Keep the explicitly configured endpoint on failure, but do not mark it as locally managed.
		bIsRunningLocally = IsLocalHost(ConnectExistingSettings.HostName) && SettleSystemServiceMigration(Migration);
		Endpoint = FZenServiceEndpoint(ConnectExistingSettings.HostName, ConnectExistingSettings.Port);
		ExpectedDataDir = ConnectExistingSettings.ExpectedDataPath;
	}
}

static void
PromptUserNeedsElevatedPermissions()
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FText ZenPermissionsPromptTitle = NSLOCTEXT("Zen", "Zen_PermissionsPromptTitle", "Administrator permissions required");
		FText ZenPermissionsPromptText = NSLOCTEXT("Zen", "Zen_PermissionsPromptText", "Unable to update Unreal Zen Storage Server. Updating the installed system service requires administrator privileges.");
		FDeferredZenPrompts::Show(MoveTemp(ZenPermissionsPromptText), MoveTemp(ZenPermissionsPromptTitle));
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unable to update Unreal Zen Storage Server. Updating the installed system service requires administrator privileges.");
	}
}

static void
PromptUserToStopRunningServerInstanceForUpdate(const FString& ServerFilePath)
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FText ZenUpdatePromptTitle = NSLOCTEXT("Zen", "Zen_UpdatePromptTitle", "Update required");
		FText ZenUpdatePromptText = FText::Format(NSLOCTEXT("Zen", "Zen_UpdatePromptText", "Unreal Zen Storage Server needs to be updated to a new version. Please shut down Unreal Editor and any tools that are using the ZenServer at '{0}'"), FText::FromString(ServerFilePath));
		FDeferredZenPrompts::Show(MoveTemp(ZenUpdatePromptText), MoveTemp(ZenUpdatePromptTitle));
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Display, "Unreal Zen Storage Server needs to be updated to a new version. Please shut down any tools that are using the ZenServer at '%ls'", *ServerFilePath);
	}
}

static void
PromptUserOfFailedShutDownOfExistingProcess(uint16 Port)
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FText ZenLaunchFailurePromptTitle = NSLOCTEXT("Zen", "Zen_ShutdownFailurePromptTitle", "Failed to launch");
		FText ZenLaunchFailurePromptText = FText::Format(NSLOCTEXT("Zen", "Zen_ShutdownFailurePromptText", "Unreal Zen Storage Server Failed to auto launch, failed to shut down currently running service using port '{0}'"), FText::AsNumber(Port, &FNumberFormattingOptions::DefaultNoGrouping()));
		FDeferredZenPrompts::Show(MoveTemp(ZenLaunchFailurePromptText), MoveTemp(ZenLaunchFailurePromptTitle));
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server Failed to auto launch, failed to shut down currently running service using port %u", Port);
	}
}

static void
PromptUserOfFailedSystemServiceInstall()
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FText ZenInstallSystemServiceFailurePromptTitle = NSLOCTEXT("Zen", "Zen_SystemServiceInstallFailurePromptTitle", "Failed to install system service");
		FText ZenInstallSystemServiceFailurePromptText = NSLOCTEXT("Zen", "Zen_SystemServiceInstallFailurePromptText", "Unreal Zen Storage Server failed to install as a system service. Zen will run using AutoLaunch or ConnectExisting settings.");
		FDeferredZenPrompts::Show(MoveTemp(ZenInstallSystemServiceFailurePromptText), MoveTemp(ZenInstallSystemServiceFailurePromptTitle));
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unreal Zen Storage Server failed to install as a system service. Zen will run using AutoLaunch or ConnectExisting settings.");
	}
}

static void
PromptUserOfFailedSystemServiceUninstall()
{
#if !IS_PROGRAM
	if (!FApp::IsUnattended() && !IsRunningCommandlet() && !UE::IsRunningUnattendedScript())
	{
		FText ZenUninstallSystemServiceFailurePromptTitle = NSLOCTEXT("Zen", "Zen_SystemServiceUninstallFailurePromptTitle", "Failed to uninstall system service");
		FText ZenUninstallSystemServiceFailurePromptText = NSLOCTEXT("Zen", "Zen_SystemServiceUninstallFailurePromptText", "Unreal Zen Storage Server was unable to uninstall a running system service instance. Zen AutoLaunch or ConnectExisting settings may fail to function correctly.");
		FDeferredZenPrompts::Show(MoveTemp(ZenUninstallSystemServiceFailurePromptText), MoveTemp(ZenUninstallSystemServiceFailurePromptTitle));
	}
	else
#endif
	{
		UE_LOGF(LogZenServiceInstance, Display, "Unreal Zen Storage Server was unable to uninstall a running system service instance. Zen AutoLaunch settings may fail to function correctly.");
	}
}

struct FInstalledPluginInfo
{
	FString Name;
	uint32_t Version;
	TArray<FString> References;
	TMap<FName, FString> Options;
};

static TArray<FInstalledPluginInfo>
ReadInstalledPluginInfo()
{
	FString PluginInfoContents;
	TArray<TSharedPtr<FJsonValue>> PluginInfoJson;
	if (FFileHelper::LoadFileToString(PluginInfoContents, *GetServicePluginsVersionInfoPath()))
	{
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(PluginInfoContents);
		if (!FJsonSerializer::Deserialize(Reader, PluginInfoJson))
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Found malformed plugin info file at '%ls'. Recreating plugin info file.", *GetServicePluginsVersionInfoPath());
			return {};
		}

		TArray<FInstalledPluginInfo> PluginInfo;
		for (const TSharedPtr<FJsonValue>& Value : PluginInfoJson)
		{
			int32 Index = PluginInfo.Emplace();

			const TSharedPtr<FJsonObject>& Object = Value->AsObject();
			PluginInfo[Index].Name = Object->GetStringField(TEXT("name"));
			PluginInfo[Index].Version = static_cast<uint32_t>(Object->GetNumberField(TEXT("version")));

			for (const TSharedPtr<FJsonValue>& Reference : Object->GetArrayField(TEXT("references")))
			{
				PluginInfo[Index].References.Add(Reference->AsString());
			}

			for (const TSharedPtr<FJsonValue>& Option : Object->GetArrayField(TEXT("options")))
			{
				for (const TTuple<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& NameValuePair : Option->AsObject()->Values)
				{
					PluginInfo[Index].Options.Add(FName(NameValuePair.Get<0>()), NameValuePair.Get<1>()->AsString());
				}
			}
		}

		return PluginInfo;
	}
	else
	{
		UE_LOGF(LogZenServiceInstance, Display, "Unable to find existing plugin information at '%ls'. Creating a new plugin info file.", *GetServicePluginsVersionInfoPath());
		return {};
	}
}

static bool
WriteInstalledPluginInfo(const TArray<FInstalledPluginInfo>& Info)
{
	TArray<TSharedPtr<FJsonValue>> Json;

	for (const FInstalledPluginInfo& PluginInfo : Info)
	{
		TSharedPtr<FJsonObject> Object = MakeShareable(new FJsonObject);
		Object->SetStringField(TEXT("name"), PluginInfo.Name);
		Object->SetNumberField(TEXT("version"), PluginInfo.Version);

		TArray<TSharedPtr<FJsonValue>> OptionsJson;
		for (const TTuple<FName, FString>& Option : PluginInfo.Options)
		{
			TSharedPtr<FJsonObject> OptionJson = MakeShareable(new FJsonObject);
			OptionJson->SetStringField(Option.Get<0>().ToString(), Option.Get<1>());
			OptionsJson.Add(MakeShareable(new FJsonValueObject(OptionJson)));
		}

		Object->SetArrayField(TEXT("options"), OptionsJson);

		TArray<TSharedPtr<FJsonValue>> ReferencesJson;
		for (const FString& Reference : PluginInfo.References)
		{
			ReferencesJson.Add(MakeShareable(new FJsonValueString(Reference)));
		}

		Object->SetArrayField(TEXT("references"), ReferencesJson);

		Json.Add(MakeShareable(new FJsonValueObject(Object)));
	}

	FString OutputString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	if (!FJsonSerializer::Serialize(Json, Writer))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to serialize plugin version info");
		return false;
	}

	const FString OutputPath = GetServicePluginsVersionInfoPath();
	UE_LOGF(LogZenServiceInstance, Display, "Writing plugin version info to '%ls'", *OutputPath);
	return FFileHelper::SaveStringToFile(OutputString, *OutputPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

static uint32_t
GetPluginVersion(const FString& Path)
{
#if PLATFORM_WINDOWS
	HMODULE DllHandle = LoadLibrary(*Path);
	if (!DllHandle)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to retrieve plugin info from '%ls' - unable to load library. This plugin will be skipped.", *Path);
		return static_cast<uint32_t>(-1);
	}

	ON_SCOPE_EXIT
	{
		FreeLibrary(DllHandle);
	};

	typedef void (*PfnGetTransportPluginVersion)(uint32_t* OutApiVersion, uint32_t* OutPluginVersion);
	// Cast through void* to avoid FARPROC function-type warnings.
	PfnGetTransportPluginVersion GetVersionFn = (PfnGetTransportPluginVersion)(void*)GetProcAddress(DllHandle, "GetTransportPluginVersion");

	if (!GetVersionFn)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to retrieve plugin version info from '%ls' - library does not implement GetTransportPluginVersion()", *Path);
		return static_cast<uint32_t>(-1);
	}

	uint32_t ApiVersion;
	uint32_t PluginVersion;

	GetVersionFn(&ApiVersion, &PluginVersion);

	return PluginVersion;
#else
	return static_cast<uint32_t>(-1);
#endif
}

// Retain newer/shared plugins; only denylisted versions may remove another workspace's dependency.
static bool
UpdateInstalledPluginInfo(TArray<FInstalledPluginInfo>& InstalledPluginInfo, TArray<FServicePluginSettings>& PluginSettings)
{
	bool bNeedsUpdate = false;
	FString ReferenceDir = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());

	for (FServicePluginSettings& Plugin : PluginSettings)
	{
		if (FInstalledPluginInfo* InstalledPlugin = InstalledPluginInfo.FindByPredicate([&Plugin](const FInstalledPluginInfo& Info) { return Info.Name == Plugin.Name; }))
		{
			uint32_t Version = GetPluginVersion(Plugin.AbsPath);
			if (Version == static_cast<uint32_t>(-1))
			{
				continue;
			}

			if (Version > InstalledPlugin->Version)
			{
				UE_LOGF(LogZenServiceInstance, Display, "Updating plugin '%ls' from version '%d' to version '%d'", *Plugin.Name, InstalledPlugin->Version, Version);

				InstalledPlugin->Version = Version;
				InstalledPlugin->Options = Plugin.Options;

				Plugin.bNeedsInstall = true;
				bNeedsUpdate = true;
			}

			for (const TTuple<FName, FString>& Option : Plugin.Options)
			{
				const FString* ExistingOption = InstalledPlugin->Options.Find(Option.Get<0>());
				if (!ExistingOption || *ExistingOption != Option.Get<1>())
				{
					UE_LOGF(LogZenServiceInstance, Display, "Updating plugin installation due to new or changed value for option '%ls' : '%ls'", *(Option.Get<0>().ToString()), *Option.Get<1>());

					InstalledPlugin->Options.Add(Option.Get<0>(), Option.Get<1>());

					Plugin.bNeedsInstall = true;
					bNeedsUpdate = true;
				}
			}

			if (!InstalledPlugin->References.Contains(ReferenceDir))
			{
				InstalledPlugin->References.Add(ReferenceDir);
			}
		}
		else
		{
			FInstalledPluginInfo NewPlugin;
			uint32_t Version = GetPluginVersion(Plugin.AbsPath);
			if (Version == static_cast<uint32_t>(-1))
			{
				continue;
			}

			NewPlugin.Name = Plugin.Name;
			NewPlugin.Version = Version;
			NewPlugin.Options = Plugin.Options;
			NewPlugin.References.Add(ReferenceDir);

			InstalledPluginInfo.Add(NewPlugin);

			Plugin.bNeedsInstall = true;
			bNeedsUpdate = true;
		}
	}

	TArray<FString> PluginsToRemove;

	// Remove this workspace's stale references, but preserve plugins still referenced elsewhere.
	for (FInstalledPluginInfo& Info : InstalledPluginInfo)
	{
		const FServicePluginSettings* Plugin = PluginSettings.FindByPredicate([&Info](const FServicePluginSettings& P) { return P.Name == Info.Name; });
		if (!Plugin)
		{
			Info.References.Remove(ReferenceDir);
			if (Info.References.IsEmpty())
			{
				UE_LOGF(LogZenServiceInstance, Display, "Removing installed plugin '%ls' as it is no longer referenced by any workspace", *Info.Name);

				PluginsToRemove.Add(Info.Name);

				bNeedsUpdate = true;
			}
			else
			{
				FServicePluginSettings NewPlugin;
				NewPlugin.Name = Info.Name;
				NewPlugin.Options = Info.Options;

				PluginSettings.Add(NewPlugin);
			}
		}
	}

	// Deny-list versions use X, bounded X-Y, or open X- ranges.
	if (GConfig->DoesSectionExist(TEXT("Zen.Plugin.DenyList"), GEngineIni))
	{
		for (const FInstalledPluginInfo& Info : InstalledPluginInfo)
		{
			TArray<FString> DenyVersions;
			if (GConfig->GetArray(TEXT("Zen.Plugin.DenyList"), *Info.Name, DenyVersions, GEngineIni) > 0)
			{
				for (const FString& Version : DenyVersions)
				{
					uint32 Begin, End;
					if (!LexTryParseString(Begin, *Version))
					{
						UE_LOGF(LogZenServiceInstance, Warning, "Unable to parse plugin deny list version '%ls' for plugin '%ls'", *Version, *Info.Name);
						continue;
					}

					if (Version.Contains(TEXT("-")))
					{
						if (Version.EndsWith(TEXT("-")))
						{
							End = INT_MAX;
						}
						else
						{
							int32 DashIndex = Version.Find(TEXT("-"));
							if (!LexTryParseString(End, *Version + DashIndex + 1))
							{
								UE_LOGF(LogZenServiceInstance, Warning, "Unable to parse plugin deny list version '%ls' for plugin '%ls'", *Version, *Info.Name);
								continue;
							}
						}
					}
					else
					{
						End = Begin;
					}

					if (Info.Version >= Begin && Info.Version <= End)
					{
						UE_LOGF(LogZenServiceInstance, Display, "Removing denylisted plugin version '%d'", Info.Version);
						PluginsToRemove.Add(Info.Name);

						bNeedsUpdate = true;
					}
				}
			}
		}
	}

	InstalledPluginInfo.RemoveAll([&](const FInstalledPluginInfo& I) { return PluginsToRemove.Contains(I.Name); });
	PluginSettings.RemoveAll([&](const FServicePluginSettings& S) { return PluginsToRemove.Contains(S.Name); });
	
	return bNeedsUpdate;
}

// Structured fields, not console text, define the service-status contract.
// Starting counts as installed occupancy so callers do not treat the service as a foreign server.
static bool InterpretSystemServiceStatus(const FZenServiceStatusResult& Status, FString& OutExecutable, FString& OutCommandLine, uint16& OutPort)
{
	if (!Status.bInstalled || !(Status.bRunning || Status.bStarting))
	{
		return false;
	}
	if (Status.Executable.IsEmpty() || Status.CommandLine.IsEmpty())
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to determine the executable and command line of the running Unreal Zen Storage Server service");
		return false;
	}
	if (Status.Port == 0)
	{
		// Reported only when the registered command line carries --port.
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to determine the port of the running Unreal Zen Storage Server service");
		return false;
	}

	OutExecutable  = Status.Executable;
	OutCommandLine = Status.CommandLine;
	OutPort		   = Status.Port;
	return true;
}

static bool DetermineSystemServiceInfo(const FString UtilityPath, FString& OutExecutable, FString& OutCommandLine, uint16& OutPort)
{
	FZenVerbCommand Command(TEXTVIEW("service status"), EZenCrashHandler::Disabled);

	const FZenVerbOutcome Outcome = RunZenVerbForResult(UtilityPath, Command);
	const TOptional<FZenServiceStatusResult> Status = Outcome.Succeeded() && Outcome.HasResult() ? ParseZenServiceStatusResult(Outcome.Result) : TOptional<FZenServiceStatusResult>();
	if (!Status)
	{
		// Callers flatten query failure to not-running; preserve the actual cause in the warning.
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"Could not query the system service status (zen exit %d); treating it as not running",
				Outcome.ReturnCode);
		return false;
	}
	return InterpretSystemServiceStatus(*Status, OutExecutable, OutCommandLine, OutPort);
}

// Stopping invalidates endpoints observed before this call.
static
bool UninstallSystemService(FString UtilityPath, bool* bOutStoppedService)
{
	if (bOutStoppedService != nullptr)
	{
		*bOutStoppedService = false;
	}

	// The in-tree CLI must support structured service status.
	FZenVerbCommand Command(TEXTVIEW("service status"), EZenCrashHandler::Disabled);
	const FZenVerbOutcome Outcome = RunZenVerbForResult(UtilityPath, Command);
	const TOptional<FZenServiceStatusResult> Status = Outcome.Succeeded() && Outcome.HasResult() ? ParseZenServiceStatusResult(Outcome.Result) : TOptional<FZenServiceStatusResult>();
	if (!Status)
	{
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"Could not query the system service status (zen exit %d); leaving the service alone",
				Outcome.ReturnCode);
		PromptUserOfFailedSystemServiceUninstall();
		return false;
	}
	if (!Status->bInstalled)
	{
		return true;
	}

	FString Output;
	int32 ReturnCode;

	// service stop waits for pending starts; uninstall rejects a service that has not stopped.
	// A queued systemd start may report stopped and still prevent uninstall.
	if (Status->bRunning || Status->bStarting)
	{
		// User-context status can miss LocalService-owned holders; SCM state authorizes this stop.
		if (!RunZenUtilityElevated(UtilityPath, TEXT("service stop"), Output, ReturnCode))
		{
			PromptUserOfFailedSystemServiceUninstall();
			return false;
		}

		// Uninstall after failed stop can leave a running server without registration.
		if (ReturnCode != 0)
		{
			if (ReturnCode == -1)
			{
				PromptUserNeedsElevatedPermissions();
			}
			else
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Stopping the zen system service failed (zen exit %d); leaving it installed", ReturnCode);
				PromptUserOfFailedSystemServiceUninstall();
			}
			return false;
		}

		if (bOutStoppedService != nullptr)
		{
			*bOutStoppedService = true;
		}
	}

	// service uninstall handles registration deletion still completing after stop.
	if (!RunZenUtilityElevated(UtilityPath, TEXT("service uninstall"), Output, ReturnCode))
	{
		PromptUserOfFailedSystemServiceUninstall();
		return false;
	}

	if (ReturnCode != 0)
	{
		if (ReturnCode == -1)
		{
			PromptUserNeedsElevatedPermissions();
		}
		else
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Uninstalling the zen system service failed (zen exit %d); leaving it installed", ReturnCode);
			PromptUserOfFailedSystemServiceUninstall();
		}
		return false;
	}

	return true;
}

#if PLATFORM_WINDOWS
// Only inheritable full access on the directory propagates to its files.
static bool HasServiceAccountGrant(PACL Acl)
{
	BYTE  LocalServiceSid[SECURITY_MAX_SID_SIZE];
	DWORD LocalServiceSidSize = sizeof(LocalServiceSid);
	if (Acl == nullptr || !CreateWellKnownSid(WinLocalServiceSid, nullptr, LocalServiceSid, &LocalServiceSidSize))
	{
		return false;
	}
	constexpr BYTE InheritFlags = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
	for (DWORD AceIndex = 0; AceIndex < Acl->AceCount; ++AceIndex)
	{
		ACCESS_ALLOWED_ACE* Ace = nullptr;
		if (GetAce(Acl, AceIndex, reinterpret_cast<LPVOID*>(&Ace)) && Ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE
			&& (Ace->Header.AceFlags & INHERITED_ACE) == 0 && (Ace->Header.AceFlags & InheritFlags) == InheritFlags
			&& (Ace->Mask & FILE_ALL_ACCESS) == FILE_ALL_ACCESS && EqualSid(&Ace->SidStart, LocalServiceSid))
		{
			return true;
		}
	}
	return false;
}
#endif

#if WITH_LOW_LEVEL_TESTS
static TFunction<void(EDataPathAccess&)> DataPathAccessFilterForTesting;
static TFunction<void()>				 DataPathGrantHookForTesting;

void
SetDataPathAccessFilterForTesting(TFunction<void(EDataPathAccess&)> Filter)
{
	DataPathAccessFilterForTesting = MoveTemp(Filter);
}

void
SetDataPathGrantHookForTesting(TFunction<void()> Hook)
{
	DataPathGrantHookForTesting = MoveTemp(Hook);
}
#endif

// Keep the access check read-only so recursive grants can run outside L/I.
static EDataPathAccess InspectSystemServiceDataPathAccess(const FString& DataPath)
{
#if PLATFORM_WINDOWS
	const DWORD Attributes = ::GetFileAttributesW(*DataPath);
	if (Attributes == INVALID_FILE_ATTRIBUTES)
	{
		const DWORD Error = ::GetLastError();
		if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND)
		{
			return EDataPathAccess::Missing;
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Could not inspect the data path '%ls' (error %u)", *DataPath, Error);
		return EDataPathAccess::Error;
	}
	if ((Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "The data path '%ls' is not a directory", *DataPath);
		return EDataPathAccess::Error;
	}

	PACL				 Acl				= nullptr;
	PSECURITY_DESCRIPTOR SecurityDescriptor = nullptr;
	const DWORD			 Result				= GetNamedSecurityInfo(*DataPath, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &Acl, NULL, &SecurityDescriptor);
	if (Result != ERROR_SUCCESS)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Could not read the permissions of the data path '%ls' - GetNamedSecurityInfo failed with %d", *DataPath, Result);
		return EDataPathAccess::Error;
	}
	ON_SCOPE_EXIT{ LocalFree(SecurityDescriptor); };
	return HasServiceAccountGrant(Acl) ? EDataPathAccess::Ready : EDataPathAccess::NeedsGrant;
#else
	return EDataPathAccess::Ready;
#endif
}

static
bool UpdateSystemServiceDataPathPermissions(const FString& DataPath)
{
#if PLATFORM_WINDOWS
	if (!FPaths::DirectoryExists(DataPath))
	{
		// LocalService creates new directories with its own permissions.
		return true;
	}

	DWORD Result = 0;
	PACL OldAcl = nullptr;
	PACL NewAcl = nullptr;
	PSECURITY_DESCRIPTOR SecurityDescriptor = nullptr;
	EXPLICIT_ACCESS Access{};

	Result = GetNamedSecurityInfo(*DataPath, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &OldAcl, NULL, &SecurityDescriptor);
	if (Result != ERROR_SUCCESS)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to update data path permissions - GetNamedSecurityInfo failed with %d", Result);
		return false;
	}

	ON_SCOPE_EXIT{ LocalFree(SecurityDescriptor); };

	if (HasServiceAccountGrant(OldAcl))
	{
		return true;
	}

	// Inheritable grants rewrite descendant ACLs and can take minutes.
	UE_LOGF(LogZenServiceInstance, Display, "Granting the zen system service account access to '%ls'; this updates every file in it and can take minutes for a large data directory", *DataPath);
	const double GrantStartSeconds = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		UE_LOGF(LogZenServiceInstance, Display, "Access update for '%ls' took %.1lf seconds", *DataPath, FPlatformTime::Seconds() - GrantStartSeconds);
	};

	Access.grfAccessMode = GRANT_ACCESS;
	Access.grfAccessPermissions = STANDARD_RIGHTS_ALL | FILE_ALL_ACCESS;
	Access.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
	Access.Trustee.TrusteeForm = TRUSTEE_IS_NAME;
	Access.Trustee.TrusteeType = TRUSTEE_IS_USER;
	Access.Trustee.MultipleTrusteeOperation = NO_MULTIPLE_TRUSTEE;

	TCHAR AccountName[26];
	FPlatformString::Strcpy(AccountName, TEXT("NT AUTHORITY\\LocalService"));
	Access.Trustee.ptstrName = AccountName;

	Result = SetEntriesInAcl(1, &Access, OldAcl, &NewAcl);
	if (Result != ERROR_SUCCESS)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to update data path permissions - SetEntriesInAcl failed with %d", Result);
		return false;
	}

	ON_SCOPE_EXIT{ LocalFree(NewAcl); };

	TArray<TCHAR> DataPathArr(*DataPath, DataPath.Len() + 1);

	Result = SetNamedSecurityInfo(DataPathArr.GetData(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, NewAcl, NULL);
	if (Result != ERROR_SUCCESS)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to update data path permissions - SetNamedSecurityInfo failed with %d", Result);
		return false;
	}

#endif
	return true;
}

#if PLATFORM_WINDOWS
// Grants hold P alone so a recursive permission update does not block every launch.
static TUniquePtr<FSystemWideCriticalSection> AcquireServicePreparationLock()
{
	return AcquireLifecycleLock(TEXT("ZenServerServicePreparation"), FApp::IsUnattended() ? 30.0 : 10.0, []() { return false; });
}
#endif

FZenServiceInstance::ESystemServiceStart FZenServiceInstance::ConditionalUpdateSystemServiceInstall(const FSystemServiceSettings &InSettings)
{
	FDeferredZenPrompts DeferredPrompts;
#if PLATFORM_WINDOWS
	// A visible directory grant may still be propagating; warm starts must also take P.
	TUniquePtr<FSystemWideCriticalSection> PreparationCriticalSection = AcquireServicePreparationLock();
	if (!PreparationCriticalSection || IsEngineExitRequested())
	{
		return ESystemServiceStart::NotReady;
	}
#endif
	// Recheck after unlocked grants, retaining security changes until a restart is proved.
	// Two grants bound retries if another operation keeps revoking access.
	bool bSecurityConfigChanged = false;
	for (int32 GrantCount = 0;; ++GrantCount)
	{
		bool					  bNeedsDataPathGrant = false;
		const ESystemServiceStart Start				  = RunSystemServiceAttempt(InSettings, bSecurityConfigChanged, bNeedsDataPathGrant);
		if (!bNeedsDataPathGrant)
		{
			return Start;
		}
		if (GrantCount == 2)
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Not installing the zen system service: the service account's access to '%ls' keeps being removed; retry later", *InSettings.DataPath);
			return ESystemServiceStart::NotReady;
		}
		if (IsEngineExitRequested())
		{
			return ESystemServiceStart::NotReady;
		}
		bool bGranted = false;
		{
			TOptional<FScopedSlowTask> GrantSlowTask;
			if (IsInGameThread())
			{
				GrantSlowTask.Emplace(0.0f, NSLOCTEXT("Zen", "Zen_GrantingSystemServiceAccess", "Granting the ZenServer system service access to its data directory"));
				GrantSlowTask->MakeDialog();
			}
#if WITH_LOW_LEVEL_TESTS
			if (DataPathGrantHookForTesting)
			{
				DataPathGrantHookForTesting();
			}
#endif
			bGranted = UpdateSystemServiceDataPathPermissions(InSettings.DataPath);
		}
		if (IsEngineExitRequested())
		{
			return ESystemServiceStart::NotReady;
		}
		// Not rolled back: a partial grant may be what another operation on the directory now relies on.
		if (!bGranted)
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Not installing the zen system service: access to '%ls' could not be granted to the service account; retry later", *InSettings.DataPath);
			return ESystemServiceStart::NotReady;
		}
	}
}

static bool IsCurrentRegistrationStarting(const FZenUpResult& Up, bool bVersionOutOfDate,
	bool bSecurityConfigChanged, const FString& DesiredCommandLine)
{
	return Up.IsStarting() && Up.Service && Up.Service->bInstalled && !bVersionOutOfDate
		&& (!bSecurityConfigChanged || Up.bServiceStarted)
		&& IsSameServiceCommandLine(Up.Service->CommandLine, DesiredCommandLine);
}

#if WITH_LOW_LEVEL_TESTS
bool IsCurrentRegistrationStartingForTesting(const FZenUpResult& Up, bool bVersionOutOfDate,
	bool bSecurityConfigChanged, const FString& DesiredCommandLine)
{
	return IsCurrentRegistrationStarting(Up, bVersionOutOfDate, bSecurityConfigChanged, DesiredCommandLine);
}
#endif

static bool IsCurrentRegistrationStopped(const FZenUpResult& Up, bool bRunning, bool bInstalled,
	bool bVersionOutOfDate, const FString& DesiredCommandLine)
{
	return !Up.IsStarting() && !bRunning && bInstalled && !bVersionOutOfDate && Up.Service
		&& IsSameServiceCommandLine(Up.Service->CommandLine, DesiredCommandLine);
}

void FZenServiceInstance::WriteSystemServiceRunContext(const FSystemServiceSettings& Settings, const FString& InstallPath,
	const FString& Executable, const FString& CommandLine)
{
	FZenLocalServiceRunContext Context;
	Context.Executable = Executable;
	Context.CommandlineArguments = CommandLine;
	Context.WorkingDirectory = FPaths::GetPath(InstallPath);
	Context.DataPath = Settings.DataPath;
	Context.bSystemService = true;
	if (!Context.WriteToJsonFile(*GetServiceRunContextPath()))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Could not record the zen system service's run context in '%ls'", *GetServiceRunContextPath());
	}
}

FZenServiceInstance::ESystemServiceStart FZenServiceInstance::LeaveSystemServiceStarting(const FZenUpResult& Up,
	bool bVersionCurrent, const FSystemServiceSettings& Settings, const FString& InstallPath, const FString& DesiredCommandLine)
{
	UE_LOGF(LogZenServiceInstance, Warning, "Gave up waiting for the zen system service to become ready; it is left starting");
	// Guard the context so a later initializer cannot mistake this start for an old process launch.
	if (bVersionCurrent && Up.Service && Up.Service->bInstalled
		&& FPaths::IsSamePath(Up.Service->Executable, InstallPath)
		&& IsSameServiceCommandLine(Up.Service->CommandLine, DesiredCommandLine))
	{
		WriteSystemServiceRunContext(Settings, InstallPath, Up.Service->Executable, Up.Service->CommandLine);
	}
	return ESystemServiceStart::NotReady;
}

FZenServiceInstance::ESystemServiceStart FZenServiceInstance::RunSystemServiceAttempt(const FSystemServiceSettings& InSettings, bool& bInOutSecurityConfigChanged, bool& bOutNeedsDataPathGrant)
{
	bOutNeedsDataPathGrant = false;
	FString SystemServiceInstallPath = GetSystemServiceInstallPath(InSettings);
	FString SystemUtilityInstallPath = GetSystemUtilityInstallPath(InSettings);
	FString SystemVersionCache = GetSystemServiceVersionCachePath(InSettings);

	FString InTreeUtilityPath = GetInTreeUtilityPath();
	FString InTreeServicePath = GetInTreeServicePath();
	FString InTreeVersionCache = GetInTreeVersionCache();

	FString Output;
	int ReturnCode;

	// Exit abandonment is not a service failure requiring a fallback prompt.
	auto FailUnlessExiting = [](TFunctionRef<void()> Prompt)
	{
		if (IsEngineExitRequested())
		{
			return ESystemServiceStart::NotReady;
		}
		Prompt();
		return ESystemServiceStart::Failed;
	};
	// Lock before reading configuration: a concurrent launch or delete would invalidate those decisions.
	const auto LaunchCriticalSection = AcquireLifecycleLock(TEXT("ZenServerLaunch"), FApp::IsUnattended() ? 30.0 : 10.0, []() { return false; });
	if (!LaunchCriticalSection)
	{
		return ESystemServiceStart::NotReady;
	}
	if (IsEngineExitRequested())
	{
		return ESystemServiceStart::NotReady;
	}
	const auto InstallCriticalSection = AcquireLifecycleLock(TEXT("ZenServerInstall"), FApp::IsUnattended() ? 30.0 : 10.0, []() { return false; });
	if (!InstallCriticalSection)
	{
		return ESystemServiceStart::NotReady;
	}
	if (IsEngineExitRequested())
	{
		return ESystemServiceStart::NotReady;
	}

	FString SystemInstallPath = GetSystemInstallPath(InSettings);
	// Stopping the service needs elevation, so the configuration is written first and the restart owed
	// to it is kept on disk until a (re)start proves the service loaded it; a later initializer sees
	// an unchanged file and would otherwise reuse the stale service. The marker lands before the
	// configuration changes, so an attempt interrupted between the two still owes the restart.
	const FString SecurityRestartMarkerPath = GetSecurityConfigPath(SystemInstallPath) + TEXT(".restart-pending");
	auto		  MarkSecurityConfigApplied = [&SecurityRestartMarkerPath]()
	{
		IFileManager::Get().Delete(*SecurityRestartMarkerPath, /*RequireExists*/ false, /*EvenReadOnly*/ false, /*Quiet*/ true);
	};
	bool						bRestartMarkerFailed = false;
	const ESecurityConfigUpdate SecurityConfigUpdate = ConditionalUpdateSecurityConfig(InSettings.RemoteNetworkService, SystemInstallPath,
		[&SecurityRestartMarkerPath, &bRestartMarkerFailed]()
		{
			bRestartMarkerFailed = !FFileHelper::SaveStringToFile(TEXT("restart"), *SecurityRestartMarkerPath)
								|| !IFileManager::Get().FileExists(*SecurityRestartMarkerPath);
			return !bRestartMarkerFailed;
		});
	if (bRestartMarkerFailed)
	{
		// Nothing changed; the intact service keeps serving and fallback would only crowd it.
		UE_LOGF(LogZenServiceInstance,
				Display,
				"Not changing the zen system service security configuration: '%ls' could not be written to record the restart it requires; retry later",
				*SecurityRestartMarkerPath);
		return ESystemServiceStart::NotReady;
	}
	if (SecurityConfigUpdate == ESecurityConfigUpdate::Failed)
	{
		return FailUnlessExiting([]() { PromptUserOfFailedSystemServiceInstall(); });
	}
	bInOutSecurityConfigChanged |= SecurityConfigUpdate == ESecurityConfigUpdate::Changed || IFileManager::Get().FileExists(*SecurityRestartMarkerPath);
	FString SecurityConfigPath = (InSettings.RemoteNetworkService == ERemoteNetworkService::GeneratedStaticKey) ? GetSecurityConfigPath(SystemInstallPath) : FString();

	FString RunningExecutable;
	FString RunningCommandLine;
	uint16 RunningPort;

	TArray<FServicePluginSettings> Plugins;
	FString DesiredCommandLine = DetermineCmdLineWithoutTransientComponents(InSettings.DataPath, InSettings.ExtraArgs, Plugins, InSettings.bSendUnattendedBugReports, InSettings.RemoteNetworkService, InSettings.DesiredPort, SecurityConfigPath);

	// Stop a recorded process holder first so service start needs at most one elevation prompt.
	FZenLocalServiceRunContext RecordedContext;
	const bool				   bHaveRecordedContext = RecordedContext.ReadFromJsonFile(*GetServiceRunContextPath());
	const bool bRecordedProcessMode = bHaveRecordedContext && !FPaths::IsSamePath(RecordedContext.GetExecutable(), SystemServiceInstallPath);
	if (bRecordedProcessMode && !ShutDownZenServerProcessLockingDataDir(InSettings.DataPath))
	{
		return FailUnlessExiting([&InSettings]() { PromptUserOfFailedShutDownOfExistingProcess(InSettings.DesiredPort); });
	}
	// Avoid prompting to start a registration that will be replaced by installation.
	const TOptional<bool> bInstalledVersionOutOfDate = IsInstallVersionOutOfDate(InTreeUtilityPath, SystemUtilityInstallPath, InTreeServicePath, SystemServiceInstallPath, InTreeVersionCache, SystemVersionCache);
	if (!bInstalledVersionOutOfDate.IsSet())
	{
		return ESystemServiceStart::NotReady;
	}
	const bool bInstalledVersionCurrent = FPaths::FileExists(SystemUtilityInstallPath) && !*bInstalledVersionOutOfDate;
	const bool bStartWorthElevating = bInstalledVersionCurrent
		&& (!bHaveRecordedContext || bRecordedProcessMode || IsSameServiceCommandLine(RecordedContext.GetCommandlineArguments(), DesiredCommandLine));
	// The service block avoids a separate registration query on the warm path.
	auto RunServiceUp = [&InSettings, &MarkSecurityConfigApplied](bool bAllowElevation)
	{
		FZenUpResult Up = RunZenUpService(InSettings.DataPath, InSettings.DesiredPort, bAllowElevation, []() { return IsEngineExitRequested(); });
		// AutoLaunch owns the service port: a server of another directory holding it is stopped, addressed
		// by its directory and session, and the wait resumed once. A holder that survives stays reported.
		if (Up.ServicePortHolder && !Up.bWaitAbandoned && !IsEngineExitRequested()
			&& ShutDownZenServerProcessLockingDataDir(Up.ServicePortHolder->DataPath, &Up.ServicePortHolder->SessionId))
		{
			const bool bStartedBeforeStop = Up.bServiceStarted;
			Up = RunZenUpService(InSettings.DataPath, InSettings.DesiredPort, /*bAllowElevation*/ false, []() { return IsEngineExitRequested(); });
			// The registration that start loaded is the one now waited for.
			Up.bServiceStarted |= bStartedBeforeStop;
		}
#if WITH_LOW_LEVEL_TESTS
		if (ServiceUpResultFilterForTesting)
		{
			ServiceUpResultFilterForTesting(Up);
		}
#endif
		// A start this wait performed loaded the configuration on disk.
		if (Up.bServiceStarted)
		{
			MarkSecurityConfigApplied();
		}
		return Up;
	};
	FZenUpResult ServiceUp = RunServiceUp(bStartWorthElevating);
	if (IsEngineExitRequested() || ServiceUp.bWaitAbandoned)
	{
		return ServiceUp.IsStarting()
			? LeaveSystemServiceStarting(ServiceUp, bInstalledVersionCurrent, InSettings, SystemServiceInstallPath, DesiredCommandLine)
			: ESystemServiceStart::NotReady;
	}
	if (ServiceUp.ServicePortHolder)
	{
		return FailUnlessExiting([&InSettings]() { PromptUserOfFailedShutDownOfExistingProcess(InSettings.DesiredPort); });
	}
	bool bIsServiceRunning = ServiceUp.Service
		? InterpretSystemServiceStatus(*ServiceUp.Service, RunningExecutable, RunningCommandLine, RunningPort)
		: DetermineSystemServiceInfo(InTreeUtilityPath, RunningExecutable, RunningCommandLine, RunningPort);
	const bool bIsServiceInstalled = bIsServiceRunning || (ServiceUp.Service && ServiceUp.Service->bInstalled);
	const bool bIsVersionOutOfDate = bIsServiceInstalled && !bInstalledVersionCurrent;
	if (IsCurrentRegistrationStarting(ServiceUp, bIsVersionOutOfDate, bInOutSecurityConfigChanged, DesiredCommandLine))
	{
		return LeaveSystemServiceStarting(ServiceUp, !bIsVersionOutOfDate, InSettings, SystemServiceInstallPath, DesiredCommandLine);
	}
	if (!bStartWorthElevating && IsCurrentRegistrationStopped(ServiceUp, bIsServiceRunning, bIsServiceInstalled, bIsVersionOutOfDate, DesiredCommandLine))
	{
		ServiceUp = RunServiceUp(/*bAllowElevation*/ true);
		if (IsEngineExitRequested() || ServiceUp.bWaitAbandoned)
		{
			return ServiceUp.IsStarting()
				? LeaveSystemServiceStarting(ServiceUp, !bIsVersionOutOfDate, InSettings, SystemServiceInstallPath, DesiredCommandLine)
				: ESystemServiceStart::NotReady;
		}
		if (ServiceUp.ServicePortHolder)
		{
			return FailUnlessExiting([&InSettings]() { PromptUserOfFailedShutDownOfExistingProcess(InSettings.DesiredPort); });
		}
		bIsServiceRunning = ServiceUp.Service && InterpretSystemServiceStatus(*ServiceUp.Service, RunningExecutable, RunningCommandLine, RunningPort);
		if (IsCurrentRegistrationStarting(ServiceUp, bIsVersionOutOfDate, bInOutSecurityConfigChanged, DesiredCommandLine))
		{
			return LeaveSystemServiceStarting(ServiceUp, !bIsVersionOutOfDate, InSettings, SystemServiceInstallPath, DesiredCommandLine);
		}
	}
	auto InspectDataPathAccess = [&InSettings]()
	{
		EDataPathAccess DataPathAccess = InspectSystemServiceDataPathAccess(InSettings.DataPath);
#if WITH_LOW_LEVEL_TESTS
		if (DataPathAccessFilterForTesting)
		{
			DataPathAccessFilterForTesting(DataPathAccess);
		}
#endif
		return DataPathAccess;
	};
	if (IsCurrentRegistrationStopped(ServiceUp, bIsServiceRunning, bIsServiceInstalled, bIsVersionOutOfDate, DesiredCommandLine))
	{
		// A service that cannot read its data directory stops again at once; the grant is the repair.
		if (InspectDataPathAccess() == EDataPathAccess::NeedsGrant)
		{
			bOutNeedsDataPathGrant = true;
			return ESystemServiceStart::NotReady;
		}
		UE_LOGF(LogZenServiceInstance,
				Warning,
				"The zen system service could not be started: %ls",
				ServiceUp.ServiceError.IsEmpty() ? TEXT("it is not running") : *ServiceUp.ServiceError);
		return FailUnlessExiting([]() { PromptUserOfFailedSystemServiceInstall(); });
	}
	// A start under way with no registration to compare: nothing may be installed over it.
	if (ServiceUp.IsStarting() && !ServiceUp.Service)
	{
		return LeaveSystemServiceStarting(ServiceUp, !bIsVersionOutOfDate, InSettings, SystemServiceInstallPath, DesiredCommandLine);
	}
	// Security changes require a restart unless this wait started the selected registration.
	const bool bRunningOnStaleSecurityConfig = bInOutSecurityConfigChanged && (bIsServiceRunning || ServiceUp.IsStarting()) && !ServiceUp.bServiceStarted;
	// Starting alone does not require reinstall; configuration and version do.
	const bool bServiceNeedsUpdate =
		!bIsServiceRunning || !IsSameServiceCommandLine(RunningCommandLine, DesiredCommandLine) || bIsVersionOutOfDate || bRunningOnStaleSecurityConfig;

	if (bServiceNeedsUpdate)
	{
		// Grant permissions outside L/I before making machine changes; unknown access cannot authorize fallback.
		switch (InspectDataPathAccess())
		{
		case EDataPathAccess::Ready:
		case EDataPathAccess::Missing:
			break;
		case EDataPathAccess::NeedsGrant:
			bOutNeedsDataPathGrant = true;
			return ESystemServiceStart::NotReady;
		case EDataPathAccess::Error:
			UE_LOGF(LogZenServiceInstance, Warning, "Not installing the zen system service: the permissions of '%ls' could not be inspected; retry later", *InSettings.DataPath);
			return ESystemServiceStart::NotReady;
		}

		FZenInstance Incumbent;
		const EZenPortQuery PortQuery = TryGetLocalServiceOnPort(InSettings.DesiredPort, Incumbent);
		if (PortQuery == EZenPortQuery::QueryFailed)
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Not installing the zen system service: occupancy on port %u is unknown", InSettings.DesiredPort);
			return ESystemServiceStart::NotReady;
		}
		const bool bHaveIncumbent = PortQuery == EZenPortQuery::Found;
		// Lookup uses the desired port, not the effective port of a relocated service. Installation restarts it.
		bool bIsServiceRunningOnPort = (bIsServiceRunning && bHaveIncumbent && RunningPort == InSettings.DesiredPort);
		// service install stops its own incumbent; unrelated process holders need an explicit stop.
		if (bHaveIncumbent && !bIsServiceRunningOnPort)
		{
			// Its directory and session re-address it across slices; a bare pid cannot be.
			const bool bStopped = Incumbent.DataPath.IsEmpty() ? ShutdownZenServerProcess(Incumbent.Pid, &Incumbent.SessionId)
															   : ShutDownZenServerProcessLockingDataDir(Incumbent.DataPath, &Incumbent.SessionId);
			if (!bStopped)
			{
				return FailUnlessExiting([&InSettings]() { PromptUserOfFailedShutDownOfExistingProcess(InSettings.DesiredPort); });
			}
		}

		FZenVerbCommand InstallCommand(TEXTVIEW("service install"), EZenCrashHandler::Enabled);
		InstallCommand.Flag(TEXTVIEW("--full")).PathOption(TEXTVIEW("--install-path"), SystemInstallPath);
#if PLATFORM_LINUX
		InstallCommand.Option(TEXTVIEW("--user"), FPlatformProcess::UserName(false));
#endif
		if (RefuseInvalidPath(InstallCommand))
		{
			return ESystemServiceStart::NotReady;
		}

		TOptional<FScopedSlowTask> InstallSlowTask;
		if (IsInGameThread())
		{
			InstallSlowTask.Emplace(0.0f, NSLOCTEXT("Zen", "Zen_InstallingSystemService", "Installing the ZenServer system service"));
			InstallSlowTask->MakeDialog();
		}
		// Do not begin installation during exit or while an abandoned service start may still be running.
		if (IsEngineExitRequested() || ServiceUp.bWaitAbandoned)
		{
			return ESystemServiceStart::NotReady;
		}
		bool bInstallAbandoned = false;
		if (!RunZenUtilityElevated(InTreeUtilityPath, InstallCommand.ToString(), Output, ReturnCode, DesiredCommandLine, &bInstallAbandoned))
		{
			// An abandoned launcher may leave the elevated installer changing the registration; fallback cannot share the machine with it.
			if (bInstallAbandoned)
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Gave up waiting for the zen system service installation; it may still be in progress");
				return ESystemServiceStart::NotReady;
			}
			return FailUnlessExiting([]() { PromptUserOfFailedSystemServiceInstall(); });
		}

		if (ReturnCode != 0)
		{
			return FailUnlessExiting([]() { PromptUserNeedsElevatedPermissions(); });
		}
		MarkSecurityConfigApplied();

		ServiceUp = RunServiceUp(/*bAllowElevation*/ false);
		if (IsEngineExitRequested() || ServiceUp.bWaitAbandoned)
		{
			return ServiceUp.IsStarting()
				? LeaveSystemServiceStarting(ServiceUp, true, InSettings, SystemServiceInstallPath, DesiredCommandLine)
				: ESystemServiceStart::NotReady;
		}
		bIsServiceRunning = ServiceUp.Service
			? InterpretSystemServiceStatus(*ServiceUp.Service, RunningExecutable, RunningCommandLine, RunningPort)
			: DetermineSystemServiceInfo(SystemUtilityInstallPath, RunningExecutable, RunningCommandLine, RunningPort);
	}

	// A successful reinstall can leave a queued start reporting stopped.
	if (ServiceUp.IsStarting())
	{
		return LeaveSystemServiceStarting(ServiceUp, bServiceNeedsUpdate || !bIsVersionOutOfDate, InSettings, SystemServiceInstallPath, DesiredCommandLine);
	}

	if (!bIsServiceRunning)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Unknown error starting Unreal Zen Storage Server");
		return ESystemServiceStart::Failed;
	}

	if (ServiceUp.bServiceStarted)
	{
		UE_LOGF(LogZenServiceInstance, Display, "Started the zen system service");
	}

	// The service manager owns lifetime; sponsor attachment is ineffective.

	// Registration holds the desired port; use the verified service endpoint after relocation.
	uint16 ServingPort = RunningPort;
	if (ServiceUp.WasReused() && ServiceUp.Port != 0)
	{
		ServingPort = ServiceUp.Port;
	}
	else
	{
		UE_LOGF(LogZenServiceInstance,
				Log,
				"zen up --service did not confirm the system service (%ls%ls); asking its data directory for the port",
				ServiceUp.Outcome.IsEmpty() ? TEXT("no result") : *ServiceUp.Outcome,
				ServiceUp.ServiceError.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(": %ls"), *ServiceUp.ServiceError));
		if (uint16 ServedPort = 0; TryGetLocalServicePort(*InSettings.DataPath, ServedPort))
		{
			ServingPort = ServedPort;
		}
		else
		{
			// The configured port is where the service was told to listen, not where it does; a
			// relocated service leaves that port to whatever occupies it.
			UE_LOGF(LogZenServiceInstance, Warning, "The zen system service's port could not be verified for '%ls'; not publishing an endpoint", *InSettings.DataPath);
			return ESystemServiceStart::NotReady;
		}
	}
	if (ServingPort != RunningPort)
	{
		UE_LOGF(LogZenServiceInstance,
				Display,
				"The zen system service is listening on port %u, not the port %u it is configured with",
				ServingPort,
				RunningPort);
	}

	Endpoint = FZenServiceEndpoint(TEXT("[::1]"), ServingPort);
	// Even a service endpoint can be recycled; retain its expected directory for identity checks.
	ExpectedDataDir = InSettings.DataPath;

	WriteSystemServiceRunContext(InSettings, SystemServiceInstallPath, RunningExecutable, RunningCommandLine);

	bHasLaunchedSystemService = true;

	// Reaching here means the registration is current or was just replaced; no restart is owed.
	MarkSecurityConfigApplied();
	return ESystemServiceStart::Running;
}

bool
FZenServiceInstance::ConditionalUpdateLocalInstallLaunchLockHeld(FServiceAutoLaunchSettings::EInstallMode InstallMode)
{
	bool bNeedsPluginUpdate = FParse::Param(FCommandLine::Get(), TEXT("ForceZenPluginsInstall"));

	// Record this workspace's plugin references even without a plugin update.
	TArray<FInstalledPluginInfo> InstalledPluginInfo = ReadInstalledPluginInfo();
	bNeedsPluginUpdate = UpdateInstalledPluginInfo(InstalledPluginInfo, Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().Plugins) || bNeedsPluginUpdate;
	// A deferred plugin update is not recorded as installed.
	bool bPluginUpdateDeferred = false;
	ON_SCOPE_EXIT
	{
		if (!bPluginUpdateDeferred)
		{
			WriteInstalledPluginInfo(InstalledPluginInfo);
		}
	};

	if (InstallMode == FServiceAutoLaunchSettings::EInstallMode::Link)
	{
		const FString LinkPath = GetServiceLinkPath();
		IFileManager& FileManager = IFileManager::Get();

		bool LinkIsValid = false;
		const FZenServiceLink Link = FZenServiceLink::Read(LinkPath);
		if (Link)
		{
			if (!FileManager.FileExists(*Link.ServicePath))
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Found service link file '%ls' pointing to unreachable service executable '%ls'", *LinkPath, *Link.ServicePath);
			}
			else if (!FileManager.FileExists(*Link.UtilityPath))
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Found service link file '%ls' pointing to unreachable utility executable '%ls'", *LinkPath, *Link.UtilityPath);
			}
			else
			{
				LinkIsValid = true;
			}
		}
		else if (FileManager.FileExists(*LinkPath))
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Found invalid service link file '%ls', ignoring it", *LinkPath);
		}
		
		FString InTreeServicePath = GetInTreeServicePath();
		// Matching in-tree link/version needs no occupancy probe unless plugins must change.
		if (LinkIsValid && InTreeServicePath == Link.ServicePath && !bNeedsPluginUpdate && Link.Version
			&& GetZenVersion(GetInTreeUtilityPath(), InTreeServicePath, GetInTreeVersionCache()) == Link.Version)
		{
			WriteLocalPluginsConfig();
			UE_LOGF(LogZenServiceInstance, Log, "Service link '%ls' pointing to '%ls', version %ls is current", *LinkPath, *Link.ServicePath, *Link.Version.ToString(false));
			return true;
		}
		auto KeepOccupiedLink = [this, bNeedsPluginUpdate, &bPluginUpdateDeferred, &Link, &LinkPath](const FImageOccupancy& Occupancy)
		{
			if (!Occupancy.IsImageInUse())
			{
				return false;
			}
			if (bNeedsPluginUpdate)
			{
				const bool bStopped = Occupancy.bHaveIdentifiedMatch
					&& (Occupancy.DataPath.IsEmpty() ? ShutdownZenServerProcess(Occupancy.Pid, &Occupancy.SessionId)
													 : ShutDownZenServerProcessLockingDataDir(Occupancy.DataPath, &Occupancy.SessionId));
				if (bStopped)
				{
					UE_LOGF(LogZenServiceInstance, Log, "Plugin update required - stopped running service at '%ls'", *Link.ServicePath);
					WriteLocalPluginsConfig();
				}
				else
				{
					// Nothing recorded or copied: the next start retries the update.
					UE_LOGF(LogZenServiceInstance, Warning, "Plugin update at '%ls' deferred: the running instance could not be %ls", *Link.ServicePath,
							Occupancy.bHaveIdentifiedMatch ? TEXT("stopped") : TEXT("identified"));
					bPluginUpdateDeferred = true;
				}
			}
			else if (!Occupancy.bHaveIdentifiedMatch)
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Update/verification of '%ls' deferred until occupancy can be established; retaining the linked install", *Link.ServicePath);
			}
			else
			{
				UE_LOGF(LogZenServiceInstance, Log, "Service link '%ls' to '%ls', version %ls is running", *LinkPath, *Link.ServicePath, *Link.Version.ToString(false));
			}
			return true;
		};
		if (LinkIsValid && InTreeServicePath == Link.ServicePath)
		{
			// An unchanged executable with changed plugins needs a restart, not a service reinstall.
			const FImageOccupancy Occupancy = QueryImageOccupancy(InTreeServicePath);
			if (KeepOccupiedLink(Occupancy))
			{
				return true;
			}
		}

		FString InTreeUtilityPath = GetInTreeUtilityPath();
		FZenVersion InTreeVersion;
		if (!GetZenVersion(InTreeUtilityPath, InTreeVersion))
		{
			// A probe abandoned at engine exit is no broken binary.
			if (!IsEngineExitRequested())
			{
				PromptUserToSyncInTreeVersion(InTreeServicePath);
			}
			return false;
		}
		if (LinkIsValid)
		{
			if (Link.Version < InTreeVersion)
			{
				UE_LOGF(LogZenServiceInstance, Display, "Installing service link '%ls' to '%ls', version %ls", *LinkPath, *InTreeServicePath, *InTreeVersion.ToString(false));
			}
			else
			{
				// The identical in-tree path was already queried; reuse its free result.
				const FImageOccupancy Occupancy =
					(InTreeServicePath == Link.ServicePath) ? FImageOccupancy() : QueryImageOccupancy(Link.ServicePath);
				if (KeepOccupiedLink(Occupancy))
				{
					return true;
				}

				// Reuse the in-tree version probe when the link names the same utility.
				FZenVersion LinkedVersion;
				bool bLinkedVersionValid;
				if (Link.UtilityPath == InTreeUtilityPath)
				{
					LinkedVersion = InTreeVersion;
					bLinkedVersionValid = true;
				}
				else
				{
					bLinkedVersionValid = GetZenVersion(Link.UtilityPath, LinkedVersion);
				}
				if (bLinkedVersionValid)
				{
					if (LinkedVersion == Link.Version)
					{
						WriteLocalPluginsConfig();
						UE_LOGF(LogZenServiceInstance, Display, "Service link '%ls' pointing to '%ls', version %ls is up to date", *LinkPath, *Link.ServicePath, *Link.Version.ToString(false));
						return true;
					}
					else
					{
						UE_LOGF(LogZenServiceInstance, Display, "Updating service link '%ls' to '%ls', version %ls (link '%ls', version %ls does not match executable version %ls)", *LinkPath, *InTreeServicePath, *InTreeVersion.ToString(false), *Link.ServicePath, *Link.Version.ToString(false), *LinkedVersion.ToString(false));
					}
				}
				else
				{
					UE_LOGF(LogZenServiceInstance, Display, "Updating service link '%ls' to '%ls', version %ls (link '%ls', version %ls pointing to invalid executable)", *LinkPath, *InTreeServicePath, *InTreeVersion.ToString(false), *Link.ServicePath, *Link.Version.ToString(false));
				}
			}
		}

		FZenServiceLink NewLink{ .ServicePath = InTreeServicePath, .UtilityPath = InTreeUtilityPath, .Version = InTreeVersion };
		if (!FZenServiceLink::Write(NewLink, LinkPath))
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Failed to update service link file '%ls'", *LinkPath);
			return false;
		}

		FString ServiceCopyInstallPath = GetServiceCopyInstallPath();
		if (FileManager.FileExists(*ServiceCopyInstallPath))
		{
			ShutDownZenServerProcessExecutable(ServiceCopyInstallPath);
		}

		WriteLocalPluginsConfig();

		TArray<FString> FilesToCleanUp{ GetUtilityCopyInstallPath(), ServiceCopyInstallPath, GetInstallVersionCachePath() };
#if PLATFORM_WINDOWS
		FilesToCleanUp.Add(FPaths::SetExtension(FilesToCleanUp[0], TEXT("pdb")));
		FilesToCleanUp.Add(FPaths::SetExtension(FilesToCleanUp[1], TEXT("pdb")));
#endif
		for (const FString& FileToCleanUp : FilesToCleanUp)
		{
			// A running server can prevent cleanup; retry next startup.
			if (!AttemptFileDeleteWithRetries(*FileToCleanUp, 1.0))
			{
				UE_LOGF(LogZenServiceInstance, Log, "Failed cleaning up file {%ls} (not critical)", *FileToCleanUp);
			}
		}

		UE_LOGF(LogZenServiceInstance, Display, "Installed service link '%ls' to '%ls', version %ls", *LinkPath, *InTreeServicePath, *InTreeVersion.ToString(false));
		return true;
	}
	else if (InstallMode == FServiceAutoLaunchSettings::EInstallMode::Copy)
	{
		FString InTreeUtilityPath = GetInTreeUtilityPath();
		FString InstallUtilityPath = GetUtilityCopyInstallPath();
		FString InTreeVersionCache = GetInTreeVersionCache();

		FString InTreeServicePath = GetInTreeServicePath();
		FString InstallServicePath = GetServiceCopyInstallPath();
		FString InstallVersionCache = GetInstallVersionCachePath();

		FZenVersion VersionToInstall;

		IFileManager& FileManager = IFileManager::Get();

		bool bMainExecutablesUpdated = false;
		const TOptional<bool> bInstallOutOfDate = IsInstallVersionOutOfDate(InTreeUtilityPath, InstallUtilityPath, InTreeServicePath, InstallServicePath, InTreeVersionCache, InstallVersionCache, &VersionToInstall);
		if (!bInstallOutOfDate.IsSet())
		{
			return false;
		}
		if (*bInstallOutOfDate)
		{
			UE_LOGF(LogZenServiceInstance, Display, "Installing service version '%ls', from '%ls' to '%ls'", *VersionToInstall.ToString(), *InTreeServicePath, *InstallServicePath);
			if (!ShutDownZenServerProcessExecutable(InstallServicePath))
			{
				PromptUserToStopRunningServerInstanceForUpdate(InstallServicePath);
				return false;
			}

			// File replacement can fail briefly even after the process exits.
			if (!AttemptFileCopyWithRetries(*InstallServicePath, *InTreeServicePath, 5.0))
			{
				PromptUserToStopRunningServerInstanceForUpdate(InstallServicePath);
				return false;
			}

			if (!AttemptFileCopyWithRetries(*InstallUtilityPath, *InTreeUtilityPath, 5.0))
			{
				PromptUserToStopRunningServerInstanceForUpdate(InstallServicePath);
				return false;
			}

			AttemptFileCopyWithRetries(*InstallVersionCache, *InTreeVersionCache, 1.0);

			WriteLocalPluginsConfig();

			bMainExecutablesUpdated = true;

			UE_LOGF(LogZenServiceInstance, Display, "Installed service version '%ls' from '%ls' to '%ls'", *VersionToInstall.ToString(), *InTreeServicePath, *InstallServicePath);
		}
		else
		{
			UE_LOGF(LogZenServiceInstance, Display, "Installed service at '%ls' is up to date", *InstallServicePath);
		}

		if (bNeedsPluginUpdate && !bMainExecutablesUpdated)
		{
			if (!ShutDownZenServerProcessExecutable(InstallServicePath))
			{
				PromptUserToStopRunningServerInstanceForUpdate(InstallServicePath);
				return false;
			}

			WriteLocalPluginsConfig();
			return true;
		}

#if PLATFORM_WINDOWS
		struct FZenExecutable
		{
			FString& InTreeFilePath;
			FString& InstallFilePath;
		};
		const FZenExecutable ZenExecutables[] = {
			{InTreeServicePath, InstallServicePath},
			{InTreeUtilityPath, InstallUtilityPath},
		};
		for (const FZenExecutable& Executable : ZenExecutables)
		{
			FString InTreeSymbolFilePath = FPaths::SetExtension(Executable.InTreeFilePath, TEXT("pdb"));
			FString InstallSymbolFilePath = FPaths::SetExtension(Executable.InstallFilePath, TEXT("pdb"));

			if (FileManager.FileExists(*InTreeSymbolFilePath) && (bMainExecutablesUpdated || !FileManager.FileExists(*InstallSymbolFilePath)))
			{
				AttemptFileCopyWithRetries(*InstallSymbolFilePath, *InTreeSymbolFilePath, 1.0);
			}
		}
#endif

		FString InTreeCrashpadHandlerFilePath = GetInTreeCrashpadHandlerFilePath();
		FString InstallCrashpadHandlerFilePath = GetInstallCrashpadHandlerFilePath(InTreeCrashpadHandlerFilePath);

		if (FileManager.FileExists(*InTreeCrashpadHandlerFilePath) && (bMainExecutablesUpdated || !FileManager.FileExists(*InstallCrashpadHandlerFilePath)))
		{
			AttemptFileCopyWithRetries(*InstallCrashpadHandlerFilePath, *InTreeCrashpadHandlerFilePath, 1.0);
		}

		FString InTreeOidcTokenPath = GetInTreeOidcTokenPath();
		FString InstallOidcTokenPath = GetInstallOidcTokenPath();

		if (FileManager.FileExists(*InTreeOidcTokenPath) && (bMainExecutablesUpdated || !FileManager.FileExists(*InstallOidcTokenPath)))
		{
			if (!AttemptFileCopyWithRetries(*InstallOidcTokenPath, *InTreeOidcTokenPath, 1.0))
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Failed to update OidcToken executable");
			}
		}

		const FString LinkPath = GetServiceLinkPath();
		if (FZenServiceLink Link = FZenServiceLink::Read(LinkPath); Link)
		{
			// The link keeps lookups aimed at the executable that still runs.
			if (!ShutDownZenServerProcessExecutable(Link.ServicePath))
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Keeping {%ls}: the zenserver running from the linked install could not be stopped", *LinkPath);
			}
			else if (!AttemptFileDeleteWithRetries(*LinkPath, 1.0))
			{
				UE_LOGF(LogZenServiceInstance, Log, "Failed cleaning up file {%ls} (not critical)", *LinkPath);
			}
		}

		return true;
	}
	else
	{
		return false;
	}
}

void
FZenServiceInstance::WriteLocalPluginsConfig()
{
#if PLATFORM_WINDOWS
	TConstArrayView<FServicePluginSettings> PluginsSettings = Settings.SettingsVariant.Get<FServiceAutoLaunchSettings>().Plugins;

	TArray<TSharedPtr<FJsonValue>> JsonArray;

	for (const FServicePluginSettings& PluginSettings : PluginsSettings)
	{
		FString InstallPath = FPaths::Combine(GetLocalInstallPath(), FPaths::GetCleanFilename(PluginSettings.AbsPath));

		if (PluginSettings.bNeedsInstall)
		{
			if (!AttemptFileCopyWithRetries(*InstallPath, *PluginSettings.AbsPath, 5.0))
			{
				UE_LOGF(LogZenServiceInstance, Warning, "Failed to copy plugin '%ls' to '%ls' - plugin will be skipped", *PluginSettings.AbsPath, *InstallPath);
				continue;
			}
		}

		TSharedPtr<FJsonObject> JsonObject = MakeShareable(new FJsonObject);

		JsonObject->SetStringField(TEXT("name"), InstallPath); // Absolute plugin names are accepted by zenserver.
		for (const TPair<FName, FString>& Option: PluginSettings.Options)
		{
			JsonObject->SetStringField(Option.Key.ToString(), Option.Value);
		}

		TSharedPtr<FJsonValueObject> JsonValueObject = MakeShareable(new FJsonValueObject(MoveTemp(JsonObject)));
		JsonArray.Add(JsonValueObject);
	}

	FString OutputString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	if (!FJsonSerializer::Serialize(JsonArray, Writer))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to serialize the plugin configuration");
		return;
	}

	const FString OutputPath = GetServicePluginsConfigPath();
	UE_LOGF(LogZenServiceInstance, Display, "Writing plugin configuration to '%ls'", *OutputPath);
	if (!FFileHelper::SaveStringToFile(OutputString, *OutputPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Failed to write the plugin configuration to '%ls'", *OutputPath);
	}
#endif
}

bool
FZenServiceInstance::AutoLaunch(const FServiceAutoLaunchSettings& InSettings, const FString& ExecutablePath, const FString& ExecutionContextFilePath, FZenServiceEndpoint& OutEndpoint, FSystemServiceMigration* Migration, bool* bOutRefused)
{
	if (bOutRefused != nullptr)
	{
		*bOutRefused = false;
	}
	FString WorkingDirectory = FPaths::GetPath(ExecutablePath);
	FString SecurityConfigPath = (InSettings.RemoteNetworkService == ERemoteNetworkService::GeneratedStaticKey) ? GetSecurityConfigPath(GetLocalInstallPath()) : FString();

	// Reuse these arguments for comparison and launch; link installs must locate OidcToken.exe explicitly.
	FString ParmsWithoutTransients = DetermineCmdLineWithoutTransientComponents(InSettings.DataPath, InSettings.ExtraArgs, InSettings.Plugins, InSettings.bSendUnattendedBugReports, InSettings.RemoteNetworkService, InSettings.DesiredPort, SecurityConfigPath);
	if (InSettings.InstallMode == FServiceAutoLaunchSettings::EInstallMode::Link)
	{
		ParmsWithoutTransients.Appendf(TEXT(" --oidctoken-exe-path \"%s\""), *GetInTreeOidcTokenPath());
	}

	// Preserve user-selected data paths; only unused default-path migrations permit cleanup.
	if (InSettings.bIsDefaultDataPath && InSettings.bIsDefaultSharedRunContext)
	{
		EnsureEditorSettingsConfigLoaded();
		FString InUseDefaultDataPath;
		if (!GConfig->GetString(TEXT("/Script/UnrealEd.ZenServerSettings"), TEXT("InUseDefaultDataPath"), InUseDefaultDataPath, GEditorSettingsIni))
		{
			InUseDefaultDataPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::ApplicationSettingsDir(), TEXT("Zen\\Data")));
		}
		if (!InUseDefaultDataPath.IsEmpty() && !FPaths::IsSamePath(InUseDefaultDataPath, InSettings.DataPath) && !IsLocalServiceDataDirInUse(*InUseDefaultDataPath))
		{
			UE_LOGF(LogZenServiceInstance, Display, "Migrating default data path from '%ls' to '%ls'.  Old location will be deleted.", *InUseDefaultDataPath, *InSettings.DataPath);
			IFileManager::Get().DeleteDirectory(*InUseDefaultDataPath, false, true);
		}
	}

	FZenLocalServiceRunContext EffectiveRunContext;
	EffectiveRunContext.Executable = ExecutablePath;
	EffectiveRunContext.CommandlineArguments = ParmsWithoutTransients;
	EffectiveRunContext.WorkingDirectory = WorkingDirectory;
	EffectiveRunContext.DataPath = InSettings.DataPath;
	EffectiveRunContext.bShowConsole = InSettings.bShowConsole;
	EffectiveRunContext.bLimitProcessLifetime = InSettings.bLimitProcessLifetime;

	// UE owns argument equivalence; zen cannot compare the recorded launch context.
	if (InSettings.bIsDefaultSharedRunContext)
	{
		FZenLocalServiceRunContext CurrentRunContext;
		const bool bReadCurrentContextOK = CurrentRunContext.ReadFromJsonFile(*ExecutionContextFilePath);
		if (bReadCurrentContextOK && (EffectiveRunContext == CurrentRunContext))
		{
			UE_LOGF(LogZenServiceInstance, Log, "Recorded run context for port %u matches our settings, reusing any running instance", InSettings.DesiredPort);
		}
		else
		{
			FString JsonTcharText;
			{
				TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&JsonTcharText);
				Writer->WriteObjectStart();
				Writer->WriteObjectStart("Current");
				CurrentRunContext.WriteToJson(*Writer);
				Writer->WriteObjectEnd();
				Writer->WriteObjectStart("Desired");
				EffectiveRunContext.WriteToJson(*Writer);
				Writer->WriteObjectEnd();
				Writer->WriteObjectEnd();
				Writer->Close();
			}
			UE_LOGF(LogZenServiceInstance, Log, "Run context for port %u differs from our settings, stopping any instance holding '%ls'\n{%ls}", InSettings.DesiredPort, *InSettings.DataPath, *JsonTcharText);
			// Service contexts name the system install and must pass through migration.
			if (bool bStoppedService = false; !SettleSystemServiceMigrationLaunchLockHeld(Migration, bStoppedService))
			{
				return false;
			}
			if (!ShutDownZenServerProcessLockingDataDir(InSettings.DataPath))
			{
				PromptUserOfFailedShutDownOfExistingProcess(InSettings.DesiredPort);
				return false;
			}
		}
	}

	const EZenUpWait WaitPolicy = IsInGameThread() ? EZenUpWait::Interactive : EZenUpWait::Bounded;
	bool			 bLeftRunningUnready = false;
	FZenUpResult	 Up = RunZenUp(EffectiveRunContext, WaitPolicy, &bLeftRunningUnready);

	// Migration precedes reuse decisions. A stopped service invalidates Up even when its outcome says started.
	if (Migration != nullptr && Migration->bPending)
	{
		if (Up.Service && !Up.Service->bInstalled)
		{
			Migration->MarkSettled();
		}
		else
		{
			bool bStoppedService = false;
			if (!SettleSystemServiceMigrationLaunchLockHeld(Migration, bStoppedService))
			{
				// A server this call started is unpublished and nobody else's yet; it does not outlive the
				// failure. A reused one stays with its other users. Only its session may address it: the
				// directory's current holder could already be a replacement.
				if (Up.WasStarted() && Up.Pid != 0 && Up.SessionId != FCbObjectId())
				{
					ShutDownZenServerProcessLockingDataDir(InSettings.DataPath, &Up.SessionId);
				}
				return false;
			}
			if (bStoppedService)
			{
				Up = RunZenUp(EffectiveRunContext, WaitPolicy, &bLeftRunningUnready);
			}
		}
	}

	auto ReusedIdentity = [&InSettings](const FZenUpResult& Result)
	{
		return !Result.IsUp() || !Result.WasReused() ? EZenIdentityVerdict::Same
			: ConfirmSameDataDir(Result.bHasDataPath ? Result.DataPath : FString(), InSettings.DataPath,
				FZenServiceEndpoint(TEXTVIEW("localhost"), Result.Port));
	};
	const EZenIdentityVerdict Identity = ReusedIdentity(Up);
	if (Identity == EZenIdentityVerdict::Unverified)
	{
		UE_LOGF(LogZenServiceInstance, Warning, "Could not verify the reused zen server on port %u for '%ls'; leaving it running", Up.Port, *InSettings.DataPath);
		return false;
	}
	if (Identity == EZenIdentityVerdict::Different)
	{
		if (!InSettings.bIsDefaultSharedRunContext)
		{
			UE_LOGF(LogZenServiceInstance, Display, "Port %u belongs to a different data directory; refusing to use or stop that zen server", Up.Port);
			if (bOutRefused != nullptr)
			{
				*bOutRefused = true;
			}
			return false;
		}
		UE_LOGF(LogZenServiceInstance, Log, "Stopping reused zen server %u on port %u to launch the shared context", Up.Pid, Up.Port);
		// Its directory or its state entry's session re-addresses it across slices; a bare pid cannot.
		const bool bStopped = Up.bHasDataPath ? ShutDownZenServerProcessLockingDataDir(Up.DataPath, &Up.SessionId)
											  : Up.Pid != 0 && ShutdownZenServerProcess(Up.Pid, &Up.SessionId);
		if (!bStopped)
		{
			PromptUserOfFailedShutDownOfExistingProcess(InSettings.DesiredPort);
			return false;
		}
		Up = RunZenUp(EffectiveRunContext, WaitPolicy, &bLeftRunningUnready);
		if (ReusedIdentity(Up) != EZenIdentityVerdict::Same)
		{
			UE_LOGF(LogZenServiceInstance, Warning, "Could not validate the replacement zen server on port %u", Up.Port);
			return false;
		}
	}

	// A ready result without a port cannot publish a usable endpoint.
	if (!Up.IsUp() || Up.Port == 0)
	{
		// Retain starting context so the next launch reuses it instead of restarting it.
		if (InSettings.bIsDefaultSharedRunContext && bLeftRunningUnready)
		{
			EffectiveRunContext.WriteToJsonFile(*ExecutionContextFilePath);
		}
		UE_LOGF(LogZenServiceInstance, Warning, "Failed launch service using executable '%ls' on port %u", *ExecutablePath, InSettings.DesiredPort);
		return false;
	}

	// A slow successful launch can finish with already-running, so record both outcomes. Outside the shared run context,
	// record only when service mode is disabled, as on build machines: a desktop default process that finds another
	// server's record stops the shared server or restarts the system service.
	if (InSettings.bIsDefaultSharedRunContext)
	{
		EffectiveRunContext.WriteToJsonFile(*ExecutionContextFilePath);
	}
	else if (InSettings.bIsDefaultInstance && IsSystemServiceDisabledByEnvironment())
	{
		// Nothing compares this record with the running server, so a reused server keeps the record already written for its
		// data dir: this process's arguments may not be the ones it was launched with. UAT on Mac and Linux takes the port
		// from these arguments, so name the port in use. The shared record keeps the desired port, which its next launch
		// compares against.
		FZenLocalServiceRunContext RecordedRunContext = EffectiveRunContext;
		FZenLocalServiceRunContext ExistingRunContext;
		if (Up.WasReused()
			&& ExistingRunContext.ReadFromJsonFile(*ExecutionContextFilePath)
			&& FPaths::IsSamePath(ExistingRunContext.DataPath, InSettings.DataPath))
		{
			RecordedRunContext = ExistingRunContext;
		}
		ReplaceLaunchPort(RecordedRunContext.CommandlineArguments, Up.Port);
		RecordedRunContext.WriteToJsonFile(*ExecutionContextFilePath);
	}

	if (InSettings.bIsDefaultDataPath && InSettings.bIsDefaultSharedRunContext)
	{
		GConfig->SetString(TEXT("/Script/UnrealEd.ZenServerSettings"), TEXT("InUseDefaultDataPath"), *InSettings.DataPath, GEditorSettingsIni);
	}

	OutEndpoint = FZenServiceEndpoint(TEXTVIEW("[::1]"), Up.Port);
	return true;
}

// Fetches must own their inputs: the instance may die before the worker finishes.
template<typename T, typename FetchType>
static void GetCachedAsyncValue(TZenCachedAsyncValue<T>& Cached, T& OutValue, FetchType&& Fetch)
{
	TUniqueLock Lock(Cached.Mutex);
	if (Cached.Pending.IsReady())
	{
		Cached.Last			  = Cached.Pending.Get();
		Cached.LastTimeCycles = FPlatformTime::Cycles64();
		Cached.Pending.Reset();
	}
	OutValue = Cached.Last;

	constexpr double MinTimeBetweenRequestsInSeconds = 0.5;
	const double	 SinceLastSeconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - Cached.LastTimeCycles);
	if (!Cached.Pending.IsValid() && SinceLastSeconds > MinTimeBetweenRequestsInSeconds)
	{
#if WITH_EDITOR
		EAsyncExecution ThreadPool = EAsyncExecution::LargeThreadPool;
#else
		EAsyncExecution ThreadPool = EAsyncExecution::ThreadPool;
#endif
		Cached.Pending = Async(ThreadPool, Forward<FetchType>(Fetch));
	}
}

bool
FZenServiceInstance::GetCacheStats(FZenCacheStats& Stats)
{
	GetCachedAsyncValue(CachedCacheStats, Stats,
		[Endpoint = Endpoint, Health = HealthState, ExpectedDataDir = ExpectedDataDir]
		{
			// Stats may be the only identity probe for connect-existing instances.
			if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, Health, /*bThrottled*/ true))
			{
				return FZenCacheStats{};
			}

			UE::Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);

			TArray64<uint8> GetBuffer;
			FZenHttpRequest::Result Result = Request.PerformBlockingDownload(TEXTVIEW("/stats/z$"), &GetBuffer, Zen::EContentType::CbObject);

			// Validate bytes before constructing CB views; throttled identity checks do not protect every response.
			FZenCacheStats Stats;
			if (Result == Zen::FZenHttpRequest::Result::Success && Request.GetResponseCode() == 200 && GetBuffer.Num() > 0
				&& ValidateCompactBinary(MakeMemoryView(GetBuffer), ECbValidateMode::Default) == ECbValidateError::None)
			{
				FCbFieldView RootView(GetBuffer.GetData());
				Stats.bIsValid = LoadFromCompactBinary(RootView, Stats);
			}
			NoteZenRequestOutcome(Health, Result == Zen::FZenHttpRequest::Result::Success);
			return Stats;
		});
	return Stats.bIsValid;
}

bool
FZenServiceInstance::GetProjectStats(FZenProjectStats& Stats)
{
	GetCachedAsyncValue(CachedProjectStats, Stats,
		[Endpoint = Endpoint, Health = HealthState, ExpectedDataDir = ExpectedDataDir]
		{
			if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, Health, /*bThrottled*/ true))
			{
				return FZenProjectStats{};
			}

			UE::Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);

			TArray64<uint8> GetBuffer;
			FZenHttpRequest::Result Result = Request.PerformBlockingDownload(TEXTVIEW("/stats/prj"), &GetBuffer, Zen::EContentType::CbObject);

			FZenProjectStats Stats;
			if (Result == Zen::FZenHttpRequest::Result::Success && Request.GetResponseCode() == 200 && GetBuffer.Num() > 0
				&& ValidateCompactBinary(MakeMemoryView(GetBuffer), ECbValidateMode::Default) == ECbValidateError::None)
			{
				FCbFieldView RootView(GetBuffer.GetData());
				Stats.bIsValid = LoadFromCompactBinary(RootView, Stats);
			}
			NoteZenRequestOutcome(Health, Result == Zen::FZenHttpRequest::Result::Success);
			return Stats;
		});
	return Stats.bIsValid;
}

bool
FZenServiceInstance::GetGCStatus(FGCStatus& Status)
{
	TOptional<FGCStatus> LastStatus;
	GetCachedAsyncValue(CachedGCStatus, LastStatus,
		[Endpoint = Endpoint, Health = HealthState, ExpectedDataDir = ExpectedDataDir]
		{
			if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, Health, /*bThrottled*/ true))
			{
				return TOptional<FGCStatus>();
			}

			UE::Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);

			TArray64<uint8> GetBuffer;
			FZenHttpRequest::Result Result = Request.PerformBlockingDownload(TEXTVIEW("/admin/gc"), &GetBuffer, Zen::EContentType::CbObject);

			TOptional<FGCStatus> GCStatus;
			if (Result == Zen::FZenHttpRequest::Result::Success && Request.GetResponseCode() == 200 && GetBuffer.Num() > 0
				&& ValidateCompactBinary(MakeMemoryView(GetBuffer), ECbValidateMode::Default) == ECbValidateError::None)
			{
				// Validated as a field of any type; only an object may be viewed as one.
				FCbFieldView Root(GetBuffer.GetData());
				if (Root.IsObject())
				{
					GCStatus.Emplace();
					GCStatus->Description = FString(Root.AsObjectView()["Status"].AsString());
				}
			}
			NoteZenRequestOutcome(Health, Result == Zen::FZenHttpRequest::Result::Success);
			return GCStatus;
		});

	if (LastStatus.IsSet())
	{
		Status = LastStatus.GetValue();
	}
	return LastStatus.IsSet();
}

bool 
FZenServiceInstance::RequestGC(const bool* OverrideCollectSmallObjects, const uint32* OverrideMaxCacheDuration)
{
	if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, HealthState, /*bThrottled*/ true))
	{
		return false;
	}

	UE::Zen::FZenHttpRequest Request(Endpoint, /*bLogErrors*/ false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);

	TStringBuilder<128> Query;
	Query << TEXTVIEW("/admin/gc");

	bool bFirstParameter = true;
	if (OverrideCollectSmallObjects)
	{
		Query << (bFirstParameter ? TEXT('?') : TEXT('&')) << TEXT("smallobjects=") << ::LexToString(*OverrideCollectSmallObjects);
		bFirstParameter = false;
	}

	if (OverrideMaxCacheDuration)
	{
		Query << (bFirstParameter ? TEXT('?') : TEXT('&')) << TEXT("maxcacheduration=") << ::LexToString(*OverrideMaxCacheDuration);
		bFirstParameter = false;
	}

	FZenHttpRequest::Result Result = Request.PerformBlockingPost(Query, FMemoryView());

	// Declining GC is an application result, not a transport-health failure.
	NoteZenRequestOutcome(HealthState, Result == Zen::FZenHttpRequest::Result::Success);

	if (Result == Zen::FZenHttpRequest::Result::Success && Request.GetResponseCode() == 200 && !Request.GetResponseBuffer().IsEmpty()
		&& ValidateCompactBinary(MakeMemoryView(Request.GetResponseBuffer()), ECbValidateMode::Default) == ECbValidateError::None)
	{
		// Validated as a field of any type; a non-object views as empty and answers no status.
		FCbObjectView ResponseObject = FCbFieldView(Request.GetResponseBuffer().GetData()).AsObjectView();
		FUtf8StringView ResponseStatus = ResponseObject["status"].AsString();

		return (ResponseStatus == "Started") || (ResponseStatus == "Running");
	}
	return false;
}

bool 
FZenServiceInstance::GatherAnalytics(TArray<FAnalyticsEventAttribute>& Attributes)
{
	FZenCacheStats ZenCacheStats;
	FZenProjectStats ZenProjectStats;

	if (GetCacheStats(ZenCacheStats) == false)
		return false;

	if (GetProjectStats(ZenProjectStats) == false)
		return false;

	const FString BaseName = TEXT("Zen_");

	{
		FString AttrName = BaseName + TEXT("Enabled");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.bIsValid && ZenProjectStats.bIsValid);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Size_Disk");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.Size.Disk);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Size_Memory");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.Size.Memory);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Hits");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.Hits);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Misses");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.Misses);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Writes");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.Writes);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_HitRatio");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.HitRatio);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Cas_Hits");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.CidHits);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Cas_Misses");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.CidMisses);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Cas_Writes");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.CidWrites);
	}

	{
		// External telemetry consumers still use both names.
		FString AttrName = BaseName + TEXT("Cache_Requests");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Request.Count);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_BadRequests");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.General.BadRequestCount);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Requests_Count");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Request.Count);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Requests_RateMean");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Request.RateMean);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Requests_TAverage");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Request.TAverage);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Requests_TMin");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Request.TMin);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_Requests_TMax");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Request.TMax);
	}

	{
		FString AttrName = BaseName + TEXT("Cache_TotalUploadedMB");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Upstream.TotalUploadedMB);
	}

	{
		FString AttrName = BaseName + TEXT("Upstream_TotalDownloadedMB");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Upstream.TotalDownloadedMB);
	}

	{
		FString AttrName = BaseName + TEXT("Upstream_TotalUploadedMB");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.Upstream.TotalUploadedMB);
	}

	{
		FString AttrName = BaseName + TEXT("Upstream_Requests_Count");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.UpstreamRequest.Count);
	}
	{
		FString AttrName = BaseName + TEXT("Upstream_Requests_RateMean");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.UpstreamRequest.RateMean);
	}
	{
		FString AttrName = BaseName + TEXT("Upstream_Requests_TAverage");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.UpstreamRequest.TAverage);
	}
	{
		FString AttrName = BaseName + TEXT("Upstream_Requests_TMin");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.UpstreamRequest.TMin);
	}
	{
		FString AttrName = BaseName + TEXT("Upstream_Requests_TMax");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.UpstreamRequest.TMax);
	}

	{
		FString AttrName = BaseName + TEXT("Cas_Size_Large");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.CID.Size.Large);
	}

	{
		FString AttrName = BaseName + TEXT("Cas_Size_Small");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.CID.Size.Small);
	}

	{
		FString AttrName = BaseName + TEXT("Cas_Size_Tiny");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.CID.Size.Tiny);
	}

	{
		FString AttrName = BaseName + TEXT("Cas_Size_Total");
		Attributes.Emplace(MoveTemp(AttrName), ZenCacheStats.CID.Size.Total);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Size_Disk");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Size.Disk);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Size_Memory");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Size.Memory);
	}

	{
		FString AttrName = BaseName + TEXT("Project_WriteCount");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Project.WriteCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_ReadCount");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Project.ReadCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_DeleteCount");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Project.DeleteCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Oplog_WriteCount");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Oplog.WriteCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Oplog_ReadCount");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Oplog.ReadCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Oplog_DeleteCount");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Oplog.DeleteCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Op_Hits");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Op.HitCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Op_Misses");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Op.MissCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Op_Writes");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Op.WriteCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Chunk_Hits");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Chunk.HitCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Chunk_Misses");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Chunk.MissCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Chunk_Writes");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.Chunk.WriteCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Requests");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.RequestCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_BadRequests");
		Attributes.Emplace(MoveTemp(AttrName), ZenProjectStats.General.BadRequestCount);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Op_HitRatio");
		double Total = static_cast<double>(ZenProjectStats.General.Op.HitCount + ZenProjectStats.General.Op.MissCount);
		Attributes.Emplace(MoveTemp(AttrName), Total > 0 ? static_cast<double>(ZenProjectStats.General.Op.HitCount) / Total : 0.0);
	}

	{
		FString AttrName = BaseName + TEXT("Project_Chunk_HitRatio");
		double Total = static_cast<double>(ZenProjectStats.General.Chunk.HitCount + ZenProjectStats.General.Chunk.MissCount);
		Attributes.Emplace(MoveTemp(AttrName), Total > 0 ? static_cast<double>(ZenProjectStats.General.Chunk.HitCount) / Total : 0.0);
	}

	return true;
}

bool
FZenServiceInstance::GetWorkspaces(FZenWorkspaces& Workspaces) const
{
	Workspaces = FZenWorkspaces();
	if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, HealthState, /*bThrottled*/ true))
	{
		return false;
	}
	{
		UE::Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);

		FZenHttpRequest::Result Result = Request.PerformBlockingDownload(TEXTVIEW("/ws"), nullptr, Zen::EContentType::CbObject);
		// A server with workspaces disabled answers /ws with an error; it is still a live server.
		NoteZenRequestOutcome(HealthState, Result == Zen::FZenHttpRequest::Result::Success);

		if (Result == Zen::FZenHttpRequest::Result::Success && Request.GetResponseCode() == 200
			&& ValidateCompactBinary(MakeMemoryView(Request.GetResponseBuffer()), ECbValidateMode::Default) == ECbValidateError::None)
		{
			FMemoryReaderView Reader(Request.GetResponseBuffer());
			FCbObject ResponseObj = LoadCompactBinary(Reader).AsObject();

			FCbArrayView WorkspacesArray = ResponseObj["workspaces"].AsArrayView();
			for (FCbFieldView WorkspaceField : WorkspacesArray)
			{
				FCbObjectView WorkspaceObject = WorkspaceField.AsObjectView();

				FZenWorkspaces::Workspace Workspace = {
					.Id = *WriteToString<64>(WorkspaceObject["id"].AsObjectId()),
					.BaseDir = FString(WorkspaceObject["root_path"].AsString()),
					.bDynamicShare = WorkspaceObject["allow_share_creation_from_http"].AsBool()
				};

				if (!Workspace.Id.IsEmpty())
				{
					FCbArrayView WorkspaceShares = WorkspaceObject["shares"].AsArrayView();

					for (FCbFieldView ShareField : WorkspaceShares)
					{
						FCbObjectView ShareObject = ShareField.AsObjectView();

						FZenWorkspaces::Share Share = {
							.Id = *WriteToString<64>(ShareObject["id"].AsObjectId()),
							.Dir = FString(ShareObject["share_path"].AsString()),
							.Alias = FString(ShareObject["alias"].AsString())
						};

						if (!Share.Id.IsEmpty())
						{
							Workspace.WorkspaceShares.Add(Share);
						}
					}

					Workspaces.ZenWorkspaces.Add(Workspace);
				}
			}

			Workspaces.bIsValid = true;
		}
	}

	return Workspaces.bIsValid;
}

int32
FZenServiceInstance::GetWorkspaceCount() const
{
	FZenWorkspaces Workspaces;
	if (!GetWorkspaces(Workspaces))
	{
		return 0;
	}

	return Workspaces.ZenWorkspaces.Num();
}

bool
FZenServiceInstance::GetProjects(TArray<FZenProject>& OutProjects) const
{
	if (!VerifyServedDataDir(Endpoint, ExpectedDataDir, HealthState, /*bThrottled*/ true))
	{
		return false;
	}

	UE::Zen::FZenHttpRequest Request(Endpoint, false, DefaultSmallOperationConnectTimeoutMS, DefaultSmallOperationTimeoutMS);

	FZenHttpRequest::Result Result = Request.PerformBlockingDownload(TEXTVIEW("/prj"), nullptr, Zen::EContentType::CbObject);
	NoteZenRequestOutcome(HealthState, Result == Zen::FZenHttpRequest::Result::Success);

	if (Result != Zen::FZenHttpRequest::Result::Success || Request.GetResponseCode() != 200
		|| ValidateCompactBinary(MakeMemoryView(Request.GetResponseBuffer()), ECbValidateMode::Default) != ECbValidateError::None)
	{
		return false;
	}

	FMemoryReaderView Reader(Request.GetResponseBuffer());
	// The /prj endpoint returns a top-level array of project objects (PascalCase fields).
	FCbArray ProjectsArray = LoadCompactBinary(Reader).AsArray();

	TArray<FZenProject> Projects;
	for (FCbFieldView ProjectField : ProjectsArray)
	{
		FCbObjectView ProjectObject = ProjectField.AsObjectView();

		FZenProject Project = {
			.Id = FString(ProjectObject["Id"].AsString()),
			.RootDir = FString(ProjectObject["RootDir"].AsString()),
			.ProjectRootDir = FString(ProjectObject["ProjectRootDir"].AsString()),
			.EngineRootDir = FString(ProjectObject["EngineRootDir"].AsString()),
			.ProjectFilePath = FString(ProjectObject["ProjectFilePath"].AsString()),
			.OplogCount = ProjectObject["OplogCount"].AsInt64(),
			.Size = ProjectObject["Size"].AsInt64(),
			.LastAccessTime = ProjectObject["LastAccessTime"].AsInt64()
		};

		if (!Project.Id.IsEmpty())
		{
			Projects.Add(MoveTemp(Project));
		}
	}

	OutProjects = MoveTemp(Projects);
	return true;
}

}
