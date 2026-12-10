// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Value helpers shared by the Record files, the record builder (write), the record half of compose and the record loading rules
 * (Record::Private).
 */

#pragma once

#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "Misc/TVariant.h"
#include "UObject/OverriddenPropertySet.h"

class FArrayProperty;
class FProperty;
class UObject;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData
{

namespace Record::Private
{

/**
 * InParentHeader and InParentPayload, a level of another class, converted into InComponentClass's types by field name: the values a component
 * of InComponentClass starts from when loading makes a component of a subclass its archetype. The subobjects stay the parent's (a subclass
 * has every field of its class); the paths of fields only the subclass has hold nothing in InComponentClass's types.
 */
bool ConvertComponentLevelToClass(const UClass& InComponentClass, const FEntityMetaDataComponentHeader* InParentHeader, const FInstancedStruct& InParentPayload, FComponentLevel& OutComponentLevel);

/** A node saying the property's value was set at this level: SubObjectsShadowing only tracks subobjects, not values. */
bool HasValueOperation(const FOverriddenPropertyNode* InNode);

void SetReplaced(const FOverriddenPropertyNodeID& InID, FOverriddenPropertySet& OutSet, FOverriddenPropertyNode& InOutParent);

EOverriddenPropertyOperation GetSubObjectOperation(const FOverriddenPropertySet& InOverrides, const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

/**
 * Records operations in a component level's header override set (FComponentLevel::HeaderOverrides), hiding its nodes: each operation
 * marks the root Modified, as the override system does for the parents of an overridden property, and an entry's operation goes on its
 * key in the node of the header's subobject map (FEntityMetaDataSavedComponentHeader::SubObjects), which is made Modified on first use.
 *
 * Example: AddSubObject("Tan") on an empty set gives root Modified, SubObjects Modified, key "Tan" Add.
 */
class FHeaderOperations
{
public:
	explicit FHeaderOperations(FOverriddenPropertySet& InOutHeaderOverrides);

	/** The level holds the header entry at InSubObjectPropertyPath (Add): it lists the object there, or holds values for it. */
	void AddSubObject(const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

	/** The level lacks the parent level's header entry at InSubObjectPropertyPath (Remove). */
	void RemoveSubObject(const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

	/** The level holds the header field InFieldName whole (Replace), whatever the parent level's value; its sub-operations are dropped. */
	void ReplaceField(FName InFieldName);

private:
	/** Records InOperation on the header entry of InSubObjectPropertyPath, replacing the one it had. */
	void SetSubObjectOperation(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, EOverriddenPropertyOperation InOperation);

	FOverriddenPropertySet& HeaderOverrides;
};

/** Makes InOutParent Modified when it has no operation yet, as the override system does for the parents of an overridden property. */
void MarkModified(FOverriddenPropertyNode& InOutParent);

FOverriddenPropertyNode& FindOrAddChild(const FOverriddenPropertyNodeID& InID, FOverriddenPropertyNode& InOutParent, FOverriddenPropertySet& OutSet);

/**
 * Writes InSourceObject's property InSourceProperty into InGeneratedField (same name and type: MakeField duplicates it) of the generated
 * value at InOutGeneratedValue. bInSavedObject: see GetCapturedAssetPath. A soft object reference (a Verse asset's AssetForEditor) stays
 * one, written as an index into the record's asset paths (FRecordTables), held by the package's soft object path table. No generated
 * struct holds a hard reference (MakeField).
 */
void CopyFieldValue(const UObject& InSourceObject, const FProperty& InSourceProperty, const FProperty& InGeneratedField, bool bInSavedObject, void* InOutGeneratedValue);

/** The objects of an array of subobjects, in order (null for a null element). */
TArray<const UObject*> GetArrayElements(const UObject& InObject, const FArrayProperty& InArray);

/**
 * Whether InElement (of a subobject array of InOwner) is a subobject, and so has a value and a path: an object under InOwner's component,
 * whatever its outer is under that component.
 *
 * Why the component, not InOwner: loading instances every element under the instancing root, the component (FObjectInstancingGraph, the
 * IsIn test on the source root), not only the elements whose outer is the array's owner.
 *
 * InOwner's component: the first component in InOwner's outer chain, InOwner included. With none (InOwner a class-defaults object of a class
 * that is not a component, or one of its default subobjects), the outermost object under the package: loading's instancing root when a new
 * object starts from that class default object.
 *
 * Example: P_Truck's Body class default nests Layers := array{ LayerTan{} } in its material wrapper Tan := material_tan{ ... }. Verse gives
 * LayerTan_0 the class default object as outer, not TanWrapper_0, and instancing keeps that shape in P_Truck: LayerTan_0's outer is Body.
 * LayerTan_0 is a subobject (it is under Body), listed by its name, with the entry "Tan.Layers[LayerTan_0]".
 */
bool IsElementSubObject(const UObject& InOwner, const UObject* InElement);

/**
 * The name an element is listed under: its object name for a subobject (IsElementSubObject); None for null or another object (not under the
 * owner's component), which has no value nor header entry (a record never holds its path in a name, since a header patch can rename it).
 */
FName GetElementListName(const UObject& InOwner, const UObject* InElement);

/** The archetype an object of a converted payload starts from (ConvertPayload): its loading pair in the parent level, or a class-defaults object. */
struct FPayloadArchetype
{
	/** No archetype: the values keep their struct defaults (an owner without an archetype, or a subobject whose class is unknown). */
	struct FNone
	{
	};

	/** The object of the parent level loading pairs it with. */
	struct FParentLevel
	{
		/** The object's subobject property path in the parent payload (None: the component itself). */
		FEntityMetaDataRecordPath Path;
		/** The parent payload's value at Path, and its struct; both null when it has no field there (the fields keep their defaults). */
		const UScriptStruct* Type = nullptr;
		const void* Value = nullptr;
	};

	/** An object of the class defaults: a class default object, or one of its default subobjects. */
	struct FClassDefaults
	{
		const UObject* Object = nullptr;
	};

	/** Where the archetype's values come from: nowhere, the parent level, or the class defaults. */
	TVariant<FNone, FParentLevel, FClassDefaults> Source;
};

/**
 * The subobject name chain key of the names InSubObjectNameChain: each name after a '/', outer first ("/TanWrapper_0/DirtTexture_0"); empty
 * for no name (the component itself).
 *
 * Why: a subobject is one object per outer and name, so its outer chain under the component, as one string, says which object it is. Loading
 * pairs a subobject with its archetype the same way: its outer's archetype first, then the object of its name under it
 * (FindArchetypeFromRequiredInfoImpl).
 *
 * The key is never saved: it is built from FEntityMetaDataSavedComponentSubObjectEntry::SubObjectNameChain whenever it is needed.
 */
FString MakeSubObjectNameChainKey(TConstArrayView<FName> InSubObjectNameChain);

/**
 * The subobject name chain key of InEntry's subobject (MakeSubObjectNameChainKey of its SubObjectNameChain).
 *
 * Edge case: an entry with an empty SubObjectNameChain (no component in its subobject's outer chain) gets the key of its SubObjectName
 * alone, "/" + SubObjectName.
 *
 * Example: P_Truck's Body class default nests Tan := material_tan{ Dirt := texture_dirt{} }. Verse gives DirtTexture_0 the class default
 * object as outer, not TanWrapper_0, and instancing keeps that shape: the entry "Tan.Dirt" of P_Truck's Body has SubObjectNameChain
 * [DirtTexture_0] and the key "/DirtTexture_0". Created in the details panel, DirtTexture_0 would have TanWrapper_0 as outer: the key would
 * be "/TanWrapper_0/DirtTexture_0".
 */
FString MakeSubObjectNameChainKey(const FEntityMetaDataSavedComponentSubObjectEntry& InEntry);

/**
 * The subobject property path of each subobject of InHeader, by subobject name chain key (MakeSubObjectNameChainKey): the parent level's
 * index for the archetype search (FindPayloadArchetype).
 *
 * Edge case: two paths naming one subobject (the same key) give the path processed last: shorter paths first, paths of equal length in
 * lexical order, so the result does not depend on the map's order.
 */
TMap<FString, FEntityMetaDataRecordPath> IndexBySubObjectNameChainKeys(const FEntityMetaDataComponentHeader& InHeader);

/**
 * The value of the subobject at InSubObjectPropertyPath in a payload of InType at InMemory, and its type; null when the payload has no such
 * field.
 */
const void* FindValueAtPath(const UScriptStruct& InType, const void* InMemory, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const UScriptStruct*& OutType);

/** The context of one ConvertPayload. */
struct FConvertContext
{
	const UClass& ComponentClass;
	const FEntityMetaDataComponentHeader& ParentHeader;
	const UScriptStruct* ParentType;
	const void* ParentMemory;
	const FEntityMetaDataComponentHeader& Header;
	/** The parent level's subobject property paths by subobject name chain key (IndexBySubObjectNameChainKeys). */
	TMap<FString, FEntityMetaDataRecordPath> ParentPropertyPathsBySubObjectNameChainKey;
	TArray<FEntityMetaDataRecordPath>* OutNewSubObjects;
	/**
	 * The archetype found so far for each subobject of this level, by subobject name chain key, and the component's under the empty key:
	 * where FindPayloadArchetype starts the archetype search of a subobject, from the archetype of its real outer. Filled owners first, by the
	 * caller for the component and by FindPayloadArchetype for each subobject.
	 */
	TMap<FString, FPayloadArchetype> ArchetypesBySubObjectNameChainKey;
};

/**
 * Where the subobject InEntry (this level's subobject at InSubObjectPropertyPath) starts from on load: its archetype, whose values this
 * level's delta applies to. Called owners first (ConvertObjectValues), with InOwnerArchetype the archetype found for its owner (the
 * subobject holding the field).
 *
 * Why by the real outer chain and the name: loading pairs a subobject with the subobject of the same name under its outer's archetype
 * (FindArchetypeFromRequiredInfoImpl, RecordLoadingRules::PairsWithArchetype), not with the subobject of the same field, and not under the
 * subobject holding the field when that one is not its outer.
 *
 * Steps:
 *   1. The real outer: InEntry's SubObjectNameChain without its last name.
 *   2. The archetype of the nearest outer found in InOutContext.ArchetypesBySubObjectNameChainKey: the real outer itself when it was paired
 *      before (the usual case: owners first), else one of its outers, at least the component.
 *   3. From there, the archetype of InEntry, below.
 *   4. The result goes to InOutContext.ArchetypesBySubObjectNameChainKey under InEntry's key, for the subobjects under it.
 *
 * Results, the first that applies:
 *   1. That outer's archetype is in the parent level (or is the parent level's component): the parent level's subobject of the same
 *      subobject name chain key (MakeSubObjectNameChainKey).
 *   2. That outer's archetype is a class-defaults object: the object found under it name by name along the rest of the chain
 *      (FindObjectWithOuter), when it pairs with InEntry.
 *   3. No match: the subobject is new at this level and starts from InClass's class default object. InSubObjectPropertyPath goes to
 *      InOutContext.OutNewSubObjects, for the decode's check of default subobjects (CheckNewSubObjectDefaults), whether its owner's archetype
 *      is in the parent level or is a class-defaults object (an owner new at this level too: a new subobject under a new subobject).
 *
 * Examples, with a prefab P_Truck whose mesh component Body holds TanWrapper_0 in its field Tan, and Truck_1, an instance of P_Truck:
 *   - Truck_1's Tan holds TanWrapper_0: case 1, P_Truck's TanWrapper_0 (still found if P_Truck moved it to another field).
 *   - Truck_1 put a new RedWrapper_0 in Tan: no subobject of that name in P_Truck, case 3: material_red's class default object; "Tan" is a
 *     new subobject.
 *   - Truck_1 added a component Siren: Siren's archetype is its class default object, so Siren's TanWrapper_0 is case 2.
 *   - Body's class default nests Tan := material_tan{ Dirt := texture_dirt{} }, so DirtTexture_0's outer is Body, not TanWrapper_0 (chain
 *     [DirtTexture_0]): case 1 with Body as the outer, P_Truck's subobject of key "/DirtTexture_0". If P_Truck later replaces it by a new
 *     DirtTexture_0 created inside TanWrapper_0 (key "/TanWrapper_0/DirtTexture_0"), Truck_1's old flat DirtTexture_0 finds no subobject of
 *     its key: case 3, as loading gives it its class default object.
 *
 * Edge cases:
 *   - InSubObjectPropertyPath is the field path ("Tan.Dirt"); InEntry.SubObjectNameChain is the subobject names ([TanWrapper_0,
 *     DirtTexture_0]): not the same thing.
 *   - an outer that is not yet paired when InEntry is (it is held at a deeper path, or by no field) is taken as paired by name with the
 *     parent level's subobject of its key, or found by name under the class-defaults object of the nearest paired outer.
 *   - an empty InSubObjectPropertyPath is a caller error (ensure): no archetype.
 */
FPayloadArchetype FindPayloadArchetype(const FPayloadArchetype& InOwnerArchetype, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const FEntityMetaDataSavedComponentSubObjectEntry& InEntry, const UClass& InClass, FConvertContext& InOutContext);

} // namespace Record::Private

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
