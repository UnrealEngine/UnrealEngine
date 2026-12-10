// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreMiscDefines.h"

class FAutomationTestBase;

CORE_API DECLARE_LOG_CATEGORY_EXTERN(LogSharedCVarState, Log, All);

/**
 * Manages a set of bool console variable overrides shared by consecutive automation tests, so that
 * state changes are paid at test-block transitions instead of per test. Reconcile moves each named
 * CVar toward its desired value, calling Set only where the current value differs:
 * IConsoleVariable::Set fires change delegates even when the value is unchanged, and some of those
 * delegates are expensive (e.g. the IDO.* delegates walk every class in memory).
 *
 * The tracked set is defined by usage: the first Reconcile call that forces a CVar snapshots its
 * pre-override state (value and SetBy priority tier) before anything is written, then forces
 * values at this instance's priority tier. Restoring unsets this instance's tier so value and
 * priority fall back through the console-variable history, and - because a same-tier write
 * replaces the tier's single history slot rather than stacking - re-establishes the snapshot value
 * at the tier when the pre-override value lived there. Either way the CVar returns to its
 * pre-override value and priority; the overrides never ratchet the CVar's priority. A CVar this
 * instance never actually wrote (the forced value already matched) is never touched by restores.
 * Instances sharing a CVar at the same tier can momentarily drop each other's override when one of
 * them restores; the owning instance re-forces it in its next Reconcile (BeforeEach), before any
 * of its tests run. A restore lands on the restoring instance's own snapshot, so when another
 * same-tier writer changed the CVar between that snapshot and the restore, tests outside every
 * owning spec can transiently observe the snapshot value rather than the latest ambient one.
 *
 * Restore happens automatically at the earliest moment the overrides could be observed - when a
 * test that never used this instance starts (OnTestStartEvent fires before the test runs), or when
 * the test session ends (OnAfterAllTestsEvent) - whichever comes first. Tests outside the owning
 * specs therefore never observe the forced values, while consecutive tests that reconcile to
 * identical values pay no CVar changes at all.
 *
 * Typical use: one static instance per group of related CVars in a test module, reconciled from
 * BeforeEach.
 *
 * Logging (LogSharedCVarState, silent by default):
 *   Verbose     - every actual Set (block transitions) and every ambient restore, with its trigger
 *   VeryVerbose - additionally one line per Reconcile with the values read back from the console
 *                 manager, so each test's log section shows the state it really ran with
 */
class FSharedCVarTestState
{
public:
	explicit CORE_API FSharedCVarTestState(EConsoleVariableFlags InSetBy);

	/**
	 * Restores any active overrides and unregisters the framework delegates. Instances are
	 * typically module statics, and the Core-resident automation framework outlives a test
	 * module that gets unloaded mid-session (e.g. plugin recompile).
	 */
	CORE_API ~FSharedCVarTestState();

	// Holds raw-pointer delegate registrations and identity-based bookkeeping.
	UE_NONCOPYABLE(FSharedCVarTestState);

	/** One forced CVar value, bound to its name. */
	struct FDesiredValue
	{
		const TCHAR* Name = nullptr;
		bool bValue = false;
	};

	/**
	 * Call from BeforeEach with the full desired override map for the calling test's block: each
	 * named CVar is forced to its value at this instance's priority tier, and every CVar this
	 * instance previously forced that is not named here is restored to its pre-override value and
	 * priority. Registers the calling spec so its own tests don't trigger the automatic restore
	 * between consecutive runs. Names are stored by pointer and must be string literals or
	 * otherwise outlive the instance.
	 */
	CORE_API void Reconcile(FAutomationTestBase& InOwningTest, TConstArrayView<FDesiredValue> InForcedValues);

	/** Restores every previously forced CVar to its pre-override state; no-op while dormant. */
	CORE_API void ReconcileToAmbient(FAutomationTestBase& InOwningTest);

	/** Cached by-name lookup; avoids the console manager's FindConsoleObject() frequency warning. */
	CORE_API IConsoleVariable* GetCVar(const TCHAR* InName);

private:
	struct FTrackedCVar
	{
		const TCHAR* Name = nullptr;
		IConsoleVariable* CVar = nullptr;
		// Pre-override snapshot, taken the first time a Reconcile forces this CVar in a session
		// segment, before this instance writes anything: the value, and the priority tier holding
		// it. Needed because a same-tier write replaces the tier's single history slot, so Unset
		// alone cannot bring a same-tier pre-override value back.
		bool bAmbientValue = false;
		EConsoleVariableFlags AmbientSetBy = ECVF_SetByConstructor;
		// Whether a Reconcile call has forced this CVar this segment: membership for the restore
		// sweep and the VeryVerbose audit listing.
		bool bEverForced = false;
		// Whether this instance actually wrote the CVar at its tier since the snapshot; restores
		// only touch console state when this is set.
		bool bTierWritten = false;
	};

	FTrackedCVar* FindOrAddTracked(const TCHAR* InName);
	void RestoreTracked(FTrackedCVar& Tracked, FAutomationTestBase* InOwningTest);
	void EnsureFrameworkHooks();
	void HandleTestStarting(FAutomationTestBase* StartingTest);
	void HandleAllTestsComplete();
	void RestoreAmbient();

	TArray<FTrackedCVar> TrackedCVars;
	EConsoleVariableFlags SetBy;
	TSet<FAutomationTestBase*> OwningTests;
	bool bActive = false;
	FDelegateHandle TestStartHandle;
	FDelegateHandle AfterAllTestsHandle;
};
