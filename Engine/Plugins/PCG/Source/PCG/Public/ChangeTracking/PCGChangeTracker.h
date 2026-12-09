// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "PCGCommon.h"
#include "PCGSettings.h"
#include "Elements/PCGActorSelector.h"

class UPCGGraph;
class IPCGGraphExecutionSource;

struct FPCGChangeTracker
{
public:
	PCG_API void AddLocalSourceDynamicTrackingKeys(const FPCGSelectionKeyToSettingsMap& InLocalSourceDynamicTrackingKeys);
	PCG_API void AddLocalSourceCurrentTrackingKeys(const FPCGSelectionKeyToSettingsMap& InLocalSourceCurrentExecutionTrackingKeys, const TSet<const UPCGSettings*>& InLocalSourceCurrentExecutionTrackingSettings);
	PCG_API void RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling);
	PCG_API void RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings);
	PCG_API void UpdateDynamicTracking(IPCGGraphExecutionSource* InExecutionSource);
	PCG_API void ResetCurrentExecution();

	PCG_API TArray<FPCGSelectionKey> GatherTrackingKeys() const;
	PCG_API bool IsKeyTrackedAndCulled(const FPCGSelectionKey& Key, bool& bOutIsCulled) const;

	/** Recomputes the statically tracked keys from the graph. InAdditionalKeysToSettings are tracked on top of the graph's, only while there is a graph. */
	PCG_API bool UpdateTrackingCache(const UPCGGraph* InGraph, TArray<FPCGSelectionKey>* OptionalChangedKeys, FPCGSelectionKeyToSettingsMap InAdditionalKeysToSettings = {});
	PCG_API void ForEachSettingTrackingKey(const FPCGSelectionKey& InKey, const TFunctionRef<void(const FPCGSelectionKey&, const FPCGSettingsAndCulling&)> InCallback) const;
	PCG_API void Serialize(FArchive& Ar);

	/** Drops the dynamically tracked keys, once the generated content they were gathered for is gone. */
	PCG_API void ResetDynamicTracking();

	const FPCGSelectionKeyToSettingsMap& GetStaticallyTrackedKeysToSettings() const { return StaticallyTrackedKeysToSettings; }
	const FPCGSelectionKeyToSettingsMap& GetDynamicallyTrackedKeysToSettings() const { return DynamicallyTrackedKeysToSettings; }

	/** Restores a snapshot of the tracked keys, e.g. onto the execution source replacing the one the snapshot was taken from. */
	PCG_API void RestoreTrackedKeysToSettings(FPCGSelectionKeyToSettingsMap InStaticallyTrackedKeysToSettings, FPCGSelectionKeyToSettingsMap InDynamicallyTrackedKeysToSettings);

private:
	FPCGSelectionKeyToSettingsMap StaticallyTrackedKeysToSettings;

	// Temporary storage for dynamic tracking that will be filled during execution source execution.
	FPCGSelectionKeyToSettingsMap CurrentExecutionDynamicTracking;
	// Temporary storage for dynamic tracking that will keep all settings that could have dynamic tracking, in order to detect changes.
	TSet<const UPCGSettings*> CurrentExecutionDynamicTrackingSettings;
	mutable FTransactionallySafeCriticalSection CurrentExecutionDynamicTrackingLock;

	// Need to keep a reference to all tracked settings to still react to changes after a map load (since the execution source won't have been executed).
	// Serialization will be done in the Serialize function
	FPCGSelectionKeyToSettingsMap DynamicallyTrackedKeysToSettings;
};

#endif