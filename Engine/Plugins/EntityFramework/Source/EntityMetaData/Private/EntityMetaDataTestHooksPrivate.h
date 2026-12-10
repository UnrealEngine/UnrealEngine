// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Instrumentation and fault injection of the EntityMetaData module for its own tests (Private/Tests) and its dev checks.
 *
 * Results:
 *   - what results do not show: what a compose or a scan did, which entities a compose touched;
 *   - a fault injected while a class is read: a hook that may drop classes from the class metadata (SetDuringClassRead).
 *
 * Compiled only with the automation tests; module-private, never exported.
 *
 * What compose decides for an entity, asked outside a compose, is in Tests/Compose/EntityMetaDataComposeTestHooks.h, not here.
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

class UEntityClassMetaData;
enum class EOverriddenPropertyOperation : uint8;
struct FEntityMetaDataComposedRecord;

namespace UE::EntityMetaData
{
class FEntityMetaDataStore;
struct FEntityMetaDataId;
}

namespace UE::EntityMetaData::Tests::Hooks
{

/**
 * Work the reads and composes did since the editor started, on the game thread, for the tests that check what an update reads or composes.
 * The time each phase takes is measured with the CPU profiler's trace scopes (Unreal Insights) instead.
 */
struct FWorkCounts
{
	/**
	 * The compose counters:
	 *   - NumComposeBatches: composes (ComposeDirtyEntities);
	 *   - NumComposeDirty: the entities dirty when each compose started;
	 *   - NumComposeCalls: the calls to compose an entity (the call for the entity itself, and the calls composing it makes for its inputs,
	 *     found composed or not);
	 *   - NumComposed: the entities composed.
	 */
	int64 NumComposeBatches = 0;
	int64 NumComposeDirty = 0;
	int64 NumComposeCalls = 0;
	int64 NumComposed = 0;

	/** Full reads of a world's store (UEntityWorldMetaData::Refresh); turning the metadata on runs one per world metadata it creates. */
	int64 NumWorldRefreshes = 0;

	/**
	 * Refreshes of the redirects mirrored onto the generated structs that composing asks for: by UEntityClassMetaData::SyncComposeInputs, and
	 * by a compose run outside a sync scope (Compose::Private::FComposeInputsSyncScope).
	 */
	int64 NumComposeInputsRefreshes = 0;
};
FWorkCounts& GetWorkCounts();

/**
 * While recording, the path of every entity composed (of any store: world stores and class template stores alike), in the order they are
 * composed, so that a test checks which entities a compose touched and not only how many. Starting a recording empties the list;
 * TakeCapturedComposedEntities stops it and returns the list.
 */
void StartCapturingComposedEntities();
TArray<FSoftObjectPath> TakeCapturedComposedEntities();

/**
 * Sets the hook UEntityClassMetaData::EnsureClassMetaData calls with the class asked for. The scan calls EnsureClassMetaData for every
 * class it meets while a class is read (FindOrLoad), so the hook lets a test drop classes at that point. A null hook: none is called.
 */
void SetDuringClassRead(TFunction<void(const FTopLevelAssetPath& ClassPath)> InHook);

/*
 * The calls the product code of this module makes into the hooks above, each the only test line at its site and compiled only with the automation
 * tests. Their state lives in EntityMetaDataTestHooks.cpp, not in product files.
 */

/** Calls the hook SetDuringClassRead set, if any, with the class asked for. Called by UEntityClassMetaData::EnsureClassMetaData. */
void CallDuringClassRead(const FTopLevelAssetPath& InClassPath);

/** While a recording runs, adds InEntityPath to the recorded entities (StartCapturingComposedEntities). Compose calls it per entity composed. */
void CaptureComposedEntity(const FSoftObjectPath& InEntityPath);

/**
 * Composes one entity now if it is dirty for composing, as Compose::ComposeDirtyEntities composes it: first the dirty entities it reads (its
 * ancestors), then the entity. What it composes is no longer dirty, so the next ComposeDirtyEntities does not compose it again. Refused, with
 * an ensure, from an OnChanging listener of the store (FEntityMetaDataStore::IsBroadcastingChanging).
 *
 * A test hook only, because it has no production caller and is not safe as one: when an input of compose changed, BeginCompose marks the
 * whole store dirty and stamps the new compose inputs hash, and this then composes one entity and its ancestors only. The other entities stay
 * dirty, and as the hash is stamped already, the world's next compose composes them without reporting them Updated.
 * UEntityWorldMetaData::ComposeStore is the entry point that handles an input change.
 */
void ComposeEntity(FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore);

} // namespace UE::EntityMetaData::Tests::Hooks

#endif // WITH_DEV_AUTOMATION_TESTS
