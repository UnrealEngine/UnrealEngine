// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetaData/Record/EntityMetaDataRecord.h"

class UClass;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Compose
{

struct FComposeLevelReport;

/**
 * Composes one level of an entity: folds InLevelRecord, what this level's package saved, over InInherited, the entity as its parent levels
 * compose it, into OutComposed: the entity's components as loading the package builds them.
 *
 * Why: a record holds only what its level changed, and readers need the whole entity, so each level is folded over its parent level, as
 * loading applies a package over its archetypes.
 *
 * Steps:
 *   1. Start from InInherited's components (Components and ShadowedComponents), in InInherited.ComponentOrder; the names of its
 *      UncomposedComponents count as inherited too.
 *   2. Read InLevelRecord.ComponentsDelta over their names (DecodeComponentsDelta). A Modified or Remove of a name no parent level has any
 *      more is dropped.
 *   3. Remove: the inherited component is taken out.
 *   4. Add or Modified: the component's header, then its payload, are read over a parent (DecodeComponentLevel):
 *        - the inherited component of the same name and class, which loading makes its archetype (KEB_ArchetypeByClassAndName), whether this
 *          level added or modified it;
 *        - else its class defaults.
 *   5. An inherited component InLevelRecord has no entry for keeps its values.
 *   6. One component per key type is kept, the later in the components array (KEB_OneComponentPerKeyTypeAfterLoad). On a prefab level the
 *      others go to ShadowedComponents, as its default object keeps them.
 *
 * When the name and the class disagree (RecordLoadingRules::DecideComponentClassConflict):
 *   - the inherited component's class is a subclass of InLevelRecord's: read over it, keeping InLevelRecord's class (loading pairs by name
 *     and IsA: the inherited component is the archetype);
 *   - Add of another class, listed in InLevelRecord.Decoded.ComponentsReplacingInherited: replaces the inherited one in place;
 *   - Add of another class under a name the inherited level got only since:
 *       - instance: InLevelRecord's component moves to the first free number of its base name, values kept, as loading renames it;
 *       - prefab level: InLevelRecord's values are read into the inherited component, which keeps its class, by field name, as the
 *         reinstancing on compile pairs the two by name alone (KEB_ReinstancingPairsComponentsByNameOnly); left out when that class is not
 *         in memory;
 *   - Modified whose inherited class changed since InLevelRecord was saved:
 *       - instance: InLevelRecord's values are dropped, the inherited component is kept as is;
 *       - prefab level: InLevelRecord's values are read over it with the new class, by field name (measured).
 *
 * Instance levels only: each object InLevelRecord's package saved keeps the class it was saved with, before InLevelRecord's values are read
 * (InLevelRecord.Decoded.ExportClasses, KEB_InstanceSubObjectKeepsSavedClass).
 *
 * 2 examples, with a prefab P_Truck whose components are a mesh component Body, holding a material wrapper TanWrapper_0, and a light
 * component Headlight, and Truck_1, an instance of P_Truck placed in a map M:
 *
 * Example 1 - map M saves Truck_1 while TanWrapper_0 is of class material_tan, then P_Truck's TanWrapper_0 becomes material_tan_v2:
 *   Truck_1's TanWrapper_0 stays material_tan (map M's export class, which loading keeps on an instance).
 *
 * Example 2 - Truck_1 changes Body, deletes Headlight and adds a component Siren, so InLevelRecord = { Body: Modified, Headlight: Remove,
 *   Siren: Add }:
 *   Components = { Body (P_Truck's values with Truck_1's on top), Siren (Truck_1's values over the class defaults of Siren) };
 *   RemovedComponents [Headlight].
 *
 * InInherited: null when no parent level exists or none is readable; then only InLevelRecord's Add entries resolve.
 * bInPrefabLevel: InLevelRecord is a prefab level (a template entity of a prefab class), not an instance.
 * OutReport: when not null, filled with what the compose read of InLevelRecord (FComposeLevelReport, EntityMetaDataComposeLevelReport.h), for the
 *   metadata viewer's per-level view. Same result and composed record as without a report: compose itself passes none.
 *
 * @return False when some component of InLevelRecord could not be resolved (a class or a subobject class it names is missing, or its bytes
 *   are unreadable), or holds a value the record rules record since the level was saved (MarkStaleFields: the record is stale until its
 *   package is saved again).
 */
ENTITY_API bool ComposeEntityRecordLevel(const FEntityMetaDataComposedRecord* InInherited, const FEntityMetaDataSavedRecord& InLevelRecord, FEntityMetaDataComposedRecord& OutComposed, bool bInPrefabLevel = false, FComposeLevelReport* OutReport = nullptr);

/**
 * The stale fields of one level: the values its level saved while the record rules did not record their property, which the rules record
 * now. The record lacks those values; loading reads them from the level's package.
 *
 * Results:
 *   - OutPaths: the value property paths of those values ("Field" or "<subobject property path>.Field", current names);
 *   - true when OutPaths is not empty.
 *
 * When: InHeader is a resolved header of a component of InComponentClass, read from a level's own bytes. Its list
 * (FEntityMetaDataSavedComponentHeader::UnrecordedSavedValues) is always the level's own: the level's bytes write it whole or not at all,
 * and DecodeComponentLevel never takes it from the parent level (an empty list when the bytes do not write it).
 *
 * Edge case: for a level saved while the component's class had no record rules, with edited values, every path the rules record now, since
 * any may be among the edits.
 *
 * Example: P_Truck saved Body's CastShadow while the rules did not record CastShadow; the rules record it now: OutPaths is [CastShadow].
 */
ENTITY_API bool CollectStaleFields(const UClass& InComponentClass, const FEntityMetaDataComponentHeader* InHeader, TArray<FEntityMetaDataRecordPath>& OutPaths);

} // namespace UE::EntityMetaData::Compose

#endif // WITH_EDITORONLY_DATA
