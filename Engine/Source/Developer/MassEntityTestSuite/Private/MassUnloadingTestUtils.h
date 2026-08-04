// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

class IModuleInterface;

namespace UE::Mass::Test::UnloadingModule
{
	/** Name of the sacrificial module hosting Mass types used as unload fodder by module-unloading tests. */
	extern const FName ModuleName;

	/** Script package path of the sacrificial module. */
	extern const TCHAR* const ScriptPackagePath;

	/**
	 * Loads the sacrificial MassUnloadingTestModule on demand and verifies its compiled-in types
	 * registered (script package resolvable, known types reachable).
	 * @return the loaded module's interface, or nullptr if loading or type-registration verification failed
	 */
	IModuleInterface* LoadTestTypesModule();

	/**
	 * Resolves the given script package paths (e.g. "/Script/MassUnloadingTestModule") and broadcasts
	 * FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate for them, driving the same notification
	 * a merged-modules build fires before unloading a module - without unloading anything, so the call
	 * is non-destructive on the engine side and repeatable within a session.
	 * @return false if any package could not be resolved, in which case nothing is broadcast
	 */
	bool BroadcastUnloadFor(TConstArrayView<FName> ScriptPackagePaths);

	/** Single-package convenience overload of BroadcastUnloadFor. */
	bool BroadcastUnloadFor(const FName ScriptPackagePathName);

	/**
	 * Broadcasts FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate with a terminal status for the
	 * given module, driving the same notification a real module load fires once its types are enumerable.
	 * An unload broadcast (see BroadcastUnloadFor) makes the ledger drop the package's provenance record even
	 * though the tests never unload anything; re-broadcasting the registration restores the record and keeps
	 * unload-simulating tests independent of one another.
	 */
	void BroadcastRegisteredFor(const FName InModuleName);
} // namespace UE::Mass::Test::UnloadingModule
