// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/TargetPlatformSettingsBase.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigUtilities.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogTargetPlatformCustomConfig, Log, All);

namespace UE::TargetPlatform::Private
{
	/** Target platform name without its cook flavor (Android_ASTC -> Android) */
	static FString RemoveCookFlavor(const FString& TargetPlatformName)
	{
		int32 FlavorStart;
		return TargetPlatformName.FindChar(TEXT('_'), FlavorStart) ? TargetPlatformName.Left(FlavorStart) : TargetPlatformName;
	}

	/**
	 * The -TargetPlatform entry that a settings object named PlatformName is for, without its cook flavor, or empty.
	 * Settings of a platform without separate client settings (e.g. IOS) also serve its client target (IOSClient), but an
	 * exact entry wins, so a platform's game settings do not take an entry that its client settings serve.
	 */
	static FString FindCookedTargetPlatform(const TCHAR* PlatformName)
	{
		static const TArray<FString> CookedPlatforms = []()
		{
			TArray<FString> Result;
			FString Value;
			if (FParse::Value(FCommandLine::Get(), TEXT("-TargetPlatform="), Value))
			{
				Value.ParseIntoArray(Result, TEXT("+"));
			}
			return Result;
		}();

		for (const FString& Cooked : CookedPlatforms)
		{
			const FString Name = RemoveCookFlavor(Cooked);
			if (Name.Equals(PlatformName, ESearchCase::IgnoreCase))
			{
				return Name;
			}
		}

		const FString ClientName = FString(PlatformName) + TEXT("Client");
		for (const FString& Cooked : CookedPlatforms)
		{
			const FString Name = RemoveCookFlavor(Cooked);
			if (Name.Equals(ClientName, ESearchCase::IgnoreCase))
			{
				return Name;
			}
		}
		return FString();
	}

	struct FIniPlatformTargets
	{
		TArray<FString> Platforms;
		/** The target platform whose CustomConfig is in the ini platform's config, if any */
		FString PlatformWithCustomConfig;
		bool bConflictReported = false;
	};

	static FCriticalSection Lock;
	static TMap<FString, FIniPlatformTargets> TargetsPerIniPlatform;
	/** Target platforms whose CustomConfig is in their config */
	static TSet<FString> PlatformsWithCustomConfig;

	static void ReportConflict(FIniPlatformTargets& Targets, const FString& IniPlatform)
	{
		if (!Targets.bConflictReported)
		{
			Targets.bConflictReported = true;
			UE_LOGF(LogTargetPlatformCustomConfig, Error, "%ls share the %ls config, and the CustomConfig of %ls applies to all of them; cook them separately.",
				*FString::Join(Targets.Platforms, TEXT(", ")), *IniPlatform, *Targets.PlatformWithCustomConfig);
		}
	}

	static FString GetTargetPlatformCustomConfig(FConfigCacheIni* ConfigSystem, const FString& TargetPlatformName)
	{
		FString CustomConfig;
		ConfigSystem->GetString(TEXT("TargetPlatformCustomConfig"), *TargetPlatformName, CustomConfig, GEngineIni);
		return CustomConfig;
	}

