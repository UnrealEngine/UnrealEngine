// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Mass/ModuleUnloadTypes.h"
// needed by the testable macros' expansion (UE_LOGF), which TestableEnsures.h leaves to the consumer
#include "Logging/LogMacros.h"
#include "Mass/TestableEnsures.h"
#include "Misc/NotNull.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class UClass;
class UPackage;
class UScriptStruct;

namespace UE::Mass
{

/**
 * Describes a single module-unload event. Built once per unload broadcast and passed to every participant at
 * every stage. The UClass/UScriptStruct instances defined by the unloaded packages are still fully valid while
 * the sweep runs (the broadcast precedes the engine-side object removal).
 */
struct FModuleUnloadContext
{
	/**
	 * The unloading packages. On a direct broadcast this is CoreUObject's array verbatim; on a deferred replay it
	 * is rebuilt from the latched names - the union of every deferred broadcast, null-free, minus any package that
	 * no longer resolves.
	 */
	TConstArrayView<UPackage*> Packages;

	/**
	 * Names of the unloaded packages. The affected sets can be empty while Packages is not (the conservative
	 * full sweep of a package the ledger never observed registering); matching against this set stays correct
	 * on that path.
	 */
	TSet<FName> UnloadedPackageNames;

	/** UMassProcessor subclasses recorded as defined by the unloaded packages. */
	TSet<const UClass*> AffectedProcessorClasses;

	/** Mass element structs (fragments, tags, chunk/shared/const-shared fragments) defined by the unloaded packages. */
	TSet<const UScriptStruct*> AffectedElementStructs;

	/** FMassSystem-derived subsystem wrapper structs defined by the unloaded packages. */
	TSet<const UScriptStruct*> AffectedSystemStructs;

	/**
	 * Tracked base classes and their subclasses defined by the unloaded packages (see RegisterTrackedBaseClass).
	 * A subclass that is also a UMassProcessor is surfaced through AffectedProcessorClasses instead.
	 */
	TSet<const UClass*> AffectedExtensionClasses;

	/**
	 * The durable, GC-proof product of this event: the affected sets keyed by TObjectKey, plus the package names
	 * and the completeness flag. The context dies with the broadcast; the manifest is what a parking participant
	 * retains. Always set by the time any participant sees the context.
	 */
	TSharedPtr<const FModuleUnloadManifest> Manifest;

	/**
	 * Whether the affected sets enumerate every recorded type this event touches: true when every unloaded
	 * package was seen by the ledger and every recorded entry still resolved. Complete means complete over what
	 * records hold - element structs, system wrapper structs, processor classes, tracked extension classes;
	 * subsystem classes and dynamically-minted wrapper structs are never recorded, and a participant keyed on
	 * those derives them itself. Take a targeted path off the sets only when true; otherwise match by package
	 * name.
	 */
	bool bAffectedSetsComplete = false;

	/** @return whether the package of the given name is part of this unload event. */
	bool IsUnloading(const FName PackageName) const
	{
		return UnloadedPackageNames.Contains(PackageName);
	}

	/**
	 * @return whether the given class is defined by an unloading package. The precomputed affected sets (processor
	 * and tracked-extension classes) are the primary key; matching the class's package name is the backstop that
	 * keeps the conservative full-sweep path (a package unknown to the ledger, affected sets empty) correct.
	 * Null-tolerant, returning false.
	 */
	MASSCORE_API bool IsAffected(const UClass* Class) const;

	/** UScriptStruct counterpart of IsAffected(const UClass*), keyed on both struct sets - element and system. */
	MASSCORE_API bool IsAffected(const UScriptStruct* Struct) const;

