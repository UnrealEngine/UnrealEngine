// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/SoftObjectPath.h"

class UScriptStruct;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Record
{

/*
 * Errors of the functions below: each returns false and gives the reason in OutError when given, a clause without a final period (example:
 * "FEntityMetaDataSavedComponentHeader bytes are in format 3, expected 4"). None of them logs: they do not know the package or the component
 * the bytes belong to. The caller, which does, logs the failure once with the reason.
 */

/**
 * The names and asset paths the bytes of one record refer to by index (FEntityMetaDataSavedRecord::NameTable, AssetPathTable).
 *
 * Results:
 *   - every name inside the bytes is an index into the name table;
 *   - every asset path inside the bytes is an index into the asset path table;
 *   - neither is ever a string inside the bytes.
 *
 * Why: the package's structured metadata writer stores them in the package's own name map and soft object path table, so the bytes hold
 * small indices.
 *
 * Steps:
 *   - the tables are shared by every block of bytes of the record (EncodeStructDelta, DecodeStructDelta);
 *   - writing: each block appends what it refers to, once;
 *   - reading: each block looks it up;
 *   - every block of bytes is written and read with its record's tables.
 *
 * What goes to the name table: every name the bytes of a record being written use, whatever its use in the bytes:
 *   - a property name, an object name, a property type name, a struct name or its package, a struct GUID;
 *   - the names only the bytes' own schema uses: the field names of the header and of the component map and their struct names, the nested
 *     struct name, element fields "<field>[<element>]", composite subobject property paths.
 * The table is serialized with the record, so the package saves its names among its header's names
 * (FPackageHarvester::HarvestPackageStructuredMetadata).
 *
 * Edge cases:
 *   - an index the tables do not hold makes the bytes unreadable.
 */
class FRecordTables
{
public:
	/**
	 * The tables of a record being written: the names the bytes refer to are appended to InOutNames, the asset paths to InOutAssetPaths.
	 *
	 * Why a named function rather than a constructor: tables made of mutable arrays would otherwise become tables being written where tables
	 * being read are meant.
	 */
	ENTITY_API static FRecordTables ForWriting(TArray<FName>& InOutNames, TArray<FSoftObjectPath>& InOutAssetPaths);

	/** The tables of a record being read. */
	ENTITY_API FRecordTables(TConstArrayView<FName> InNames, TConstArrayView<FSoftObjectPath> InAssetPaths);

	/** Whether these are the tables of a record being written, which take what the bytes refer to. False for tables being read. */
	ENTITY_API bool IsWriting() const;

	/** The index of InName, appended when new. INDEX_NONE for tables being read. */
	ENTITY_API int32 AddName(FName InName);

	/** The index of InPath, appended when new. INDEX_NONE for tables being read. */
	ENTITY_API int32 AddAssetPath(const FSoftObjectPath& InPath);

	/** The name at InIndex; false when there is none. */
	ENTITY_API bool FindName(int32 InIndex, FName& OutName) const;

	/** The asset path at InIndex; false when there is none. */
	ENTITY_API bool FindAssetPath(int32 InIndex, FSoftObjectPath& OutPath) const;

	/** The sizes of the tables being written, for Truncate. */
	struct FTablesMark
	{
		int32 NumNames = 0;
		int32 NumAssetPaths = 0;
	};

	/** The current sizes of the tables being written; zero for tables being read. */
	ENTITY_API FTablesMark GetMark() const;

	/**
	 * Drops the entries added since InMark.
	 *
	 * When: a block of bytes failed partway and is not written.
	 *
	 * Why: no byte would refer to those entries, and an asset path would still reach the package's soft object path table.
	 *
	 * Edge cases:
	 *   - ensures InMark is not above the tables' sizes, as the tables only append;
	 *   - no effect on tables being read.
	 */
	ENTITY_API void Truncate(const FTablesMark& InMark);

private:
	/** Writing (ForWriting). */
	FRecordTables(TArray<FName>* InOutNames, TArray<FSoftObjectPath>* InOutAssetPaths);

	/** Writing: the record's tables, appended to. Null when reading. */
	TArray<FName>* MutableNames = nullptr;
	TArray<FSoftObjectPath>* MutableAssetPaths = nullptr;

	/** Reading: the record's tables. Empty when writing. */
	TConstArrayView<FName> Names;
	TConstArrayView<FSoftObjectPath> AssetPaths;

