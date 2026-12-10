// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/UObjectGlobals.h" // FLoadPackageAsyncDelegate, TAsyncLoadPriority, EAsyncLoadingResult

class UPackage;

namespace UE::Net
{

/** Outcome of IIrisAsyncLoadHandler::TrySyncLoad -- three states so the caller can tell "not mine" from
 *  "mine, but unsatisfiable synchronously". */
enum class EIrisSyncLoadResult : uint8
{
	/** Not the handler's package; the caller performs its own synchronous load. */
	Declined,
	/** Synchronously loaded; OutPackage holds the result and the caller must not load again. */
	Loaded,
	/** The handler owns this package but cannot satisfy it synchronously; the caller must NOT load (doomed) -- treat the reference as broken. */
	Failed,
};

/** Outcome of IIrisAsyncLoadHandler::RequestAsyncLoad -- mirrors EIrisSyncLoadResult so a load that fails to
 *  even start is not papered over by the caller's own load. */
enum class EIrisAsyncLoadResult : uint8
{
	/** Not the handler's package; the caller performs its own LoadPackageAsync. */
	Declined,
	/** Took ownership; OnCompleted will fire (a null Package there means the load failed). */
	Started,
	/** The handler owns this package but could not start the load; the caller must NOT fall back -- treat the reference as broken. */
	Failed,
};

/**
 * Extension point that lets an external module own the package load Iris performs while resolving a replicated
 * object reference (e.g. to fetch content before loading). IrisCore knows nothing about how the load is
 * satisfied; FObjectReferenceCache's pending-load bookkeeping blocks the resolve until completion. Register one
 * implementation with FIrisAsyncLoadHandlerRegistry before the first ReplicationSystem; with none registered,
 * Iris loads packages directly.
 */
class IIrisAsyncLoadHandler
{
public:
	virtual ~IIrisAsyncLoadHandler() = default;

	/**
	 * Asynchronously load PackagePath for a replication resolve. On Started, OnCompleted fires exactly once on the
	 * game thread with the LoadPackageAsync (PackageName, Package, Result) contract (a null Package means failure).
	 * Called on the game thread from the resolve path; must not block.
	 */
	virtual EIrisAsyncLoadResult RequestAsyncLoad(FName PackagePath, TAsyncLoadPriority Priority, FLoadPackageAsyncDelegate OnCompleted) = 0;

	/**
	 * Synchronous counterpart, consulted on the blocking-load paths (async loading disabled, bForceSyncLoad, or
	 * finishing a partially-loaded package). OutPackage is set only on Loaded. Called on the game thread; must not
	 * block (in particular must not kick a blocking fetch to satisfy the load).
	 */
	virtual EIrisSyncLoadResult TrySyncLoad(FName PackagePath, UPackage*& OutPackage) = 0;
};

/**
 * Holds the single process-wide IIrisAsyncLoadHandler. Register before the first Iris ReplicationSystem is
 * created; the pointer is read lock-free from the resolve path thereafter (frozen-before-first-use, same
 * contract as FNetObjectFactoryRegistry).
 */
class FIrisAsyncLoadHandlerRegistry
{
public:
	/** Register the handler. Only one may be registered at a time. */
	IRISCORE_API static void RegisterHandler(IIrisAsyncLoadHandler* Handler);

	/** Unregister Handler if it is the currently registered one; otherwise a no-op. */
	IRISCORE_API static void UnregisterHandler(IIrisAsyncLoadHandler* Handler);

	/** Returns the registered handler, or nullptr when none is registered (Iris then loads packages directly). */
	IRISCORE_API static IIrisAsyncLoadHandler* GetHandler();

private:
	FIrisAsyncLoadHandlerRegistry() = delete;
	~FIrisAsyncLoadHandlerRegistry() = delete;

	static IIrisAsyncLoadHandler* Handler;
};

} // namespace UE::Net