	/**
	 * Requests that this whole unload event be deferred to a later safe point instead of swept now. Honored only
	 * from a SafePoint-stage callback (ensured). A deferred event is replayed in full by FlushDeferredSweep; a
	 * replay that is again vetoed defers again.
	 */
	void RequestSweepDeferral() const
	{
		// fail closed: a wrong-stage call must not become a live veto in configurations that compile ensures out
		if (testableEnsureMsgf(CurrentStage == EModuleUnloadStage::SafePoint
			, "RequestSweepDeferral is honored only from a SafePoint-stage callback; this call from stage %d is ignored."
			, static_cast<int32>(CurrentStage)))
		{
			bSweepDeferralRequested = true;
		}
	}

private:
	friend class FModuleElementLedger;

	/** Mutable so SafePoint participants, which receive the context by const reference, can raise the veto. */
	mutable bool bSweepDeferralRequested = false;

	/**
	 * The stage the ledger is currently dispatching, backing RequestSweepDeferral's wrong-stage gate. MAX so a
	 * context that never passed through the stage loop's assignment fails that gate rather than inheriting a pass.
	 */
	EModuleUnloadStage CurrentStage = EModuleUnloadStage::MAX;
};

/** Signature of a module-unload participant: invoked once per stage per unload event. */
using FModuleUnloadParticipantFunction = TFunction<void(EModuleUnloadStage Stage, const FModuleUnloadContext& Context)>;

/** Signature of a manifest participant - the contract lives on RegisterManifestUnloadParticipant. */
using FManifestUnloadParticipantFunction = TFunction<EModuleUnloadDisposition(const FModuleUnloadContext& Context
	, const TSharedRef<const FModuleUnloadManifest>& Manifest)>;

/** Signature of a manifest participant's parked-work deadline callback - see RegisterManifestUnloadParticipant. */
using FManifestUnloadDeadlineFunction = TFunction<void(EModuleUnloadDeadline Reason)>;

} // namespace UE::Mass

/**
 * The module-element ledger: the central authority for handling runtime module unloads in Mass (merged-modules
 * deployments, where compiled-in UObjects are actually removed when a module gets unloaded).
 *
 * The ledger tracks provenance at registration time: for every script package it observes registering (via
 * FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate) it records which Mass-relevant types the package
 * defines - UMassProcessor subclasses, subclasses of additionally registered base classes (see
 * RegisterTrackedBaseClass), and structs in the Mass element and FMassSystem hierarchies. Raw callables, whose
 * provenance cannot be derived at unload time, declare it explicitly via RegisterCallableProvenance.
 *
 * The ledger is the sole Mass subscriber to FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate. On unload
 * it builds a single FModuleUnloadContext and drives all registered participants through the EModuleUnloadStage
 * sequence. The unload of packages that are known to the ledger and define no Mass-relevant types is skipped
 * entirely; the unload of a package the ledger never saw registering indicates a registration hole and
 * conservatively runs the full sweep so participants can match against the raw package list.
 *
 * The ledger instance is an implementation detail: these functions are the whole public surface, so production
 * code cannot cache a reference across the ledger's lifetime transitions. (An Internal header exposes the class
 * for detached test instances; nothing outside MassCore may construct the live one.) The instance is created on
 * first registration and never freed before process exit - teardown retires it in place (the debug-only scoped
 * ledger swap is the exception). The passive functions (the unregisters and the queries) are safe at any point
 * in the process's life; the create-or-revive functions ensure once process teardown has begun.
 *
 * Thread safety: registration, unregistration and the queries are safe from any thread, creation and revival
 * included; the delegate subscriptions and the package backfill are game-thread work, deferred by an off-thread
 * construction or revival until the first game-thread create-or-revive call or the scheduled game-thread task.
 * Unload sweeps and every participant callback run on the game thread.
 *
 * A participant that registers while a sweep is in flight joins after that sweep completes; the one rejected
 * registration is one that races the ledger's own retirement (ensures, yields an invalid handle).
 * Callback code must outlive the registration: instance-bound participants unregister with their owner's
 * teardown, and a static-lifetime registration belongs only in a module that never unloads - the ledger tracks
 * no participant provenance and cannot prune a registration whose module unmapped.
 * Unregistration takes effect immediately even mid-sweep and blocks until any callback the sweep is currently
 * executing has returned, so a caller destroying itself cannot race its own callback. A participant callback
 * must not block waiting on another thread; that thread could be unregistering, waiting on the sweep.
 */
