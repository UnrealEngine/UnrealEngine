// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/ConfigAccessTracking.h"

namespace UE::Engine::Private
{
/** [Kismet] bEnableInheritableComponents from the engine ini, cached for the process; provides the read to the package being cooked. */
bool IsInheritableComponentsEnabled();
}

#if UE_WITH_CONFIG_TRACKING

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

namespace UE::ConfigAccessTracking
{

/**
 * The config reads made while computing a value that is then cached for the whole process.
 *
 * Cooks record config reads as dependencies of the package being processed on the reading thread, so without this a
 * cache hit gives the dependency only to the first package per process that computes the value. Replaying the reads
 * (or recomputing when they cannot be replayed) gives it to every package that uses the value.
 */
class FRecordedConfigReads
{
public:
	/**
	 * Reads the recorded values again on the current thread so the config tracker attributes them to the current
	 * package. Returns false without reading anything if a read cannot be replayed (it came from a temporary or
	 * external config file, or its file is no longer loaded); the caller must recompute the value instead.
	 */
	bool TryReplay() const;

private:
	friend class FConfigReadRecorder;

	struct FRead
	{
		FName PlatformName;
		FString Filename;
		FName BaseName;
		FName SectionName;
		FName ValueName;
	};
	TArray<FRead> Reads;
	bool bReplayable = true;
};

/** Records the config reads made on the current thread while in scope. */
class FConfigReadRecorder
{
public:
	UE_NONCOPYABLE(FConfigReadRecorder);

	explicit FConfigReadRecorder(FRecordedConfigReads& InRecording);
	~FConfigReadRecorder();

private:
	FRecordedConfigReads& Recording;
	FConfigValueReadCallbackId CallbackId;
};

/** Whether anything records config reads (the cook's config tracker subscribes when dependency tracking is on). */
bool IsConfigReadTrackingActive();

/**
 * Whether the current thread records config reads as cook dependencies of a package that has not yet received, for
 * the current target platform, the reads behind the cached value CacheKey. Marks them as received. Returns false, and
 * marks nothing, outside package build scopes (including UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED scopes) and
 * when config reads are not tracked.
 */
ENGINE_API bool ShouldProvideCachedConfigReads(FStringView CacheKey);
/** ShouldProvideCachedConfigReads for a key that is already an FName. */
ENGINE_API bool ShouldProvideCachedConfigReadsByName(FName CacheKey);

/**
 * For a single config value cached in a function-local static: reads Section/Key from Filename again when the current
 * package has not yet received it for the current target platform, so every package that uses the cached value records
 * it, not only the first one per process. Call on every use of the cached value. CacheKey names the value.
 */
ENGINE_API void ProvideCachedConfigValueRead(FName CacheKey, const TCHAR* Section, const TCHAR* Key, const FString& Filename);

} // namespace UE::ConfigAccessTracking

/** Place right after a function-local static that caches Section/Key of Filename; see ProvideCachedConfigValueRead. */
#define UE_PROVIDE_CACHED_CONFIG_VALUE_READ(Section, Key, Filename) \
	do \
	{ \
		static const FName UE_CachedConfigValueKey(*(FString(Filename) + TEXT(":") + (Section) + TEXT(":") + (Key))); \
		UE::ConfigAccessTracking::ProvideCachedConfigValueRead(UE_CachedConfigValueKey, (Section), (Key), (Filename)); \
	} while (0)

#else

#define UE_PROVIDE_CACHED_CONFIG_VALUE_READ(Section, Key, Filename) do { } while (0)

#endif // UE_WITH_CONFIG_TRACKING
