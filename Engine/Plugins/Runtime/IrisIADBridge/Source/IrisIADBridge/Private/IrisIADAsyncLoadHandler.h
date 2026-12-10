// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Mutex.h"
#include "HAL/ThreadSafeCounter.h"
#include "HAL/ThreadSafeCounter64.h"
#include "IO/IoStoreOnDemand.h"
#include "Iris/ReplicationSystem/IrisAsyncLoadHandler.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Net::IADBridge
{

/** Aggregate counters for replication-driven on-demand installs, for the on-screen debug overlay. */
struct FReplicationDownloadStatsSnapshot
{
	int32 InflightInstalls = 0;
	int32 CompletedInstalls = 0;
	int32 FailedInstalls = 0;
	uint64 TotalBytesFetched = 0;
};

/**
 * Implements the IrisCore async-load extension point by installing on-demand content
 * before loading the replicated package. Iris offers every replication-driven package load here; this
 * handler claims only packages that are actually on-demand (declining the rest so Iris loads them
 * directly, preserving the pre-IAD behavior for regular / StreamOnDemand content).
 *
 * For an on-demand package the handler kicks an IOnDemandIoStore::Install to pin the on-demand chunks in the
 * install cache, then (on success) drives a normal LoadPackageAsync. The content handle stays pinned for as long
 * as the loaded package is resident -- on-demand-backed assets read install-cache chunks (streamed mips, audio,
 * bulk data) after load -- and is released once the package is garbage-collected (see OnPostGarbageCollect).
 * All completions fire on the game thread.
 *
 * Must be owned by a TSharedPtr: the install and package-load completions outlive a CancelAll (neither the
 * install cancel nor an in-flight LoadPackageAsync is synchronous), so they hold weak references and are
 * dropped rather than dereferencing a destroyed handler after module shutdown.
 */
class FIrisIADAsyncLoadHandler final
	: public UE::Net::IIrisAsyncLoadHandler
	, public TSharedFromThis<FIrisIADAsyncLoadHandler>
{
public:
	FIrisIADAsyncLoadHandler();
	virtual ~FIrisIADAsyncLoadHandler() override;

	//~ Begin IIrisAsyncLoadHandler
	virtual UE::Net::EIrisAsyncLoadResult RequestAsyncLoad(FName PackagePath, TAsyncLoadPriority Priority, FLoadPackageAsyncDelegate OnCompleted) override;
	virtual UE::Net::EIrisSyncLoadResult TrySyncLoad(FName PackagePath, UPackage*& OutPackage) override;
	//~ End IIrisAsyncLoadHandler

	/** Cancels every in-flight install/load and drops all entries. Called on module shutdown. */
	void CancelAll();

	/** Reads the current process-wide replication-download stats. */
	static FReplicationDownloadStatsSnapshot GetStats();

private:
	/**
	 * One in-flight on-demand package load. The ContentHandle pins the on-demand chunks so the loader's chunk
	 * reads resolve. On successful load the handle is moved into ResidentPins (kept pinned while the package is
	 * resident); on failure/cancel the entry is dropped, releasing the pin. Completions collects every Iris
	 * RequestAsyncLoad delegate targeting the same package while the install/load is in flight (package-keyed dedup).
	 */
	struct FInstall
	{
		UE::IoStore::FOnDemandContentHandle ContentHandle;
		UE::IoStore::FOnDemandInstallRequest InstallRequest;
		TArray<FLoadPackageAsyncDelegate> Completions;
	};

	/** Fires (Package, Loaded, Result) on every stored completion. Caller must NOT hold the mutex. */
	static void FireCompletions(TArray<FLoadPackageAsyncDelegate>& Completions, FName PackagePath, UPackage* Package, EAsyncLoadingResult::Type Result);

	/** Game-thread install completion for PackagePath. */
	void OnInstallComplete(FName PackagePath, TAsyncLoadPriority Priority, UE::IoStore::FOnDemandInstallResult Result);

	/** Game-thread package-load completion for PackagePath. */
	void OnPackageLoaded(FName PackagePath, UPackage* Package, EAsyncLoadingResult::Type Result);

	/** Post-GC sweep: releases each resident pin whose package was collected this run. */
	void OnPostGarbageCollect();

	// Guards Installs and ResidentPins. Completion delegates are always fired with the lock released.
	// Store calls ARE made under it -- IOnDemandIoStore::Install in RequestAsyncLoad, and content-handle release
	// when an entry is dropped. Both are safe only because they defer their work off this call: Install's
	// completion is deferred by EOnDemandInstallOptions::CallbackOnGameThread, and FOnDemandContentInstaller::
	// ReleaseContent posts to the installer thread. FMutex is not recursive, so a store call that can complete
	// inline would re-enter OnInstallComplete and self-deadlock -- do not add one under this lock.
	UE::FMutex InstallsMutex;
	TMap<FName, FInstall> Installs;

	// Content handles kept alive while their loaded package is resident; released in OnPostGarbageCollect once the
	// package is collected. Keyed by FObjectKey -- a stale key (resolves to null) marks a collected package. A
	// referenced export keeps its package alive through GC, so this releases exactly when the asset is unused.
	TMap<FObjectKey, UE::IoStore::FOnDemandContentHandle> ResidentPins;

	FDelegateHandle PostGarbageCollectHandle;
};

} // namespace UE::Net::IADBridge
