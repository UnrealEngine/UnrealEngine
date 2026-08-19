// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioParameter.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/TopLevelAssetPath.h"

#include <atomic>

#include "MetaSoundParameterOverrides.generated.h"

#define UE_API METASOUNDENGINE_API

USTRUCT()
struct FMetaSoundParameterOverride
{
	GENERATED_BODY()

	// Path of the MetaSound source, either /Game/Path/MSS_Name or /Game/Path/MSS_Name.MSS_Name
	UPROPERTY()
	FString Asset;

	UPROPERTY()
	FName Input;

	UPROPERTY()
	FString Value;
};

// Records MetaSound graph-input value overrides from ini config, hotfixes, or console commands; future
// plays pick them up. Owned by UMetaSoundBuilderSubsystem, which drives Initialize()/Shutdown().
UCLASS(MinimalAPI, config = Game)
class UMetaSoundParameterOverrides : public UObject
{
	GENERATED_BODY()

public:
	// Registers the config-change hook and applies the config baseline. Game thread.
	UE_API void Initialize();

	// Unregisters the config-change hook.
	UE_API void Shutdown();

	// Overrides declared in config, section [/Script/MetasoundEngine.MetaSoundParameterOverrides]. Applied
	// at init and re-applied on hotfix, additively -- entries dropped from config are not removed, so true
	// removal is au.MetaSound.RemoveDefaultOverride.
	UPROPERTY(config)
	TArray<FMetaSoundParameterOverride> Overrides;

	// Records a raw override for an asset, seeding future plays. The source need not be loaded; the asset
	// types the value when it registers.
	UE_API bool AddDefaultOverride(const FMetaSoundParameterOverride& InOverride, FString& OutError);

	// Erases a stored override so future plays get the authored default. Already-playing instances keep it.
	// False + OutError if no record existed.
	UE_API bool RemoveDefaultOverride(const FString& InAsset, FName InInput, FString& OutError);

	// Bulk AddDefaultOverride; logs and continues on per-record failure.
	UE_API void ApplyAll(TConstArrayView<FMetaSoundParameterOverride> InOverrides);

	// Reloads Overrides from config and applies them. Game thread only.
	UE_API void ReloadAndApplyConfigOverrides();

	// Pushes a value to currently-playing instances; not recorded, so the next play reverts to the stored
	// value. Requires the source loaded.
	UE_API bool SetInputParameterLive(const FMetaSoundParameterOverride& InOverride, FString& OutError);

	// True once any override has been recorded. Only a hint -- GetRawOverridesForSource re-checks, so
	// calling it unguarded is equally safe.
	bool HasAnyOverrides() const { return bHasAnyOverrides.load(std::memory_order_relaxed); }

	// Types one raw value against one graph input's declared type. Static because it touches no store
	// state; keeping that visible is what makes the parse layer reachable without a registered asset.
	static UE_API bool TryResolveOverrideValue(
		FName InInputName,
		const FString& InRawValue,
		EAudioParameterType InParamType,
		FAudioParameter& OutParameter,
		FString& OutError);

	// Copies out an asset's raw (unparsed) records, keyed by input name; clears OutRaw first. Typing them
	// is the caller's job, because the type comes from the input map being built and only the builder of
	// that map knows which one this play will use.
	UE_API void GetRawOverridesForSource(const FTopLevelAssetPath& InAssetPath, TMap<FName, FString>& OutRaw) const;

private:
	// Validates and stores one record, reporting the asset it landed on. Split out of AddDefaultOverride so
	// ApplyAll can store a whole batch before republishing anything.
	UE_API bool RecordOverride(const FMetaSoundParameterOverride& InOverride, FTopLevelAssetPath& OutAssetPath, FString& OutError);

	// Rebuilds and republishes the loaded source at InAssetPath, if any, from the current records.
	UE_API void RepublishLoadedSource(const FTopLevelAssetPath& InAssetPath) const;

	void OnConfigSectionsChanged(const FString& IniFilename, const TSet<FString>& SectionNames);
	void OnConfigSectionsChanged_GameThread();
	FDelegateHandle ConfigSectionsChangedHandle;

	mutable FRWLock RecordedOverridesLock;

	TMap<FTopLevelAssetPath, TMap<FName, FString>> RecordedOverrides;

	// Lets the play-start read skip the lock and lookup when nothing is recorded. Maintained under
	// RecordedOverridesLock, which stays the source of truth, so a relaxed read is enough.
	std::atomic<bool> bHasAnyOverrides { false };
};

#undef UE_API
