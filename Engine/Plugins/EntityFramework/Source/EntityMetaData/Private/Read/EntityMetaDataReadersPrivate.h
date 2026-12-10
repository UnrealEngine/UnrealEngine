// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The readers of an entity's prefab inheritance chain (Read), and the private declarations the Read files and the levels report share
 * (Read::Private).
 */

#pragma once

#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataReaders.h"
#include "UObject/ObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"

class UEntityClassMetaData;
class UMaterialInterface;
class UObject;
class UScriptStruct;
struct FEntityMetaDataComposedRecord;
struct FEntityMetaDataTransformComponentValues;

namespace UE::EntityMetaData::Read
{

/*
 * The consumer readers of an entity, from its chain: a store entity or a template-only one alike, with the rules every reader shares
 * (EntityMetaDataReaders.h). The caller builds the chain (Compose::Private::MakeInheritanceChain, Read::MakeTemplateOnlyChildChain).
 */

/**
 * The entity's composed record: every level folded.
 *
 * Results:
 *   - the entity's own for a store entity, else the nearest level's;
 *   - null when no level has a record;
 *   - null, with an ensure, for a store entity whose store was not composed yet.
 *
 * It gives no status: prefer the readers below, which say whether the record can be trusted.
 */
const FEntityMetaDataComposedRecord* FindComposedRecord(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData);

namespace Private
{

/** ReadComponentValues of OutValues, a value of InValuesStruct. Use the template ReadComponentValues, which gives the struct of its T. */
FReadResult ReadComponentValues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, const UScriptStruct* InValuesStruct, void* OutValues);

} // namespace Private

/**
 * The values of one of the entity's components.
 *
 * Results:
 *   - OutValues, a value of the struct T, filled by the registered component reader of that struct (FComponentReader) from the entity's
 *     composed record;
 *   - the status follows the rules every component reader shares (EntityMetaDataReaders.h) and the reader's own (FComponentReader::RefineStatus);
 *   - Unavailable, with an ensure, when no registered reader fills T.
 *
 * It loads nothing.
 */
template <typename T>
FReadResult ReadComponentValues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, T& OutValues)
{
	return Private::ReadComponentValues(InEntityChain, InClassMetaData, T::StaticStruct(), &OutValues);
}

/** The mesh asset the entity's mesh component draws (GetMeshAssetPathFromRecord). Never Stale from a field: the mesh follows from the class. */
FReadResult GetMeshAssetPath(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FSoftObjectPath& OutPath);

/** The class of the entity's mesh component; answers for a procedural mesh too. */
FReadResult GetMeshComponentClass(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FTopLevelAssetPath& OutClass);

/**
 * The classes of the entity's components, by component name. Stale when the list may be incomplete: a component could not be resolved, or
 * the component list could not be read (MayHideComponents).
 */
FReadResult GetComponentClasses(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<TPair<FName, FTopLevelAssetPath>>& OutComponents);

/**
 * The entity's children as loading creates them (GetResolvedChildren).
 *
 * Results:
 *   - NotPresent or Unavailable (output untouched) when the entity's issues decide it (the rules every reader shares);
 *   - Unavailable (output untouched) also while a stored child of the entity waits for its compose: whether a child is listed depends on its
 *     compose-time issues, which may still be the ones of its previous compose;
 *   - Stale when the entity's own record or a level it folds from is stale (StaleRecord, InheritsStaleRecord), or when a stored child it
 *     lists has an unknown base (BaseUnavailable, as a child whose own record could not be read is kept when loading may or may not create
 *     it): the list may then miss a child or hold one loading does not create.
 */
FReadResult ReadResolvedChildren(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<Compose::Private::FPrefabInheritanceChain>& OutChildren);

} // namespace UE::EntityMetaData::Read

