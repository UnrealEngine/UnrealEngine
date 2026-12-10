// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EntityMetaDataStore.h"
#include "Math/MathFwd.h"
#include "MetaData/Read/EntityMetaDataReadResult.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

class UEntityClassMetaData;
class UMaterialInterface;
class UObject;
struct FEntityMetaDataComposedRecord;
struct FEntityMetaDataMeshComponentMaterials;
struct FEntityMetaDataMeshComponentValues;
struct FEntityMetaDataTransformComponentValues;

/**
 * The consumer read API: an entity's composed record, and the readers that answer from it with a status (FReadResult).
 *
 * Results:
 *   - each component reader fills the metadata struct of its component (FEntityMetaDataTransformComponentValues,
 *     FEntityMetaDataMeshComponentValues, FEntityMetaDataMeshComponentMaterials), built by the record readers of the components' modules
 *     (TransformComponentMetaData.h, MeshComponentMetaData.h);
 *   - no reader returns a type of another system: a consumer converts the values itself.
 *
 * The readers keep the metadata in use while they run (FMetaDataUseScope). Work deferred while the metadata is in use runs synchronously when
 * the outermost use ends.
 *
 * Two rules concern loading:
 *   - no reader loads anything;
 *   - a consumer that loads (the mesh asset, the materials of BuildMaterialInstances), called while no metadata is in use, can make the
 *     worlds recompose and broadcast UEntityWorldMetaData::OnStoreChanged before the consumer's call returns. A caller keeping metadata
 *     pointers across such a call keeps the metadata in use around the call.
 */
namespace UE::EntityMetaData::Read
{

/** The classes of the record's components, by component name. */
UE_API void GetComponentClasses(const FEntityMetaDataComposedRecord& InRecord, TArray<TPair<FName, FTopLevelAssetPath>>& OutComponents);

UE_API const TCHAR* LexToString(EReadStatus InStatus);

/*
 * The readers of an entity's values.
 *
 * Results:
 *   - values, or pointers into the stores valid until the store or the class metadata next changes;
 *   - each reader holds what it reads until the reader returns (FMetaDataUseScope);
 *   - a component's values are read by one reader for every component type, ReadComponentValues, which fills the struct of any registered
 *     component reader (FComponentReader, EntityMetaDataComponentReaders.h).
 *
 * The forms here take a composed record. The chain forms (EntityMetaDataReadersPrivate.h) read an entity from its prefab inheritance chain, a
 * store entity or a template-only entity alike.
 *
 * Rules every reader shares:
 *   - Unavailable, before the rules below, while the entity waits for the compose that follows a change of its store: a store entity marked
 *     dirty for composing (FEntityMetaDataStore::IsComposeDirty), or an entity only a template has while any entity of its store is. Its
 *     issues and its values may still be the ones of its previous compose. This happens only between the change and the compose (an
 *     OnChanging listener of a later package of the same update, or the tick after an object replacement told while the store could not
 *     change).
 *   - NotPresent when loading does not create the entity (ClassMissing, TemplateChildMissing).
 *   - Unavailable when the metadata cannot say what the entity is (BaseUnavailable, RecordMissing, NotRepresentable, DuplicateMetadata,
 *     MetaDataUnreadable).
 *
 * Rules of the component readers (ReadComponentValues, GetMeshAssetPath, GetMeshComponentClass):
 *   - NotPresent when the entity has no such component; Unavailable instead when an unresolved component may be that component.
 *   - Unavailable when the component is present but its values cannot be built from the record (its bytes could not be decoded, or it has no
 *     payload): unknown, never read as absent. The output is left untouched, as for every Unavailable.
 *   - Unavailable with RecordRulesRefused when the record rules of the component's class are refused (Generated::AreRecordRulesRefused).
 *   - Stale when a field the reader uses is in the component's StaleFields, or when a component that compose could not resolve may
 *     replace the one read (its name in UnresolvedComponents).
 */

} // namespace UE::EntityMetaData::Read

#undef UE_API
