// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityMetaDataStore.h"

#define UE_API ENTITYMETADATA_API

class UEntityClassMetaData;

/**
 * Reading an entity's metadata as what it inherits from its prefabs plus what the instance changed.
 *
 * This is needed because a store holds exactly what one package said. For a prefab instance that is only what the instance changed;
 * everything else is absent, and absence means "inherit". So a store alone does not answer "what does this entity look like": that needs
 * the prefab levels the entity inherits from too: the prefab of every instance root around the entity (the entity itself or an ancestor),
 * each with its parent chain.
 *
 * Example: a prefab P_Truck whose template root has the components Body and Headlight, and Truck_1, an instance of P_Truck placed in a map
 * M that turns Body's CastShadow off and deletes Headlight. Map M's store holds only those two changes for Truck_1. What Truck_1 looks like
 * is P_Truck's template with the two changes folded on (everything else is inherited from P_Truck).
 *
 * Composing (ComposeDirtyEntities) writes each entity's composed value beside what its package said: into the metadata pool's composed slot
 * (FMetadataPool::ComposedStorage, an FEntityMetaDataComposedRecord for a record), never into the level's own record
 * (FEntityMetaDataStore::GetMetadata). So:
 *   - overridden and inherited stay distinguishable (the editor wants that for override markers);
 *   - composing again decodes nothing;
 *   - a prefab edit only invalidates the class metadata and composes the prefab's instances again (FindInstancesOfClasses), instead of
 *     rescanning every world that places the prefab.
 */
namespace UE::EntityMetaData::Compose
{

/**
 * Composes every entity dirty for composing (FEntityRecord::bComposeDirty), and nothing else: each entity once, its inputs first (its
 * parent entity).
 *
 * Results, for each composed entity:
 *   - the entity's override record folded over what the entity inherits, into the store's composed slots (FMetadataPool::ComposedStorage);
 *   - the issues that depend on the class metadata (listed below).
 *
 * It is called:
 *   - after a store is scanned, before anything reads it: a class's template store after the class is read, a world's store after the
 *     scan (a new store's entities are all dirty);
 *   - again after anything changes what composing reads. The store's updates (ApplyPackage, RemovePackage, ReplaceObjectReferences,
 *     MarkUpdated) mark the entities they change dirty for composing, with their descendants (FEntityRecord::bComposeDirty); the owner
 *     marks the instances of a class whose metadata changed (FindInstancesOfClasses, then FEntityMetaDataStore::MarkUpdated);
 *   - a full compose is the same call after FEntityMetaDataStore::MarkAllComposeDirty; there is no other path.
 *
 * Composing is needed, and cheap to repeat:
 *   - a record names only what its level changed. Until ComposeDirtyEntities has run, a record describes one level, not the entity;
 *   - cheap to run again: each composition starts from the level's own record, which the scan decoded once and composing never writes to.
 *     Composing again after a prefab is saved decodes nothing.
 *
 * Issues decided here, afresh each time:
 *   - BaseUnavailable: an overrides-only record whose base the metadata cannot read while loading builds the entity (a prefab saved
 *     without metadata, or unreadable while its class is in memory). The record composes nothing: what the record inherits is missing.
 *   - ClassMissing, with the entity's descendants: loading cannot find the entity's class at all. PlaceholderClass instead when instance
 *     data object placeholders are on.
 *   - TemplateChildMissing, InheritsStaleRecord and RecordMissing.
 *   - StaleRecord: a component of the record could not be composed (a class or subobject class it names is missing, or its bytes are
 *     unreadable).
 *   - NotRepresentable: the record's writer marked it (FEntityMetaDataSavedRecord::bNotRepresentable), or a value it holds is one loading
 *     changes in a way the metadata does not follow.
 *
 * Other payloads (the classes the scan reads for an entity without a record, FEntityMetaDataExportClasses, or a struct another writer of
 * package structured metadata adds) are whole-value structs: the composed value of a whole-value struct is the nearest level that has it,
 * so nothing is folded for them.
 */
UE_API void ComposeDirtyEntities(UEntityClassMetaData* InClassMetaData, FEntityMetaDataStore& InOutStore);

} // namespace UE::EntityMetaData::Compose

#undef UE_API
