// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Misc/OutputDeviceRedirector.h"
#include "ShaderCompilerCore.h"
#include "Stats/Stats.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/MonitoredProcess.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformControls.h"
#include "Interfaces/ITargetPlatformSettings.h"
#include "Interfaces/ITargetPlatformModule.h"
#include "Interfaces/ITargetPlatformControlsModule.h"
#include "Interfaces/ITargetPlatformSettingsModule.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/IAudioFormat.h"
#include "Interfaces/IAudioFormatModule.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "Interfaces/ITextureFormat.h"
#include "Interfaces/ITextureFormatManagerModule.h"
#include "Interfaces/ITextureFormatModule.h"
#include "Logging/StructuredLog.h"
#include "PlatformInfo.h"
#include "DesktopPlatformModule.h"
#include "Interfaces/ITurnkeySupportModule.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogTargetPlatformManager, Log, All);

// AutoSDKs needs the extra DDPI info
#ifndef AUTOSDKS_ENABLED
#define AUTOSDKS_ENABLED DDPI_HAS_EXTENDED_PLATFORMINFO_DATA
#endif

namespace UE::AutoSDK
{
	static const TCHAR* SDKRootEnvVar = TEXT("UE_SDKS_ROOT");
	static const TCHAR* SDKInstallManifestFileName = TEXT("CurrentlyInstalled.txt");
	static const TCHAR* SDKLastScriptRunVersionFileName = TEXT("CurrentlyInstalled.Version.txt");
	static const TCHAR* SDKRequiredScriptVersionFileName = TEXT("Version.txt");
	static const TCHAR* SDKEnvironmentVarsFile = TEXT("OutputEnvVars.txt");
}

static const TCHAR* SkipUBTSDKSetupEnvVar = TEXT("UE_SKIP_UBT_SDK_SETUP");
static FProcHandle SDKSetupUBTProc;

static FConfigFile& GetCachedInfoToSaveAfterUBT()
{
	static FConfigFile CachedInfoToSaveAfterUBT;
	return CachedInfoToSaveAfterUBT;
}

static bool IsAutoSDKsEnabled()
{
#if AUTOSDKS_ENABLED
	FString SDKPath = FPlatformMisc::GetEnvironmentVariable(UE::AutoSDK::SDKRootEnvVar);

	// AutoSDKs only enabled if UE_SDKS_ROOT is set.
	if (SDKPath.Len() != 0)
	{
		return true;
	}
#endif
	return false;
}

static FString GetProjectPathForUBT()
{
	if (FPaths::IsProjectFilePathSet())
	{
		return FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
	}
	if (FApp::HasProjectName())
	{
		FString ProjectPath = FPaths::ProjectDir() / FApp::GetProjectName() + TEXT(".uproject");
		if (FPaths::FileExists(ProjectPath))
		{
			return ProjectPath;
		}
	}
	return FString();
}

// get a value from an SDK.json file
static FString GetSDKInfo(const TCHAR* Platform, const TCHAR* Key)
{
	// 1. start with per-project json
	//   a. look in platform extension location, then non-platext location, for a file
	//   b. if key not found, look up the ParentSdkFile chain (which is relative paths)
	// 2. if key still not found, go back to 1. but using engine-wide SDK.json file

	auto MakeConfigFilename = [Platform](const FString& RootDir) -> FString
		{
			FString PlatformExtensionLocation = FString::Printf(TEXT("%s/Platforms/%s/Config/%s_SDK.json"), *RootDir, Platform, Platform);
			if (FPaths::FileExists(PlatformExtensionLocation))
			{
				return PlatformExtensionLocation;
			}
			FString StandardLocation = FString::Printf(TEXT("%s/Config/%s/%s_SDK.json"), *RootDir, Platform, Platform);
			if (FPaths::FileExists(StandardLocation))
			{
				return StandardLocation;
			}
			return TEXT("");
		};

	auto GetJsonObject = [](const FString& Filename) -> TSharedPtr<FJsonObject>
		{
			FString FileContents;
			if (!FFileHelper::LoadFileToString(FileContents, *Filename))
			{
				return nullptr;
			}

			TSharedPtr<FJsonObject> Object;
			TSharedRef<TJsonReader<> > Reader = TJsonReaderFactory<>::Create(FileContents);
			if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
			{
				return nullptr;
			}

			return Object;
		};

	// Steps 1 or 2 above
	for (int Pass = 0; Pass < 2; Pass++)
	{
		// Step 1 - ProjectDir; Step 2 - EngineDir
		FString RootDir = Pass == 0 ? GetProjectPathForUBT() : FPaths::EngineDir();
		// Step a. Choose platformextension or standard location
		FString InfoFile = RootDir.IsEmpty() ? FString() : MakeConfigFilename(RootDir);

		// make sure we found a file
		if (InfoFile.IsEmpty())
		{
			continue;
		}

		bool bContinueUpToParent;
		do
		{
			bContinueUpToParent = false;

			// read the file and get the key if it exists
			TSharedPtr<FJsonObject> JsonObj = GetJsonObject(InfoFile);
			if (JsonObj != nullptr)
			{
				if (JsonObj->HasField(Key))
				{
					// if we have a value, we are done!
					return JsonObj->GetStringField(Key);
				}
				// step b. go up parent chain
				if (JsonObj->HasField(TEXT("ParentSDKFile")))
				{
					// the parent field is relative to current json file
					InfoFile = FPaths::GetPath(InfoFile) / JsonObj->GetStringField(TEXT("ParentSDKFile"));
					FPaths::NormalizeFilename(InfoFile);

					bContinueUpToParent = true;
				}
			}
			else
			{
				UE_LOGF(LogTargetPlatformManager, Error, "Failed to parse SDK json file '%ls'", *InfoFile);
			}
		} while (bContinueUpToParent);
	}

	// if we got no value, then return empty string for failure
	return FString();
}

static FString GetAutoSDKPlatformDir(const TCHAR* Platform)
{
	FString SDKPath = FPlatformMisc::GetEnvironmentVariable(UE::AutoSDK::SDKRootEnvVar);
#if PLATFORM_WINDOWS
	static FString HostPlatform(TEXT("HostWin64"));
#else
	static FString HostPlatform = FString::Printf(TEXT("Host%hs"), FPlatformProperties::IniPlatformName());
#endif		
	FString AutoSDKPlatform = GetSDKInfo(Platform, TEXT("AutoSDKPlatform"));

	return FPaths::Combine(*SDKPath, *HostPlatform, AutoSDKPlatform.Len() > 0 ? *AutoSDKPlatform : Platform);
}

