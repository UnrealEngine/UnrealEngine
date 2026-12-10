// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/OverriddenPropertySet.h"

class UClass;

#if WITH_EDITORONLY_DATA

/**
 * Values of the generated structs (EntityMetaDataGeneratedStructs.h): one component at one inheritance level.
 *
 * The life of one component level:
 *   - captured from the live component (CaptureComponentLevel);
 *   - saved as the engine's own delta over the parent level (EncodeComponentLevel);
 *   - decoded back from those bytes over the parent level (DecodeComponentLevel): what loading the package would do to the component.
 *
 * A level is a header (FEntityMetaDataComponentHeader: which subobject, of which class, is at each subobject property path) and a payload (the
 * recorded values at every depth), each with the operations the level made on it, mirrored from the override sets of the component and its
 * subobjects.
 *
 * Saving writes the header over the parent's header, then the payload over the parent's payload converted into this level's payload struct;
 * resolving reads them back the same way.
 */
namespace UE::EntityMetaData::Record
{

/**
 * One component's value at one inheritance level, with every farther level folded in, plus this level's own operations on it
 * (HeaderOverrides, PayloadOverrides): what the writer saves (EncodeComponentLevel) and what compose reads back (DecodeComponentLevel).
 *
 * Where the value comes from: the decode reads the level's bytes over the parent level's value, which holds every farther level; the
 * capture mirrors the live component, which holds what every farther level gave it.
 *
 * Example: a prefab P_Truck whose template has a mesh component Body with sort priority 0 and cast shadow on, and Truck_1, an instance of
 * P_Truck placed in a map M that sets Body's sort priority to 7. Truck_1's level of Body holds sort priority 7 and cast shadow on (P_Truck's
 * value folded in); its PayloadOverrides hold an operation on the sort priority only (Truck_1's own change).
 *
 * Why the override sets are here, not in the store: the folded component keeps only its header and payload
 * (FEntityMetaDataComposedComponent); the operations are needed only while a level is written or read.
 *
 * 3 examples, with a prefab P_Truck whose template has a mesh component Body, and Truck_1, an instance of P_Truck placed in a map M:
 *
 * Example 1 - saving map M: Truck_1's Body is captured live (CaptureComponentLevel) and saved over P_Truck's Body, also captured live (so
 *   Truck_1's level holds only what Truck_1 changed).
 *
 * Example 2 - composing Truck_1: Truck_1's Body is read from map M's bytes over P_Truck's composed Body (DecodeComponentLevel).
 *
 * Example 3 - a component Siren that map M added to Truck_1: Siren is saved and read over the defaults level of Siren's class
 *   (GetDefaultsLevel), since P_Truck has no Siren to inherit from.
 *
 * Temporary: made when a level is captured (save), read (compose) or as a class's defaults level; never saved, never in a store. The
 * override sets have no owner: they only describe the values next to them.
 */
struct FComponentLevel
{
	/**
	 * Which subobject, of which class, is at each subobject property path: decides the payload struct.
	 *
	 * Edge case: unset for a level that was neither captured nor read (a default-constructed one, or one whose capture or read failed).
	 */
	TOptional<FEntityMetaDataComponentHeader> Header;

	/** The recorded values: an instance of the generated payload struct (GetPayloadStruct) of the component's class and Header. */
	FInstancedStruct Payload;

	/**
	 * This level's operations on Header. The header has no source object (it describes the component's subobjects, which decide the
	 * payload struct), so its operations are derived:
	 *   - by the capture (CaptureComponentLevel), from the override sets of the component and its subobjects: Add on the SubObjects entry of
	 *     every subobject this level is responsible for (its field set at this level, an array element this level created, an object under
	 *     one set at this level, an owner saved whole, or values at this level, its own or below it); Replace on UnrecordedSavedValues when
	 *     this level saved values the record does not record; Replace on the root when the component is saved whole;
	 *   - by the encode (EncodeComponentLevel), against the parent level: Remove on every parent entry this level's header lacks;
	 *   - or read from the level's bytes (DecodeComponentLevel).
	 * An entry without an operation is in Header for the payload's layout only: it is inherited, not written.
	 *
	 * Example: a prefab P_Truck whose mesh component Body holds a material wrapper TanWrapper_0 in its slot field Tan, and Truck_1, an
	 * instance of P_Truck that puts a new wrapper RedWrapper_0 in Tan: Truck_1's level of Body has the entry "Tan" with Add (the field is
	 * set at Truck_1's level). A level that only changed Body's sort priority has "Tan" with no operation (inherited from P_Truck).
	 *
	 * No owner.
	 */
	FOverriddenPropertySet HeaderOverrides;