	/**
	 * Config/<IniPlatform>/Custom/<CustomConfig>/<IniPlatform>*.ini for the ini platform and its parents, with restricted and
	 * platform extension copies, per branch and in static hierarchy order. Dynamic layers of equal priority have no defined
	 * order, so each directory gets its own priority.
	 */
	static TMap<FName, TArray<FDynamicLayerInfo>> FindCustomConfigLayers(const FString& IniPlatform, const FString& CustomConfig, FName Tag)
	{
		TMap<FName, TArray<FDynamicLayerInfo>> LayersPerBranch;
		TArray<FString> IniPlatforms = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(FName(*IniPlatform)).IniParentChain;
		IniPlatforms.Add(IniPlatform);

		uint16 Priority = 1;
		for (const FString& Platform : IniPlatforms)
		{
			TArray<FString> Dirs = FPaths::GetExtensionDirs(FPaths::ProjectDir(), FPaths::Combine(TEXT("Config"), Platform, TEXT("Custom"), CustomConfig),
				FPaths::EGetExtensionDirsFlags::WithBase | FPaths::EGetExtensionDirsFlags::WithRestricted);
			Dirs.Add(FPaths::Combine(FPaths::ProjectPlatformExtensionDir(*Platform), TEXT("Config"), TEXT("Custom"), CustomConfig));
			for (const FString& Dir : Dirs)
			{
				TArray<FString> Filenames;
				IFileManager::Get().FindFiles(Filenames, *FPaths::Combine(Dir, Platform + TEXT("*.ini")), true, false);
				for (const FString& Filename : Filenames)
				{
					const FString BranchName = FPaths::GetBaseFilename(Filename).RightChop(Platform.Len());
					if (!BranchName.IsEmpty())
					{
						LayersPerBranch.FindOrAdd(FName(*BranchName)).Add({ FPaths::Combine(Dir, Filename), Tag, Priority });
					}
				}
				++Priority;
			}
		}
		return LayersPerBranch;
	}

	static void AddLayers(FConfigCacheIni* ConfigSystem, const TMap<FName, TArray<FDynamicLayerInfo>>& LayersPerBranch, const FString& IniPlatform, FConfigModificationTracker* ChangeTracker)
	{
		for (const TPair<FName, TArray<FDynamicLayerInfo>>& BranchLayers : LayersPerBranch)
		{
			FConfigBranch* Branch = ConfigSystem->FindBranch(BranchLayers.Key, FString());
			if (Branch == nullptr)
			{
				UE_LOGF(LogTargetPlatformCustomConfig, Warning, "No %ls config branch on %ls for %ls.", *BranchLayers.Key.ToString(), *IniPlatform, *BranchLayers.Value[0].Filename);
				continue;
			}
			Branch->AddDynamicLayersToHierarchy(BranchLayers.Value, ChangeTracker);
			for (const FDynamicLayerInfo& Layer : BranchLayers.Value)
			{
				UE_LOGF(LogTargetPlatformCustomConfig, Log, "Added %ls to the %ls config.", *Layer.Filename, *IniPlatform);
			}
		}
	}
}

