// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetaData/MeshComponentMetaData.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

#if WITH_EDITORONLY_DATA

struct FEntityMetaDataComposedComponent;
struct FEntityMetaDataComposedRecord;
namespace verse { class mesh_component; }

/*
 * Readers of a mesh component's metadata: what the component draws, read from its entity's composed record instead of the live component,
 * so a consumer can draw the entity without loading it. The composed payload holds the complete value of every recorded property, every
 * inheritance level applied.
 *
 * Each reader answers from the record and the component's class alone, and says when it cannot answer (a false return, an empty path)
 * rather than guess.
 */

namespace UE::EntityMetaData::Read
{

/**
 * Whether the record's mesh component draws the asset of its Mesh wrapper, asked of its class default object
 * (verse::mesh_component::DrawsMeshAsset). Loads nothing.
 *
 * Why: a class that draws a mesh of its own builds it at runtime; none of these readers can describe the built mesh.
 *
 * Edge cases:
 *   - true with no mesh component or a component class not in memory; each reader then reports on its own that it cannot answer.
 *
 * Example: a record whose mesh component is a capsule_mesh_component: false (the class draws the capsule mesh it generates, not its Mesh
 * wrapper's asset).
 */
COMPONENT_API bool DrawsMeshAsset(const FEntityMetaDataComposedRecord& InRecord);

struct FReadResult;

/**
 * Makes OutResult Unavailable with MeshNotFromAsset and no stale entry: the read of a mesh component whose class draws a mesh of its own
 * (DrawsMeshAsset false), which the record does not describe.
 *
 * When: the "Mesh" and "MeshMaterials" component readers' RefineStatus, and GetMeshAssetPath.
 */
COMPONENT_API void SetMeshNotFromAsset(FReadResult& OutResult);

/**
 * A mesh component's recorded visualization values (FEntityMetaDataMeshComponentValues), read from the component object through the getters
 * its rendering reads.
 *
 * When:
 *   - what the readers start from (the class default object);
 *   - what a test compares the metadata with (a live component).
 *
 * Edge cases:
 *   - MeshAsset is left as is: it is not a component property.
 */
COMPONENT_API void ReadLiveMeshComponentValues(const verse::mesh_component& InComponent, FEntityMetaDataMeshComponentValues& Out);

/**
 * Builds the values of the record's mesh component's visualization properties (FEntityMetaDataMeshComponentValues).
 *
 * Results:
 *   - OutStaleSources, when given: the Verse names of the sources the mapping reads whose fields kept their seed, a field the payload lacks
 *     or a value it cannot convert (FPayloadMappingApplyResult::FailedSources). Those values may differ from loading's: the reader lists them
 *     in FReadResult::StaleSources.
 *   - false, Out untouched, when:
 *     - the record has no mesh component, or its class is not in memory;
 *     - the mapping no longer fits FEntityMetaDataMeshComponentValues or mesh_component (IsMeshVisualizationMappingUsable), or could not be
 *       applied;
 *     - the component's values could not be read (no payload).
 *
 * Steps:
 *   - seed: the component class's default object values (ReadLiveMeshComponentValues): what the component has with no override at any
 *     level (Verse derived them from the mesh asset);
 *   - then filled from the composed payload through the "MeshComponentVisualization" payload mapping;
 *   - MeshAsset from the class (GetMeshAssetPathFromRecord).
 *
 * Edge cases:
 *   - a class that draws a mesh of its own (DrawsMeshAsset false): the values the record holds, MeshAsset empty. The "Mesh" reader
 *     (ReadComponentValues) reads such a class Unavailable with MeshNotFromAsset before it reads the values (DrawsMeshAsset, SetMeshNotFromAsset).
 *
 * Example: a capsule_mesh_component whose TranslucencySortPriority an instance sets to 5: true, TranslucencySortPriority 5, MeshAsset empty
 * (the capsule draws the mesh it generates, not its Mesh wrapper's asset).
 */
COMPONENT_API bool BuildMeshComponentValues(const FEntityMetaDataComposedRecord& InRecord, FEntityMetaDataMeshComponentValues& Out, TArray<FName>* OutStaleSources = nullptr);

/** A mesh component's recorded collision values (FEntityMetaDataMeshComponentCollision), read from the component object through its getters. */
COMPONENT_API void ReadLiveMeshComponentCollision(const verse::mesh_component& InComponent, FEntityMetaDataMeshComponentCollision& Out);

/**
 * Builds the values of the record's mesh component's collision properties (FEntityMetaDataMeshComponentCollision), as
 * BuildMeshComponentValues builds the visualization: seeded from the component class's default object, then filled from the composed
 * payload through the "MeshComponentCollision" payload mapping. OutStaleSources gets the sources the mapping could not fill.
 * A record saved before the collision was recorded reads the inherited values (the class defaults when no level sets them) and is not
 * reported here: compose lists its fields in the component's StaleFields (Compose::CollectStaleFields), which the "MeshCollision" reader
 * reports (FReadResult::StaleFields).
 * False, Out untouched, when the record has no mesh component, its class is not in memory, the mapping no longer fits
 * (IsMeshCollisionMappingUsable) or the component's values could not be read.
 */
COMPONENT_API bool BuildMeshComponentCollision(const FEntityMetaDataComposedRecord& InRecord, FEntityMetaDataMeshComponentCollision& Out, TArray<FName>* OutStaleSources = nullptr);

/**
 * The path of the mesh asset an entity's mesh component draws: its component class's mesh, read from the class default's mesh wrapper
 * without loading the mesh.
 *
 * Results, empty when:
 *   - the record has no mesh component, or its class is not in memory;
 *   - its class draws a mesh of its own (DrawsMeshAsset);
 *   - the class default's mesh wrapper is not set.
 *
 * Why the class: Verse generates one class per mesh asset and Mesh is not a Verse var, so no level can change it in place; replacing the
 * mesh replaces the component, and with it the class.
 */
COMPONENT_API FSoftObjectPath GetMeshAssetPathFromRecord(const FEntityMetaDataComposedRecord& InRecord);

} // namespace UE::EntityMetaData::Read

#endif // WITH_EDITORONLY_DATA
