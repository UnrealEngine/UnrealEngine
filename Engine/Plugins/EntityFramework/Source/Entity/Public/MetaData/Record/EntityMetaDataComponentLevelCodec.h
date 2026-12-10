// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Record/EntityMetaDataRecordFormat.h"
#include "UObject/NameTypes.h"

class UClass;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Record
{

/**
 * Which class the inherited subobjects of a component read with at one level, where the level's package saved a subobject at their path.
 * It exists because loading treats the two kinds of level differently: a derived prefab is rebuilt from its parent prefab when it is
 * compiled (it takes the parent's current classes), while an instance in a map keeps the class its package saved.
 *
 * Why: the choice matches loading (KEB_InstanceSubObjectKeepsSavedClass), which creates each object a package saves with the class its
 * export table names. On an instance, that object stays the field's object after the archetype's object of the same name changed class. A
 * prefab level is instanced again from its archetypes when the prefab is compiled, so it follows the parent level.
 *
 * Example: a prefab P_Truck whose mesh component Body holds a material wrapper TanWrapper_0 of class material_tan, Truck_1, an instance of
 * P_Truck placed in a map M, and a prefab P_TruckLite deriving from P_Truck. Map M is saved, then P_Truck's TanWrapper_0 becomes
 * material_tan_v2:
 *   - Truck_1's level (KeepExportClass): TanWrapper_0 reads as material_tan (map M's export class, which loading creates the object with);
 *   - P_TruckLite's level (FromParentLevel): TanWrapper_0 reads as material_tan_v2 (P_TruckLite is instanced again from P_Truck).
 *
 * KeepExportClass applies only when all of these hold (RecordLoadingRules::GetInheritedSubObjectClasses):
 *   - an instance level, not a prefab level;
 *   - the level's package exports the component;
 *   - no instance-only class redirect removes the class the level saved the component with;
 *   - that saved class, after class redirects, is the class the component resolves to (else loading drops the saved component and its
 *     objects: DecideComponentClassConflict).
 */
enum class EInheritedSubObjectClasses : uint8
{
	/** The class the parent level gives the object of that name. */
	FromParentLevel,