	/** Writing: the index of each entry already in the tables, so each is appended once. */
	TMap<FName, int32> NameIndices;
	TMap<FSoftObjectPath, int32> AssetPathIndices;
};

/**
 * Writes InData, of type InStruct, as its overrides of InParent (FOverridableManager::SerializeStruct): tagged, persistent.
 *
 * Results:
 *   - every name and every soft object path: indices into InOutTables, the record's (FRecordTables);
 *   - object references: refused, the record holds none;
 *   - the bytes start with the versions they were written with (package file version, licensee version, custom versions);
 *   - returns false when the value cannot be written as a delta.
 *
 * Why the versions: DecodeStructDelta sets them on its archive, so bytes written by one engine version read correctly in a later one.
 *
 * Why false for a whole value: it would lose the sub operations the levels fold by.
 *
 * @param InParent  Null for the struct's defaults.
 * @param OutError  When given, the reason of a failure.
 */
ENTITY_API bool EncodeStructDelta(const UScriptStruct& InStruct, TNotNull<void*> InData, const void* InParent, FOverriddenPropertySet& InOutOverrides, FRecordTables& InOutTables, TArray<uint8>& OutBytes, FString* OutError = nullptr);

/**
 * Reads bytes written by EncodeStructDelta, with the tables they were written with (the record's).
 *
 * Results:
 *   - InOutData: InParent's values with the saved overrides applied;
 *   - OutOverrides: their operations.
 *
 * Property redirects, for a generated struct:
 *   - the redirects registered on its source class (or a super) apply to the saved names as loading applies them to that class's objects,
 *     through the redirects mirrored onto the type (RefreshMirroredPropertyRedirects);
 *   - a saved name a redirect renames is read into the field of the new name, converted as loading converts it;
 *   - or dropped when the type has no such field.
 *
 * Edge cases:
 *   - returns false, with the reason in OutError when given, for bytes of another format, written by a newer engine or with versions this
 *     engine does not know, or unreadable.
 */
ENTITY_API bool DecodeStructDelta(const UScriptStruct& InStruct, const void* InParent, TConstArrayView<uint8> InBytes, const FRecordTables& InTables, TNotNull<void*> InOutData, FOverriddenPropertySet& OutOverrides, FString* OutError = nullptr);

/**
 * Writes InRecord's two plain name lists and one flag into OutBytes (FEntityMetaDataSavedRecord::NameLists, which says why they are in the
 * bytes).
 *
 * Results, in this order after a format byte:
 *   - Decoded.RemovedEntities: the child entities this level removed inline;
 *   - Decoded.ComponentsReplacingInherited: the names under which this level replaced an inherited component with one of another class;
 *   - Decoded.bOwnedEntitiesWhole: the level's owned entities array overridden whole.
 * Each name is an index into the record's names (InOutTables).
 *
 * Edge cases:
 *   - OutBytes is empty when both lists are empty and the flag is not set;
 *   - returns false, with OutBytes empty and the reason in OutError when given, when a name cannot be written.
 */
ENTITY_API bool EncodeRecordNameLists(const FEntityMetaDataSavedRecord& InRecord, TArray<uint8>& OutBytes, FRecordTables& InOutTables, FString* OutError = nullptr);

/**
 * Reads bytes written by EncodeRecordNameLists, with the tables they were written with (the record's), into a record's Decoded.
 *
 * Results:
 *   - OutRemovedEntities: Decoded.RemovedEntities;
 *   - OutComponentsReplacingInherited: Decoded.ComponentsReplacingInherited;
 *   - bOutOwnedEntitiesWhole, when given: Decoded.bOwnedEntitiesWhole.
 *
 * Edge cases:
 *   - empty bytes give two empty lists and false for the flag (the function returns true);
 *   - returns false, with both lists empty and the reason in OutError when given, when the bytes are of another format or unreadable.
 */
ENTITY_API bool DecodeRecordNameLists(TConstArrayView<uint8> InBytes, const FRecordTables& InTables, TArray<FName>& OutRemovedEntities, TArray<FName>& OutComponentsReplacingInherited, bool* bOutOwnedEntitiesWhole = nullptr, FString* OutError = nullptr);

/**
 * Readies a record read from a package before anything composes it.
 *
 * Results:
 *   - false for a record of another format version (left untouched) or with unreadable name lists, with the reason in OutError when given:
 *     the reader drops the record and flags the entity EIssue::MetaDataUnreadable.
 *
 * Steps:
 *   - checks its FormatVersion;
 *   - follows class redirects on its entity class;
 *   - reads Decoded.RemovedEntities and Decoded.ComponentsReplacingInherited from NameLists (DecodeRecordNameLists).
 *
 * Edge cases:
 *   - component and subobject classes are not touched here: they are the package's (Decoded.ExportClasses, filled by the reader),
 *     redirected when composing (ComposeEntityRecordLevel).
 */
ENTITY_API bool PrepareLoadedRecord(FEntityMetaDataSavedRecord& InOutRecord, FString* OutError = nullptr);

/**
 * What one level does to its entity's components, from its saved record alone, keyed by the component's saved object name.
 *
 * Results:
 *   - Add: a component the level creates;
 *   - Remove: an inherited component it deletes;
 *   - any other operation (Modified): an inherited component it overrides;
 *   - false, with Out empty and the reason in OutError when given, when the components delta cannot be read.
 *
 * When: for diagnostics (the world dump, the outliner). These are the operations compose reads (ComposeEntityRecordLevel); they are not
 * stored. Loads nothing, needs no class.
 *
 * InInheritedComponentNames:
 *   - the components the level is read over: the inherited composed record's Components, ShadowedComponents and the names of its
 *     UncomposedComponents (a component a parent level named but could not compose is inherited too)
 *     (UE::EntityMetaData::Tests::Hooks::FindInheritedComponentNames gives them for an entity of a store);
 *   - a Modified or Remove of a name not in it is dropped, as compose and loading drop it: the list must be exact.
 *
 * Edge cases:
 *   - decodes a record read without its package's classes too (FEntityMetaDataRecordDecoded::ExportClasses unset), which compose refuses:
 *     the operations do not depend on classes.
 *
 * Example: a prefab P_Truck with components Body and Headlight, and Truck_1, an instance of P_Truck that changes Body, deletes Headlight
 * and adds a component Siren: Truck_1's level gives { Body: Modified, Headlight: Remove, Siren: Add }.
 */
ENTITY_API bool DecodeLevelComponentOperations(const FEntityMetaDataSavedRecord& InLevelRecord, TConstArrayView<FName> InInheritedComponentNames, TMap<FName, EOverriddenPropertyOperation>& Out, FString* OutError = nullptr);

} // namespace UE::EntityMetaData::Record

#endif // WITH_EDITORONLY_DATA
