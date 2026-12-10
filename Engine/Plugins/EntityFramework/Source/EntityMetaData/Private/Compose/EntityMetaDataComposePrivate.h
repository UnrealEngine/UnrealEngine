// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The compose of one record over its levels (ComposeRecord) and the check of what compose read outside the store (AreComposeInputsCurrent),
 * shared by compose and tools that show an entity's levels (Compose::Private); the sync of those inputs for the world entry points
 * (FComposeInputsSyncScope).
 */

#pragma once

#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "EntityMetaDataStore.h"
#include "MetaData/Record/EntityMetaDataRecord.h"

class UEntityClassMetaData;

namespace UE::EntityMetaData::Compose
{
struct FComposeLevelReport;
}

namespace UE::EntityMetaData
{

namespace Compose::Private
{

/**
 * Whether what composing reads outside the store (the record rules, the generated structs, the property redirects, the engine's placeholder
 * support) is what the store's last compose read: false means the next ComposeDirtyEntities composes the whole store again.
 */
bool AreComposeInputsCurrent(const FEntityMetaDataStore& InStore);

/**
 * A value that changes when what composing reads outside the store and the class metadata changes (the record rules, the generated structs,
 * the property redirects mirrored onto them, the engine's placeholder support). Never 0, the value of a store never composed.
 */
uint32 GetComposeInputsHash();

/**
 * Brings what composing reads outside the stores up to date once (UEntityClassMetaData::SyncComposeInputs, when no scope is open yet) and
 * keeps it marked current while alive: the composes run meanwhile do not refresh the redirects again (BeginCompose, the template composes of
 * the prefabs read on the way, FindOrLoad).
 *
 * The sync is polled this way because the engine sends no notification when a redirect is added or removed.
 *
 * Example: a map open whose compose reads 200 prefabs refreshes once, instead of once for the world and once per prefab (201 times).
 *
 * Opened by the world entry points (UEntityWorldMetaData::RebuildStore, ProcessQueuedUpdates, ComposeStore), with no
 * metadata in use. A compose outside any scope (a test composing a store of its own) refreshes in BeginCompose as before. Game thread.
 */
struct FComposeInputsSyncScope
{
	explicit FComposeInputsSyncScope(UEntityClassMetaData* InClassMetaData);
	~FComposeInputsSyncScope();
	FComposeInputsSyncScope(const FComposeInputsSyncScope&) = delete;
	FComposeInputsSyncScope& operator=(const FComposeInputsSyncScope&) = delete;
};

/** Whether an FComposeInputsSyncScope is open: what composing reads outside the stores was synced and cannot have changed since. */
bool AreComposeInputsSynced();

/**
 * The composed value of the record InLevelRecord of the entity InEntityChain, in the store the chain was built from (InEntityChain: its chain,
 * MakeInheritanceChain; InLevels: its levels, MakePrefabLevels).
 *
 * Results:
 *   - OutComposed: the composed record; OutComposed.Issues holds the issues compose found;
 *   - bOutBaseUnavailable: whether the entity is to be flagged BaseUnavailable;
 *   - writes nothing to the store. Compose writes the result into the store's composed slot of the record and adds the issues to the entity.
 *
 * It is callable from outside compose because a tool that shows an entity's levels folds each level again with this same function and the
 * same inputs.
 *   - OutReport keeps what ComposeEntityRecordLevel read of the level: the level's operations and the values it set, which the composed
 *     record drops. Null for compose itself.
 *   - OutComposed then equals the store's composed record for the entity, as long as the inputs compose used have not changed since.
 *
 * Steps:
 *   - the inherited record and the base, as compose decides them (SelectInheritedRecord, DecideComposeMode);
 *   - InLevelRecord folded over them (Compose::ComposeEntityRecordLevel) into OutComposed.
 */
void ComposeRecord(const FPrefabInheritanceChain& InEntityChain, const FPrefabLevels& InLevels, const FEntityMetaDataSavedRecord& InLevelRecord, UEntityClassMetaData* InClassMetaData, FClassLoadResultCache& InOutClassLoadResults, FEntityMetaDataComposedRecord& OutComposed, bool& bOutBaseUnavailable, Compose::FComposeLevelReport* OutReport = nullptr);

} // namespace Compose::Private

} // namespace UE::EntityMetaData