	/** The class the level's package saved the subobject with, where it differs (RecordLoadingRules::KeepsExportSubObjectClass). */
	KeepExportClass,
};

/**
 * Writes InOutComponentLevel as its delta over InParentComponentLevel, a level of the same component class, into OutSaved.
 *
 * Results:
 *   - OutSaved.Header: the header bytes;
 *   - OutSaved.Payload: the payload bytes, a delta over InParentComponentLevel's payload converted into InOutComponentLevel's payload struct;
 *   - InOutComponentLevel gets the header operations the encode derives against InParentComponentLevel (SetHeaderEntryOperations);
 *   - a header entry that only holds values (bValuesOnly) at a path InParentComponentLevel lacks loses that flag: the level holds that subobject
 *     itself;
 *   - InOutTables, the record's (FRecordTables), gets every new name and asset path: the bytes hold them as indices into it;
 *   - false, with the reason in OutError when given, when the level cannot be written. Logs nothing: the caller knows the component and
 *     logs it.
 */
ENTITY_API bool EncodeComponentLevel(const UClass& InComponentClass, const FComponentLevel& InParentComponentLevel, FComponentLevel& InOutComponentLevel, FRecordTables& InOutTables, FEntityMetaDataSavedComponentLevel& OutSaved, FString* OutError = nullptr);

/**
 * Reads a level saved by EncodeComponentLevel over InParentComponentLevel into OutDecodedComponentLevel: values as loading would make them, and this level's
 * own operations.
 *
 * Inputs:
 *   - InHeaderBytes, InPayloadBytes: the level's saved bytes (FEntityMetaDataSavedComponentLevel);
 *   - InExportClasses: the classes the level's package saved. The class of each own header entry is the class of the subobject its package
 *     saves below the component saved as InComponentName, at FEntityMetaDataSavedComponentSubObjectEntry::SubObjectNameChain;
 *   - InInheritedClasses: KeepExportClass gives the inherited subobjects the classes the level's package saved them with, before the payload
 *     struct is chosen (see EInheritedSubObjectClasses);
 *   - InTables: the record's, which the level was saved with.
 *
 * Steps (three passes, because the payload's struct depends on the header):
 *   1. The header: which subobject, of which class, is at each subobject property path.
 *   2. The payload: the parent level's values with this level's delta applied.
 *   3. What loading does beyond reading the saved values.
 *
 * As loading does:
 *   - header paths are read under the current property names (RedirectSubObjectPropertyPaths);
 *   - values the level saved for a subobject it no longer resolves to (an entry with bValuesOnly naming another subobject than the
 *     resolved one) are dropped, as loading drops an orphaned subobject's values (RecordLoadingRules::KeepsValuesSavedFor);
 *   - inherited elements the level's array no longer lists are left out (RecordLoadingRules::IsElementInstanced);
 *   - paths naming one subobject share the value of the path the level holds it at (RecordLoadingRules::ChooseObjectValuePath);
 *   - a material wrapper with no asset path gets its class's MaterialPath, as its PostLoad gives it
 *     (RecordLoadingRules::ApplyMaterialPathFallback).
 *
 * The read fails when:
 *   - an own entry's subobject has no export;
 *   - InExportClasses is empty (a level of no package: one built in memory over class defaults) and the level holds entries of its own;
 *   - the bytes are unreadable, or the parent level's values cannot be converted (a class is missing).
 * It then returns false with the reason in OutError when given, and logs nothing: the caller knows the component and logs it.
 */
ENTITY_API bool DecodeComponentLevel(const UClass& InComponentClass, TConstArrayView<uint8> InHeaderBytes, TConstArrayView<uint8> InPayloadBytes, const FComponentLevel& InParentComponentLevel, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, EInheritedSubObjectClasses InInheritedClasses, const FRecordTables& InTables, FComponentLevel& OutDecodedComponentLevel, FString* OutError = nullptr);

/**
 * DecodeComponentLevel over a parent given as its header and payload values, all that decoding reads of a parent.
 *
 * Why: compose folds over the inherited composed component, which keeps only its header and payload (FEntityMetaDataComposedComponent).
 *
 * Edge case: fails for a null InParentHeader.
 */
ENTITY_API bool DecodeComponentLevel(const UClass& InComponentClass, TConstArrayView<uint8> InHeaderBytes, TConstArrayView<uint8> InPayloadBytes, const FEntityMetaDataComponentHeader* InParentHeader, const FInstancedStruct& InParentPayload, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, EInheritedSubObjectClasses InInheritedClasses, const FRecordTables& InTables, FComponentLevel& OutDecodedComponentLevel, FString* OutError = nullptr);

/**
 * Gives each subobject InOutHeader names the class the level's package saved it with, where the level keeps it
 * (RecordLoadingRules::KeepsExportSubObjectClass).
 *
 * How: the saved class is found in InExportClasses, below the component saved as InComponentName, at the entry's SubObjectNameChain (see
 * EInheritedSubObjectClasses for an example).
 *
 * Edge cases:
 *   - values are not converted (see ConvertPayload);
 *   - a saved class that is not in memory, after class redirects, whose package is not on disk (renamed without a redirect, or deleted from
 *     the code) or that a redirect removes, keeps the class the header names: loading cannot create the subobject with the saved class, and
 *     the field gets the subobject instancing gives it from the owner's archetype, with that class's values (measured:
 *     Parity.SubObjectClassRename, variant NoClassRedirect; RecordLoadingRules::KeepsExportSubObjectClass). A Verse class is in memory
 *     whenever it exists, and its package is never on disk (pinned by Generated.Values.SavedSubObjectClassNotLoaded);
 *   - a saved class that is not in memory whose package is on disk (a Blueprint class not loaded yet): loading would load it and create the
 *     subobject with it, which the metadata cannot read without loading it. The entry keeps the class the header names and
 *     bOutNotRepresentable is set: the caller does not represent the level. Whether the package is on disk is told as for a component's
 *     class (RecordLoadingRules::IsComponentDroppedOnLoad).
 *
 * @param bOutNotRepresentable Set when a saved class is not in memory but its package is on disk; false otherwise.
 * @return Whether an entry changed.
 */
ENTITY_API bool ApplyExportSubObjectClasses(const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, FEntityMetaDataComponentHeader& InOutHeader, bool& bOutNotRepresentable);

/**
 * Whether ApplyExportSubObjectClasses would change a class of InHeader (left unchanged), or would report the level not representable: a
 * subobject the level's package saves keeps a class other than the one InHeader names at its path (RecordLoadingRules::KeepsExportSubObjectClass),
 * or was saved with a class not in memory whose package is on disk.
 */
ENTITY_API bool KeepsAnyExportSubObjectClass(const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName);

} // namespace UE::EntityMetaData::Record

#endif // WITH_EDITORONLY_DATA
