// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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

	// Overrides declared in config, section [/Script/MetasoundEngine.MetaSoundParameterOverrides].
	UPROPERTY(config)
	TArray<FMetaSoundParameterOverride> Overrides;

	/**
	 * Records a raw override in the console plane, seeding future plays and outranking config.
	 * The value is typed against the graph input when the asset builds its runtime input map.
	 *
	 * @param InOverride
	 * @param OutError
	 * @return false + OutError for an unparseable asset path or an empty input name
	 */
	UE_API bool AddDefaultConsoleOverride(const FMetaSoundParameterOverride& InOverride, FString& OutError);
	
	/**
	 * Erases a record whatever its origin, so future plays get the authored default.
	 * Deliberately does NOT reload config, so removing a config-sourced override holds
	 * 
	 * @param InAsset 
	 * @param InInput 
	 * @param OutError 
	 * @return False + OutError if no record existed.
	 */
	UE_API bool RemoveDefaultOverride(const FString& InAsset, FName InInput, FString& OutError);

	/**
	 * Replaces everything config contributed with InOverrides (logs and continues on per-record failure)
	 * Records absent from InOverrides stop applying, which is how deleting an ini line takes effect.
	 * Console records outrank config and are left standing.
	 * 
	 * @param InOverrides 
	 */
	UE_API void ReplaceConfigOverrides(TConstArrayView<FMetaSoundParameterOverride> InOverrides);

	// Reloads Overrides from config and applies them. Game thread only.
	UE_API void ReloadAndApplyConfigOverrides();

	// Logs every recorded input, its value, and where that value came from.
	UE_API void LogRecordedOverrides() const;
	
	/**
	 * Pushes a value to currently-playing instances. NOT recorded.
	 * 
	 * @param InOverride 
	 * @param OutError 
	 * @return false + OutError for invalid override
	 */
	UE_API bool SetInputParameterLive(const FMetaSoundParameterOverride& InOverride, FString& OutError);

	/**
	 * 
	 * @return True once any override has been recorded.
	 */
	bool HasAnyOverrides() const
	{
		return bHasAnyOverrides.load(std::memory_order_relaxed);
	}

	/**
	 * Types one raw value against one graph input's declared type.
	 * 
	 * @param InInputName 
	 * @param InRawValue 
	 * @param InParamType 
	 * @param OutParameter 
	 * @param OutError 
	 * @return false if InRawValue doesn't match the parameter type and fails to parse
	 */
	static UE_API bool TryResolveOverrideValue(
		FName InInputName,
		const FString& InRawValue,
		EAudioParameterType InParamType,
		FAudioParameter& OutParameter,
		FString& OutError);

	/**
	 * Copies out an asset's raw (unparsed) records, keyed by input name. Clears OutRaw first.
	 * 
	 * @param InAssetPath 
	 * @param OutRaw 
	 */
	UE_API void GetRawOverridesForSource(const FTopLevelAssetPath& InAssetPath, TMap<FName, FString>& OutRaw) const;

private:
	// Validates and stores one console record, reporting the asset it landed on.
	UE_API bool RecordConsoleOverride(const FMetaSoundParameterOverride& InOverride, FTopLevelAssetPath& OutAssetPath, FString& OutError);

	// Rebuilds and republishes the loaded source at InAssetPath, if any, from the current records.
	UE_API void RepublishLoadedSource(const FTopLevelAssetPath& InAssetPath) const;

	void OnConfigSectionsChanged(const FString& IniFilename, const TSet<FString>& SectionNames);
	void OnConfigSectionsChanged_GameThread();
	FDelegateHandle ConfigSectionsChangedHandle;

	// Guards both override maps
	mutable FRWLock RecordedOverridesLock;

	// Two maps so that Console driven overrides take priority over config overrides
	// Overrides coming from config only interact with "ConfigOverrides"
	// Overrides removed via console remove from ConsoleOverrides AND (transiently) ConfigOverrides
	// Reapplying overrides from config after a removal allows ConfigOverrides to resurface
	TMap<FTopLevelAssetPath, TMap<FName, FString>> ConfigOverrides;
	TMap<FTopLevelAssetPath, TMap<FName, FString>> ConsoleOverrides;

	// Lets the play-start read skip the lock and lookup when nothing is recorded. Maintained under
	// RecordedOverridesLock, which stays the source of truth, so a relaxed read is enough.
	std::atomic<bool> bHasAnyOverrides { false };
};

#undef UE_API
