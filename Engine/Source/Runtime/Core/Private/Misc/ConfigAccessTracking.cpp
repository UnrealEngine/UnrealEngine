// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/ConfigAccessTracking.h"

#if UE_WITH_CONFIG_TRACKING
#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Misc/ConfigAccessData.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/Tuple.h"

// LightWeightRWLock
#include <atomic>
#include "HAL/Platform.h"
#include "HAL/PlatformProcess.h"
#endif

#if UE_WITH_CONFIG_TRACKING

namespace UE::ConfigAccessTracking
{

thread_local bool bIgnoreReads = false;

FFile::FFile(const FConfigFile* InConfigFile)
	: ConfigFile(InConfigFile)
	, bSavedHasConfigFile(false)
	, bSavedConfigFileHasPlatformName(false)
	, bPlatformNameInitialized(false)
	, bOverridePlatformName(false)
	, bSavedOverridePlatformName(false)
{
}

FName FFile::GetFilenameToLoad() const
{
	if (!ConfigFile)
	{
		return NAME_None;
	}
	if (!OverrideFilenameToLoad.IsNone())
	{
		return OverrideFilenameToLoad;
	}
	// Branch->IniName is used by FindBranch and is more authoritative for finding the ConfigFile than
	// ConfigFile->Name.
	if (ConfigFile->Branch && !ConfigFile->Branch->IniName.IsNone())
	{
		return ConfigFile->Branch->IniName;
	}
	return ConfigFile->Name;
}

FName FFile::GetPlatformName()
{
	bool bDirty = false;
	bool bHasConfigFile = ConfigFile != nullptr;
	if (!bPlatformNameInitialized)
	{
		bDirty = true;
	}
	else if (bSavedHasConfigFile != bHasConfigFile || bSavedOverridePlatformName != bOverridePlatformName)
	{
		bDirty = true;
	}
	// if !bHasConfigFile there is nothing further to test; not dirty
	else if (bHasConfigFile)
	{
		if (ConfigFile->bHasPlatformName != bSavedConfigFileHasPlatformName)
		{
			bDirty = true;
		}
		else
		{
			if (!ConfigFile->bHasPlatformName || ConfigFile->PlatformName.IsEmpty())
			{
				bDirty = !SavedConfigFilePlatformName.IsEmpty();
			}
			else
			{
				// Compare by pointer rather than by string compare, to be cheaper
				bDirty = (SavedConfigFilePlatformName.GetData() != *ConfigFile->PlatformName ||
					SavedConfigFilePlatformName.Len() != ConfigFile->PlatformName.Len());
			}
		}
	}
	if (!bDirty)
	{
		return PlatformName;
	}
	bSavedHasConfigFile = bHasConfigFile;
	bSavedOverridePlatformName = bOverridePlatformName;
	if (!bHasConfigFile)
	{
		bSavedConfigFileHasPlatformName = false;
		SavedConfigFilePlatformName.Reset();
	}
	else
	{
		bSavedConfigFileHasPlatformName = ConfigFile->bHasPlatformName;
		SavedConfigFilePlatformName = ConfigFile->PlatformName;
	}
	bPlatformNameInitialized = true;

	if (bOverridePlatformName)
	{
		// Currently the only time we need to override the platformname is when we are clearing it, so we don't keep a
		// separate variable for OverriddenPlatformName, we just interpret it as being NAME_None
		PlatformName = NAME_None;
	}
	else if (!ConfigFile)
	{
		PlatformName = NAME_None;
	}
	else if (ConfigFile->bHasPlatformName)
	{
		// The platform that was passed to LoadExternalIniFile
		PlatformName = FName(FStringView(ConfigFile->PlatformName));
	}
	else if (!GConfig || !GConfig->IsReadyForUse())
	{
		// All unmarked-platform config files read during config startup are platform-agnostic.
		// That property is required because we cannot fall back to the search through
		// GetAllPlatformInfos and SourceIniHierarchy below during startup, because they are not
		// yet threadsafe to access.
		PlatformName = NAME_None;
	}
	else if (ConfigFile->Branch != nullptr)
	{
		PlatformName = ConfigFile->Branch->Platform;
	}
	else
	{
		// if it didn't have a branch or a platformname in itself, there's no Platform to be found
		PlatformName = NAME_None;
	}
	return PlatformName;
}

void FFile::SetAsLoadTypeConfigSystem(FConfigCacheIni& ConfigSystem, FConfigFile& InConfigFile)
{
	check(&InConfigFile == this->ConfigFile);
	if (!ConfigSystem.IsGloballyRegistered())
	{
		// We only know how to load globally registered ConfigSystems. If this system is not globally registered leave its
		// FConfigFiles as Uninitialized LoadType.
		return;
	}
	InConfigFile.LoadType = UE::ConfigAccessTracking::ELoadType::ConfigSystem;
	if (&ConfigSystem == GConfig)
	{
		// GConfig's platform is set equal to the editor's platform (e.g. Windows), but we need to mark
		// FConfigFiles as coming from GConfig, so set the override platformname
		bOverridePlatformName = true;
	}
}

FSection::FSection(FFile& InFileAccess, FStringView InSectionName)
	: FileAccess(&InFileAccess)
	, SectionName(FName(InSectionName, NAME_NO_NUMBER_INTERNAL).GetComparisonIndex())
{
}

FIgnoreScope::FIgnoreScope()
	: bPreviousIgnoreReads(bIgnoreReads)
{
	bIgnoreReads = true;
}

FIgnoreScope::~FIgnoreScope()
{
	bIgnoreReads = bPreviousIgnoreReads;
}

namespace Private
{

std::atomic<int32> ConfigValueReadCallbackQuantity;

struct FConfigReadCallbacks
{
	static FConfigReadCallbacks& Get()
	{
		static FConfigReadCallbacks Callbacks;
		return Callbacks;
	}

