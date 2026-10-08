// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/CachedConfigReads.h"

#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"

bool UE::Engine::Private::IsInheritableComponentsEnabled()
{
	static const FBoolConfigValueHelper EnableInheritableComponents(TEXT("Kismet"), TEXT("bEnableInheritableComponents"), GEngineIni);
	UE_PROVIDE_CACHED_CONFIG_VALUE_READ(TEXT("Kismet"), TEXT("bEnableInheritableComponents"), GEngineIni);
	return EnableInheritableComponents;
}

#if UE_WITH_CONFIG_TRACKING

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Set.h"
#include "HAL/PlatformTLS.h"
#include "Misc/PackageAccessTracking.h"

class ITargetPlatform;

namespace UE::ConfigAccessTracking
{

bool FRecordedConfigReads::TryReplay() const
{
	if (!bReplayable)
	{
		return false;
	}

	TArray<const FConfigValue*, TInlineAllocator<32>> Values;
	Values.Reserve(Reads.Num());
	for (const FRead& Read : Reads)
	{
		FConfigCacheIni* ConfigSystem = FConfigCacheIni::ForPlatform(Read.PlatformName);
		if (!ConfigSystem)
		{
			return false;
		}
		FConfigFile* ConfigFile = ConfigSystem->FindConfigFile(Read.Filename);
		if (!ConfigFile && !Read.BaseName.IsNone())
		{
			ConfigFile = ConfigSystem->FindConfigFileWithBaseName(Read.BaseName);
		}
		if (!ConfigFile)
		{
			return false;
		}
		const FConfigSection* Section = ConfigFile->FindSection(Read.SectionName.ToString());
		if (!Section)
		{
			return false;
		}
		// A value that was found when recording but is gone now means the config changed; recompute.
		const FConfigValue* Value = Section->Find(Read.ValueName);
		if (!Value)
		{
			return false;
		}
		Values.Add(Value);
	}

	for (const FConfigValue* Value : Values)
	{
		// GetValue reports the read to the config read callbacks, which attribute it to the current package.
		Value->GetValue();
	}
	return true;
}

FConfigReadRecorder::FConfigReadRecorder(FRecordedConfigReads& InRecording)
	: Recording(InRecording)
{
	const uint32 RecordingThreadId = FPlatformTLS::GetCurrentThreadId();
	CallbackId = AddConfigValueReadCallback(
		[this, RecordingThreadId](FSection* Section, FMinimalName ValueName, const FConfigValue& /*ConfigValue*/)
		{
			if (FPlatformTLS::GetCurrentThreadId() != RecordingThreadId)
			{
				return;
			}
			// The callback contract guarantees Section, FileAccess and ConfigFile are valid.
			const FConfigFile* ConfigFile = Section->FileAccess->ConfigFile;
			if (ConfigFile->LoadType != ELoadType::ConfigSystem)
			{
				// Temporary and external files cannot be looked up again later.
				Recording.bReplayable = false;
				return;
			}
			FRecordedConfigReads::FRead& Read = Recording.Reads.AddDefaulted_GetRef();
			Read.PlatformName = Section->FileAccess->GetPlatformName();
			Read.Filename = Section->FileAccess->GetFilenameToLoad().ToString();
			Read.BaseName = ConfigFile->Name;
			Read.SectionName = FName::CreateFromDisplayId(Section->SectionName, NAME_NO_NUMBER_INTERNAL);
			Read.ValueName = FName(ValueName);
		});
}

FConfigReadRecorder::~FConfigReadRecorder()
{
	RemoveConfigValueReadCallback(CallbackId);
}

bool IsConfigReadTrackingActive()
{
	return Private::ConfigValueReadCallbackQuantity.load(std::memory_order_relaxed) > 0;
}

namespace
{
	struct FProvidedKey
	{
		FName PackageName;
		const ITargetPlatform* TargetPlatform;
		FName CacheKey;

		bool operator==(const FProvidedKey& Other) const
		{
			return PackageName == Other.PackageName && TargetPlatform == Other.TargetPlatform && CacheKey == Other.CacheKey;
		}
		friend uint32 GetTypeHash(const FProvidedKey& Key)
		{
			return HashCombineFast(HashCombineFast(GetTypeHash(Key.PackageName), GetTypeHash(Key.TargetPlatform)),
				GetTypeHash(Key.CacheKey));
		}
	};

	// The config tracker never drops records, so ProvidedKeys is not reset; if that changes, reset it at GC like the unversioned schema replay.
	UE::FMutex ProvidedKeysLock;
	TSet<FProvidedKey> ProvidedKeys;

#if UE_WITH_PACKAGE_ACCESS_TRACKING
	/** The current thread's package build scope, or null when config reads are not recorded as package dependencies. */
	const PackageAccessTracking_Private::FTrackedData* GetBuildScopeForCachedConfigReads()
	{
		if (!IsConfigReadTrackingActive())
		{
			return nullptr;
		}
		const PackageAccessTracking_Private::FTrackedData* AccumulatedScopeData =
			PackageAccessTracking_Private::FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
		if (!AccumulatedScopeData || AccumulatedScopeData->BuildOpName.IsNone() || AccumulatedScopeData->PackageName.IsNone())
		{
			return nullptr;
		}
		return AccumulatedScopeData;
	}

