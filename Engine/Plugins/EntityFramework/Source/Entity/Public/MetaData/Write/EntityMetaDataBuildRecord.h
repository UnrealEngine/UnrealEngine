// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetaData/Record/EntityMetaDataRecord.h"

class FPackageStructuredMetadataContext;
class UObject;

namespace verse
{
class entity;
}

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Write
{

/**
 * Builds what this inheritance level of InEntity says into OutRecord, as its package saves it: which components are inherited, added or
 * removed, and which child entities were removed.
 *
 * Results:
 *   - returns whether this level has a metadata base;
 *   - OutRecord.ComponentsDelta: the components, as the map delta over the names of the archetype's components (see the list below);
 *   - OutRecord.Decoded.ExportClasses is left unset: the save writes no class, and a reader takes them from the package's export table. A
 *     test that composes the record it built fills them with Tests::Hooks::BuildEntityRecordWithClasses.
 *
 * The operations in OutRecord.ComponentsDelta:
 *   - Add: a component with no counterpart (also listed in OutRecord.Decoded.ComponentsReplacingInherited when the archetype has its name
 *     with another class), or one the override system records as added to the Components array;
 *   - Modified: an inherited one with an operation of its own;
 *   - Remove: an archetype component the override system records as removed from the Components array (what the save writes), not one an
 *     entity's initialization dropped as a duplicate of its key type (KEB_OneComponentPerKeyTypeAfterLoad), which loading instances again.
 *
 * InSaveContext: the save writing the record (the record writer's context), which says which objects the save writes. What the save
 * writes, and so what the record says:
 *   - no component its save leaves out (RecordLoadingRules::IsSaved);
 *   - child removals only when its children are saved inline (RecordLoadingRules::SavesOwnedEntityRemovals).
 *
 * Steps: each component is saved as its delta over what it inherits now (EncodeComponentLevel):
 *   - its counterpart in the archetype, captured live (converted to the component's class): the archetype's component of its name whose
 *     class is the component's class or a subclass, the archetype loading gives it (FindArchetypeFromRequiredInfoImpl);
 *   - or its class defaults when it has none.
 */
ENTITY_API bool BuildEntityRecord(const FPackageStructuredMetadataContext& InSaveContext, const verse::entity& InEntity, FEntityMetaDataSavedRecord& OutRecord);

/**
 * Whether InObject has somewhere to inherit metadata from: it was instanced from a template of a prefab class (a class a UEntityPrefab
 * generated).
 *
 * Results, for entity roots and the objects under them alike:
 *   - has a base: a placed prefab instance, a nested prefab instance, a prefab deriving from another prefab;
 *   - has none: a prefab's own root, an entity authored in place, a component or child entity added at this level.
 *
 * Why: the answer decides whether a record is relative to a prefab (FEntityMetaDataSavedRecord::Base); a reader that cannot find such a
 * record's base flags the entity instead of resolving it against class defaults.
 *
 * Edge cases:
 *   - whether that prefab's package holds metadata is not checked.
 *
 * Example: a prefab P_Truck whose template has a mesh component Body, and Truck_1, an instance of P_Truck placed in a map M:
 *   - Truck_1: true (instanced from P_Truck's template);
 *   - Truck_1's Body: true (instanced from the Body of P_Truck's template);
 *   - a component Siren that map M added to Truck_1: false (P_Truck's template has no Siren to inherit from).
 */
ENTITY_API bool HasMetaDataBase(const UObject& InObject);

} // namespace UE::EntityMetaData::Write

#endif // WITH_EDITORONLY_DATA