namespace UE::EntityMetaData::Read::Private
{

/**
 * The status of the entity as a whole:
 * - the status the readers start with, from the entity's issues (NotPresent, Unavailable);
 * - else Stale when a level of the entity is stale, a component may be missing (an unresolved component, its name in
 *   UnresolvedComponents) or a component holds stale values;
 * - Valid otherwise.
 */
FReadResult GetEntityReadResult(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData);

/**
 * The status of a reader of every field of the entity's component InComponentName, as the component readers decide it: Unavailable for a
 * component that holds no values, as ReadComponentValues reads it.
 */
FReadResult GetComponentReadResult(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FName InComponentName);

/**
 * The record a reader of InEntityChain reads, or null when the read stops before it: OutResult's status then says why. OutResult's issues are
 * set either way.
 *
 * Results:
 *   - null, Unavailable, while the entity waits for its compose (IsWaitingForCompose), whatever its issues say: they may be the ones of its
 *     previous compose;
 *   - else what PrepareRecordToRead makes of the entity's composed record (Read::FindComposedRecord).
 */
const FEntityMetaDataComposedRecord* FindRecordToRead(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FReadResult& OutResult);

/**
 * InRecord as a reader reads it under InOutResult's issues.
 *
 * Results:
 *   - null when the issues stop the read: NotPresent for an entity loading does not create, Unavailable for one the metadata cannot describe;
 *   - else InRecord;
 *   - else, for an entity no level recorded anything for (InRecord null), an empty record, never null: its component list is unknown
 *     (FEntityMetaDataComposedRecord::bComponentListUnknown) when the entity is flagged stale, so the readers say it may hold components.
 */
const FEntityMetaDataComposedRecord* PrepareRecordToRead(const FEntityMetaDataComposedRecord* InRecord, FReadResult& InOutResult);

/**
 * Whether what a reader of InEntityChain would read was decided before a change its store has not composed yet. A reader then answers
 * Unavailable before it looks at the issues (the rules every reader shares, EntityMetaDataReaders.h).
 *
 * Results: true for
 *   - a store entity marked dirty for composing (FEntityMetaDataStore::IsComposeDirty): its composed record, and the compose-time issues on
 *     it, are the ones of its previous compose;
 *   - an entity only a template has, while any entity of its store waits for its compose: its issues follow its stored ancestor's
 *     (FPrefabInheritanceChain::ParentEntityIssues), which may be among them.
 *
 * An entity is dirty only between a change of its store and the compose that follows: inside UEntityWorldMetaData::ProcessQueuedUpdates (an
 * OnChanging listener of a later package of the same update), or until the next tick after an object replacement told while the store could
 * not change.
 */
bool IsWaitingForCompose(const Compose::Private::FPrefabInheritanceChain& InEntityChain);

/**
 * ReadComponentValues (the chain form above) of OutValues, a value of InValuesStruct, for a record composed outside a store. Use the template
 * ReadComponentValues below, which gives the struct of its T.
 *
 * It is called as follows:
 *   - InRecord: composed by Compose::ComposeEntityRecordLevel, or a test's hand-built record; a caller without one reads the record
 *     PrepareRecordToRead gives for none (FindRecordToRead does);
 *   - InIssues: the issues the store would flag: StaleRecord when ComposeEntityRecordLevel returned false; InheritsStaleRecord when a level
 *     the record was composed over is stale;
 *   - the other forms run this one with the entity's issues and composed record.
 *
 * Steps, in order:
 *   - the issues (PrepareRecordToRead);
 *   - the reader of InValuesStruct (none: Unavailable, with an ensure);
 *   - the reader's component (FindComponent);
 *   - the shared component rules with the fields the reader uses (IsFieldUsed);
 *   - the reader's own rules (RefineStatus);
 *   - a component without payload (Unavailable);
 *   - the read (a failure: Unavailable);
 *   - the stale sources the read reports (Stale, naming them in StaleSources).
 */
FReadResult ReadComponentValues(const FEntityMetaDataComposedRecord& InRecord, EIssue InIssues, const UScriptStruct* InValuesStruct, void* OutValues);

/** ReadComponentValues of a record for the struct T (FEntityMetaDataMeshComponentValues, FEntityMetaDataTransformComponentValues, ...). */
template <typename T>
FReadResult ReadComponentValues(const FEntityMetaDataComposedRecord& InRecord, EIssue InIssues, T& OutValues)
{
	return ReadComponentValues(InRecord, InIssues, T::StaticStruct(), &OutValues);
}

/**
 * Makes the world transform Unavailable when InLocal, a level's transform component, has an origin set.
 *
 * Results: OutWorld Unavailable, with UnrecordedValueSet and the origin's path (one segment, the origin field) in UnavailableFields.
 *
 * This applies when the origin is set at some level or by its class defaults (FEntityMetaDataTransformComponentValues::bOriginSet).
 *
 * This is because the local transform is then relative to the origin -- another entity, an actor, a socket -- which the record does not record.
 *
 * @todo_sg_metadata record what the origin is, so that the world transform composes across it instead of reading Unavailable.
 */
void FoldTransformOrigin(const FEntityMetaDataTransformComponentValues& InLocal, FReadResult& OutWorld);

/**
 * Folds InSource into InOutResult: issues are or-ed, unavailable fields are joined (InOutResult's first), and the worst of Valid, Stale and
 * Unavailable wins. A Stale InSource's stale entries (StaleFields, UnresolvedComponents, StaleSources) are joined unless InOutResult is
 * Unavailable, which keeps none. InOutResult is not NotPresent: a NotPresent InOutResult folded with a Stale InSource would read Stale.
 */
void FoldReadResult(const FReadResult& InSource, FReadResult& InOutResult);

} // namespace UE::EntityMetaData::Read::Private
