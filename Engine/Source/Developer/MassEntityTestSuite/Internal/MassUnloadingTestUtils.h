// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

#define UE_API MASSENTITYTESTSUITE_API

class FAutomationTestBase;
class IModuleInterface;

namespace UE::Mass::Test::UnloadingModule
{
	/** Name of the sacrificial module hosting Mass types used as unload fodder by module-unloading tests. */
	extern UE_API const FName ModuleName;

	/** Script package path of the sacrificial module. */
	extern UE_API const TCHAR* const ScriptPackagePath;

	/**
	 * Loads the sacrificial MassUnloadingTestModule on demand and verifies its compiled-in types
	 * registered (script package resolvable, known types reachable).
	 * @return the loaded module's interface, or nullptr if loading or type-registration verification failed.
	 */
	UE_API IModuleInterface* LoadTestTypesModule();

	/**
	 * Resolves the given script package paths (e.g. "/Script/MassUnloadingTestModule") and broadcasts
	 * FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate for them, driving the same notification
	 * a merged-modules build fires before unloading a module - without unloading anything, so the call
	 * is non-destructive on the engine side and repeatable within a session.
	 * @return false if any package could not be resolved, in which case nothing is broadcast.
	 */
	UE_API bool BroadcastUnloadFor(TConstArrayView<FName> ScriptPackagePaths);

	/** Single-package convenience overload of BroadcastUnloadFor. */
	UE_API bool BroadcastUnloadFor(const FName ScriptPackagePathName);

	/**
	 * Broadcasts FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate with a terminal status for the
	 * given module, driving the same notification a real module load fires once its types are enumerable.
	 * An unload broadcast (see BroadcastUnloadFor) makes the ledger drop the package's provenance record even
	 * though the tests never unload anything; re-broadcasting the registration restores the record and keeps
	 * unload-simulating tests independent of one another.
	 */
	UE_API void BroadcastRegisteredFor(const FName InModuleName);

	/**
	 * Restores the fodder package's ledger record, which every sweep drops for the packages it swept.
	 * @return whether the package is Mass-relevant afterwards.
	 * A seen package with no record is skipped as Mass-free without running a single participant or emitting any
	 * diagnostic, so callers assert on this instead of trusting the sweep call that follows.
	 */
	[[nodiscard]] UE_API bool RestoreFodderPackageLedgerRecord(FName FodderPackageName);

	/**
	 * Suppresses the sparse-element gap report an InstanceData-stage purge will make once a participant of that
	 * stage exists - EModuleUnloadStage::InstanceData documents that none does yet.
	 * Suppressed rather than counted: how many live entity managers report depends on the host.
	 */
	UE_API void SuppressSparseElementGapReport(FAutomationTestBase& TestRunner);
} // namespace UE::Mass::Test::UnloadingModule

#undef UE_API
