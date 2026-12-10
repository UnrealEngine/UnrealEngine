// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Record format functions of the Entity module that the EntityMetaData module uses (its compose and the levels report, its tests and dev
 * tools): not part of the module's public API.
 */

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Serialization/CustomVersion.h"
#include "UObject/NameTypes.h"

class FArchive;
enum class EOverriddenPropertyOperation : uint8;
struct FEntityMetaDataSavedComponentLevelMap;
struct FEntityMetaDataSavedRecord;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Record
{

struct FComponentLevel;

/**
 * Reads InLevelRecord.ComponentsDelta: which components this level adds, modifies or removes, with each one's Header and Payload bytes.
 *
 * Results:
 *   - OutComponents: the inherited names with empty entries, merged with this level's entries. An entry with an operation holds InLevelRecord's
 *     bytes; they hold no class (the compose resolves it later, from the component's export in InLevelRecord's package).
 *   - OutOperations: InLevelRecord's operation per name (Add, Modified, Remove); names without an operation are not listed.
 *   - Returns false when the bytes cannot be read (OutComponents then holds the inherited names only, OutError the reason when given); true
 *     for an empty ComponentsDelta.
 *
 * Why InInheritedComponentNames:
 *   - the bytes are the engine's map delta over the names of the components the level inherited (BuildEntityRecord);
 *   - a map delta does not hold that base map, only what changed per name: Add applies whatever the base holds; Modified and Remove are kept
 *     only when the base holds the name;
 *   - so the read rebuilds the base from InInheritedComponentNames, the components the entity inherits now (ComposeEntityRecordLevel passes
 *     those of the inherited composed record);
 *   - a component the parent levels no longer have loses its Modified or Remove, as loading drops the overrides of a component the archetype
 *     no longer has.
 *
 * Edge cases:
 *   - a superset of names (InLevelRecord.NameTable, for example) keeps every Modified and Remove whose name is in the superset.
 *
 * Example: prefab P_Truck's template root has components Body and Headlight; Truck_1, an instance of P_Truck, modifies Body, removes
 * Headlight and adds Siren.
 *   - InInheritedComponentNames = [Body, Headlight]: Body Modified, Headlight Remove, Siren Add.
 *   - P_Truck has since deleted Headlight, so InInheritedComponentNames = [Body]: Body Modified, Siren Add; Headlight's Remove is dropped
 *     (the base no longer holds Headlight).
 */
ENTITY_API bool DecodeComponentsDelta(const FEntityMetaDataSavedRecord& InLevelRecord, TConstArrayView<FName> InInheritedComponentNames, FEntityMetaDataSavedComponentLevelMap& OutComponents, TMap<FName, EOverriddenPropertyOperation>& OutOperations, FString* OutError = nullptr);

/**
 * The versions header leading the bytes EncodeStructDelta writes. It holds:
 *   - the format byte;
 *   - the writing engine's package file and licensee versions;
 *   - the custom versions the body used.
 *
 * Why: DecodeStructDelta reads the body with these versions. It refuses bytes an older engine cannot read (written by a newer engine, or
 * with an unknown custom version).
 */
struct FStructDeltaHeader
{
	uint8 Format = 0;
	int32 FileVersionUE4 = 0;
	int32 FileVersionUE5 = 0;
	int32 LicenseeVersion = 0;
	FCustomVersionContainer CustomVersions;
};

/**
 * Writes InOutHeader to InOutArchive, or reads it when the archive is loading (the same bytes either way).
 *
 * Reading stops, with the archive in error, at a format other than StructDeltaFormat (InOutHeader.Format then holds the one read) or at a
 * custom versions' count the bytes left cannot hold: corrupt bytes fail cleanly instead of sizing an array.
 */
ENTITY_API void SerializeStructDeltaHeader(FArchive& InOutArchive, FStructDeltaHeader& InOutHeader);

} // namespace UE::EntityMetaData::Record

#endif // WITH_EDITORONLY_DATA