	void OnConfigValueRead(UE::ConfigAccessTracking::FSection& Section, FMinimalName ValueName)
	{
		UE::TReadScopeLock _(HandleLock);
		if (ConfigValueReadCallbacks.IsEmpty())
		{
			return;
		}
		FFile& FileAccess = *Section.FileAccess;
		const FNameEntryId FileName = FileAccess.GetFilenameToLoad().GetComparisonIndex();
		if (FileName.IsNone() || Section.SectionName.IsNone())
		{
			return;
		}
		const FConfigAccessData AccessData(FileAccess.ConfigFile->LoadType, FileAccess.GetPlatformName().GetComparisonIndex(),
			FileName, Section.SectionName, ValueName, nullptr /* RequestingPlatform */);
		for (auto& Pair : ConfigValueReadCallbacks)
		{
			Pair.Value(AccessData, FileAccess.ConfigFile);
		}
	}

	void ReportConfigValueRead(const FConfigAccessData& AccessData)
	{
		UE::TReadScopeLock _(HandleLock);
		for (auto& Pair : ConfigValueReadCallbacks)
		{
			Pair.Value(AccessData, nullptr /* ConfigFile */);
		}
	}

	FConfigValueReadCallbackId AddConfigValueReadCallback(FConfigValueReadCallbackFunc Func)
	{
		FConfigValueReadCallbackId Result;
		UE::TWriteScopeLock _(HandleLock);
		NextHandleId++;
		ConfigValueReadCallbacks.Add({ NextHandleId, Func });
		UE_AUTORTFM_OPEN
		{
			++ConfigValueReadCallbackQuantity;
		};
		UE_AUTORTFM_ONABORT()
		{
			--ConfigValueReadCallbackQuantity;
		};
		Result = FConfigValueReadCallbackId{ NextHandleId };
		return Result;
	}

	void RemoveConfigValueReadCallback(FConfigValueReadCallbackId Handle)
	{
		UE::TWriteScopeLock _(HandleLock);
		for (int32 i = ConfigValueReadCallbacks.Num() - 1; i >= 0; --i)
		{
			auto& Pair = ConfigValueReadCallbacks[i];
			if (Pair.Key == Handle.Id)
			{
				ConfigValueReadCallbacks.RemoveAt(i);
				UE_AUTORTFM_OPEN
				{
					--ConfigValueReadCallbackQuantity;
				};
				UE_AUTORTFM_ONABORT()
				{
					++ConfigValueReadCallbackQuantity;
				};
			}
		}
	}

private:
	int32 NextHandleId = 0;
	TArray<TTuple<int32, FConfigValueReadCallbackFunc>> ConfigValueReadCallbacks;
	FTransactionallySafeRWLock HandleLock;
};

void OnConfigValueReadInternal(UE::ConfigAccessTracking::FSection* Section, FMinimalName ValueName,
	const FConfigValue& ConfigValue)
{
	// By contract with FConfigFile::SuppressReporting we guarantee that we do not report reads of FConfigValue of
	// suppressed ConfigFiles; we implement this by early exiting if the ConfigFile pointer is null.
	if (!Section || !Section->FileAccess || !Section->FileAccess->ConfigFile)
	{
		return;
	}

	// Implementation of FIgnoreScope
	if (bIgnoreReads)
	{
		return;
	}

	FConfigReadCallbacks::Get().OnConfigValueRead(*Section, ValueName);
}

} // namespace Private

void ReportConfigValueRead(const FConfigAccessData& AccessData)
{
	if (Private::ConfigValueReadCallbackQuantity.load(std::memory_order_acquire) == 0 || bIgnoreReads)
	{
		return;
	}
	Private::FConfigReadCallbacks::Get().ReportConfigValueRead(AccessData);
}

FConfigValueReadCallbackId AddConfigValueReadCallback(FConfigValueReadCallbackFunc Callback)
{
	return UE::ConfigAccessTracking::Private::FConfigReadCallbacks::Get().AddConfigValueReadCallback(Callback);
}

void RemoveConfigValueReadCallback(FConfigValueReadCallbackId Handle)
{
	UE::ConfigAccessTracking::Private::FConfigReadCallbacks::Get().RemoveConfigValueReadCallback(Handle);
}

} // namespace UE::ConfigAccessTracking

#endif
