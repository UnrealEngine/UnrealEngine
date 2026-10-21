// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Regex.h"
#include "Misc/Optional.h"
#include "MountInspectorTypes.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

/**
 * Polls the platform IInstallBundleManager for the state of every bundle, and works out which bundle owns each file from the
 * install bundle config. Install bundles are not reported through UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider,
 * because the bundle manager isn't an IoDispatcher system. Game thread only.
 */
class FMountInspectorBundleGatherer
{
public:
	/** The FileRegex of one bundle section, and of its subset if the bundle manager selected one. */
	struct FBundleRule
	{
		FName BundleName;
		TArray<FRegexPattern> FilePatterns;
		/** Unset if the bundle has no subset selected. A selected subset with no patterns matches nothing. */
		TOptional<TArray<FRegexPattern>> SubsetPatterns;
	};

	/** Waits for the ownership task, so it can't still be running after the module that holds its code unloads. */
	~FMountInspectorBundleGatherer();

	/** Replaces the previous bundle states with fresh ones from the bundle manager. */
	void Gather();

	/**
	 * Sets FMountInspectorFileEntry::OwningBundle on every file in Snapshot and fills Snapshot.Bundles from the last Gather.
	 * Must be called after the containers are sorted, because the bundles refer to them by index.
	 * Files not seen before are matched on a background task, which takes a second or two the first time. Until it
	 * finishes, those files have no owner and Snapshot.bBundleOwnershipPending is set.
	 */
	void ApplyToSnapshot(FMountInspectorSnapshot& Snapshot);

	/** True when the ownership task has finished and its results are waiting for the next ApplyToSnapshot. */
	bool IsOwnershipReady() const;

	/** Blocks until the ownership task, if any, has finished. */
	void WaitForOwnership();

private:
	/**
	 * Loaded once, the first time a bundle manager is available. Like the bulk bundle source, this does not follow later
	 * changes to the install bundle config.
	 */
	void LoadRules();

	/** Adds the results of a finished ownership task to OwningBundleByPath. */
	void CollectOwnership();

	TArray<FMountInspectorBundle> Bundles;
	bool bBundleManagerAvailable = false;

	/** Sorted by Order, as in the config, because the first match owns the file. Shared with the ownership task, and never changed once loaded. */
	TSharedPtr<const TArray<FBundleRule>> Rules;
	/** Keyed by full, normalized path. Cached because the patterns are slow to evaluate. */
	TMap<FString, FName> OwningBundleByPath;
	UE::Tasks::TTask<TArray<TPair<FString, FName>>> OwnershipTask;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