// Check to see if any platforms are not up to date with AutoSDK setup. This is how it's determined:
// 1. Load an existing <proj>/Intermediate/CachedAutoSdkInfo.ini to get cached info from last run
// 2. -> Compare current vs cached value for UE_SDKS_ROOT
// 3. For each (real) platform:
//   a. Get the current AutoSDKVersion from <platform>_SDK.json (looking in project overrides, and parent SDK.json chain as needed)
//   b. -> Compare current vs cached AutoSDKVersion
//   c. Set TargetSDKRoot to UE_SDKS_ROOT/<Platform>/<AutoSDKVersion>
//   d. Check if TargetSDKRoot/AutoSDKVersion/setup.bat|sh [aka SetupScript] exists
//   e. -> Compare current vs cached SetupScript existence
//   f. Read TargetSDKRoot/CurrentlyInstalled.txt
//   g. Get installed version, and if it's AutoSDK or ManualSDK
//   h. If ManualSDK, skip and move to next platform
//   i. -> Compare installed version to AutoSDKVersion
//   j. -> Compare installed "script version" to required "script version" (this manages updating setup.bat)
//   j. -> Check for existence of TargetSDKRoot/OutputEnvVars.txt
// 4. If anything above (marked with ->) doesn't match up, then run UBT which will update CurrentlyInstalled.txt and OutputEnvVars.txt
// 5. [much later] Read in OutputEnvVars.txt (either from step 4, or a previous UBT run) to set envvars for the editor process
//
// Still todo: 
//   Manage CurrentlyInstalled.Version.txt, which allows for forcing a re-run of the SetupScript, which would mean that we need to run UBT
//   Double check what happens if a user goes from manual->auto or auto->manual
//   We can't tell here if the platform prefers auto vs manual, which may affect the previous line
//   ManualSDKEnvVars.txt? I believe this is not used and we can ignore it
//   Maybe force run UBT if UBT.dll has been updated since last run of editor, just in case
static bool NeedsToRunSetupPlatformsUBT()
{
	int32 SkipUBTSDKSetupEnvVarValue = FCString::Atoi(*FPlatformMisc::GetEnvironmentVariable(SkipUBTSDKSetupEnvVar));
	if (SkipUBTSDKSetupEnvVarValue == 1)
	{
		return false;
	}

	if (!IsAutoSDKsEnabled())
	{
		// UBT is usually always invoked when AutoSDK is disabled to check platform status, as there is no other way to check sdk validity. 
		// This causes a startup overhead and unexpected console log output because we have to launch an UBT process and read the output in order to check platform validity.
		// Returning false here for program target type solves the problem by skipping calling UBT, we assume all platforms are valid.
#if IS_PROGRAM
		return false;
#else
		return true;
#endif
	}

	// early out and always return true on builders
	if (GIsBuildMachine)
	{
		return true;
	}

	SCOPED_BOOT_TIMING("AutoSDKInit - NeedsToRunSetupPlatformsUBT");

	FString CachedAutoSDKPath = FPaths::ProjectIntermediateDir() / TEXT("CachedAutoSdkInfo.ini");
	FConfigFile CachedInfo;
	CachedInfo.Read(CachedAutoSDKPath);

	// first check that the UE_SDKS_ROOT var is the same
	FString SDKsRoot = FPlatformMisc::GetEnvironmentVariable(UE::AutoSDK::SDKRootEnvVar);
	FString CachedValue;
	CachedInfo.GetString(TEXT("Global"), TEXT("SDKsRoot"), CachedValue);
	GetCachedInfoToSaveAfterUBT().SetString(TEXT("Global"), TEXT("SDKsRoot"), *SDKsRoot);

	// even if we need to run, we finish this function to get all the cached info to check next run
	bool bNeedsToRun = false;
	if (SDKsRoot != CachedValue)
	{
		UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because the value of %ls changed", UE::AutoSDK::SDKRootEnvVar);
		bNeedsToRun = true;
	}

	for (const TPair<FName, FDataDrivenPlatformInfo>& Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
	{
		// check only real platforms, that have an AutoSDK path
		if (!Pair.Value.bEnabledForUse || Pair.Value.bIsFakePlatform || Pair.Value.AutoSDKPath.IsEmpty())
		{
			continue;
		}

		// get the AutoSDK version - AutoSDKDirectory if specified, or use default of MainVersion
		FString PlatformName = Pair.Key.ToString();
		FString AutoSDKVersion = GetSDKInfo(*PlatformName, TEXT("AutoSDKDirectory"));
		if (AutoSDKVersion.IsEmpty())
		{
			AutoSDKVersion = GetSDKInfo(*PlatformName, TEXT("MainVersion"));
		}
		CachedInfo.GetString(*PlatformName, TEXT("AutoSDKDirectory"), CachedValue);
		GetCachedInfoToSaveAfterUBT().SetString(*PlatformName, TEXT("AutoSDKDirectory"), *AutoSDKVersion);

		if (AutoSDKVersion != CachedValue)
		{
			UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because AutoSDK version for %ls changed", *PlatformName);
			bNeedsToRun = true;
		}

		FString TargetSDKRoot = GetAutoSDKPlatformDir(*PlatformName);

		// check if presence of setup.bat, etc matches
#if PLATFORM_WINDOWS
		FString SetupScript = TargetSDKRoot / AutoSDKVersion / "setup.bat";
#else
		FString SetupScript = TargetSDKRoot / AutoSDKVersion / "setup.sh";
#endif
		bool bSetupScriptExists = FPaths::FileExists(SetupScript);
		bool bCachedValue;
		CachedInfo.GetBool(*PlatformName, TEXT("bSetupScriptExists"), bCachedValue);
		GetCachedInfoToSaveAfterUBT().SetBool(*PlatformName, TEXT("bSetupScriptExists"), bSetupScriptExists);
		if (bSetupScriptExists != bCachedValue)
		{
			UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because the existence of %ls changed", *SetupScript);
			bNeedsToRun = true;
		}

		// only deal with autosdk stuff if the setupscript actually exists now - if it doesn't, none of this will do anything in UBT
		if (bSetupScriptExists)
		{
			// check the currently installed manifest file - if the version doesn't match and it's not a ManualSDK installation,
			// we will need to run UBT
			TArray<FString> FileLines;
			bool bIsManualInstall = false;
			if (FFileHelper::LoadFileToStringArray(FileLines, *(TargetSDKRoot / UE::AutoSDK::SDKInstallManifestFileName)) &&
				FileLines.Num() > 1)
			{
				if (FileLines[1] == TEXT("ManualSDK"))
				{
					bIsManualInstall = true;
				}
				if (FileLines[0] != AutoSDKVersion && !bIsManualInstall)
				{
					UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because the installed version of %ls doesn't match the required version", *PlatformName);
					bNeedsToRun = true;
				}
			}
			else
			{
				UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because the the file %ls is invalid", *(TargetSDKRoot / UE::AutoSDK::SDKInstallManifestFileName));
				bNeedsToRun = true;
			}

			if (!bIsManualInstall)
			{
				// check if the last run script version matches what the AutoSDK version requires
				// if they mismatch, or if the installed version is missing, run UBT
				FString InstalledScriptVersion;
				FString RequiredScriptVersion;
				if (!FFileHelper::LoadFileToString(RequiredScriptVersion, *(TargetSDKRoot / AutoSDKVersion / UE::AutoSDK::SDKRequiredScriptVersionFileName)))
				{
					RequiredScriptVersion = TEXT("UnspecifiedScriptVersion");
				}
				if (!FFileHelper::LoadFileToString(InstalledScriptVersion, *(TargetSDKRoot / UE::AutoSDK::SDKLastScriptRunVersionFileName)) ||
					RequiredScriptVersion.TrimStartAndEnd() != InstalledScriptVersion.TrimStartAndEnd())
				{
					UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because the last run script version in %ls doesn't match required (%ls !- %ls)", *(TargetSDKRoot / UE::AutoSDK::SDKLastScriptRunVersionFileName), *InstalledScriptVersion, *RequiredScriptVersion);
					bNeedsToRun = true;
				}
			}

			// autosdk writes out the OUtputEnvvars.txt file that should exists if autosdk ran
			if (!bIsManualInstall && !FPaths::FileExists(*(TargetSDKRoot / UE::AutoSDK::SDKEnvironmentVarsFile)))
			{
				UE_LOGF(LogTargetPlatformManager, Log, "Running UBT for AutoSDK init because the file %ls is missing", *(TargetSDKRoot / UE::AutoSDK::SDKEnvironmentVarsFile));
				bNeedsToRun = true;
			}
		}
	}

	UE_LOGFMT(LogTargetPlatformManager, Log, "{CachedAutoSDKPath} is {Status}", CachedAutoSDKPath, bNeedsToRun ? "out-of-date" : "up-to-date");
	return bNeedsToRun;
}

void LaunchUBTValidatePlatformsProc(FName PlatformName = NAME_None)
{
	FString UBTParams(TEXT("-Mode=ValidatePlatforms -OutputSDKs "));
	if (PlatformName == NAME_None)
	{
		UBTParams += TEXT(" -AllPlatforms ");
	}
	else
	{
		UBTParams += FString::Printf(TEXT("  -Platforms=%s "), *(PlatformName.ToString()));
	}

	if (FString Project = GetProjectPathForUBT(); Project.Len() > 0)
	{
		UBTParams += FString::Printf(TEXT(" -project=\"%s\""), *Project);
	}
	// Write the output to a separate file since it performs much better than read pipes in this scenario
	// where the invocation script is quite involved and is in turn calling other scripts and programs...
	{
		FString LogFile = FPaths::Combine(FPaths::ProjectLogDir(), "AutoSDKInfo.txt");
		FString AbsLogFile = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*LogFile);
		UBTParams += FString::Printf(TEXT(" -log=\"%s\" -verbose -timestamps"), *AbsLogFile);
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("Multiprocess")) == false && NeedsToRunSetupPlatformsUBT())
	{
		int32 UBTReturnCode = -1;

		void* ReadPipe = nullptr;
		void* WritePipe = nullptr;
		SDKSetupUBTProc = FDesktopPlatformModule::Get()->InvokeUnrealBuildToolAsync(UBTParams, *GLog, ReadPipe, WritePipe, true);
		if (!SDKSetupUBTProc.IsValid())
		{
			UE_LOGF(LogTargetPlatformManager, Warning, "AutoSDK is enabled (UE_SDKS_ROOT is set), but failed to run UBT to check SDK status! Check your installation.");
		}
	}
}

// kick off a call to UBT nice and early so that it's results are hopefully ready when needed
FDelayedAutoRegisterHelper GSDKInit(EDelayedRegisterRunPhase::FileSystemReady, []
	{
		SCOPED_BOOT_TIMING("AutoSDKInit - DelayedAutoRegisterHelper");
		LaunchUBTValidatePlatformsProc();
	}
);

static const size_t MaxPlatformCount = 64;

static const ITargetPlatformControls* TargetPlatformControlsArray[MaxPlatformCount];

static int32 PlatformControlsCounter = 0;

int32 ITargetPlatformControls::AssignPlatformOrdinal(const ITargetPlatformControls& Platform)
{
	check(PlatformControlsCounter < MaxPlatformCount);

	const int32 Ordinal = PlatformControlsCounter++;

	check(TargetPlatformControlsArray[Ordinal] == nullptr);
	TargetPlatformControlsArray[Ordinal] = &Platform;

	return Ordinal;
}

const ITargetPlatformControls* ITargetPlatformControls::GetPlatformFromOrdinal(int32 Ordinal)
{
	check(Ordinal < PlatformControlsCounter);

	return TargetPlatformControlsArray[Ordinal];
}

const class ITargetPlatformSettings& ITargetDevice::GetPlatformSettings() const
{
	return *(GetTargetPlatform().GetTargetPlatformSettings());
}
const class ITargetPlatformControls& ITargetDevice::GetPlatformControls() const
{
	return *(GetTargetPlatform().GetTargetPlatformControls());
}

ITargetPlatform::FOnTargetDeviceDiscovered& ITargetPlatform::OnDeviceDiscovered()
{
	static FOnTargetDeviceDiscovered Delegate;
	return Delegate;
}

ITargetPlatform::FOnTargetDeviceLost& ITargetPlatform::OnDeviceLost()
{
	static FOnTargetDeviceLost Delegate;
	return Delegate;
}

ITargetPlatformControls::FOnTargetDeviceDiscovered& ITargetPlatformControls::OnDeviceDiscovered()
{
	static FOnTargetDeviceDiscovered Delegate;
	return Delegate;
}

ITargetPlatformControls::FOnTargetDeviceLost& ITargetPlatformControls::OnDeviceLost()
{
	static FOnTargetDeviceLost Delegate;
	return Delegate;
}

/**
 * Module for the target platform manager
 */
