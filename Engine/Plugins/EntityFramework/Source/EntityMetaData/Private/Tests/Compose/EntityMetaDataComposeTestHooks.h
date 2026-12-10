// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * What compose decides for an entity, asked outside a compose, for the EntityMetaData module's tests and dev dumps: the record an entity's
 * own record is folded onto, the components it is read over, the operations its level makes on them, and the path a removal placeholder is
 * matched with. Compiled only with the automation tests; module-private, never exported.
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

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
 * The archetype path the metadata compares a removal placeholder of the record InOwner of InStore with, for the child the placeholder's tag
 * names (HierarchyLoadingRules::GetInheritedChildArchetypePath over InOwner's inheritance chain, and GetArchetypePathChildName). Equal to the tag
 * the save wrote, for a placeholder the engine outers to the entity it removed the child of. Empty for an invalid id.
 */
FSoftObjectPath GetRemovalPlaceholderArchetypePath(const FEntityMetaDataStore& InStore, FEntityMetaDataId InOwner, const FSoftObjectPath& InPlaceholderTag, UEntityClassMetaData* InClassMetaData);

/**
 * The names of the components the record of the entity InId is read over when composed: the keys of the inherited composed record's
 * Components and ShadowedComponents, and the names of its UncomposedComponents (inherited too), exactly as compose finds them (the levels,
 * the compose mode: SelectInheritedRecord, DecideComposeMode). What
 * Record::DecodeLevelComponentOperations needs to decode the level's operations.
 *
 * Example: a prefab P_Truck whose template root has the components Body and Headlight, and Truck_1, an instance of P_Truck: [Body,
 * Headlight] for Truck_1 (Truck_1's record is read over the components inherited from P_Truck).
 *
 * Empty when compose reads the record over nothing inherited (no inherited record, a placeholder class). False, with OutNames empty, when
 * the entity has no record, or when compose reads nothing of the record (the record's base cannot be read:
 * EIssue::BaseUnavailable).
 */
bool FindInheritedComponentNames(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, TArray<FName>& OutNames);

/**
 * What the level of the record InId (an entity's own record, or a prefab level's template entity in the prefab's template store) does to the
 * entity's components (Record::DecodeLevelComponentOperations of the record, read over the names FindInheritedComponentNames gives): Add,
 * Remove, or another operation (Modified), by the component's saved object name. Computed on each call, from the saved record, loading
 * nothing: a path to a level's operations apart from the fold's report (Compose::FComposeLevelReport::Operations), for the dev dumps and
 * for the tests that compare the two.
 *
 * Example: a prefab P_Truck whose template root has the components Body and Headlight, and Truck_1, an instance of P_Truck in a map M
 * that changes Body, deletes Headlight and adds a component Siren: { Body: Modified, Headlight: Remove, Siren: Add } (what map M's level
 * does to each component).
 *
 * False, with Out empty, when the entity has no record of its own, when compose reads nothing of the record (the record's base cannot be
 * read), or when the record's components delta cannot be read.
 */
bool GetLevelComponentOperations(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, TMap<FName, EOverriddenPropertyOperation>& Out);

} // namespace UE::EntityMetaData::Tests::Hooks

#endif // WITH_DEV_AUTOMATION_TESTS
