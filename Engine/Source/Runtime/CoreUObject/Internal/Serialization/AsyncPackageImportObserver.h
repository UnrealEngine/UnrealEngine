// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/NameTypes.h"

// This header is engine-internal, and there is deliberately no public equivalent. The loader
// notifies at most one registered observer, so this path cannot accumulate listeners that each
// have to independently get the thread-safety and latency right.

#ifndef UE_WITH_ASYNC_PACKAGE_IMPORT_OBSERVER
#	define UE_WITH_ASYNC_PACKAGE_IMPORT_OBSERVER (!UE_BUILD_SHIPPING && !UE_BUILD_TEST)
#endif

#if UE_WITH_ASYNC_PACKAGE_IMPORT_OBSERVER

/**
 * Engine-internal interface for observing package load registration in the async loader, both
 * top-level requests and per-import, for dev-mode tooling that needs to attribute a package
 * load to whatever caused it.
 *
 * Single-subscriber, mirroring IIoChunkMetadataSink.
 */
class IAsyncPackageImportObserver
{
public:
	virtual ~IAsyncPackageImportObserver() = default;

	/**
	 * Called as the loader registers a package load.
	 *
	 * Runs concurrently on the async loading and parallel loading threads, once per import edge.
	 * Packages share dependencies, so one top-level load can produce thousands of calls: an
	 * implementation must not block, take a lock, or allocate heavily here.
	 *
	 * @param PackageName          The package being loaded.
	 * @param ImportingPackageName The package that imported it, or NAME_None for a top-level
	 *                             request. Use this rather than the calling thread to tell the
	 *                             two apart, because a top-level load can be issued off the
	 *                             game thread.
	 */
	virtual void OnAsyncPackageImport(FName PackageName, FName ImportingPackageName) = 0;

	/** Get the registered observer, or nullptr if none. Thread-safe (atomic load). */
	static COREUOBJECT_API IAsyncPackageImportObserver* Get();

	/**
	 * Register an observer instance. Pass nullptr to clear.
	 * Register before loading starts and clear at shutdown: reads are lock-free, so swapping a
	 * live instance mid-load is not supported. Logs a warning if an instance is already
	 * registered (the existing instance is kept; the new one is rejected).
	 */
	static COREUOBJECT_API void Set(IAsyncPackageImportObserver* InObserver);
};

#endif // UE_WITH_ASYNC_PACKAGE_IMPORT_OBSERVER
