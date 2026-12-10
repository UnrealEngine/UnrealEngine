// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Engine/StreamableManager.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundOperatorSettings.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "HAL/CriticalSection.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Sound/SoundGenerator.h"
#include "AudioMixerEngineSubsystem.h"
#include "MetasoundFrontendRegistryKey.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

#include "MetasoundSource.h"

#include "MetasoundOperatorCacheSubsystem.generated.h"

#define UE_API METASOUNDENGINE_API

#ifndef UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
#define UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED !UE_BUILD_SHIPPING
#endif

class IPlugin;
class UMetaSoundCacheSubsystem;

namespace Metasound
{
	class FOperatorPool;
	struct FOperatorPoolEntryID;

	namespace OperatorCachePrivate
	{
		struct FRequestState;
	}

	/**
	 * Returned by UMetaSoundCacheSubsystem::RetainOperators. Releasing the last reference releases the operators it retains.
	 * Game thread only.
	 */
	class FRetainedOperatorsHandle
	{
	public:
		UE_NONCOPYABLE(FRetainedOperatorsHandle);
		UE_API ~FRetainedOperatorsHandle();

		/** InNumInstances: count of instances to retain. Ignored after ReleaseHandle. */
		UE_API void SetNumInstances(int32 InNumInstances);

		UE_API int32 GetNumInstances() const;

		UE_API void ReleaseHandle();

	private:
		friend class ::UMetaSoundCacheSubsystem;

		FRetainedOperatorsHandle(UMetaSoundCacheSubsystem& InSubsystem, const FSoftObjectPath& InSoundPath, int32 InNumInstances, int32 InMaxGraphInstances);

		TWeakObjectPtr<UMetaSoundCacheSubsystem> Subsystem;
		FSoftObjectPath SoundPath;
		int32 NumInstances = 0;
		int32 MaxGraphInstances = 0;
		bool bIsReleased = false;
	};
} // namespace Metasound

/** One MetaSound retained on one audio device. Internal to UMetaSoundCacheSubsystem. */
USTRUCT()
struct FMetaSoundRetainRequest
{
	GENERATED_BODY()

	/** Keeps the asset loaded while retained. Cleared when it is destroyed or its plugin unmounts. */
	UPROPERTY(Transient)
	TObjectPtr<UMetaSoundSource> MetaSound;

	TSharedPtr<FStreamableHandle> LoadHandle;

	/** Registry key of the MetaSound's graph. Presets of the same graph share the key. Invalid until the MetaSound loads and registers, or if it cannot be cached. */
	Metasound::Frontend::FGraphRegistryKey GraphRegistryKey;

	/** Settings of the MetaSound's operators. Together with GraphRegistryKey, these identify the pool entry. */
	TOptional<Metasound::FOperatorSettings> OperatorSettings;

	bool bWarnedUnresolved = false;

	int32 NumHandles = 0;

	/** Sum of the instance counts of every handle. */
	int32 NumRequestedInstances = 0;

	/** Graph instance cap of each handle. A handle without a cap adds none. */
	TArray<int32> MaxGraphInstanceLimits;
};