class FTargetPlatformManagerModule
	: public ITargetPlatformManagerModule
{
	void SDKSetup(FName InPlatformName = NAME_None)
	{
		if (SDKSetupUBTProc.IsValid())
		{
			SCOPED_BOOT_TIMING("AutoSDKInit - WaitForUBTProc");
			// wait for UBT to finish
			FPlatformProcess::WaitForProc(SDKSetupUBTProc);

			FString LogFile = FPaths::Combine(FPaths::ProjectLogDir(), "AutoSDKInfo.txt");
			FString AbsLogFile = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*LogFile);

			TArray<FString> Lines;

			bool bIsAutoSDKEnabled = IsAutoSDKsEnabled();
			if (FFileHelper::LoadFileToStringArray(Lines, *AbsLogFile) && !bIsAutoSDKEnabled)
			{
				TMap<FName, FName> UBTNameToIniPlatformName;
				for (auto Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
				{
					FName PlatformName = Pair.Key;
					if (InPlatformName == PlatformName || InPlatformName == NAME_None)
					{
						const FDataDrivenPlatformInfo& Info = Pair.Value;
						UBTNameToIniPlatformName.Add(Info.UBTPlatformName, PlatformName);
					}
				}

				for (int Index = 0; Index < Lines.Num(); ++Index)
				{
					FString Item = Lines[Index];
					FString ValidateTag = TEXT("##PlatformValidate: ");
					int32 StartIndex = Item.Find(ValidateTag, ESearchCase::IgnoreCase);
					if (StartIndex != INDEX_NONE)
					{
						StartIndex += ValidateTag.Len();
						int32 EndIndex = Item.Find(TEXT(" "), ESearchCase::IgnoreCase, ESearchDir::FromStart, StartIndex);
						bool bIsSDKValid = !Item.Contains(TEXT("INVALID"));
						if (EndIndex != INDEX_NONE)
						{
							FName UBTName = FName(Item.Mid(StartIndex, EndIndex - StartIndex));
							FName* IniPlatformName = UBTNameToIniPlatformName.Find(UBTName);
							if (IniPlatformName != nullptr)
							{
								PlatformsSetup.Add(*IniPlatformName, bIsSDKValid);
							}
						}
					}
				}
			}
			// if it failed, we don't want to cache the saved info, so we make sure we run it again next time
			int32 ReturnCode = 0;

			FPlatformProcess::GetProcReturnCode(SDKSetupUBTProc, &ReturnCode);
			FPlatformProcess::CloseProc(SDKSetupUBTProc);
			SDKSetupUBTProc.Reset();
			if (IsAutoSDKsEnabled() && ReturnCode == 0)
			{
				// now save out the cached info so next run we can skip UBT
				GetCachedInfoToSaveAfterUBT().Write(*(FPaths::ProjectIntermediateDir() / TEXT("CachedAutoSdkInfo.ini")));
			}

			UE_LOGFMT(LogTargetPlatformManager, Log, "UBT AutoSDK ReturnCode: {ReturnCode}", ReturnCode);
		}

		// we have to setup our local environment according to AutoSDKs or the ITargetPlatform's IsSDkInstalled calls may fail
		// before we get a change to setup for a given platform.  Use the platforminfo list to avoid any kind of interdependency.
		SCOPED_BOOT_TIMING("AutoSDKInit - SetupAutoSDK");
		if (IsAutoSDKsEnabled())
		{
			for (auto Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
			{
				FName PlatformName = Pair.Key;
				if (InPlatformName == PlatformName || InPlatformName == NAME_None)
				{
					if (Pair.Value.AutoSDKPath.Len() > 0)
					{
						SetupAutoSDK(Pair.Value.AutoSDKPath);
					}
				}
			}
		}
		else if (!NeedsToRunSetupPlatformsUBT())
		{
			// If AutoSDK is disabled and we didn't run UBT, assume all platforms are valid as there is no way to check.
			for (auto Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
			{
				FName PlatformName = Pair.Key;
				PlatformsSetup.Add(PlatformName, true);
			}
		}

		FString ManualSDKEnvironmentVarsPath = FPaths::EngineIntermediateDir() / FString(TEXT("ManualSDKEnvVars.txt"));
		if (IFileManager::Get().FileExists(*ManualSDKEnvironmentVarsPath))
		{
			SetupEnvironmentFromManualSDK(ManualSDKEnvironmentVarsPath);
		}
	}

public:

	/** Default constructor. */
	FTargetPlatformManagerModule()
		: bRestrictFormatsToRuntimeOnly(false)
		, bForceCacheUpdate(true)
		, bHasInitErrors(false)
		, bIgnoreFirstDelegateCall(true)
	{
	}

	/** Destructor. */
	virtual ~FTargetPlatformManagerModule()
	{
		if (bIsInitialized)
		{
			FModuleManager::Get().OnModulesChanged().RemoveAll(this);
		}
	}


	virtual void Initialize()
	{
		if (bIsInitialized)
		{
			return;
		}

		bIsInitialized = true;

#if WITH_EDITOR && UE_WITH_TURNKEY_SUPPORT
		ITurnkeySupportModule::Get().UpdateSdkInfo();
#endif

		SDKSetup();

		TextureFormatManager = FModuleManager::LoadModulePtr<ITextureFormatManagerModule>("TextureFormat");

		// Must stay ahead of the OnModulesChanged registration below - see PreloadTargetPlatformModules.
		PreloadTargetPlatformModules();

		Invalidate();

		FModuleManager::Get().OnModulesChanged().AddRaw(this, &FTargetPlatformManagerModule::ModulesChangesCallback);
	}

public:

	// ITargetPlatformManagerModule interface

	virtual bool HasInitErrors(FString* OutErrorMessages) const
	{
		if (OutErrorMessages)
		{
			*OutErrorMessages = InitErrorMessages;
		}
		return bHasInitErrors;
	}

	virtual void Invalidate() override
	{
		// Drop everything created so far; platforms are rebuilt on demand from here, so this does
		// not immediately re-create the ones nobody has asked for.
		ResetCreatedPlatforms();

		bForceCacheUpdate = true;
		GetActiveTargetPlatforms();

		bForceCacheUpdate = false;

		// If we've had an error due to an invalid target platform, don't do additional work
		if (!bHasInitErrors)
		{
			// These now only load the format modules hinted by the platforms being built for, rather
			// than by every discovered platform, so warming them here is cheap. It is also the only
			// place they can be warmed: format lookups arrive on task graph workers, and a module
			// cannot be loaded from there at all, so anything missed here cannot be recovered later.
			GetAudioFormats();
			GetShaderFormats();
		}

		OnTargetPlatformsInvalidated.Broadcast();
	}

	virtual FOnTargetPlatformsInvalidated& GetOnTargetPlatformsInvalidatedDelegate() override
	{
		return OnTargetPlatformsInvalidated;
	}

	virtual FOnTargetPlatformCreated& GetOnTargetPlatformCreatedDelegate() override
	{
		return OnTargetPlatformCreated;
	}

	virtual TArray<ITargetPlatform*> GetCreatedTargetPlatforms() override
	{
		FScopeLock Lock(&PlatformsLock);

		return Platforms;
	}

	// Note: this creates every platform - loading three modules and constructing objects for each
	// one - which is rarely what a caller actually wants. Prefer FindTargetPlatform for a known
	// platform, or GetActiveTargetPlatforms for the ones being built for.
	virtual const TArray<ITargetPlatform*>& GetTargetPlatforms() override
	{
		CreateAllPlatforms();

		return Platforms;
	}

	virtual const TArray<ITargetPlatformControls*>& GetTargetPlatformControls() override
	{
		CreateAllPlatforms();

		return PlatformControls;
	}

	// Settings are the half that needs no SDK and owns no devices, so this deliberately does not
	// create Controls. RenderUtilsInit calls this during PreInit to build its per-shader-platform
	// masks, and making that drag in SDK validation and device discovery for every platform on disk
	// would defeat the point of creating platforms on demand.
	virtual const TArray<ITargetPlatformSettings*>& GetTargetPlatformSettings() override
	{
		CreateAllPlatformSettings();

		return PlatformSettings;
	}

	virtual ITargetDevicePtr FindTargetDevice(const FTargetDeviceId& DeviceId) override
	{
		ITargetPlatform* Platform = FindTargetPlatform(DeviceId.GetPlatformName());

		if (Platform != nullptr)
		{
			return Platform->GetDevice(DeviceId);
		}

		return nullptr;
	}

	virtual ITargetPlatform* FindTargetPlatform(FStringView Name) override
	{
		return FindTargetPlatform(FName(Name));
	}

	/**
	 * Which ini platform, if any, would produce a TargetPlatform of this name.
	 *
	 * TargetPlatform names are composed as IniPlatformName [+ "_" + CookFlavor] [+ TargetType], so the
	 * owning ini platform is the longest DataDrivenPlatformInfo name that prefixes the request -
	 * longest so that "LinuxArm64Server" resolves to LinuxArm64 rather than Linux. This is a guess
	 * made without loading anything; callers confirm it by looking the name up afterwards.
	 */
	FName ResolveIniPlatformForTargetPlatformName(FName Name) const
	{
		const FString NameStr = Name.ToString();

		FName BestMatch = NAME_None;
		int32 BestMatchLen = 0;

		for (const TPair<FName, FDataDrivenPlatformInfo>& Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
		{
			const FString IniPlatformStr = Pair.Key.ToString();
			if (IniPlatformStr.Len() > BestMatchLen && NameStr.StartsWith(IniPlatformStr, ESearchCase::IgnoreCase))
			{
				BestMatch = Pair.Key;
				BestMatchLen = IniPlatformStr.Len();
			}
		}

		return BestMatch;
	}

	virtual ITargetPlatform* FindTargetPlatform(FName Name) override
	{
		FScopeLock Lock(&PlatformsLock);

		if (ITargetPlatform** Platform = PlatformsByName.Find(Name))
		{
			return *Platform;
		}

		if (bCreatedAllPlatforms)
		{
			return nullptr;
		}

		// Create just the ini platform that would own this name.
		if (FName IniPlatformName = ResolveIniPlatformForTargetPlatformName(Name); !IniPlatformName.IsNone())
		{
			CreateIniPlatform(IniPlatformName);

			if (ITargetPlatform** Platform = PlatformsByName.Find(Name))
			{
				return *Platform;
			}
		}

		// Custom platforms name themselves whatever they like, so there is nothing to resolve against -
		// they have to be created as a group before we can say the name does not exist.
		CreateCustomPlatforms();

		if (ITargetPlatform** Platform = PlatformsByName.Find(Name))
		{
			return *Platform;
		}

		return nullptr;
	}

	virtual ITargetPlatform* FindTargetPlatform(const TCHAR* Name) override
	{
		return FindTargetPlatform(FName(Name));
	}

	virtual ITargetPlatformSettings* FindTargetPlatformSettingsWithSupport(FName SupportType, FName RequiredSupportedValue) override
	{
		// Same active-platforms-first priority as FindTargetPlatformWithSupport, so that when several
		// platforms support the value the one being built for wins.
		for (ITargetPlatform* Platform : GetActiveTargetPlatforms())
		{
			if (Platform->SupportsValueForType(SupportType, RequiredSupportedValue))
			{
				return Platform->GetTargetPlatformSettings();
			}
		}

		// SupportsValueForType is a Settings method and needs no SDK, so this pass costs Settings
		// objects rather than fully created platforms.
		for (ITargetPlatformSettings* Settings : GetTargetPlatformSettings())
		{
			if (Settings->SupportsValueForType(SupportType, RequiredSupportedValue))
			{
				return Settings;
			}
		}

		return nullptr;
	}

	virtual ITargetPlatform* FindTargetPlatformWithSupport(FName SupportType, FName RequiredSupportedValue)
	{
		// first try to find an active target platform. if that fails, try all target platforms.
		// this gives priority to the active target platform if multiple platforms support the same value
		for (int Pass = 0; Pass < 2; Pass++)
		{
			const TArray<ITargetPlatform*>& TargetPlatforms = (Pass == 0) ? GetActiveTargetPlatforms() : GetTargetPlatforms();

			for (int32 Index = 0; Index < TargetPlatforms.Num(); Index++)
			{
				if (TargetPlatforms[Index]->SupportsValueForType(SupportType, RequiredSupportedValue))
				{
					return TargetPlatforms[Index];
				}
			}
		}

		return nullptr;
	}

	virtual const TArray<ITargetPlatform*>& GetCookingTargetPlatforms() override
	{
		return GetActiveTargetPlatforms();
	}

	virtual const TArray<ITargetPlatform*>& GetActiveTargetPlatforms() override
	{
		static bool bInitialized = false;
		static FRWLock InitializedLock;
		static TArray<ITargetPlatform*> Results;

		// Check if result is already initialized with lightweight read-only lock
		{
			FRWScopeLock InitializedLockGuard(InitializedLock, FRWScopeLockType::SLT_ReadOnly);
			if (bInitialized && !bForceCacheUpdate)
			{
				return Results;
			}
		}

		// Initialize the result now
		{
			FRWScopeLock InitializedLockGuard(InitializedLock, FRWScopeLockType::SLT_Write);
			// Check if another thread initialized the result before this thread received the write lock
			if (!bInitialized || bForceCacheUpdate)
			{
				bInitialized = InitializeActiveTargetPlatforms(Results);
			}
		}

		return Results;
	}

	virtual bool RestrictFormatsToRuntimeOnly() override
	{
		GetActiveTargetPlatforms(); // make sure this is initialized

		return bRestrictFormatsToRuntimeOnly;
	}

	virtual ITargetPlatform* GetRunningTargetPlatform() override
	{
		static bool bInitialized = false;
		static FRWLock InitializedLock;
		static ITargetPlatform* Result = nullptr;

		// Check if result is already initialized with lightweight read-only lock
		{
			FRWScopeLock InitializedLockGuard(InitializedLock, FRWScopeLockType::SLT_ReadOnly);
			if (bInitialized && !bForceCacheUpdate)
			{
				return Result;
			}
		}

		// Initialize the result now
		{
			FRWScopeLock InitializedLockGuard(InitializedLock, FRWScopeLockType::SLT_Write);
			// Check if another thread initialized the result before this thread received the write lock
			if (!bInitialized || bForceCacheUpdate)
			{
				Result = nullptr;

				// The running platform can only come from the host's own ini platform, so create
				// just that one rather than every platform on disk.
				{
					FScopeLock PlatformsScopeLock(&PlatformsLock);
					CreateIniPlatform(FName(FPlatformProperties::IniPlatformName()));
					Result = FindRunningPlatformIn(Platforms);
				}

				// A custom platform can also claim to be the running platform (a cooked editor, for
				// instance), so fall back to the full set if the host's ini platform had no match.
				if (Result == nullptr)
				{
					Result = FindRunningPlatformIn(GetTargetPlatforms());
				}

				bInitialized = (Result != nullptr);
			}
		}

		return Result;
	}

	static ITargetPlatform* FindRunningPlatformIn(const TArray<ITargetPlatform*>& InPlatforms)
	{
		ITargetPlatform* Result = nullptr;

		for (ITargetPlatform* Platform : InPlatforms)
		{
			if (Platform->IsRunningPlatform())
			{
				// we should not have two running platforms
				checkf((Result == nullptr),
					TEXT("Found multiple running platforms.\n\t%s\nand\n\t%s"),
					Result ? *Result->PlatformName() : TEXT("<null>"),
					*Platform->PlatformName()
				);
				Result = Platform;
			}
		}

		return Result;
	}

	template<typename FormatType, typename FormatModuleType, typename HelperType>
	const TArray<const FormatType*>& GetFormatsWithHints()
	{
		// Each build publishes a fresh array that is never mutated afterwards, and superseded ones are
		// retained rather than freed. Callers iterate the returned reference with no lock held, while a
		// widened search can rebuild from another worker at any time - rebuilding in place would pull
		// the array out from under them. Rebuilds only happen on a widened search or a forced update,
		// so at most a couple of small pointer arrays are retained.
		static FRWLock CacheLock;
		static TArray<TUniquePtr<TArray<const FormatType*>>> Snapshots;
		static const TArray<const FormatType*>* Current = nullptr;
		static bool bCurrentBuiltWithAllModules = false;

		// Sample once, so the checks below and the build all agree on which set was scanned. Widening
		// means loading format modules, and only the game thread can do that - off it LoadModulePtr
		// quietly returns null for anything not already loaded - so a widened build is only achievable
		// there, and asking for one anywhere else would produce a snapshot full of holes.
		const bool bLoadAllModules = bLoadAllFormatModules && IsInGameThread();

		{
			FRWScopeLock CacheLockGuard(CacheLock, FRWScopeLockType::SLT_ReadOnly);
			if (Current && !bForceCacheUpdate && bCurrentBuiltWithAllModules == bLoadAllModules)
			{
				return *Current;
			}

			// A worker that saw a widened flag must not rebuild for it. It would publish a snapshot
			// missing every module that is not loaded yet, stamped as though the widened set had been
			// scanned, so every later reader - the game thread included - would keep that incomplete
			// answer while the one-shot widen had already been spent. Use what is published instead:
			// Invalidate() warms these on the game thread, and the game thread rebuilds for the widened
			// set itself.
			if (Current && !IsInGameThread())
			{
				return *Current;
			}
		}

		{
			FRWScopeLock CacheLockGuard(CacheLock, FRWScopeLockType::SLT_Write);
			// Check if another thread published a matching snapshot before this thread got the write lock
			if (!Current || bForceCacheUpdate || bCurrentBuiltWithAllModules != bLoadAllModules)
			{
				TUniquePtr<TArray<const FormatType*>> Rebuilt = MakeUnique<TArray<const FormatType*>>();
				InitializeFormatsWithHints<FormatType, FormatModuleType, HelperType>(*Rebuilt, bLoadAllModules);

				Current = Rebuilt.Get();
				bCurrentBuiltWithAllModules = bLoadAllModules;
				Snapshots.Add(MoveTemp(Rebuilt));
			}

			return *Current;
		}
	}

	/**
	 * Widens format discovery to every format module on disk, once per process.
	 *
	 * Formats are discovered from the hints of the platforms being built for, so a request for a
	 * format belonging to some other platform will not find it. The first such miss falls back to
	 * the exhaustive scan, which the format caches notice so they rebuild against the wider set.
	 *
	 * Only does anything on the game thread, because only the game thread can load a module that is
	 * not loaded yet.
	 *
	 * Preloading the format modules up front - the trick PreloadTargetPlatformModules uses to make
	 * platform creation module-load-free - does not lift that restriction, so it is not worth trying:
	 *   - Format modules do not share the TargetPlatform modules' empty StartupModule. MetalShaderFormat
	 *     builds its format there, so preloading moves that cost to startup rather than removing it.
	 *   - The formats that are lazy are lazy without synchronisation ("if (!Singleton) Singleton = new",
	 *     in ShaderFormatD3D, VulkanShaderFormat and AudioFormatOpus alike), and AudioFormatOGG loads
	 *     the Vorbis DLLs inside GetAudioFormat(). Creating those off the game thread races regardless
	 *     of whether the module was already loaded, in code this module does not own.
	 *
	 * @return false if the scan cannot run here or has already run, so callers stop retrying.
	 */
	bool WidenFormatSearch(const TCHAR* FormatKindDesc, FName MissingFormat)
	{
		// FModuleManager refuses to load an unloaded module off the game thread, so the exhaustive scan
		// would rediscover exactly the set already loaded, still miss, and consume the one-shot flag -
		// leaving a later game-thread miss unable to heal. Report it instead: reaching here means a
		// format is being requested that the hints did not cover, which is a bug either way.
		if (!IsInGameThread())
		{
			UE_LOGF(LogTargetPlatformManager, Error, "%ls format %ls was requested off the game thread and no loaded module provides it. Format modules can only be loaded on the game thread, so the search cannot be widened here. Add its module to the platform's %ls format module hints so it is loaded up front.",
				FormatKindDesc, *MissingFormat.ToString(), FormatKindDesc);

			return false;
		}

		// Claim the widening exactly once, so repeated misses do not each log and rebuild the caches.
		// Setting this is also what invalidates them: they record which set they were built against.
		bool bExpected = false;
		if (!bLoadAllFormatModules.compare_exchange_strong(bExpected, true))
		{
			return false;
		}

		UE_LOGF(LogTargetPlatformManager, Warning, "%ls format %ls was not provided by the hinted modules of the platforms being built for; loading all %ls format modules to find it. If this format is needed regularly, add its module to the platform's format module hints.",
			FormatKindDesc, *MissingFormat.ToString(), FormatKindDesc);

		return true;
	}

	struct FAudioHintHelper
	{
		static IAudioFormat* GetFormatFromModule(IAudioFormatModule* Module)
		{
			return Module->GetAudioFormat();
		}
		static const TCHAR* GetAllModuleWildcard()
		{
			return TEXT("*AudioFormat*");
		}
		static const TCHAR* GetFormatDesc()
		{
			return TEXT("audio");
		}
#if WITH_ENGINE 
		static void GetHintedModules(ITargetPlatform* Platform, TArray<FName>& Hints)
		{
			Platform->GetWaveFormatModuleHints(Hints);
		}
		static void GetRequiredFormats(ITargetPlatform* Platform, TArray<FName>& RequiredFormats)
		{
			Platform->GetAllWaveFormats(RequiredFormats);
		}
#endif
	};

	struct FShaderHintHelper
	{
		static IShaderFormat* GetFormatFromModule(IShaderFormatModule* Module)
		{
			return Module->GetShaderFormat();
		}
		static const TCHAR* GetAllModuleWildcard()
		{
			return SHADERFORMAT_MODULE_WILDCARD;
		}
		static const TCHAR* GetFormatDesc()
		{
			return TEXT("shader");
		}
#if WITH_ENGINE 
		static void GetHintedModules(ITargetPlatform* Platform, TArray<FName>& Hints)
		{
			Platform->GetShaderFormatModuleHints(Hints);
			Hints.Add(TEXT("ShaderFormatVectorVM"));
		}
		static void GetRequiredFormats(ITargetPlatform* Platform, TArray<FName>& RequiredFormats)
		{
			Platform->GetAllTargetedShaderFormats(RequiredFormats);
		}
#endif
	};

	virtual const TArray<const IAudioFormat*>& GetAudioFormats() override
	{
		return GetFormatsWithHints<IAudioFormat, IAudioFormatModule, FAudioHintHelper>();
	}

	static const IAudioFormat* FindAudioFormatInSet(FName Name, const TArray<const IAudioFormat*>& AudioFormats)
	{
		for (int32 Index = 0; Index < AudioFormats.Num(); Index++)
		{
			TArray<FName> Formats;

			AudioFormats[Index]->GetSupportedFormats(Formats);

			for (int32 FormatIndex = 0; FormatIndex < Formats.Num(); FormatIndex++)
			{
				if (Formats[FormatIndex] == Name)
				{
					return AudioFormats[Index];
				}
			}
		}

		return nullptr;
	}

	virtual const IAudioFormat* FindAudioFormat(FName Name) override
	{
		if (const IAudioFormat* Format = FindAudioFormatInSet(Name, GetAudioFormats()))
		{
			return Format;
		}

		if (WidenFormatSearch(TEXT("Audio"), Name))
		{
			return FindAudioFormatInSet(Name, GetAudioFormats());
		}

		return nullptr;
	}

	virtual const ITextureFormat* FindTextureFormat(FName Name) override
	{
		return TextureFormatManager->FindTextureFormat(Name);
	}

	virtual const TArray<const IShaderFormat*>& GetShaderFormats() override
	{
		//if (!AllowShaderCompiling())
		//{
		//	static TArray<const IShaderFormat*> Empty;
		//	return Empty;
		//}

		return GetFormatsWithHints<IShaderFormat, IShaderFormatModule, FShaderHintHelper>();
	}

	virtual const IShaderFormat* FindShaderFormat(FName Name) override
	{
		if (const IShaderFormat* Format = ::FindShaderFormat(Name, GetShaderFormats()))
		{
			return Format;
		}

		if (WidenFormatSearch(TEXT("Shader"), Name))
		{
			return ::FindShaderFormat(Name, GetShaderFormats());
		}

		return nullptr;
	}

	virtual uint32 ShaderFormatVersion(FName Name) override
	{
		uint32 Version = 0;
		if (TryGetShaderFormatVersion(Name, Version))
		{
			return Version;
		}

		if (WidenFormatSearch(TEXT("Shader"), Name) && TryGetShaderFormatVersion(Name, Version))
		{
			return Version;
		}

		// Off the game thread the widen above declined to run, so do not claim the exhaustive scan
		// happened - it would send whoever reads this looking in the wrong place.
		UE_CLOGF(IsInGameThread(), LogTargetPlatformManager, Fatal, "ShaderFormat not found for %ls, even after loading every shader format module. No loaded module reports supporting it.", *Name.ToString());
		UE_LOGF(LogTargetPlatformManager, Fatal, "ShaderFormat not found for %ls, requested off the game thread where the search cannot be widened. No already-loaded module reports supporting it.", *Name.ToString());
		return INDEX_NONE;
	}

	bool TryGetShaderFormatVersion(FName Name, uint32& OutVersion)
	{
		static bool bInitialized = false;
		static bool bBuiltWithAllModules = false;
		static FRWLock InitializedLock;
		static TMap<FName, uint32> FormatVersionCache;

		// Sample once, so the checks below and the build all agree on which set was scanned. Sampled the
		// same way as GetFormatsWithHints, which this is built from: a widened set is only reachable on
		// the game thread, and the two must agree or they would rebuild against each other forever.
		const bool bLoadAllModules = bLoadAllFormatModules && IsInGameThread();

		// Check if result is already initialized with lightweight read-only lock
		{
			FRWScopeLock InitializedLockGuard(InitializedLock, FRWScopeLockType::SLT_ReadOnly);
			if (bInitialized && !bForceCacheUpdate && bBuiltWithAllModules == bLoadAllModules)
			{
				return FindShaderFormatVersion(FormatVersionCache, Name, OutVersion);
			}

			// As in GetFormatsWithHints: a worker rebuilding for a widened flag it cannot satisfy would
			// stamp a narrow result as widened and strand everyone on it.
			if (bInitialized && !IsInGameThread())
			{
				return FindShaderFormatVersion(FormatVersionCache, Name, OutVersion);
			}
		}

		// Initialize the result now
		{
			FRWScopeLock InitializedLockGuard(InitializedLock, FRWScopeLockType::SLT_Write);
			// Check if another thread initialized the result before this thread received the write lock
			if (!bInitialized || bForceCacheUpdate || bBuiltWithAllModules != bLoadAllModules)
			{
				InitializeShaderFormatVersions(FormatVersionCache);
				bBuiltWithAllModules = bLoadAllModules;
				bInitialized = true;
			}

			return FindShaderFormatVersion(FormatVersionCache, Name, OutVersion);
		}
	}

	virtual const TArray<const IPhysXCooking*>& GetPhysXCooking() override
	{
		static TArray<const IPhysXCooking*> Results;

		return Results;
	}

	virtual const IPhysXCooking* FindPhysXCooking(FName Name) override
	{
		return nullptr;
	}

	virtual void SetupEnvironmentVariables(TArray<FString>& EnvVarNames, const TArray<FString>& EnvVarValues) override
	{
		checkf(EnvVarNames.Num() == EnvVarValues.Num(), TEXT("EnvVarNames and EnvVarValues are expected to have the same number of elements."));
		for (int i = 0; i < EnvVarNames.Num(); ++i)
		{
			const FString& EnvVarName = EnvVarNames[i];
			const FString& EnvVarValue = EnvVarValues[i];
			UE_LOGF(LogTargetPlatformManager, Verbose, "Setting variable '%ls' to '%ls'.", *EnvVarName, *EnvVarValue);
			FPlatformMisc::SetEnvironmentVar(*EnvVarName, *EnvVarValue);
		}
	}

protected:

	bool InitializeSinglePlatform(FName PlatformName, const FString& AutoSDKPath)
	{
		InitializeSinglePlatformSettings(PlatformName);
		return InitializeSinglePlatformControls(PlatformName, AutoSDKPath);
	}

	/**
	 * Creates a platform's ITargetPlatformSettings, and nothing else.
	 *
	 * Settings need no SDK and own no devices - they are the cheap half of a target platform - so
	 * consumers that only read per-platform rendering or texture settings can have every platform's
	 * Settings without paying for SDK validation, device discovery, or the merged ITargetPlatform.
	 */
	bool InitializeSinglePlatformSettings(FName PlatformName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::InitializeSinglePlatformSettings);

		const FName PlatformSettingsModuleName = *(PlatformName.ToString() + TEXT("TargetPlatformSettings"));

		ITargetPlatformSettingsModule* ModuleSettings = nullptr;
		if (FModuleManager::Get().ModuleExists(*PlatformSettingsModuleName.ToString()))
		{
			ModuleSettings = FModuleManager::LoadModulePtr<ITargetPlatformSettingsModule>(PlatformSettingsModuleName);
		}

		if (ModuleSettings == nullptr)
		{
			return false;
		}

		// The umbrella module's PlatformSettings array is deliberately left alone here. Every platform
		// module's GetTargetPlatforms override ignores that argument and reaches Settings through the
		// Controls back-pointer instead, so populating it would mean loading that module for nothing.
		bool bIsRunningPlatform = false;
		for (ITargetPlatformSettings* Platform : ModuleSettings->GetTargetPlatformSettings())
		{
			// one running platform
			if (Platform->IsRunningPlatform())
			{
				checkf(!bIsRunningPlatform, TEXT("Cannot have more than one Running Platform"));
				bIsRunningPlatform = true;
			}
			PlatformSettings.Add(Platform);
		}

		if (bIsRunningPlatform)
		{
			checkf(RunningIniPlatform.IsNone() || RunningIniPlatform == PlatformName,
				TEXT("Ini platform '%s' reports a running TargetPlatform, but '%s' already did. Only one ini platform can be the running one."),
				*PlatformName.ToString(), *RunningIniPlatform.ToString());
			RunningIniPlatform = PlatformName;
		}

		return true;
	}

	/** Completes a platform: SDK validation, Controls, and the merged ITargetPlatforms. */
	bool InitializeSinglePlatformControls(FName PlatformName, const FString& AutoSDKPath)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::InitializeSinglePlatformControls);

		// Controls creation is game-thread-only: it broadcasts OnTargetPlatformCreated, whose
		// subscribers do work that is not safe elsewhere - UDeviceProfileManager looks up a UObject to
		// push texture LOD settings, for one - and it sets up AutoSDK environment state on the way.
		// Creating only a platform's Settings has neither problem. Checked on entry so an offending
		// caller fails before any of that happens rather than half way through. If this fires, the fix
		// is to make the subscribers defer rather than to relax the check.
		checkf(IsInGameThread(), TEXT("Target platform '%s' Controls were created off the game thread, which OnTargetPlatformCreated subscribers and AutoSDK setup do not support."), *PlatformName.ToString());

		// try the incoming name as a module name, or as a platform name
		FName PlatformModuleName = PlatformName;
		//@todo Custom TargetPlatforms
		FName PlatformControlsModuleName = *(PlatformName.ToString() + TEXT("TargetPlatformControls"));
		FName PlatformSettingsModuleName = *(PlatformName.ToString() + TEXT("TargetPlatformSettings"));

		ITargetPlatformModule* Module = nullptr;
		ITargetPlatformControlsModule* ModuleControls = nullptr;

		FModuleManager& ModuleManager = FModuleManager::Get();

		if (!ModuleManager.ModuleExists(*PlatformModuleName.ToString()))
		{
			PlatformModuleName = *(PlatformName.ToString() + TEXT("TargetPlatform"));
		}

		if (ModuleManager.ModuleExists(*PlatformModuleName.ToString()))
		{
			Module = FModuleManager::LoadModulePtr<ITargetPlatformModule>(PlatformModuleName);
		}

		const bool bIsRunningPlatform = !PlatformName.IsNone() && RunningIniPlatform == PlatformName;

		if (Module == nullptr)
		{
			if (ModuleManager.ModuleExists(*PlatformModuleName.ToString()))
			{
				// Retry module load with error logging enabled
				EModuleLoadResult Result;
				Module = static_cast<ITargetPlatformModule*>(ModuleManager.LoadModuleWithFailureReason(PlatformModuleName, Result, ELoadModuleFlags::LogFailures));
				UE_CLOGFMT(!Module, LogTargetPlatformManager, Warning,
					"Failed to load module '{PlatformModuleName}' for platform {PlatformName} (Reason={Reason}).",
					PlatformModuleName, PlatformName.ToString(), LexToString(Result));
			}
			else
			{
				UE_LOGFMT(LogTargetPlatformManager, Log,
					"Failed to load module '{PlatformModuleName}' for platform {PlatformName} (Reason={Reason}).",
					PlatformModuleName, PlatformName.ToString(), LexToString(EModuleLoadResult::FileNotFound));
			}
		}

		// original logic for module loading here
		if (Module)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::InitializeSinglePlatform Loading);
			// If AutoSDK is enabled, then we skip the check if AutoSDKPath of this platform is Empty.
			// If AutoSDK is disabled for whatever reason, then we do not skip and base the platform validity on UBT.
			// If the platform is not in the DataDrivenPlatformInfoRegistry, it's a custom platform module
			// that doesn't participate in the standard SDK management system, so skip SDK validation
			bool bSkipSDKCheck = !FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Contains(PlatformName);
			if (bSkipSDKCheck)
			{
				UE_LOGF(LogTargetPlatformManager, Log, "Platform '%ls' not in DataDrivenPlatformInfoRegistry, skipping SDK validation", *PlatformName.ToString());
			}
			FName PlatformSDKNameToCheck = PlatformName;
			if (IsAutoSDKsEnabled())
			{
				bSkipSDKCheck = bSkipSDKCheck || (AutoSDKPath == TEXT(""));
				PlatformSDKNameToCheck = FName(*AutoSDKPath);
				if (!bSkipSDKCheck)
				{
					SetupAutoSDK(AutoSDKPath);
				}
			}

			if (bSkipSDKCheck || bIsRunningPlatform || ValidateSDK(PlatformSDKNameToCheck))
			{
				if (ModuleManager.ModuleExists(*PlatformControlsModuleName.ToString()))
				{
					ModuleControls = FModuleManager::LoadModulePtr<ITargetPlatformControlsModule>(PlatformControlsModuleName);
				}

				if (ModuleControls != nullptr)
				{
					TArray<ITargetPlatformControls*> TargetPlatformControls = ModuleControls->GetTargetPlatformControls(PlatformSettingsModuleName);
					for (ITargetPlatformControls* Platform : TargetPlatformControls)
					{
						PlatformControls.Add(Platform);
						Module->PlatformControls.Add(Platform);
					}
				}

				TArray<ITargetPlatform*> TargetPlatforms = Module->GetTargetPlatforms();
				for (ITargetPlatform* Platform : TargetPlatforms)
				{
					UE_LOGF(LogTargetPlatformManager, Display, "Loaded TargetPlatform '%ls'", *Platform->PlatformName());
					Platforms.Add(Platform);
					PlatformsByName.Add(FName(Platform->PlatformName()), Platform);
				}

				// Broadcast after the whole module's platforms are registered, so a subscriber that
				// looks the platform up by name during the callback finds it.
				for (ITargetPlatform* Platform : TargetPlatforms)
				{
					OnTargetPlatformCreated.Broadcast(Platform);
				}

				// only success path
				return true;
			}
			else
			{
				UE_LOGF(LogTargetPlatformManager, Display, "Failed to SetupSDK for platform '%ls'", *PlatformName.ToString());
			}
		}

		return false;
	}

	/**
	 * Discards every created platform, so the next demand rebuilds from scratch.
	 *
	 * Holders of ITargetPlatform* are told to requery via OnTargetPlatformsInvalidated.
	 */
	void ResetCreatedPlatforms()
	{
		FScopeLock Lock(&PlatformsLock);

		Platforms.Empty(Platforms.Num());
		PlatformsByName.Empty(PlatformsByName.Num());
		// InitializeSinglePlatform appends to these unconditionally, so they have to be reset here
		// alongside Platforms or a second discovery pass leaves duplicates behind.
		PlatformControls.Empty(PlatformControls.Num());
		PlatformSettings.Empty(PlatformSettings.Num());

		CreatedIniPlatforms.Empty(CreatedIniPlatforms.Num());
		CreatedSettingsIniPlatforms.Empty(CreatedSettingsIniPlatforms.Num());
		RunningIniPlatform = NAME_None;
		bCreatedCustomPlatforms = false;
		bCreatedAllPlatforms = false;
		bCreatedAllPlatformSettings = false;
		// bAddedBinariesDirectories is deliberately not reset. Those directories are registered with
		// FModuleManager for the life of the process, so re-adding them finds nothing new - it just
		// repeats the recursive module-directory scan, which the preload has already paid for.
	}

	void EnsureBinariesDirectoriesAdded()
	{
		if (bAddedBinariesDirectories)
		{
			return;
		}
		bAddedBinariesDirectories = true;

#if !IS_MONOLITHIC
		// Find all module subdirectories and add them so we can load dependent modules for target platform modules
		// We may not be able to restrict this to subdirectories found in FPlatformInfo because we could have a subdirectory
		// that is not one of these platforms. Imagine a "Sega" shared directory for the "Genesis" and "Dreamcast" platforms
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::EnsureBinariesDirectoriesAdded FindFilesRecursive);

			TArray<FString> ModuleSubdirs;
			IFileManager::Get().FindFilesRecursive(ModuleSubdirs, *FPlatformProcess::GetModulesDirectory(), TEXT("*"), false, true);
			for (const FString& ModuleSubdir : ModuleSubdirs)
			{
				FModuleManager::Get().AddBinariesDirectory(*ModuleSubdir, false);
			}
		}
