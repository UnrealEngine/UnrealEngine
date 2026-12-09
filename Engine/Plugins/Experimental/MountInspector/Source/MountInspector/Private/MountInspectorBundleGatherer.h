// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** The result of matching one file against the rules. */
	struct FFileOwnership
	{
		FName OwningBundle;
		/** The bundle whose FileRegex matched while its selected subset didn't. NAME_None otherwise. */
		FName SubsetExcludedBundle;
	};

	/** Waits for the ownership task, so it can't still be running after the module that holds its code unloads. */
	~FMountInspectorBundleGatherer();

	/** Replaces the previous bundle states with fresh ones from the bundle manager. */
	void Gather();

	/**
	 * Sets the owning bundle of every file and companion file in Snapshot, fills Snapshot.Bundles from the last Gather, and sets
	 * each container's BundleWarnings. Must be called after the containers are sorted, because the bundles refer to them by index.
	 * Files not seen before are matched on a background task, which takes a second or two the first time. Until it
	 * finishes, those files have no owner, no container has warnings, and Snapshot.BundleOwnership is Matching. It is Known once
	 * every file is matched.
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

	/** Adds the results of a finished ownership task to OwnershipByPath. */
	void CollectOwnership();

	TArray<FMountInspectorBundle> Bundles;
	bool bBundleManagerAvailable = false;
	/** The bundle manager finished initializing with no FileRegex rules and no bundles. */
	bool bNoBundles = false;

	/** Sorted by Order, as in the config, because the first match owns the file. Shared with the ownership task, and never changed once loaded. */
	TSharedPtr<const TArray<FBundleRule>> Rules;
	/** Keyed by full, normalized path. Cached because the patterns are slow to evaluate. */
	TMap<FString, FFileOwnership> OwnershipByPath;
	UE::Tasks::TTask<TArray<TPair<FString, FFileOwnership>>> OwnershipTask;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
