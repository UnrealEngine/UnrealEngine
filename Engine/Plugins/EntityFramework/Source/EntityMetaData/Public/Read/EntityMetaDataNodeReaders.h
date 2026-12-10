// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Read/EntityMetaDataReaders.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

struct FEntityMetaDataComposedRecord;
struct FEntityMetaDataMeshComponentMaterials;
struct FEntityMetaDataMeshComponentValues;
struct FEntityMetaDataTransformComponentValues;

/**
 * The consumer readers, for a node of a resolved entity tree (FResolvedEntityTree): a stored node or a template-only node alike, with the
 * rules of EntityMetaDataReaders.h.
 *
 * Steps: each reader walks the node and its ancestors for the node's inheritance chain, inside the call.
 *
 * What is kept across calls:
 *   - the handle, which the tree validates on every call;
 *   - the world transform (BuildWorldTransform), which the tree's provider cache keeps until a flush drops it;
 *   - the pointers FindComposedRecord and FindComposedMetaData return, only while an FMetaDataUseScope is held. A consumer that reads
 *     outside the tree's events (OnChanged, OnRebuilt, which hold one) holds an FMetaDataUseScope across the call and every use of the
 *     pointer; both readers ensure that one is held. The other readers copy what they return and need none;
 *   - nothing else.
 *
 * The readers handle these cases as follows:
 *   - an invalid handle: Unavailable (output untouched), with no issue;
 *   - a node whose store entity, or whose nearest stored ancestor's, reads invalid: Unavailable (output untouched), with no issue. Between a
 *     store change and the tree's next flush, a node may still be bound to a store entity the change removed (BuildWorldTransform then gives
 *     the value cached before the change, if any);
 *   - GetResolvedEntityIssues, which has no status, gives BaseUnavailable in both cases instead.
 *
 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M, and Trailer, a child entity P_Truck's template gained after map M was saved:
 *   - for Trailer's node (template-only), ReadComponentValues of FEntityMetaDataMeshComponentValues reads the mesh values of P_Truck's
 *     template entity Trailer.
 */
