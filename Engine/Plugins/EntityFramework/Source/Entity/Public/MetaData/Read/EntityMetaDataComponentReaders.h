// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "MetaData/Read/EntityMetaDataReadResult.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#if WITH_EDITORONLY_DATA

class UClass;
class UScriptStruct;
struct FEntityMetaDataComposedComponent;
struct FEntityMetaDataComposedRecord;

/**
 * The registry of component readers, one for each component type whose metadata struct the entity metadata builds (mesh values, mesh
 * materials, transform values).
 *
 * Results, per reader:
 *   - how the struct is read from a composed record;
 *   - when the read reports stale sources, which fields those sources affect.
 *
 * When: each component module registers its own, next to the component's record rules.
 *
 * Why:
 *   - tools treating every component type alike (the metadata viewer's grid, the dumps, the test descriptions) iterate the registry instead
 *     of naming each type, so a component module adds a reader without code in them;
 *   - a consumer wanting one typed struct calls the generic reader with it (Read::ReadComponentValues), which finds the struct's reader here
 *     and applies the status rules all component readers share (IsFieldUsed and RefineStatus are the per-reader parts).
 *
 * Example:
 *   - the mesh component's module registers "Mesh" (FEntityMetaDataMeshComponentValues, read by BuildMeshComponentValues) and
 *     "MeshMaterials" (FEntityMetaDataMeshComponentMaterials, read by BuildMeshComponentMaterials);
 *   - the Entity module registers "Transform" (FEntityMetaDataTransformComponentValues, read by BuildTransformComponentValues);
 *   - the viewer's grid loops over the registry to show the three structs under the component rows they read.
 */
namespace UE::EntityMetaData::Read
{

/** How one component type's metadata struct is read: one entry of the registry (RegisterComponentReader). */
struct FComponentReader
{
	/** The reader's name, for a tool's group label and a dump: "Mesh", "MeshMaterials", "Transform". */
	FName Name;

	/** The metadata struct the reader fills: FEntityMetaDataMeshComponentValues, FEntityMetaDataMeshComponentMaterials, ... */
	TFunction<const UScriptStruct*()> GetValuesStruct;

	/** The component of the composed record the reader reads, or null when the record has none. */
	TFunction<const FEntityMetaDataComposedComponent*(const FEntityMetaDataComposedRecord& InRecord)> FindComponent;

	/**
	 * Fills OutValues, a value of GetValuesStruct's struct, from the record.
	 *
	 * Results:
	 *   - false when the reader's component cannot be read from the record;
	 *   - OutStaleSources, when given: the sources (GetFieldSources' names) whose values may differ from loading; ReadComponentValues lists
	 *     them in FReadResult::StaleSources.
	 */
	TFunction<bool(const FEntityMetaDataComposedRecord& InRecord, void* OutValues, TArray<FName>* OutStaleSources)> Read;

	/**
	 * Maps the stale sources Read reports to the fields they affect.
	 *
	 * Results:
	 *   - OutSources: the sources (Verse names of the component's properties) the values struct's field at InFieldPath (its first segment:
	 *     "TranslucencySortPriority") is read from;
	 *   - bOutFromClass: set for a field the component's class gives (a mesh asset).
	 *
	 * Edge cases:
	 *   - null for a reader whose Read reports no stale source.
	 */
	TFunction<void(FStringView InFieldPath, TArray<FName>& OutSources, bool& bOutFromClass)> GetFieldSources;

	/**
	 * Whether the component's field InField (the first segment of a path in the component's StaleFields), of class InComponentClass, is one
	 * the reader's struct is read from.
	 *
	 * Why:
	 *   - a stale field the reader uses makes the read Stale, naming the field (FReadResult::StaleFields);
	 *   - one it does not use leaves the read Valid.
	 *
	 * Example: the "Mesh" reader uses CastShadow (a visualization field), not a material slot; "MeshMaterials" uses the slots; "Transform"
	 * uses the local transform only.
	 */
	TFunction<bool(const UClass& InComponentClass, FName InField)> IsFieldUsed;

	/**
	 * The reader's own rules: may set the status to Unavailable, with a reader issue, before the struct is read.
	 *
	 * When: for a record whose component the shared rules read as present (the result has output).
	 *
	 * Edge cases:
	 *   - null for a reader with no rule of its own.
	 *
	 * Example: the mesh readers read Unavailable with MeshNotFromAsset when the component's class draws a mesh of its own, which the record
	 * does not describe.
	 */
	TFunction<void(const FEntityMetaDataComposedRecord& InRecord, const FEntityMetaDataComposedComponent& InComponent, FReadResult& InOutResult)> RefineStatus;
};

/** Adds InReader to the registry. A reader of the same name is replaced (a module reloaded). Game thread, or a module's static initialization. */
ENTITY_API void RegisterComponentReader(FComponentReader InReader);

/** Visits every registered reader, in registration order. */
ENTITY_API void ForEachComponentReader(TFunctionRef<void(const FComponentReader& Reader)> InVisitor);

} // namespace UE::EntityMetaData::Read

#endif // WITH_EDITORONLY_DATA
