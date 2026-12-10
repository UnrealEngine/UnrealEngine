// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "RigLogic.h"
#include "RigResidency.h"
#include "Serialization/BulkData.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UDNA;
struct FSharedRigRuntimeContext;

/**
 * Owns a UDNA's runtime rig snapshot and decides when it is resident.
 *
 * Eager assets: the owner publishes a snapshot once (SetContext) and it stays. Deferred cooked
 * assets: the two payloads live in bulk data; the snapshot is rebuilt on a thread-pool worker when
 * the first Request arrives and dropped a.RigLogic.ResidencyUnloadDelay seconds after the last
 * Release. Each Request adds a row and returns a handle; Release removes that row.
 *
 * Thread-safe. The owner must call BeginShutdown() from BeginDestroy and gate
 * IsReadyForFinishDestroy on HasWorkerFinished().
 */
class FRigRuntimeResidency
{
public:
	FRigRuntimeResidency() = default;

	/** Called once by the owner's constructor. The owner stamps issued handles and bounds our lifetime. */
	void SetOwner(UDNA* InOwner);

	// --- Demand API (evaluators) ---

	/** OnReady always runs on the game thread, never inside Request(): queued at once when the rig is
	  * resident or not restorable, otherwise once the restore has published. A request released before
	  * dispatch does not receive it; a callback already dispatching cannot be retracted. */
	RIGLOGICMODULE_API FRigResidencyHandle Request(const FRigResidencyRequest& Request, TFunction<void(bool bSuccess)> OnReady = {});
	RIGLOGICMODULE_API void Release(FRigResidencyHandle Handle, bool bImmediate = false);
	RIGLOGICMODULE_API bool IsHandleHeld(FRigResidencyHandle Handle) const;
	RIGLOGICMODULE_API ERigResidencyState GetState() const;
	RIGLOGICMODULE_API int32 GetRequestCount() const;

	/** Current snapshot, or null while unloaded / loading. Evicts first if the grace has expired. */
	RIGLOGICMODULE_API TSharedPtr<FSharedRigRuntimeContext> GetContext();

	/** Drop the snapshot if no demand remains and the unload grace has expired. Evaluators past their
	  * LOD threshold call this. Returns true while a deadline is armed but not yet due. */
	RIGLOGICMODULE_API bool EvictIfDue();

	/** Deferred cooked asset whose snapshot can be dropped and rebuilt from bulk. Lock-free. */
	RIGLOGICMODULE_API bool IsEvictable() const;

	// --- Owner API (UDNA) ---

	/** Publish a snapshot built by the owner (editor / eager). Null clears. */
	void SetContext(TSharedPtr<FSharedRigRuntimeContext> InContext);

	/** The owner now has DNA of its own; never evict back to the cooked payload. */
	void OnOwnerAcquiredDNA();

	void SerializeBulks(FArchive& Ar, UObject* Owner);

	/** Cook-save: stage the two payloads for the archive. bDeferred selects non-inline + SingleUse. */
	void StageCookPayload(const TArray<uint8>& MinRuntimeDNABytes, const TArray<uint8>& RuntimeDumpBytes, bool bDeferred);
	void ReleaseStagedCookPayload();

	/** Cooked load: remember the payloads are restorable. Eager (!bDeferred) builds the snapshot now
	  * and returns whether that succeeded; deferred always returns true. */
	bool OnCookedPackageLoaded(bool bDeferred, const FRigLogicConfiguration& InRigLogicConfiguration);

	/** Refuses new restores and drops all requests. Call from BeginDestroy; then gate
	  * IsReadyForFinishDestroy on HasWorkerFinished so GC is never blocked on a restore. */
	void BeginShutdown();
	bool HasWorkerFinished() const;

private:
	bool CanRestoreFromBulk() const;
	TSharedPtr<FSharedRigRuntimeContext> BuildFromBulk();
	bool EvictRuntime(bool bOnlyIfDue);

	// A restore is armed under the lock and launched after it is released (Async may run inline).
	bool ArmRestore_Locked(uint32 LoadId, bool bHandoverFromCurrentWorker = false);
	void LaunchArmedRestore(uint32 LoadId);
	// Returns true if it armed a replacement worker, which then owns bRestoreWorkerActive.
	bool PublishRestoredRuntime(uint32 LoadId, TSharedPtr<FSharedRigRuntimeContext> Pending);
	static void QueueCompletion(TWeakObjectPtr<UDNA> WeakOwner, FRigResidencyHandle Handle, bool bSuccess);
	void DispatchCompletion(FRigResidencyHandle Handle, bool bSuccess);

	TWeakObjectPtr<UDNA> Owner;

	// Cooked RigLogic dump + MinRuntimeDNA. BULKDATA_SingleUse so Unlock() frees the payload at
	// runtime; non-inline when deferred so it reloads from disk on each restore.
	FByteBulkData RuntimeDump;
	FByteBulkData MinRuntimeDNA;
	FRigLogicConfiguration RestoreConfiguration;

	// Only a cooked-package load may restore from the bulks. Cook-save fills the same members on the
	// editor object, which must never trade its full reader for the LOD-filtered cook payload.
	// Written on the game thread at load / reinit; read lock-free as a plain bool.
	bool bRestorable = false;

	// --- Guarded by Lock ---
	mutable FTransactionallySafeRWLock Lock;
	TSharedPtr<FSharedRigRuntimeContext> Context;
	ERigResidencyState State = ERigResidencyState::Unloaded;
	uint32 NextHandleId = 1;
	uint32 InFlightHandleId = 0;
	bool bRestoreWorkerActive = false;
	bool bRestoreFailed = false;
	bool bShutdown = false;
	double EvictAfterSeconds = 0.0;

	struct FRequest
	{
		FRigResidencyHandle Handle;
		TFunction<void(bool)> OnReady;
	};
	TArray<FRequest> Requests;
};
