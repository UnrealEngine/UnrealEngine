// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class FPackageStructuredMetadataContext;
class FProperty;
class UClass;
class UObject;
class UScriptStruct;
struct FTopLevelAssetPath;

namespace verse
{
class component;
class entity;
}

#if WITH_EDITORONLY_DATA

/**
 * Writing an entity's override record (FEntityMetaDataSavedRecord): what one inheritance level of an entity overrode, relative to its
 * archetype. Generic on purpose, in three parts, each owned by what knows it:
 *   - the override system decides what was overridden;
 *   - a small rule owned by each component type decides which properties matter to metadata at all (RegisterComponentRecordRules,
 *     EntityMetaDataRecordRules.h);
 *   - the engine's own delta serialization writes the record, over generated struct types (EntityMetaDataGeneratedStructs.h,
 *     EntityMetaDataComponentLevel.h).
 */
namespace UE::EntityMetaData::Write
{

/**
 * Adds InEntity's entity metadata to InOutSaveContext.
 *
 * Results:
 *   - its override record for this inheritance level (FEntityMetaDataSavedRecord, built by Write::BuildEntityRecord), when the level has
 *     anything to say;
 *   - the package marker (FEntityMetaDataPackageMarker), when InEntity is one of the package's outermost entities.
 *
 * When: on every save of an entity (entity::GetPackageStructuredMetadata). The save in progress (InOutSaveContext's save queries) answers
 * which objects the package saves (RecordLoadingRules::IsSaved) and which names it holds (the record's tables, FRecordTables).
 *
 * Why one call for both:
 *   - a package saved with entity metadata on always carries a marker, even when none of its entities writes a record;
 *   - the marker is what tells "inherits everything" from "saved with metadata off";
 *   - keeping both here keeps that rule in one place.
 *
 * Example, with a prefab P_Truck and Truck_1, an instance of P_Truck placed in a map M that changes nothing on Truck_1:
 *   - Truck_1 adds no record (it inherits everything);
 *   - Truck_1 adds the marker (it is map M's outermost entity);
 *   - so readers read Truck_1 as inheriting everything from P_Truck.
 */
ENTITY_API void ContributeEntityMetaData(const verse::entity& InEntity, FPackageStructuredMetadataContext& InOutSaveContext);

} // namespace UE::EntityMetaData::Write

#endif // WITH_EDITORONLY_DATA