	/** This level's operations on Payload, as HeaderOverrides. */
	FOverriddenPropertySet PayloadOverrides;

	/**
	 * The subobject property paths whose subobject starts from its class's defaults at this level, having no archetype in the parent level
	 * (ConvertPayload). Filled by DecodeComponentLevel.
	 */
	TArray<FEntityMetaDataRecordPath> NewSubObjects;

	/**
	 * Whether loading builds part of this component in a way the level does not represent (see
	 * FEntityMetaDataSavedRecord::bNotRepresentable): captured from a component (an element its package does not save,
	 * RecordLoadingRules::IsElementDefaultConstructedOnLoad), or found by DecodeComponentLevel (a subobject starting from its class
	 * defaults whose class default subobjects the level lacks).
	 */
	bool bNotRepresentable = false;
};

/**
 * The level of InComponentClass's default object, with no operation: the parent of a component added at a level (FComponentLevel, Example
 * 3). GetDefaultsLevel keeps one per class.
 */
ENTITY_API bool MakeDefaultsLevel(const UClass& InComponentClass, FComponentLevel& OutComponentLevel);

/**
 * InParentPayload, the payload of the parent level whose subobjects InParentHeader names, converted into the payload struct of the
 * subobjects InHeader names.
 *
 * Why: the payload struct depends on the header, and a level is saved and read over its parent converted into its own type, as loading
 * starts this level's subobjects from their archetypes.
 *
 * How:
 *   - each field of the same name and type is copied;
 *   - each subobject continues the parent level's subobject that loading pairs it with (RecordLoadingRules::PairsWithArchetype: the
 *     subobject of its name under its outer's archetype, of its class or a subclass), at whatever path that one is;
 *   - a subobject with no such archetype starts from the class defaults (its class default object's subobjects below it, by name), and
 *     its path is listed in OutNewSubObjects.
 *
 * Example: a prefab P_Truck whose mesh component Body has a material slot field Tan holding a material wrapper TanWrapper_0, and Truck_1,
 * an instance of P_Truck that puts a new wrapper RedWrapper_0 in Tan: RedWrapper_0 starts from its class defaults, and OutNewSubObjects
 * gets "Tan" (P_Truck's Body has no subobject named RedWrapper_0 to be its archetype).
 *
 * Edge cases: a null InParentHeader names no subobject; a null InHeader fails.
 */
ENTITY_API bool ConvertPayload(const UClass& InComponentClass, const FEntityMetaDataComponentHeader* InParentHeader, const FInstancedStruct& InParentPayload, const FEntityMetaDataComponentHeader* InHeader, FInstancedStruct& OutPayload, TArray<FEntityMetaDataRecordPath>* OutNewSubObjects = nullptr);

/**
 * MakeDefaultsLevel of InComponentClass, made once and kept until the generated structs are invalidated or are no longer the class's
 * current ones. Null when the class has no generated structs. Game thread only.
 */
ENTITY_API const FComponentLevel* GetDefaultsLevel(const UClass& InComponentClass);

/**
 * Copies InFrom and all its sub nodes into OutToSet, as the sub node InToID of OutToParent: an exact copy of the operations and node IDs,
 * nothing inferred. OutToParent may be any node of OutToSet. Returns the new node.
 *
 * Edge case: a sub node identified by an object (an element of an array of instanced subobjects) is copied as is, even into a set without
 * an owner, which then names an object it does not own. The capture never copies one: a generated field holds no object reference
 * (HoldsObjectReference), so the property its operations come from has no node identified by an object.
 */
ENTITY_API FOverriddenPropertyNode* CopyOperationTree(const FOverriddenPropertyNode& InFrom, const FOverriddenPropertyNodeID& InToID, FOverriddenPropertySet& OutToSet, FOverriddenPropertyNode& OutToParent);

} // namespace UE::EntityMetaData::Record

#endif // WITH_EDITORONLY_DATA