void FTargetPlatformSettingsBase::ApplyTargetCustomConfig(const TCHAR* PlatformName)
{
#if ALLOW_OTHER_PLATFORM_CONFIG
	using namespace UE::TargetPlatform::Private;

	// Settings exist for every variant of an ini platform but share its config, so only cooked variants may add to it
	const FString TargetPlatformName = FindCookedTargetPlatform(PlatformName);
	if (TargetPlatformName.IsEmpty())
	{
		return;
	}

	FScopeLock ScopeLock(&Lock);

	const FString IniPlatform = IniPlatformName();
	FIniPlatformTargets& Targets = TargetsPerIniPlatform.FindOrAdd(IniPlatform);
	if (Targets.Platforms.Contains(TargetPlatformName))
	{
		return;
	}
	Targets.Platforms.Add(TargetPlatformName);

	// Another cooked variant's CustomConfig is already in the shared config
	if (!Targets.PlatformWithCustomConfig.IsEmpty())
	{
		ReportConflict(Targets, IniPlatform);
		return;
	}

	FConfigCacheIni* PlatformConfig = FConfigCacheIni::ForPlatform(FName(*IniPlatform));
	const FString CustomConfig = GetTargetPlatformCustomConfig(PlatformConfig, TargetPlatformName);
	if (CustomConfig.IsEmpty())
	{
		return;
	}

	// The process CustomConfig is in every platform's config already
	const bool bIsProcessCustomConfig = CustomConfig == FConfigCacheIni::GetCustomConfigString();
	if (!bIsProcessCustomConfig)
	{
		// The project-level CustomConfig layer ranks below the platform files, which a dynamic layer cannot
		for (const FString& Dir : FPaths::GetExtensionDirs(FPaths::ProjectDir(), FPaths::Combine(TEXT("Config"), TEXT("Custom"), CustomConfig),
			FPaths::EGetExtensionDirsFlags::WithBase | FPaths::EGetExtensionDirsFlags::WithRestricted))
		{
			if (IFileManager::Get().DirectoryExists(*Dir))
			{
				UE_LOGF(LogTargetPlatformCustomConfig, Error, "CustomConfig %ls of %ls has project-level files in %ls, which cannot be applied per target platform.", *CustomConfig, *TargetPlatformName, *Dir);
				return;
			}
		}

		const bool bIsHostIniPlatform = IniPlatform == ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
		if (PlatformConfig == GConfig && !bIsHostIniPlatform)
		{
			UE_LOGF(LogTargetPlatformCustomConfig, Error, "The %ls config is not loaded, so CustomConfig %ls of %ls cannot be applied.", *IniPlatform, *CustomConfig, *TargetPlatformName);
			return;
		}

		if (Targets.Platforms.Num() > 1)
		{
			Targets.PlatformWithCustomConfig = TargetPlatformName;
			ReportConflict(Targets, IniPlatform);
			return;
		}

		const FName Tag(*FString::Printf(TEXT("TargetPlatformCustomConfig_%s"), *TargetPlatformName));
		const TMap<FName, TArray<FDynamicLayerInfo>> LayersPerBranch = FindCustomConfigLayers(IniPlatform, CustomConfig, Tag);
		if (LayersPerBranch.IsEmpty())
		{
			UE_LOGF(LogTargetPlatformCustomConfig, Warning, "No %ls config files for CustomConfig %ls of %ls.", *IniPlatform, *CustomConfig, *TargetPlatformName);
			return;
		}

		if (PlatformConfig != GConfig)
		{
			// No change tracker: its cvar updates would apply to the host's live cvars
			AddLayers(PlatformConfig, LayersPerBranch, IniPlatform, nullptr);
			// Platform cvar values are emulated from config and cached on first use
			IConsoleManager::Get().ClearAllPlatformCVars(FName(*IniPlatform));
		}

		// On a host of the same ini platform, GConfig is the target's config, and cooking reads some of its cvars live
		if (bIsHostIniPlatform)
		{
			UE::DynamicConfig::PerformDynamicConfig(Tag, [&LayersPerBranch, &IniPlatform](FConfigModificationTracker* ChangeTracker)
			{
				AddLayers(GConfig, LayersPerBranch, IniPlatform, ChangeTracker);
			});
			// As engine startup does; dynamic config does not update cvars before the device profile manager exists
			UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.RendererSettings"), *GEngineIni, ECVF_SetByProjectSetting);
			UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("ConsoleVariables"), *GEngineIni, ECVF_SetBySystemSettingsIni);
		}
	}

	Targets.PlatformWithCustomConfig = TargetPlatformName;
	PlatformsWithCustomConfig.Add(TargetPlatformName);
	if (Targets.Platforms.Num() > 1)
	{
		ReportConflict(Targets, IniPlatform);
	}
#endif
}

FString UE::TargetPlatform::GetUnappliedTargetCustomConfig(const ITargetPlatform& TargetPlatform)
{
#if ALLOW_OTHER_PLATFORM_CONFIG
	using namespace UE::TargetPlatform::Private;

	const FString TargetPlatformName = RemoveCookFlavor(TargetPlatform.PlatformName());
	const FString CustomConfig = GetTargetPlatformCustomConfig(TargetPlatform.GetConfigSystem(), TargetPlatformName);
	FScopeLock ScopeLock(&Lock);
	if (!CustomConfig.IsEmpty() && CustomConfig != FConfigCacheIni::GetCustomConfigString() && !PlatformsWithCustomConfig.Contains(TargetPlatformName))
	{
		return CustomConfig;
	}
#endif
	return FString();
}