namespace UE::EntityMetaData::Read
{

/**
 * The node's composed record: every level folded, the entity's own for a stored node, else the nearest level's. Null when no level has
 * a record.
 *
 * Two limits of this reader:
 *   - no status. Prefer the other readers of this file, which say whether the record can be trusted;
 *   - null, with an ensure, for a stored node whose store was not composed yet
 *     (FEntityMetaDataStore::FindComposedRecord); never the composed record of a level the entity inherits from instead.
 *
 * The pointer is valid until the store or the class metadata next changes (EntityMetaDataReaders.h): hold an FMetaDataUseScope across the
 * call and every use of the pointer (ensured at the call).
 */
UE_API const FEntityMetaDataComposedRecord* FindComposedRecord(const FResolvedEntityTree& InTree, FResolvedEntityId InNode);

/** The node's issues (GetResolvedEntityIssues); BaseUnavailable for an invalid handle or a binding that reads invalid. */
UE_API EIssue GetResolvedEntityIssues(const FResolvedEntityTree& InTree, FResolvedEntityId InNode);

/**
 * The node's metadata struct of this type (FindComposedMetaData), written by the entity or inherited. Null when no level provides it.
 *
 * The pointer is valid until the store or the class metadata next changes (EntityMetaDataReaders.h): hold an FMetaDataUseScope across the
 * call and every use of the pointer (ensured at the call).
 */
UE_API const void* FindComposedMetaData(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, const UScriptStruct* InStruct);

template <typename T>
const T* FindComposedMetaData(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
{
	static_assert(!std::is_same_v<T, FEntityMetaDataSavedRecord>, "The composed value of a record is an FEntityMetaDataComposedRecord (FindComposedRecord)");
	return static_cast<const T*>(FindComposedMetaData(InTree, InNode, TBaseStructure<T>::Get()));
}

namespace Private
{

/** ReadComponentValues of OutValues, a value of InValuesStruct. Use the template ReadComponentValues, which gives the struct of its T. */
UE_API FReadResult ReadComponentValues(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, const UScriptStruct* InValuesStruct, void* OutValues);

} // namespace Private

/**
 * The values of one of the entity's components, in OutValues (a value of the struct T).
 *
 * Results:
 *   - OutValues is filled by the registered component reader of T (FComponentReader, EntityMetaDataComponentReaders.h), with the rules of
 *     the component readers (EntityMetaDataReaders.h) and the reader's own;
 *   - Unavailable, with an ensure, when no registered reader fills T.
 *
 * The structs the readers fill:
 *   - FEntityMetaDataMeshComponentValues (BuildMeshComponentValues): what the mesh component renders with, and whether the component is
 *     visible. A consumer converts the values itself.
 *     Unavailable:
 *       - with MeshNotFromAsset: the component's class draws a mesh of its own (a procedural mesh). The same for
 *         FEntityMetaDataMeshComponentMaterials and GetMeshAssetPath, not for GetMeshComponentClass;
 *       - with RecordMappingDrift: the visualization mapping does not fit FEntityMetaDataMeshComponentValues or mesh_component
 *         (IsMeshVisualizationMappingUsable);
 *       - the mesh component's values could not be read (no payload).
 *     Stale, with the fields in StaleSources: a field the mapping reads cannot be filled from this entity's values (the payload lacks the
 *     field, or holds a value the mapping cannot convert).
 *   - FEntityMetaDataMeshComponentMaterials (BuildMeshComponentMaterials): what the material slots of the mesh component draw with, as
 *     values. Loads nothing: a consumer builds the materials with BuildMaterialInstances and the mesh asset (GetMeshAssetPath), and keeps the
 *     instances alive itself.
 *   - FEntityMetaDataTransformComponentValues (BuildTransformComponentValues): the entity's local transform, and whether an origin is set.
 */
template <typename T>
FReadResult ReadComponentValues(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, T& OutValues)
{
	return Private::ReadComponentValues(InTree, InNode, T::StaticStruct(), &OutValues);
}

/** The mesh asset the entity's mesh component draws (GetMeshAssetPathFromRecord). Never Stale from a field: the mesh follows from the class. */
UE_API FReadResult GetMeshAssetPath(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FSoftObjectPath& OutPath);

/** The class of the entity's mesh component. Answers for a procedural mesh too (no MeshNotFromAsset). */
UE_API FReadResult GetMeshComponentClass(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FTopLevelAssetPath& OutClass);

/** The classes of the entity's components, by component name. Stale when a component could not be resolved: the list may be incomplete. */
UE_API FReadResult GetComponentClasses(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TArray<TPair<FName, FTopLevelAssetPath>>& OutComponents);

/**
 * The class of the entity loading creates for the node: the class of its record for a stored node; for a template-only node (a child an
 * instance root gets from its prefab) the class of its template entity at its nearest prefab level.
 *
 * Status, with the rules every reader shares (EntityMetaDataReaders.h):
 *   - NotPresent or Unavailable (output untouched) when the entity's issues decide it;
 *   - Unavailable (output untouched) when no level gives a class;
 *   - else Valid. Never Stale: the class is the one the entity's package or prefab saves, not a field of the record.
 *
 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M, and Trailer, a child entity of P_Truck's template: the class of
 * Truck_1's node is P_Truck's class, and the class of Trailer's node is the class of P_Truck's template entity Trailer.
 */
UE_API FReadResult GetEntityClass(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FTopLevelAssetPath& OutClass);

/**
 * The entity's world transform: the local transforms of the entity and of every ancestor, composed parent first (Local * ParentWorld).
 *
 * Status, the worst of the entity's and its ancestors':
 *   - NotPresent when the entity has no transform of its own;
 *   - Unavailable (output untouched) when any local transform is;
 *   - Unavailable with UnrecordedValueSet when the transform component of the entity or of an ancestor has an origin set, which the
 *     record does not hold (the origin's path in UnavailableFields);
 *   - Stale when any local transform is.
 * NotPresent lists the entity's own issues only; every other status lists its ancestors' too.
 *
 * The node's value of FWorldTransformProvider (FResolvedEntityTree::Get): computed on the first read, and again after a flush dropped it; cached
 * per node, read result included.
 */
UE_API FReadResult BuildWorldTransform(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode, FTransform& OutWorld);

/**
 * The node's children as loading creates them (FResolvedEntityTree::ForEachChild, listed with GetResolvedChildren's rule).
 *
 * Status:
 *   - Unavailable (output untouched) when what the entity inherits cannot be read, and for a recursive prefab instance: a node kept without
 *     children because its prefab holds an instance of itself;
 *   - Stale when the entity's own record or a level the entity folds from is stale (StaleRecord, InheritsStaleRecord): the list may then
 *     miss a child or hold one loading does not create.
 */
UE_API FReadResult ReadResolvedChildren(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TArray<FResolvedEntityId>& OutChildren);

} // namespace UE::EntityMetaData::Read

#undef UE_API