	/**
	 * The key this thread last found or added in ProvidedKeys. ProvidedKeys only grows, so a match means the key is
	 * already provided; consecutive calls usually come from the same package and skip the lock.
	 */
	thread_local FProvidedKey LastProvidedKeyOnThread{ NAME_None, nullptr, NAME_None };

	bool MarkCachedConfigReadsProvided(const PackageAccessTracking_Private::FTrackedData& ScopeData, FName CacheKey)
	{
		// The config tracker keeps records for the whole cook and filters them by the requesting target platform, so one
		// delivery per package and platform is enough.
		const FProvidedKey Key{ ScopeData.PackageName, ScopeData.TargetPlatform, CacheKey };
		if (Key == LastProvidedKeyOnThread)
		{
			return false;
		}
		bool bAlreadyProvided = false;
		{
			UE::TUniqueLock Lock(ProvidedKeysLock);
			ProvidedKeys.Add(Key, &bAlreadyProvided);
		}
		LastProvidedKeyOnThread = Key;
		return !bAlreadyProvided;
	}
#endif
}

bool ShouldProvideCachedConfigReads(FStringView CacheKey)
{
#if UE_WITH_PACKAGE_ACCESS_TRACKING
	const PackageAccessTracking_Private::FTrackedData* ScopeData = GetBuildScopeForCachedConfigReads();
	return ScopeData && MarkCachedConfigReadsProvided(*ScopeData, FName(CacheKey));
#else
	return false;
#endif
}

bool ShouldProvideCachedConfigReadsByName(FName CacheKey)
{
#if UE_WITH_PACKAGE_ACCESS_TRACKING
	const PackageAccessTracking_Private::FTrackedData* ScopeData = GetBuildScopeForCachedConfigReads();
	return ScopeData && MarkCachedConfigReadsProvided(*ScopeData, CacheKey);
#else
	return false;
#endif
}

void ProvideCachedConfigValueRead(FName CacheKey, const TCHAR* Section, const TCHAR* Key, const FString& Filename)
{
	if (GConfig && ShouldProvideCachedConfigReadsByName(CacheKey))
	{
		// The read reports the value to the config read callbacks, which attribute it to the current package.
		FString Unused;
		GConfig->GetString(Section, Key, Unused, Filename);
	}
}

} // namespace UE::ConfigAccessTracking

#if WITH_DEV_AUTOMATION_TESTS && UE_WITH_PACKAGE_ACCESS_TRACKING

#include "Cooker/CookDependency.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageAccessTrackingOps.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCachedConfigReadsDisabledTrackingScopeTest,
	"System.Core.Cooker.CachedConfigReads.DisabledTrackingScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCachedConfigReadsDisabledTrackingScopeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ConfigAccessTracking;
	using namespace PackageAccessTracking_Private;

	// Any config read callback makes config reads tracked.
	FRecordedConfigReads UnusedRecording;
	FConfigReadRecorder TrackingActive(UnusedRecording);

	const FString Unique = FGuid::NewGuid().ToString();
	const FName PackageName(*(TEXT("/Temp/CachedConfigReadsTest_") + Unique));
	const FName NestedPackageName(*(TEXT("/Temp/CachedConfigReadsTestNested_") + Unique));
	const FName CacheKey(*(TEXT("CachedConfigReadsTest:") + Unique));

	FPackageAccessRefScope SaveScope(PackageName, PackageAccessTrackingOps::NAME_Save);
	{
		UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
		const FTrackedData* Disabled = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
		TestTrue(TEXT("A disabled scope has no BuildOpName, so no tracker records"), Disabled && Disabled->BuildOpName.IsNone());
		TestTrue(TEXT("A disabled scope keeps the package name"), Disabled && Disabled->PackageName == PackageName);
		TestFalse(TEXT("A disabled scope does not provide cached config reads"), ShouldProvideCachedConfigReadsByName(CacheKey));
		{
			FPackageAccessRefScope NonBuildScope(NestedPackageName, PackageAccessTrackingOps::NAME_CreateDefaultObject);
			TestFalse(TEXT("A nested scope without a build op records nothing"), ShouldProvideCachedConfigReadsByName(CacheKey));
		}
		{
			FPackageAccessRefScope BuildScope(NestedPackageName, PackageAccessTrackingOps::NAME_CookerBuildObject);
			const FTrackedData* Nested = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
			TestTrue(TEXT("A nested scope with a build op records"), Nested && Nested->BuildOpName == PackageAccessTrackingOps::NAME_CookerBuildObject);
			TestTrue(TEXT("A nested scope with a build op provides cached config reads"), ShouldProvideCachedConfigReadsByName(CacheKey));
		}
	}
	const FTrackedData* Restored = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
	TestTrue(TEXT("Leaving the disabled scope restores the BuildOpName"), Restored && Restored->BuildOpName == PackageAccessTrackingOps::NAME_Save);
	TestTrue(TEXT("The disabled scope did not mark the read as provided"), ShouldProvideCachedConfigReadsByName(CacheKey));
	TestFalse(TEXT("A read is provided once per package"), ShouldProvideCachedConfigReadsByName(CacheKey));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_WITH_PACKAGE_ACCESS_TRACKING

#endif // UE_WITH_CONFIG_TRACKING