namespace UE::Mass::ModuleElementLedger
{
	/**
	 * Registers a participant to be invoked at every stage of every module-unload sweep. Creates or revives the
	 * ledger as needed - registration is the demand signal - from any thread; off the game thread the ledger's
	 * delegate subscriptions and backfill are deferred (see the thread-safety note above).
	 * @param Callback function invoked once per stage per unload event
	 * @param DebugName identifies the participant in diagnostics
	 */
	MASSCORE_API FModuleUnloadParticipantHandle RegisterUnloadParticipant(FModuleUnloadParticipantFunction&& Callback, FName DebugName);

	/**
	 * Registers a manifest participant: the two-phase alternative to the staged protocol above, for participants
	 * whose sweep is registration scrubbing (removal of entries keyed on the dying types) rather than data
	 * destruction. Creates or revives the ledger, from any thread, same as RegisterUnloadParticipant.
	 *
	 * Contract:
	 * - Callback is invoked on every unload broadcast AND every deferred replay (a nested re-entrant broadcast's
	 *   replay is its only delivery), on the game thread, while the dying types are still valid, before the stage
	 *   loop starts and therefore untouched by any SafePoint veto. Application must be idempotent and
	 *   order-independent.
	 * - Returning Applied means the participant is done with the event. Returning Parked means it retained the
	 *   manifest (or keys derived from it) and will apply at its own safe point - after first mutating, during
	 *   the callback, every piece of state its readers key on (see EModuleUnloadDisposition::Parked).
	 * - DeadlineCallback is a correctness mechanism, not telemetry: it fires while the participant has parked
	 *   work, at the pre-garbage-collect point and at ledger retirement, and the participant must apply then (or
	 *   log the loss). Must be safe to invoke when the parked work has already been applied - the ledger tracks
	 *   parking per event, not application.
	 * @param Callback invoked on every unload broadcast and deferred replay, with the context and its durable manifest
	 * @param DeadlineCallback invoked when parked work hits a deadline (pre-GC, ledger retirement)
	 * @param DebugName identifies the participant in diagnostics
	 * @return handle for UnregisterUnloadParticipant, same semantics as the staged registration's
	 */
	MASSCORE_API FModuleUnloadParticipantHandle RegisterManifestUnloadParticipant(FManifestUnloadParticipantFunction&& Callback
		, FManifestUnloadDeadlineFunction&& DeadlineCallback, FName DebugName);

	/**
	 * Tells the ledger a manifest participant has applied its parked work at its own safe point, clearing the
	 * parked record so no deadline fires for it. Game thread only, like the parked flags it clears. Safe to call
	 * when nothing is parked. Never creates or revives the ledger.
	 */
	MASSCORE_API void NotifyParkedWorkApplied(const FModuleUnloadParticipantHandle& Handle);

	/**
	 * Removes a previously registered participant and resets the handle. Takes effect immediately, including
	 * mid-sweep: the participant receives no further stages, and the call blocks while the sweep is inside a
	 * participant callback. Never creates or revives the ledger.
	 */
	MASSCORE_API void UnregisterUnloadParticipant(FModuleUnloadParticipantHandle& Handle);

	/**
	 * Registers an additional UClass hierarchy whose subclasses make their defining packages Mass-relevant, for
	 * modules defining Mass-relevant class types unknown to MassCore (entity trait base classes). Already-loaded
	 * subclasses are attributed to their packages immediately, later loads via the registration delegate; the
	 * hierarchy is surfaced through FModuleUnloadContext::AffectedExtensionClasses on unload. Creates or revives
	 * the ledger, from any thread.
	 */
	MASSCORE_API void RegisterTrackedBaseClass(TNotNull<const UClass*> BaseClass);