#endif
	}

	/**
	 * Whether this ini platform could provide a TargetPlatform in this process, answered purely from
	 * DataDrivenPlatformInfo so it costs nothing and needs no modules loaded.
	 */
	bool IsIniPlatformDiscoverable(FName PlatformName, const FDataDrivenPlatformInfo& Info) const
	{
		if (!Info.bEnabledForUse)
		{
			return false;
		}

#if WITH_EDITOR
		// if we have the editor and we are using -game (but not with -platformrhi)
		// only need to instantiate the current platform if we are not using OverrideSP command
		// If we are using OverrideSP command that means our SP is a preview SP
		// Because of that we must also load the TPS of the Platform we are previewing.
		if (IsRunningGame())
		{
			static bool bUsingPlatformRHI = FString(FCommandLine::Get()).Contains(TEXT("-platformrhi="));
			if (!bUsingPlatformRHI && PlatformName != FPlatformProperties::IniPlatformName() &&
				PlatformName != GetPreviewIniPlatformName())
			{
				return false;
			}
		}
#endif

		return true;
	}

	/**
	 * Loads every TargetPlatform module up front, without creating any platform.
	 *
	 * Modules can only be loaded on the game thread - FModuleManager refuses elsewhere - and a load
	 * that happens after ModulesChangesCallback is registered is indistinguishable from an external
	 * reload. Getting them all in before that point leaves on-demand creation with nothing left to
	 * load, so it can run from any thread, and any callback that does fire is a genuine reload.
	 *
	 * This is affordable only because loading a platform module does almost nothing: StartupModule is
	 * empty or trivial across them, and the platform objects, their config reads, SDK validation and
	 * device discovery all happen in GetTargetPlatform*(), which stays lazy. Format modules are
	 * deliberately not preloaded - that is the exhaustive scan this work exists to avoid.
	 */
	void PreloadTargetPlatformModules()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::PreloadTargetPlatformModules);
		SCOPED_BOOT_TIMING("FTargetPlatformManagerModule::PreloadTargetPlatformModules");

		FModuleManager& ModuleManager = FModuleManager::Get();

		EnsureBinariesDirectoriesAdded();

		auto LoadIfPresent = [&ModuleManager](const FString& ModuleName)
		{
			if (ModuleManager.ModuleExists(*ModuleName))
			{
				ModuleManager.LoadModule(*ModuleName);
			}
		};

		for (const TPair<FName, FDataDrivenPlatformInfo>& Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
		{
			if (!IsIniPlatformDiscoverable(Pair.Key, Pair.Value))
			{
				continue;
			}

			const FString PlatformName = Pair.Key.ToString();

			LoadIfPresent(PlatformName + TEXT("TargetPlatformSettings"));
			// The umbrella module is named for the platform when such a module exists, matching the
			// resolution InitializeSinglePlatformControls does.
			LoadIfPresent(ModuleManager.ModuleExists(*PlatformName) ? PlatformName : PlatformName + TEXT("TargetPlatform"));
			// Loaded regardless of the SDK, unlike creation, which gates Controls behind ValidateSDK.
			// The module on its own is inert; keeping the load unconditional is what makes creation
			// free of module loading later.
			LoadIfPresent(PlatformName + TEXT("TargetPlatformControls"));
		}

		TArray<FString> CustomTargetPlatformModules;
		GConfig->GetArray(TEXT("CustomTargetPlatforms"), TEXT("ModuleName"), CustomTargetPlatformModules, GEditorIni);
		for (const FString& ModuleName : CustomTargetPlatformModules)
		{
			LoadIfPresent(ModuleName);
		}
	}

	/** Creates one ini platform's Settings objects, without its Controls. Idempotent. */
	void CreateIniPlatformSettings(FName IniPlatformName)
	{
		FScopeLock Lock(&PlatformsLock);

		if (CreatedSettingsIniPlatforms.Contains(IniPlatformName))
		{
			return;
		}

		const FDataDrivenPlatformInfo* Info = FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Find(IniPlatformName);
		if (Info == nullptr || !IsIniPlatformDiscoverable(IniPlatformName, *Info))
		{
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*IniPlatformName.ToString());

		CreatedSettingsIniPlatforms.Add(IniPlatformName);
		EnsureBinariesDirectoriesAdded();

		InitializeSinglePlatformSettings(IniPlatformName);
	}

	/**
	 * Creates every discoverable ini platform's Settings, avoiding their Controls and SDK work.
	 *
	 * Custom platforms are the exception: their modules build Settings and Controls together, so if
	 * [CustomTargetPlatforms] is configured this does create those, with the game-thread requirement
	 * that comes with them.
	 */
	void CreateAllPlatformSettings()
	{
		FScopeLock Lock(&PlatformsLock);

		if (bCreatedAllPlatformSettings)
		{
			return;
		}

		for (const TPair<FName, FDataDrivenPlatformInfo>& Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
		{
			CreateIniPlatformSettings(Pair.Key);
		}

		// A custom platform module creates its Settings and Controls together, so there is no cheap
		// half to take - it has to be created whole.
		CreateCustomPlatforms();

		bCreatedAllPlatformSettings = true;
	}

	/** Loads one ini platform's modules and creates its TargetPlatform objects. Idempotent. */
	void CreateIniPlatform(FName IniPlatformName)
	{
		FScopeLock Lock(&PlatformsLock);

		if (CreatedIniPlatforms.Contains(IniPlatformName))
		{
			return;
		}

		const FDataDrivenPlatformInfo* Info = FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Find(IniPlatformName);
		if (Info == nullptr || !IsIniPlatformDiscoverable(IniPlatformName, *Info))
		{
			return;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*IniPlatformName.ToString());

		// Settings first: the Controls modules look their matching Settings up by module name, and the
		// SDK gate needs to know whether this is the running platform.
		CreateIniPlatformSettings(IniPlatformName);

		// Marked before the attempt, not after it: this records "we have tried this platform", so a
		// platform whose SDK is missing is not re-validated on every later lookup. A failed attempt
		// therefore sticks until the next Invalidate(), which is the same reach the eager code had when
		// it built everything once during init.
		CreatedIniPlatforms.Add(IniPlatformName);

		InitializeSinglePlatformControls(IniPlatformName, Info->AutoSDKPath);
	}

	/** Loads the [CustomTargetPlatforms] modules. Their TargetPlatform names are not predictable. */
	void CreateCustomPlatforms()
	{
		FScopeLock Lock(&PlatformsLock);

		if (bCreatedCustomPlatforms)
		{
			return;
		}
		bCreatedCustomPlatforms = true;

		TArray<FString> CustomTargetPlatformModules;
		GConfig->GetArray(TEXT("CustomTargetPlatforms"), TEXT("ModuleName"), CustomTargetPlatformModules, GEditorIni);
		if (CustomTargetPlatformModules.Num() == 0)
		{
			return;
		}

		EnsureBinariesDirectoriesAdded();

		for (const FString& ModuleName : CustomTargetPlatformModules)
		{
			InitializeSinglePlatform(*ModuleName, TEXT(""));
		}
	}

	/** Creates every platform that could exist. The expensive path, kept for GetTargetPlatforms(). */
	void CreateAllPlatforms()
	{
		FScopeLock Lock(&PlatformsLock);

		if (bCreatedAllPlatforms)
		{
			return;
		}

		DECLARE_SCOPE_CYCLE_COUNTER(TEXT("FTargetPlatformManagerModule::CreateAllPlatforms"), STAT_FTargetPlatformManagerModule_DiscoverAvailablePlatforms, STATGROUP_TargetPlatform);

		// find a set of valid target platform names (the platform DataDrivenPlatformInfo.ini file was found indicates support for the platform
		// exists on disk, so the TP is expected to work)
		FScopedSlowTask SlowTask((float)FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos().Num());
		for (const TPair<FName, FDataDrivenPlatformInfo>& Pair : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
		{
			SlowTask.EnterProgressFrame(1);
			CreateIniPlatform(Pair.Key);
		}

		CreateCustomPlatforms();

		bCreatedAllPlatforms = true;

		if (!Platforms.Num())
		{
			UE_LOGF(LogTargetPlatformManager, Error, "No target platforms found!");
		}
	}

	FName GetPreviewIniPlatformName() const
	{
#if WITH_EDITOR
		// Get the platform we are previewing if GMaxRHIShaderPlatform is a preview SP
		if (IsRunningGame() && FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(GMaxRHIShaderPlatform))
		{
			return FDataDrivenShaderPlatformInfo::GetPlatformName(GMaxRHIShaderPlatform);
		}
#endif

		return NAME_None;
	}

	bool SetupEnvironmentFromAutoSDK(const FString& AutoSDKPath)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::SetupEnvironmentFromAutoSDK);

		if (!IsAutoSDKsEnabled())
		{
			return false;
		}

		// Invoke UBT to perform SDK switching, or detect that a proper manual SDK is already setup.				
#if PLATFORM_WINDOWS
		FString HostPlatform(TEXT("HostWin64"));
#else
		FString HostPlatform = FString::Printf(TEXT("Host%hs"), FPlatformProperties::IniPlatformName());
#endif		

		FString TargetSDKRoot = GetAutoSDKPlatformDir(*AutoSDKPath);
		FString SDKInstallManifestFilePath = TargetSDKRoot / UE::AutoSDK::SDKInstallManifestFileName;

		TArray<FString> FileLines;
		// If we are using a manual install, then it is valid for there to be no OutputEnvVars file, so 
		// check for ManualINstall in the CurrentlyInstalled file
		if (FFileHelper::LoadFileToStringArray(FileLines, *SDKInstallManifestFilePath))
		{
			if (FileLines.Num() != 2 && FileLines.Num() != 3)
			{
				UE_LOGF(LogTargetPlatformManager, Warning, "Malformed install manifest file for Platform %ls", *AutoSDKPath);
				return false;
			}

			static const FString ManualSDKString(TEXT("ManualSDK"));
			if (FileLines[1].Compare(ManualSDKString, ESearchCase::IgnoreCase) == 0)
			{
				UE_LOGF(LogTargetPlatformManager, Verbose, "Platform %ls has manual sdk install", *AutoSDKPath);
				return true;
			}
		}
		else
		{
			UE_LOGF(LogTargetPlatformManager, Log, "Install manifest file for Platform %ls not found.  Platform not set up.", *AutoSDKPath);
			return false;			
		}

		static const FString SDKEnvironmentVarsFile(TEXT("OutputEnvVars.txt"));
		FString EnvVarFileName = FPaths::Combine(*TargetSDKRoot, *SDKEnvironmentVarsFile);

		if (!SetupEnvironmentFromEnvVarFile(EnvVarFileName))
		{
			UE_LOGF(LogTargetPlatformManager, Warning, "OutputEnvVars.txt not found for platform: '%ls'", *AutoSDKPath);
			return false;
		}

		UE_LOGF(LogTargetPlatformManager, Verbose, "Platform %ls has auto sdk install", *AutoSDKPath);
		return true;
	}

	void SetupAutoSDK(const FString& AutoSDKPath)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::SetupAndValidateAutoSDK);
		bool bValidSDK = false;
		if (AutoSDKPath.Len() > 0)
		{		
			FName AutoSDKName(*AutoSDKPath);

			// cache result of the last setup attempt to avoid calling UBT all the time.
			bool* bPreviousSetupSuccessful = PlatformsSetup.Find(AutoSDKName);
			if (!bPreviousSetupSuccessful)
			{
				bValidSDK = SetupEnvironmentFromAutoSDK(AutoSDKPath);
				PlatformsSetup.Add(AutoSDKName, bValidSDK);
			}
		}
	}

	bool ValidateSDK(FName PlatformName)
	{
		bool bValidSDK = false;
		bool* SetupSuccessful = PlatformsSetup.Find(PlatformName);
		if (SetupSuccessful)
		{
			bValidSDK = *SetupSuccessful;
		}
		return bValidSDK;
	}

	bool SetupEnvironmentFromManualSDK(const FString& EnvVarFileName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::SetupEnvironmentFromManualSDK);

		UE_LOGF(LogTargetPlatformManager, Verbose, "Reading the manifest for auto-selected manual sdks" );
		bool bResult = SetupEnvironmentFromEnvVarFile(EnvVarFileName);
		IFileManager::Get().Delete(*EnvVarFileName);
		return bResult;
	}

	bool SetupEnvironmentFromEnvVarFile( const FString& EnvVarFileName )
	{
		// If we are using a manual install, then it is valid for there to be no OutputEnvVars file.
		TUniquePtr<FArchive> EnvVarFile(IFileManager::Get().CreateFileReader(*EnvVarFileName));
		if (EnvVarFile)
		{
			TArray<FString> FileLines;
			{
				int64 FileSize = EnvVarFile->TotalSize();
				int64 MemSize = FileSize + 1;
				void* FileMem = FMemory::Malloc(MemSize);
				FMemory::Memset(FileMem, 0, MemSize);

				EnvVarFile->Serialize(FileMem, FileSize);

				FString FileAsString(ANSI_TO_TCHAR(FileMem));
				FileAsString.ParseIntoArrayLines(FileLines);

				FMemory::Free(FileMem);
				EnvVarFile->Close();
			}

			TArray<FString> PathAdds;
			TArray<FString> PathRemoves;
			TArray<FString> EnvVarNames;
			TArray<FString> EnvVarValues;

			const FString VariableSplit(TEXT("="));
			for (int32 i = 0; i < FileLines.Num(); ++i)
			{				
				const FString& VariableString = FileLines[i];

				FString Left;
				FString Right;
				VariableString.Split(VariableSplit, &Left, &Right);
				
				if (Left.Compare(TEXT("strippath"), ESearchCase::IgnoreCase) == 0)
				{
					PathRemoves.Add(Right);
				}
				else if (Left.Compare(TEXT("addpath"), ESearchCase::IgnoreCase) == 0)
				{
					PathAdds.Add(Right);
				}
				else
				{
					// convenience for setup.bat writers.  Trim any accidental whitespace from var names/values.
					EnvVarNames.Add(Left.TrimStartAndEnd());
					EnvVarValues.Add(Right.TrimStartAndEnd());
				}
			}

			// don't actually set anything until we successfully validate and read all values in.
			// we don't want to set a few vars, return a failure, and then have a platform try to
			// build against a manually installed SDK with half-set env vars.
			SetupEnvironmentVariables(EnvVarNames, EnvVarValues);


			FString OrigPathVar = FPlatformMisc::GetEnvironmentVariable(TEXT("PATH"));

			// actually perform the PATH stripping / adding.
			const TCHAR* PathDelimiter = FPlatformMisc::GetPathVarDelimiter();
			TArray<FString> PathVars;
			OrigPathVar.ParseIntoArray(PathVars, PathDelimiter, true);

			TArray<FString> ModifiedPathVars;
			ModifiedPathVars = PathVars;

			// perform removes first, in case they overlap with any adds.
			for (int32 PathRemoveIndex = 0; PathRemoveIndex < PathRemoves.Num(); ++PathRemoveIndex)
			{
				const FString& PathRemove = PathRemoves[PathRemoveIndex];
				for (int32 PathVarIndex = 0; PathVarIndex < PathVars.Num(); ++PathVarIndex)
				{
					const FString& PathVar = PathVars[PathVarIndex];
					if (PathVar.Find(PathRemove, ESearchCase::IgnoreCase) >= 0)
					{
						UE_LOGF(LogTargetPlatformManager, Verbose, "Removing Path: '%ls'", *PathVar);
						ModifiedPathVars.Remove(PathVar);
					}
				}
			}

			// remove all the of ADDs so that if this function is executed multiple times, the paths will be guarateed to be in the same order after each run.
			// If we did not do this, a 'remove' that matched some, but not all, of our 'adds' would cause the order to change.
			for (int32 PathAddIndex = 0; PathAddIndex < PathAdds.Num(); ++PathAddIndex)			
			{
				const FString& PathAdd = PathAdds[PathAddIndex];				
				for (int32 PathVarIndex = 0; PathVarIndex < PathVars.Num(); ++PathVarIndex)
				{
					const FString& PathVar = PathVars[PathVarIndex];
					if (PathVar.Find(PathAdd, ESearchCase::IgnoreCase) >= 0)
					{
						UE_LOGF(LogTargetPlatformManager, Verbose, "Removing Path: '%ls'", *PathVar);
						ModifiedPathVars.Remove(PathVar);
					}
				}
			}

			// perform adds, but don't add duplicates
			for (int32 PathAddIndex = 0; PathAddIndex < PathAdds.Num(); ++PathAddIndex)
			{
				const FString& PathAdd = PathAdds[PathAddIndex];
				if (!ModifiedPathVars.Contains(PathAdd))
				{
					UE_LOGF(LogTargetPlatformManager, Verbose, "Adding Path: '%ls'", *PathAdd);					
					ModifiedPathVars.Add(PathAdd);
				}
			}

			FString ModifiedPath = FString::Join(ModifiedPathVars, PathDelimiter);
			FPlatformMisc::SetEnvironmentVar(TEXT("PATH"), *ModifiedPath);			
			return true;
		}
		else
		{
			return false;
		}
	}

	bool UpdateAfterSDKInstall(FName PlatformName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTargetPlatformManagerModule::UpdateAfterSDKInstall);

		const FDataDrivenPlatformInfo& Info = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(PlatformName);


		FName AutoSDKName = NAME_None;
		FString AutoSDKPath;
		if(IsAutoSDKsEnabled())
		{
			AutoSDKPath = Info.AutoSDKPath;
			AutoSDKName = *AutoSDKPath;
			if (AutoSDKName != NAME_None)
			{
				// make sure we can re-do the AutoSDK setup
				PlatformsSetup.Remove(AutoSDKName);
			}
		}
		else
		{
			// Must call UBT again to update platform status if AutoSDK is off.
			LaunchUBTValidatePlatformsProc(PlatformName);
		}
		
		SDKSetup(PlatformName);

		// note: this assumes, along with other Turnkey code, that there is a TargetPlatform named with the IniPlatformName
		ITargetPlatform* TargetPlatform = FindTargetPlatform(PlatformName);

		bool bTPInitialized = false;
		// if we didn't have a TP before, discover it now, it will do everything we need)
		if (TargetPlatform == nullptr)
		{
			// create the TP(s) that weren't around before due to a bad SDK. The earlier
			// FindTargetPlatform will have already recorded this ini platform as created even
			// though the SDK check rejected it, so clear that first or this is a no-op.
			{
				FScopeLock Lock(&PlatformsLock);
				CreatedIniPlatforms.Remove(PlatformName);
				bCreatedAllPlatforms = false;
			}

			CreateIniPlatform(PlatformName);
			bTPInitialized = FindTargetPlatform(PlatformName) != nullptr;
		}
		else
		{
			if (IsAutoSDKsEnabled())
			{
				if (!AutoSDKPath.IsEmpty())
				{
					// setup AutoSDK, and then re-initialize the TP
					SetupAutoSDK(AutoSDKPath);
				}
			}
			bTPInitialized = TargetPlatform->InitializeHostPlatform();
		}