/** Blueprint handle for retained operators. Copies share one handle. */
USTRUCT(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
struct FMetaSoundRetainedOperatorsHandle
{
	GENERATED_BODY()

	TSharedPtr<Metasound::FRetainedOperatorsHandle> Handle;

	/** Identifies the handle. Blueprint array and equality checks use it to tell two handles apart. Kept on release, so copies stay equal. */
	UPROPERTY()
	FGuid HandleID;
};

/**
* 	UMetaSoundCacheSubsystem
*/
UCLASS(MinimalAPI)
class UMetaSoundCacheSubsystem : public UAudioMixerEngineSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual void Update() override;
	//~ End USubsystem interface

	/* Builds the requested number of MetaSound operators (asynchronously) and puts them in the pool for playback.
	(If these operators are not yet available when the MetaSound attempts to play, one will be created Independent of this request.) */
	UFUNCTION(BlueprintCallable, Category = "MetaSound", meta = (DisplayName = "Precache MetaSound"))
	UE_API void PrecacheMetaSound(UPARAM(DisplayName = "MetaSound Source") UMetaSoundSource* InMetaSound, UPARAM(DisplayName = "Num Instances") int32 InNumInstances = 1);

	/* same as PrecacheMetaSound except cached operator that already exists in the cache will be moved to the top instead of building,
	any operators that we couldn't move to the top, will be built.
	(i.e. if 2 operators are already cached and Num Instances is 4, it will construct 2 and move the existing 2 to the top of the cache) */
	UFUNCTION(BlueprintCallable, Category = "MetaSound", meta = (DisplayName = "Touch or Precache MetaSound"))
	UE_API void TouchOrPrecacheMetaSound(UPARAM(DisplayName = "MetaSound Source") UMetaSoundSource* InMetaSound, UPARAM(DisplayName = "Num Instances") int32 InNumInstances = 1);

	/* Clear the operator pool of any operators associated with the given MetaSound */
	UFUNCTION(BlueprintCallable, Category = "MetaSound", meta = (DisplayName = "RemoveCached Operators for MetaSound"))
	UE_API void RemoveCachedOperatorsForMetaSound(UPARAM(DisplayName = "MetaSound Source") UMetaSoundSource* InMetaSound);

	/**
	 * Keeps operators for the MetaSound in this audio device's pool while the handle is held.
	 * InMetaSound: loaded asynchronously if needed. Null returns null.
	 * InNumInstances: instances this handle adds to the graph's total.
	 * InMaxGraphInstances: cap on the graph's total while held. The lowest cap applies, and 0 sets none.
	 * Game thread only.
	 */
	[[nodiscard]] UE_API TSharedPtr<Metasound::FRetainedOperatorsHandle> RetainOperators(const TSoftObjectPtr<UMetaSoundSource>& InMetaSound, int32 InNumInstances = 1, int32 InMaxGraphInstances = 0);

	/* Keeps Num Instances operators in the pool until the handle is released. Max Graph Instances caps the graph's total, 0 for none. Release the handle in EndPlay. */
	UFUNCTION(BlueprintCallable, Category = "MetaSound", meta = (DisplayName = "Retain MetaSound Operators (Experimental)", DevelopmentStatus = "Experimental"))
	UE_API FMetaSoundRetainedOperatorsHandle K2_RetainOperators(UPARAM(DisplayName = "MetaSound Source") UMetaSoundSource* InMetaSound, UPARAM(DisplayName = "Num Instances") int32 InNumInstances = 1, UPARAM(DisplayName = "Max Graph Instances") int32 InMaxGraphInstances = 0);

	/* Sets how many instances the handle requests. */
	UFUNCTION(BlueprintCallable, Category = "MetaSound", meta = (DisplayName = "Set Requested MetaSound Operator Instances (Experimental)", DevelopmentStatus = "Experimental"))
	static UE_API void SetRequestedOperatorInstances(UPARAM(ref) FMetaSoundRetainedOperatorsHandle& InOutHandle, UPARAM(DisplayName = "Num Instances") int32 InNumInstances);

	UFUNCTION(BlueprintCallable, Category = "MetaSound", meta = (DisplayName = "Release Retained MetaSound Operators (Experimental)", DevelopmentStatus = "Experimental"))
	static UE_API void ReleaseRetainedOperators(UPARAM(ref) FMetaSoundRetainedOperatorsHandle& InOutHandle);

	/* Returns 0 for an empty or released handle. */
	UFUNCTION(BlueprintPure, Category = "MetaSound", meta = (DisplayName = "Get Requested MetaSound Operator Instances (Experimental)", DevelopmentStatus = "Experimental"))
	static UE_API int32 GetRequestedOperatorInstances(const FMetaSoundRetainedOperatorsHandle& InHandle);

#if WITH_EDITOR
	/** Drops the MetaSound's cached operators in every audio device's pool, then rebuilds what is retained or precached for it. Game thread only. */
	static UE_API void InvalidateCachedOperators(UMetaSoundSource& InMetaSound);
#endif // WITH_EDITOR

#if UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
	UE_API void DumpRetainedOperatorsToLog() const;

	/** Adds a handle for console commands. Replaces any earlier debug handle for InSoundPath. */
	UE_API void AddDebugRetainHandle(const FSoftObjectPath& InSoundPath, int32 InNumInstances, int32 InMaxGraphInstances);

	/** A null InSoundPath releases every debug handle. */
	UE_API void ReleaseDebugRetainHandles(const FSoftObjectPath& InSoundPath);
#endif // UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED

private:
	friend class Metasound::FRetainedOperatorsHandle;
	friend struct FMetaSoundCacheSubsystemTestAccess;
	friend struct Metasound::OperatorCachePrivate::FRequestState;

	/** Returns the registry key of the build, or unset if nothing was queued. */
	TOptional<Metasound::Frontend::FGraphRegistryKey> PrecacheMetaSoundInternal(UMetaSoundSource* InMetaSound, int32 InNumInstances, bool bTouchExisting);

	/** Sets the registry key and operator settings of the MetaSound's graph. Returns false if the key is invalid, as for a dynamic MetaSound. Registers the graph if needed. */
	bool ResolveGraph(UMetaSoundSource& InMetaSound, Metasound::Frontend::FGraphRegistryKey& OutRegistryKey, TOptional<Metasound::FOperatorSettings>& OutOperatorSettings);

	TSharedPtr<Metasound::FOperatorPool> GetOperatorPool() const;

	void ChangeRequestedInstances(const FSoftObjectPath& InSoundPath, int32 InNumInstancesDelta);
	void ReleaseRequest(const FSoftObjectPath& InSoundPath, int32 InNumInstances, int32 InMaxGraphInstances);
	void LoadRequestedMetaSound(const FSoftObjectPath& InSoundPath, FMetaSoundRetainRequest& InOutRequest);
	void HandleRequestedMetaSoundLoaded(const FSoftObjectPath& InSoundPath);
	void SetRequestedMetaSound(FMetaSoundRetainRequest& InOutRequest, UMetaSoundSource* InMetaSound);
	void ResolveUnresolvedRequests();

	void ReconcileRequest(const FMetaSoundRetainRequest& InRequest);
	void ReconcileEntry(const Metasound::FOperatorPoolEntryID& InEntryID);
	UE_API void ReconcileAllEntries();
	bool IsManuallyPrecached(const Metasound::FOperatorPoolEntryID& InEntryID) const;

	/** Invalidates the graph in this device's pool. Requests and precaches of the graph or of InSoundPath resolve again and rebuild. */
	UE_API void InvalidateGraph(const FGuid& InGraphInstanceID, const FSoftObjectPath& InSoundPath);

	void HandlePluginUnmounted(IPlugin& InPlugin);

	/** InMountedAssetPath: package path prefix, such as "/PluginName/". Releases the requests and precaches under the path and invalidates its graphs in the pool. */
	UE_API void ReleaseMetaSoundsInPath(const FString& InMountedAssetPath);

#if WITH_DEV_AUTOMATION_TESTS
	UE_API bool HasManualPrecacheForTests(const FSoftObjectPath& InSoundPath) const;
#endif // WITH_DEV_AUTOMATION_TESTS

	FSoundGeneratorInitParams BuildParams;

	UPROPERTY(Transient)
	TMap<FSoftObjectPath, FMetaSoundRetainRequest> Requests;

#if UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED
	TMap<FSoftObjectPath, TSharedPtr<Metasound::FRetainedOperatorsHandle>> DebugRetainHandles;
#endif // UE_METASOUND_OPERATOR_CACHE_DEBUG_ENABLED

	FStreamableManager StreamableManager;

	/** Per-entry state and manual precaches for this device's pool. */
	TPimplPtr<Metasound::OperatorCachePrivate::FRequestState> RequestState;

	/** Totals for the CSV stats, recorded from Update on the audio thread. */
	std::atomic<int32> NumRequestsStat = 0;
	std::atomic<int32> NumRequestedInstancesStat = 0;
	std::atomic<int32> NumCachedInstancesStat = 0;
}; //UMetaSoundCacheSubsystem

#undef UE_API