	/**
	 * Declares that a raw callable (a delegate or function bound into module code, with no UObject-based key)
	 * originates from the given script package, keeping the package relevant to unload sweeps until
	 * unregistered. Returns an invalid handle on rejection: an invalid name or a retired ledger (both ensure),
	 * or a package the in-flight sweep is itself unloading (logged). Creates or revives the ledger, from any
	 * thread.
	 * @param ProvenancePackageName the script package name of the module owning the callable's code, e.g. "/Script/MyModule"
	 */
	MASSCORE_API FCallableProvenanceHandle RegisterCallableProvenance(FName ProvenancePackageName);

	/** Removes a previously declared callable provenance and resets the handle. Never creates or revives the ledger. */
	MASSCORE_API void UnregisterCallableProvenance(FCallableProvenanceHandle& Handle);

	/** @return whether the ledger has observed the given script package registering (directly or via startup backfill). */
	MASSCORE_API bool HasSeenPackage(FName PackageName);

	/**
	 * @return whether the given package's record holds any Mass-relevant entries - types recorded at registration
	 * time or live callable provenances. The type entries are held weakly and are not re-validated here, so a
	 * package answers true from its registration until its record is dropped (by its unload's sweep), even if
	 * individual entries have since died.
	 */
	MASSCORE_API bool IsPackageMassRelevant(FName PackageName);

	/**
	 * Replays an unload event a SafePoint participant deferred, if one is pending: the whole stage sequence runs
	 * again for every staged participant, and the manifest pass is served again. Call from the safe points that
	 * end the vetoing condition - the phase coordinator does at every phase boundary and in its Deinitialize.
	 * Game thread only; a replay that is vetoed again stays deferred. Never creates or revives the ledger.
	 * The latched package names must resolve back to packages, i.e. the replay must run before the collection
	 * that destroys them; the ledger's pre-GC flush is the backstop, and a name unresolvable by then (a replay
	 * vetoed through the collection, an incremental-reachability cycle, an off-game-thread broadcast) loses its
	 * sweep with a warning.
	 */
	MASSCORE_API void FlushDeferredSweep();

	/**
	 * @return whether the handle's registration was made against the live ledger's present generation. A handle
	 * surviving a retire/revive cycle answers false (while still reporting IsValid), the signal for its holder
	 * to re-register. False with no ledger. Meaningful only for handles registered through this surface.
	 */
	MASSCORE_API bool IsParticipantRegistrationCurrent(const FModuleUnloadParticipantHandle& Handle);

	/**
	 * @return whether the OnPreExit retirement has happened.
	 * Registration latches outside MassCore stand down on it: once it is set, registering would only revive a
	 * retired ledger, on every call.
	 */
	MASSCORE_API bool IsRetiredAtExit();
} // namespace UE::Mass::ModuleElementLedger

namespace UE::Mass
{
	/**
	 * One process-lifetime unload-participant registration behind a latch, for the static instances the
	 * per-tracker sweeps keep.
	 * Register registers the callback once and re-attempts after a rejected registration (retiring, off-game-thread)
	 * or a ledger retire/revive cycle, from any thread, exactly-once under its lock.
	 * It is a no-op once the OnPreExit retirement has landed, when re-registering would only revive a husk.
	 */
	class FLatchedUnloadParticipant
	{
	public:
		/**
		 * Unregisters, upholding the callback-outlives-registration contract for non-static instances.
		 * A static instance must be function-local: constructed at first call, it is destroyed at static teardown
		 * before the ledger's own namespace-scope statics, which this destructor reads.
		 */
		MASSCORE_API ~FLatchedUnloadParticipant();

		/** Registers the callback if no current registration exists. Callback and DebugName are only consumed when it does. */
		MASSCORE_API void Register(FModuleUnloadParticipantFunction&& Callback, FName DebugName);

		/** Unregisters the current registration, if any. Safe against a ledger that is already gone. */
		MASSCORE_API void Unregister();

	private:
		FTransactionallySafeCriticalSection LatchCS;
		FModuleUnloadParticipantHandle Handle;
	};
} // namespace UE::Mass