#if UE_WITH_TURNKEY_SUPPORT
		if (bTPInitialized)
		{
			ITurnkeySupportModule::Get().UpdateSdkInfo();
		}

		ITurnkeySupportModule::Get().ClearDeviceStatus(PlatformName);
#endif
		Invalidate();

		return bTPInitialized;
	}

private:

	void ModulesChangesCallback(FName ModuleName, EModuleChangeReason ReasonForChange)
	{
		if (bIsInDelegateCall)
		{
			return;
		}
		
		if (!bIgnoreFirstDelegateCall && ModuleName.ToString().Contains(TEXT("TargetPlatform")) && !ModuleName.ToString().Contains(TEXT("ProjectTargetPlatformEditor")))
		{
			bIsInDelegateCall = true;
			Invalidate();
			bIsInDelegateCall = false;
		}
		bIgnoreFirstDelegateCall = false;
	}

	bool InitializeActiveTargetPlatforms(TArray<ITargetPlatform*>& OutResults)
	{
		bHasInitErrors = false; // If we had errors before, reset the flag and see later in this function if there are errors.
		InitErrorMessages.Empty();

		OutResults.Empty(OutResults.Num());

		FString PlatformStr;

		if (FParse::Value(FCommandLine::Get(), TEXT("TARGETPLATFORM="), PlatformStr))
		{
			if (PlatformStr == TEXT("None"))
			{
			}
			else if (PlatformStr == TEXT("All"))
			{
				OutResults = GetTargetPlatforms();
			}
			else
			{
				TArray<FString> PlatformNames;

				PlatformStr.ParseIntoArray(PlatformNames, TEXT("+"), true);

				// Resolve the named platforms directly, so only those get created rather than
				// every platform on disk just to string-match against it.
				for (const FString& PlatformName : PlatformNames)
				{
					if (ITargetPlatform* Platform = FindTargetPlatform(FName(*PlatformName)))
					{
						OutResults.AddUnique(Platform);
					}
				}

				if (OutResults.Num() == 0)
				{
					// An invalid platform was specified...
					// Inform the user. Listing what is available does need the full set.
					const TArray<ITargetPlatform*>& TargetPlatforms = GetTargetPlatforms();
					TStringBuilder<1024> AvailablePlatforms;
					for (int32 Index = 0; Index < TargetPlatforms.Num(); Index++)
					{
						if (Index > 0)
						{
							AvailablePlatforms << TEXT(", ");
						}
						AvailablePlatforms << TargetPlatforms[Index]->PlatformName();
					}
					bHasInitErrors = true;
					InitErrorMessages.Appendf(TEXT("Invalid target platform specified (%s). Available = { %s } "), *PlatformStr, *AvailablePlatforms);
					UE_LOGF(LogTargetPlatformManager, Error, "Invalid target platform specified (%ls). Available = { %ls } ", *PlatformStr, *AvailablePlatforms);
					return false;
				}
			}
		}
		else
		{
			// if there is no argument, use the current platform and only build formats that are actually needed to run.
			bRestrictFormatsToRuntimeOnly = true;

			if (ITargetPlatform* RunningPlatform = GetRunningTargetPlatform())
			{
				OutResults.Add(RunningPlatform);
			}
		}

		if (!OutResults.Num())
		{
			UE_LOGF(LogTargetPlatformManager, Display, "Not building assets for any platform.");
		}
		else
		{
			for (int32 Index = 0; Index < OutResults.Num(); Index++)
			{
				UE_LOGF(LogTargetPlatformManager, Display, "Building Assets For %ls", *OutResults[Index]->PlatformName());
			}
		}

		return true;
	}

	template<typename FormatType, typename FormatModuleType, typename HelperType>
	void InitializeFormatsWithHints(TArray<const FormatType*>& OutResults, bool bLoadAllModules)
	{
		OutResults.Empty(OutResults.Num());

		// the functions for dealing with hints are only defined with Engine				
#if WITH_ENGINE 
		TArray<FName> SupportedFormatsByHints;
		TSet<FName> RequiredFormats;

		// Only the platforms being built for need their formats. That is one platform in the cases
		// that matter: a cook names it with -TargetPlatform=, and an editor with no argument selects
		// the running platform. A format belonging to some other platform can still be requested
		// later, which WidenFormatSearch handles.
		TArray<ITargetPlatform*> TargetPlatforms = GetActiveTargetPlatforms();
		if (ITargetPlatform* RunningPlatform = GetRunningTargetPlatform())
		{
			TargetPlatforms.AddUnique(RunningPlatform);
		}

		for (ITargetPlatform* Platform : TargetPlatforms)
		{
			TArray<FName> FormatHints;
			HelperType::GetHintedModules(Platform, FormatHints);
			for (FName HintedModuleName : FormatHints)
			{
				FormatModuleType* Module = FModuleManager::Get().LoadModulePtr<FormatModuleType>(HintedModuleName);
				if (Module != nullptr)
				{
					FormatType* Format = HelperType::GetFormatFromModule(Module);
					if (Format && !OutResults.Contains(Format))
					{
						// remember the module
						OutResults.Add(Format);
						// remember its formats
						Format->GetSupportedFormats(SupportedFormatsByHints);
					}
				}
			}

			// remember the formats the TP needs
			TArray<FName> PlatformRequiredFormats;
			HelperType::GetRequiredFormats(Platform, PlatformRequiredFormats);
			RequiredFormats.Append(PlatformRequiredFormats);
		}

		// make sure every required format was found above. A previous lookup that missed forces the
		// exhaustive pass regardless, since the format it wanted is by definition not hinted here.
		bool bFoundAllFormats = !bLoadAllModules;
		for (FName Format : RequiredFormats)
		{
			if (!bFoundAllFormats)
			{
				break;
			}

			if (!SupportedFormatsByHints.Contains(Format))
			{
				UE_LOGF(LogTargetPlatformManager, Log, "Unable to find %ls format %ls from hinted modules, loading all potential format modules to find it", HelperType::GetFormatDesc(), *Format.ToString());
				bFoundAllFormats = false;
				break;
			}
		}

		// if we found all the formats from the hints, we are done, and Results is filled out
		if (bFoundAllFormats)
		{
			return;
		}
#endif

		// if the hints weren't enough to find everything, then load all modules		
		TArray<FName> Modules;
		FModuleManager::Get().FindModules(HelperType::GetAllModuleWildcard(), Modules);

		if (!Modules.Num())
		{
#if IS_PROGRAM
			// Only log this information to file, but don't report this as an error for standalone programs.
			//   UnrealPak for instance loads TPM to request shader formats only, but doesn't care about audio formats.
			//   The only format UnrealPak is built against is MetalShaderFormat to check whether native shader libs are supported.
			UE_LOGF(LogTargetPlatformManager, Log, "No target %ls formats found!", HelperType::GetFormatDesc());
#else
			UE_LOGF(LogTargetPlatformManager, Error, "No target %ls formats found!", HelperType::GetFormatDesc());
#endif
		}

		for (int32 Index = 0; Index < Modules.Num(); Index++)
		{
			FormatModuleType* Module = FModuleManager::LoadModulePtr<FormatModuleType>(Modules[Index]);
			if (Module)
			{
				FormatType* Format = HelperType::GetFormatFromModule(Module);
				UE_LOGF(LogTargetPlatformManager, Log, "Loaded format module %ls", *Modules[Index].ToString());
				if (Format != nullptr)
				{
					TArray<FName> Formats;
					Format->GetSupportedFormats(Formats);
					for (FName Name : Formats)
					{
						UE_LOGF(LogTargetPlatformManager, Log, "  %ls", *Name.ToString());
					}

					OutResults.AddUnique(Format);
				}
			}
		}
	}

	void InitializeShaderFormatVersions(TMap<FName, uint32>& OutFormatVersionCache)
	{
		OutFormatVersionCache.Reset();

		for (const IShaderFormat* SF : GetShaderFormats())
		{
			TArray<FName> Formats;
			SF->GetSupportedFormats(Formats);
			for (FName FormatName : Formats)
			{
				OutFormatVersionCache.FindOrAdd(FormatName, SF->GetVersion(FormatName));
			}
		}
	}

	bool FindShaderFormatVersion(const TMap<FName, uint32>& FormatVersionCache, FName Name, uint32& OutVersion) const
	{
		if (const uint32* Result = FormatVersionCache.Find(Name))
		{
			OutVersion = *Result;
			return true;
		}

		return false;
	}

	static FString SDKStatusMessage;
	static void OnStatusOutput(FString Message)
	{
		SDKStatusMessage += Message;
	}

	FString InitErrorMessages;

	// Delegate used to notify users of returned ITargetPlatform* pointers when those pointers are destructed due to a call to Invalidate
	FOnTargetPlatformsInvalidated OnTargetPlatformsInvalidated;

	// Fired per ITargetPlatform as it is created, for state that has to be pushed into each platform.
	FOnTargetPlatformCreated OnTargetPlatformCreated;

	// If true we should build formats that are actually required for use by the runtime. 
	// This happens for an ordinary editor run and more specifically whenever there is no
	// TargetPlatform= on the command line.
	bool bRestrictFormatsToRuntimeOnly;

	bool bIsInitialized = false;

	// Flag to force reinitialization of all cached data. This is needed to have up-to-date caches
	// in case of a module reload of a TargetPlatform-Module.
	bool bForceCacheUpdate;

	// Flag to indicate that there were errors during initialization
	bool bHasInitErrors;

	// Set once a format lookup missed and every format module had to be loaded to satisfy it. Keeps
	// subsequent misses from repeating the exhaustive scan, and doubles as the invalidation signal for
	// the format and format-version caches, which record which set they were built against. Distinct
	// from bForceCacheUpdate, which invalidates the platform caches too.
	//
	// Atomic because format lookups arrive on task graph workers, so the caches are consulted from any
	// thread even though only the game thread can set this. See WidenFormatSearch.
	std::atomic<bool> bLoadAllFormatModules = false;

	// Flag to avoid redundant reloads
	bool bIgnoreFirstDelegateCall;
	
	// Flag to avoid recursive reloads
	bool bIsInDelegateCall = false;
	
	// Guards every container below, and the creation bookkeeping that decides when to populate them.
	// Platforms are created on demand now, so these are no longer touched only during single-threaded
	// init: a lookup that hits an already-created platform is safe from any thread, which is what the
	// off-thread format queries rely on.
	//
	// Creation itself is not equally free. Building a platform's Controls broadcasts
	// OnTargetPlatformCreated and so asserts it is on the game thread (see
	// InitializeSinglePlatformControls); only creating a single ini platform's Settings avoids that.
	// A worker must therefore not be the first to ask for a platform that does not exist yet.
	//
	// FCriticalSection is re-entrant, which matters because the creation helpers nest:
	// CreateAllPlatforms -> CreateIniPlatform -> CreateIniPlatformSettings.
	FCriticalSection PlatformsLock;

	// Holds the list of discovered platforms.
	TArray<ITargetPlatform*> Platforms;
	TArray<ITargetPlatformControls*> PlatformControls;
	TArray<ITargetPlatformSettings*> PlatformSettings;

	// Map for fast lookup of platforms by name.
	TMap<FName, ITargetPlatform*> PlatformsByName;

	// Ini platforms whose modules have been loaded and objects created. Keyed by ini platform name
	// ("Windows"), not TargetPlatform name ("WindowsServer"), because one module set produces all of
	// an ini platform's target-type and cook-flavor variants at once.
	TSet<FName> CreatedIniPlatforms;

	// Ini platforms whose Settings objects exist. A superset of CreatedIniPlatforms, since
	// Settings can be created for platforms whose SDK is missing or that will never be built for.
	TSet<FName> CreatedSettingsIniPlatforms;

	// The ini platform that reported a running Settings object, recorded by the Settings phase so the
	// Controls phase can still skip the SDK check for the host platform. Only the editor variant of a
	// platform returns true from IsRunningPlatform(), so at most one platform is ever the running one.
	// NAME_None until it has been created.
	FName RunningIniPlatform;

	bool bCreatedAllPlatformSettings = false;

	// [CustomTargetPlatforms] modules are created as a group: their TargetPlatform names are not
	// derivable from DataDrivenPlatformInfo, so there is nothing to resolve a single one by.
	bool bCreatedCustomPlatforms = false;

	// Set once every discoverable platform has been created, so GetTargetPlatforms() can skip
	// re-walking the registry.
	bool bCreatedAllPlatforms = false;

	// The binaries subdirectory scan only needs doing once per discovery pass.
	bool bAddedBinariesDirectories = false;


	// External module that texture format operations are forwarded to
	ITextureFormatManagerModule* TextureFormatManager;

	// holds the list of Platforms that have attempted setup.
	// When AutoSDK is enabled this holds the AutoSDKName because multiple platform can use the same AutoSDKName
	TMap<FName, bool> PlatformsSetup;
};


FString FTargetPlatformManagerModule::SDKStatusMessage = TEXT("");


IMPLEMENT_MODULE(FTargetPlatformManagerModule, TargetPlatform);
