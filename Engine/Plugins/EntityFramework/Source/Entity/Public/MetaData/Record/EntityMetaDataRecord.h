// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "MetaData/EntityMetaDataIssue.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"

#include "EntityMetaDataRecord.generated.h"

/*
 * Editor-only data: records are written when the editor saves an entity package (into its package structured metadata) and read by the
 * editor's entity metadata (the EntityMetaData module); a cooked game does neither.
 */
#if WITH_EDITORONLY_DATA

class FPackageStructuredMetadataContext;
class FProperty;
class UClass;
class UScriptStruct;

namespace verse
{
class component;
class entity;
}

/*
 * The shape of an entity metadata record: what one inheritance level of an entity says, its components stored as deltas of generated
 * struct types (EntityMetaDataGeneratedStructs.h, EntityMetaDataComponentLevel.h), written and read by the engine's delta serialization.
 *
 * The running example of this file's comments (each example still introduces the names it uses):
 *   - a prefab P_Truck, whose root entity has two components: a mesh component Body, whose material slot field Tan holds a material
 *     wrapper TanWrapper_0 of class material_tan, and a light component Headlight;
 *   - a map M, which places Truck_1, an instance of P_Truck, turns off CastShadow on Truck_1's Body, and deletes Truck_1's Headlight.
 *
 * Truck_1 has three inheritance levels: the class defaults; P_Truck's level, saved in P_Truck's package; and Truck_1's own level, saved in
 * map M's package (or in Truck_1's own package when the map saves one file per entity).
 */

/**
 * Bytes saved as one block.
 *
 * Why: tagged serialization handles a TArray<uint8> property one element at a time through the generic property code (with a debug-data
 * scope per element in editor builds), which made reading records' blobs dominate the scan and the compose. A struct with a native
 * serializer is handed the archive instead, and TArray<uint8> serializes its elements in one call. The engine stores raw bytes the same way
 * (FFontFaceData, FRemoteObjectBytes, the per-instance data of instanced static mesh components through BulkSerialize).
 *
 * The bytes themselves are tagged data, written and read by the engine (EncodeStructDelta, DecodeStructDelta).
 */
USTRUCT()
struct FEntityMetaDataBytes
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<uint8> Bytes;

	/**
	 * Writes or reads the bytes as TArray<uint8> does: the count (int32), then the bytes.
	 *
	 * Why the count is read by hand: TArray's serialization sizes the array from the count before reading the bytes, and limits the count only
	 * on network archives. A count corrupted in an otherwise readable package would allocate up to 2 GB before the read fails. A negative
	 * count, or one larger than the bytes left in an archive that knows its size, sets the archive in error and leaves the bytes empty.
	 */
	bool Serialize(FArchive& InOutAr)
	{
		if (!InOutAr.IsLoading())
		{
			InOutAr << Bytes;
			return true;
		}
		int32 Count = 0;
		InOutAr << Count;
		const int64 TotalSize = InOutAr.TotalSize();
		const int64 Position = InOutAr.Tell();
		if (InOutAr.IsError() || Count < 0 || (TotalSize >= 0 && Position >= 0 && int64(Count) > TotalSize - Position))
		{
			InOutAr.SetError();
			Bytes.Reset();
			return true;
		}
		Bytes.SetNumUninitialized(Count);
		if (Count > 0)
		{
			InOutAr.Serialize(Bytes.GetData(), Count);
		}
		return true;
	}

	bool operator==(const FEntityMetaDataBytes& Other) const
	{
		return Bytes == Other.Bytes;
	}

	FEntityMetaDataBytes& operator=(const TArray<uint8>& InBytes)
	{
		Bytes = InBytes;
		return *this;
	}

	bool IsEmpty() const
	{
		return Bytes.IsEmpty();
	}

	int32 Num() const
	{
		return Bytes.Num();
	}

	void Reset()
	{
		Bytes.Reset();
	}

	operator TConstArrayView<uint8>() const
	{
		return Bytes;
	}
};

template<>
struct TStructOpsTypeTraits<FEntityMetaDataBytes> : public TStructOpsTypeTraitsBase2<FEntityMetaDataBytes>
{
	enum
	{
		WithSerializer = true,
		WithIdenticalViaEquality = true,
	};
};

/**
 * One subobject of a component at one level (an entry of FEntityMetaDataSavedComponentHeader::SubObjects): which object a subobject property path
 * holds. Its values are in the component's payload; its class is in a folded header (FEntityMetaDataComponentHeader::SubObjectClasses).
 *
 * Example: a prefab P_Truck whose mesh component Body has a material slot field Tan holding a material wrapper TanWrapper_0: the entry of
 * P_Truck's Body at "Tan" has SubObjectNameChain [TanWrapper_0].
 */
USTRUCT()
struct FEntityMetaDataSavedComponentSubObjectEntry
{
	GENERATED_BODY()

	/**
	 * The subobject's object name, filled when the header is read (DecodeComponentLevel) and by the capture: the last name of SubObjectNameChain for
	 * every entry below a component.
	 *
	 * Why: loading pairs a subobject with its archetype by name (the object of that name under its outer's archetype,
	 * FindArchetypeFromRequiredInfoImpl), so the name, not the field, says which parent level object a level's values continue.
	 *
	 * Edge case: a captured object with no component in its outer chain has an empty SubObjectNameChain and keeps its own name here.
	 */
	UPROPERTY(Transient)
	FName SubObjectName;

	/**
	 * The subobject name chain: the names of the subobject's outer chain under the component, outer first, from the object just below the
	 * component down to the subobject, taken from its real outers when the level is captured. The record finds the subobject's export, and so
	 * its class, by this chain (FEntityMetaDataExportClasses::FindSubObjectExportClass), and pairs the subobject with the parent level's
	 * subobject of the same chain, as loading pairs it by outer and name (the subobject name chain key, never saved).
	 *
	 * Example: a texture wrapper DirtTexture_0 held by a material wrapper TanWrapper_0, which a mesh component holds: [TanWrapper_0,
	 * DirtTexture_0].
	 */
	UPROPERTY()
	TArray<FName> SubObjectNameChain;

	/**
	 * Whether the entry's object is the one the level inherits in that field (the object instancing gives the field: an instance of its
	 * owner's archetype's subobject there), rather than one the level put there itself: the level only saved values for it. Only on a single
	 * field's subobject entry, never an array element's.
	 *
	 * False: the level's own subobject (a pure Add, decoupled from the parent level). True: values only, inside the inherited subobject,
	 * which the values follow by name.
	 *
	 * Why: loading does not read such a reference from the level (an instanced subobject equals its template, so the save writes none), only
	 * the object's values, which it pairs with an object by name (FindArchetypeFromRequiredInfoImpl). So the entry reads back as Modified:
	 * should the field later hold another object, those values are dropped, as loading drops them. The values of an object the level put in
	 * the field itself are kept, whatever the parent level does later.
	 *
	 * Why no Modified in the saved data: the engine's map merge drops a Modified entry whose key the parent level no longer has (a renamed
	 * field), while loading still applies the values. So the level saves an Add with bValuesOnly true, which the reader turns back into
	 * a modification.
	 *   - Example: P_Truck renames Tan to Beige with a property redirect. P_Truck's header now has only "Beige". A Modified "Tan" saved by
	 *     Truck_1 would be dropped by the map merge. An Add "Tan" survives, is redirected to "Beige", and is read back as Modified.
	 *
	 * 3 examples, with a prefab P_Truck whose mesh component Body has a material slot field Tan holding a material wrapper TanWrapper_0,
	 * and Truck_1, an instance of P_Truck:
	 *
	 * Example 1 - Truck_1 changes a parameter of the inherited TanWrapper_0: Truck_1's entry "Tan" is an Add with bValuesOnly true
	 *   (Truck_1 saved values for TanWrapper_0, not an object of its own). If P_Truck later replaces its wrapper by a new wrapper
	 *   GoldWrapper_0, Truck_1's values are dropped (loading pairs them with TanWrapper_0 by name, and Tan now holds GoldWrapper_0).
	 *
	 * Example 2 - Truck_1 puts a new wrapper RedWrapper_0 in Tan: Truck_1's entry "Tan" is an Add with bValuesOnly false (RedWrapper_0
	 *   is Truck_1's own). If P_Truck later replaces its wrapper by GoldWrapper_0, Truck_1 keeps RedWrapper_0 and its values (Truck_1's save
	 *   wrote the reference to it).
	 *
	 * Example 3 - Truck_1's Body is overridden whole at its root (a Replace root, which loading or pasting restores for a component copied
	 *   or saved so), so its save writes every property and its header is saved whole: Body's entries carry no operation, and bValuesOnly is
	 *   true on the entries whose object is the one instancing gives the field (the save writes no reference to such an object,
	 *   RecordLoadingRules::IsReferenceInstancedFromArchetype). A component Truck_1 adds is not saved whole: it has an override set of its
	 *   own, empty until edited. A component with no override set is not saved whole either: its save writes only what differs from its
	 *   archetype, and its level reads not representable.
	 */
	UPROPERTY()
	bool bValuesOnly = false;
};

/**
 * The header of a component at one level: which subobject, of which class, is at each subobject property path.
 *
 * Why: the header says which generated struct the payload is (UE::EntityMetaData::Generated::GetPayloadStruct), and the payload bytes hold
 * no type name, so the header is read first.
 *
 * Why a fixed type with a map rather than a generated struct per component class: subobjects nest at any depth and arrays of subobjects
 * are keyed by element name, so which paths exist is data that differs per level and instance, not a class layout. A map says which paths
 * exist directly, its delta (the engine's map delta, ExperimentalOverridableLogic) writes only the entries a level changed, and the header
 * struct needs no name, cache or redirects of its own.
 */
USTRUCT()
struct FEntityMetaDataSavedComponentHeader
{
	GENERATED_BODY()

	/**
	 * Which subobjects the component has at this level, and which object each is; their values are in the payload.
	 *
	 * Keyed by the subobject property path from the component (FEntityMetaDataRecordPath, saved as its segments' names), by field names:
	 *   - "Field": a subobject in a field;
	 *   - "Field.SubField": nested, at any depth;
	 *   - "Field[ObjectName]": an array element, by object name (loading pairs array elements by name, FEntityMetaDataRecordPathSegment).
	 *
	 * Example: a prefab P_Truck whose mesh component Body has a material slot field Tan holding a material wrapper TanWrapper_0, and Truck_1,
	 * an instance of P_Truck that replaces TanWrapper_0 by a new wrapper RedWrapper_0: Truck_1's header has one Add at "Tan", with
	 * SubObjectNameChain [RedWrapper_0] (a new object in the field). A Remove appears only for a path under TanWrapper_0 that RedWrapper_0 lacks; an
	 * instance leaving Tan alone has no entry there (it inherits everything at "Tan").
	 *
	 * The saved data holds no Modified entry: a value change is an Add with bValuesOnly true (see
	 * FEntityMetaDataSavedComponentSubObjectEntry::bValuesOnly for why).
	 *
	 * A component saved whole (a Replace root) writes its entries without operations: every entry is the component's own.
	 * A component this level added is not saved whole: it has an override set of its own, and its entries get operations like any other.
	 *
	 * Edge cases:
	 *   - paths of properties renamed since are read under their new names (property redirects), as loading reads the properties;
	 *   - an inherited element the level's array no longer lists is not an object of the level (RecordLoadingRules::IsElementInstanced) and
	 *     is left out of its resolved header.
	 *
	 * Key length: the engine's override set names each changed entry of this map by its key's export text, the path's dotted text. With the
	 * default identifier mode (OverridableSerializationLogic.UseNewIdentifier 2) that text stays a string, so a path of any length works. In
	 * modes 0 and 1 the engine turns it into one FName, so a path whose text reaches 1024 characters hits the FName length check inside the
	 * engine. No ini sets those modes (KEB_OverrideMapKeyTextBecomesOneName).
	 */
	UPROPERTY(ExperimentalOverridableLogic)
	TMap<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry> SubObjects;

	/**
	 * The properties this level saved a value for that the record rules did not record when it was saved, as hashes of their paths: CityHash32
	 * of the lower-cased path (UE::EntityMetaData::Generated::HashPropertyPath) of the component's "Field" or of "<subobject property path>.Field".
	 * The package holds their values; the record does not. A property with an override operation is saved even when its value equals the
	 * archetype's, and an object overridden whole saves every property: those are listed too.
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck, sets two properties of its mesh component Body: CastShadow, which the record rules
	 * record, and Collidable, which they do not record today. Truck_1's record stores CastShadow, and its list holds the hash of Collidable's
	 * path.
	 *
	 * Why: if the rules later start recording that property, this record lacks the value the package has; the list makes the entity read
	 * Stale (save the package again) instead of showing the prefab's value (UE::EntityMetaData::Compose::CollectStaleFields). A
	 * property the rules stop recording, or whose type changes, needs nothing: tagged loading handles it as loading does.
	 *
	 * Empty for almost every level, and then not saved (a header is a delta).
	 *
	 * Each level's own, never inherited: a level's bytes write the list whole (Replace) or not at all, and a level whose bytes do not write
	 * it reads an empty list, whatever its parent level's list holds (Record::EncodeComponentLevel and Record::DecodeComponentLevel use a
	 * parent level without the list).
	 */
	UPROPERTY()
	TArray<uint32> UnrecordedSavedValues;
};

/**
 * A component's header with the class of each of its subobjects: what capture, compose and the readers work with. Never saved.
 *
 * Why two types: the saved header (FEntityMetaDataSavedComponentHeader, the base) is the schema of a level's Header bytes, the engine's map
 * delta of its SubObjects (EncodeStructDelta and DecodeStructDelta always run on the base type). A subobject's class is never in those bytes
 * (see SubObjectClasses), yet every in-memory use of a header needs it: which generated struct the payload is
 * (UE::EntityMetaData::Generated::GetPayloadStruct), which archetype a subobject continues, what the readers report.
 *
 * Made by:
 *   - the capture of a live component (the live objects' classes);
 *   - a class's defaults level;
 *   - compose, reading a level's bytes over its parent level's folded header (DecodeComponentLevel).
 *
 * Example: a prefab P_Truck whose mesh component Body has a material slot field Tan holding a material wrapper TanWrapper_0 of class
 * material_tan: P_Truck's composed Body has SubObjects { "Tan": SubObjectNameChain [TanWrapper_0] } and SubObjectClasses { "Tan": material_tan }.
 */
USTRUCT()
struct FEntityMetaDataComponentHeader : public FEntityMetaDataSavedComponentHeader
{
	GENERATED_BODY()

	/**
	 * The class of the subobject at each path of SubObjects, same keys.
	 *
	 * Where each class comes from:
	 *   - an object the level's package saves: its export's class (FEntityMetaDataRecordDecoded::ExportClasses, found at the entry's
	 *     SubObjectNameChain);
	 *   - an entry the level inherits: the parent level's class at its path;
	 *   - an instance level's object that keeps the class its package saved it with (KEB_InstanceSubObjectKeepsSavedClass): that class.
	 *
	 * Why not saved: a class path in the bytes would be a string the asset header patcher never rewrites; the export table names each class
	 * through an import the patcher keeps correct.
	 *
	 * Why kept rather than looked up again: once composed, a path's class can come from any level, and the composed record keeps no per-level
	 * provenance.
	 */
	UPROPERTY(Transient)
	TMap<FEntityMetaDataRecordPath, FSoftClassPath> SubObjectClasses;

	/** The class path of the subobject at InSubObjectPropertyPath; null when no class is known there. */
	ENTITY_API const FSoftClassPath* FindSubObjectClassPath(const FEntityMetaDataRecordPath& InSubObjectPropertyPath) const;

	/**
	 * The class of the subobject at InSubObjectPropertyPath, followed through class redirects (UE::EntityMetaData::Generated::FindClassOfPath). Null
	 * when no class is known there, or it is not in memory.
	 */
	ENTITY_API const UClass* FindSubObjectClass(const FEntityMetaDataRecordPath& InSubObjectPropertyPath) const;

	/** Whether the class of every entry of SubObjects is in memory (FindSubObjectClass). */
	ENTITY_API bool AreSubObjectClassesInMemory() const;

	/** Whether every entry of SubObjects has a class, and SubObjectClasses names no other path. */
	ENTITY_API bool HasClassOfEveryEntry() const;
};

/**
 * One component of an entity at one level: this level's delta of its header and payload (EncodeComponentLevel), not the folded values
 * (FEntityMetaDataComposedComponent's).
 *
 * The component's class is not here: it is the class of the component's export in the level's package, named by the export table
 * (FEntityMetaDataExportClasses::FindComponentClass of FEntityMetaDataRecordDecoded::ExportClasses, by the name the level saved the
 * component under), asked when the record is composed (ComposeEntityRecordLevel).
 *
 * Example: Truck_1, an instance of a prefab P_Truck, turns off CastShadow on its mesh component Body: Truck_1's level of Body has Header
 * bytes with Truck_1's header entries, and Payload bytes saying only CastShadow = false (the one value Truck_1 changed).
 */
USTRUCT()
struct FEntityMetaDataSavedComponentLevel
{
	GENERATED_BODY()

	/**
	 * This level's delta of the component's header (FEntityMetaDataSavedComponentHeader) over the parent level's. Read first: the header
	 * decides the payload struct.
	 */
	UPROPERTY()
	FEntityMetaDataBytes Header;

	/** This level's delta of the component's recorded values over the parent level's values, in the payload struct its folded header gives. */
	UPROPERTY()
	FEntityMetaDataBytes Payload;
};

/**
 * The components of an entity at one level: the struct FEntityMetaDataSavedRecord::ComponentsDelta is a delta of, the engine's own map delta.
 *
 * Example: a prefab P_Truck with components Body and Headlight, and Truck_1, an instance of P_Truck that changes Body and deletes
 * Headlight: Truck_1's level has { Body: Modified, Headlight: Remove }.
 */
USTRUCT()
struct FEntityMetaDataSavedComponentLevelMap
{
	GENERATED_BODY()

	/**
	 * Keyed by the component's object name (UObject::GetFName), by which loading pairs a component with its archetype, not by class or key
	 * type: two mesh components of one entity have two keys (Body, Body2).
	 */
	UPROPERTY(ExperimentalOverridableLogic)
	TMap<FName, FEntityMetaDataSavedComponentLevel> Components;
};

/**
 * One component of an entity with every level folded: what loading builds for it. Made by compose (ComposeEntityRecordLevel), held in the
 * composed record (FEntityMetaDataComposedRecord::Components); never saved, so every field is Transient.
 *
 * Example: a prefab P_Truck with a mesh component Body, and Truck_1, an instance of P_Truck in a map M that turns Body's CastShadow off:
 * Truck_1's resolved Body holds P_Truck's Body values with CastShadow = false (the instance's override, applied over the prefab's values).
 */
USTRUCT()
struct FEntityMetaDataComposedComponent
{
	GENERATED_BODY()

	/** Full path of the component's class, after class redirects: the class loading creates the component with. */
	UPROPERTY(Transient)
	FTopLevelAssetPath ClassPath;

	/** The class ClassPath names, found in memory when the component was resolved. */
	UPROPERTY(Transient)
	TObjectPtr<UClass> Class;

	/**
	 * Which subobject, of which class, is at each subobject property path, every level folded.
	 *
	 * Unset (and Payload empty) whenever the component is in FEntityMetaDataComposedRecord::UncomposedComponents: its own level could not be
	 * read (its bytes could not be decoded, its class is not in memory, its package has no export of its name...), or a parent level's could
	 * not. Its values readers then answer Unavailable, never the parent level's values.
	 *
	 * Edge cases:
	 *   - a component the level could not read with the classes its package saved its subobjects with keeps its values, which are right
	 *     except for those subobjects (an instance level only);
	 *   - a record built by hand (a test) may hold values next to an uncomposed entry;
	 *   - a component whose class has no defaults level, under a name no inherited component has, is not in Components but only in
	 *     UncomposedComponents.
	 */
	UPROPERTY(Transient)
	TOptional<FEntityMetaDataComponentHeader> Header;

	/**
	 * The recorded values, every level folded over class defaults: an instance of the generated payload struct (GetPayloadStruct) of the class
	 * and Header, with one field per recorded property and a nested struct per subobject. Like a property bag's value, but written and read as
	 * a delta.
	 */
	UPROPERTY(Transient)
	FInstancedStruct Payload;

	/**
	 * The recorded values that may differ from loading, as property paths relative to the component.
	 *
	 * Why: a level saved a value while the record rules did not record it, and the rules record it now. The record lacks that level's value,
	 * so the value composed here is the inherited one, not the one loading reads.
	 *
	 * Handed down the levels, from the prefab to the instance:
	 *   - starts from the inherited component's list;
	 *   - loses the paths this level sets itself: loading reads this level's value over the inherited one, and the record has it;
	 *   - loses the paths under a subobject this level starts again from its class defaults: nothing inherited reaches them;
	 *   - gains this level's own paths saved while unrecorded (UE::EntityMetaData::Compose::CollectStaleFields).
	 * A component that replaces the inherited one starts empty.
	 *
	 * 3 examples, with a prefab P_Truck whose mesh component Body has a property CastShadow and a material slot field Tan, a prefab
	 * P_TruckLite deriving from P_Truck, and Truck_1, an instance of P_Truck:
	 *
	 * Example 1 - P_Truck saved CastShadow off before the rules recorded CastShadow:
	 *   P_Truck's Body has [CastShadow] (the record reads CastShadow on, loading reads off).
	 *
	 * Example 2 - P_TruckLite, saved since the rules record CastShadow, sets CastShadow on:
	 *   P_TruckLite's list is empty (its own value replaces the stale inherited one, in the record as in loading).
	 *
	 * Example 3 - P_Truck's list also has "Tan.Dirt.Tint" (a value of the wrapper in Tan), and Truck_1 puts a new wrapper in Tan:
	 *   Truck_1's list loses "Tan.Dirt.Tint" (the new wrapper starts from its class defaults, so nothing inherited reaches the path).
	 *
	 * Path form: "Field", or "<subobject property path>.Field" ("Tan.Dirt.Tint"). Never saved.
	 */
	UPROPERTY(Transient)
	TArray<FEntityMetaDataRecordPath> StaleFields;

	/**
	 * The unrecorded saved values (FEntityMetaDataSavedComponentHeader::UnrecordedSavedValues: CityHash32 of the lower-cased property path, as
	 * HashPropertyPath gives) of every level the component was composed over, merged.
	 *
	 * Why: the folded header keeps only the nearest level's list, and a value saved at any level counts. Read through HasUnrecordedSavedValue
	 * and IsUnrecordedValueSet.
	 *
	 * Example: a prefab P_Truck that sets its transform component's origin (a value the record does not record), and Truck_1, an instance of
	 * P_Truck placed in a map M that sets no origin: Truck_1's transform component's list holds P_Truck's hash of the origin's path, although
	 * Truck_1's own level's list is empty.
	 *
	 * Passed down to the derived levels. Never saved.
	 */
	UPROPERTY(Transient)
	TArray<uint32> UnrecordedSavedValuesOfAllLevels;

	/**
	 * Whether some level the component was composed over saved a value at InPropertyPath ("Field", or "<subobject property path>.Field") that the
	 * record does not hold (UnrecordedSavedValuesOfAllLevels).
	 */
	ENTITY_API bool HasUnrecordedSavedValue(FStringView InPropertyPath) const;

	/**
	 * Whether the value of the property InPropertyName (a property of InBaseClass, by its own name) is set at some level the component was
	 * composed over (HasUnrecordedSavedValue, under its own name or a previous name a property redirect reads into it) or by the
	 * component's class defaults (a subclass of InBaseClass whose default differs from InBaseClass's), when the record does not record that
	 * property: a reader that depends on it cannot be believed (EIssue::UnrecordedValueSet).
	 *
	 * Example: the world transform reader depends on transform_component's origin, which the record does not record. For a prefab P_Truck
	 * that sets an origin: true for P_Truck's transform component and every level composed over P_Truck.
	 *
	 * Edge case: a level that cleared an inherited value saved it too: taken as set, which makes the reader Unavailable rather than wrong.
	 */
	ENTITY_API bool IsUnrecordedValueSet(const UClass& InBaseClass, FName InPropertyName) const;

	/**
	 * The value of the payload field holding the property named InVerseName (its Verse name), with the field in OutField. Null when the
	 * payload has no such field.
	 */
	ENTITY_API const void* FindPayloadValue(FName InVerseName, const FProperty** OutField = nullptr) const;

	/**
	 * The value of the subobject at InSubObjectPropertyPath (see FEntityMetaDataSavedComponentHeader::SubObjects: "Field", "Field.SubField",
	 * "Field[ElementName]", with UE property names), as its generated struct holds it, with that type in OutType. Null when the component has
	 * no subobject there, or its record rules do not record the fields leading to it.
	 */
	ENTITY_API const void* FindSubObjectValue(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const UScriptStruct** OutType = nullptr) const;

	/**
	 * The class of the subobject at InSubObjectPropertyPath, as Header names it, followed through class redirects. Null when there is none, or it is
	 * not in memory.
	 */
	ENTITY_API const UClass* FindSubObjectClass(const FEntityMetaDataRecordPath& InSubObjectPropertyPath) const;

	/**
	 * The elements of the array of subobjects at InArrayPropertyPath (the value property path of the array field: "Field", "Detail.Field"), in
	 * order, as the element names its subobject property paths use (FEntityMetaDataRecordPathSegment). False when the record does not hold that
	 * array.
	 */
	ENTITY_API bool GetSubObjectElements(const FEntityMetaDataRecordPath& InArrayPropertyPath, TArray<FName>& OutElements) const;
};

/**
 * A component a record names but compose could not resolve: its class is not in memory although its package exists, its values could
 * not be read, or its class is gone and loading gives the component a placeholder class (bPlaceholderClass).
 *
 * Why: the component's class, hence its kind, is unknown, so a reader cannot tell whether it is the one it looks for, and says Unavailable
 * or Stale instead of NotPresent.
 *
 * Built by compose, never saved: every field is Transient.
 *
 * Example: Truck_1, an instance of a prefab P_Truck, whose record names a mesh component Body of a Verse class not in memory: Truck_1's
 * composed record lists [{ Name = Body, ClassPath = that class }], and the mesh readers answer Unavailable for Truck_1 (Body may be the
 * mesh component they look for).
 */
USTRUCT()
struct FEntityMetaDataUncomposedComponent
{
	GENERATED_BODY()

	/** The component's object name. A level whose component list could not be read sets FEntityMetaDataComposedRecord::bComponentListUnknown. */
	UPROPERTY(Transient)
	FName Name;

	/** The class path the record names for it; null when unknown. */
	UPROPERTY(Transient)
	FTopLevelAssetPath ClassPath;

	/**
	 * The class is gone and loading keeps the component with a placeholder class (RecordLoadingRules::IsMissingClassReplacedByPlaceholder):
	 * the component exists once loaded, with values the record cannot read. Readers add EIssue::PlaceholderClass to their issues.
	 */
	UPROPERTY(Transient)
	bool bPlaceholderClass = false;
};

/**
 * The classes of the objects a package saves below one entity, as its export table names them; never saved, as the record's bytes never
 * hold a class (see FEntityMetaDataComponentHeader::SubObjectClasses).
 *
 * Filled from the package's export table by the scan, or, in tests, from the live objects (Tests::Hooks::BuildEntityRecordWithClasses).
 *
 * Held by a record (FEntityMetaDataRecordDecoded::ExportClasses), by the scan's entity (FPackageEntity::ExportClasses), and, for an
 * entity the package exports without a record of its own (an instance's inherited child its level changed nothing of), as its own
 * metadata struct in the store: loading still creates that entity's saved subobjects with their saved classes
 * (KEB_InstanceSubObjectKeepsSavedClass), which compose compares with the classes its inherited record gives.
 *
 * Example: a map M that places Truck_1, an instance of a prefab P_Truck, and exports Truck_1's mesh component Body (of a mesh class) and
 * Body's material wrapper TanWrapper_0 (of a material class). For Truck_1:
 *   - FindComponentClass(Body) is the mesh class;
 *   - FindSubObjectExportClass(Body, [TanWrapper_0]) is the material class.
 */
USTRUCT()
struct FEntityMetaDataExportClasses
{
	GENERATED_BODY()

	/**
	 * Keyed by the export key (MakeExportKey), the object names along its outer chain below the entity: "<component>" for a component,
	 * "<component>.<object>[.<object>...]" for a subobject at any depth.
	 *
	 * Example: "Body.TanWrapper_0" for a material wrapper TanWrapper_0 held by a component Body.
	 */
	UPROPERTY(Transient)
	TMap<FString, FSoftClassPath> ClassesByExportKey;

	/** The class the package saved the component named InComponentName with; null when it does not export it. */
	ENTITY_API const FSoftClassPath* FindComponentClass(FName InComponentName) const;

	/**
	 * The class the package saved the subobject at InSubObjectNameChain below the component InComponentName with; null when it saves no subobject
	 * there. InSubObjectNameChain is relative to the component, excluding it (FEntityMetaDataSavedComponentSubObjectEntry::SubObjectNameChain); an
	 * empty one finds nothing (ask FindComponentClass for the component itself).
	 */
	ENTITY_API const FSoftClassPath* FindSubObjectExportClass(FName InComponentName, TConstArrayView<FName> InSubObjectNameChain) const;

	/**
	 * The export key of an object in ClassesByExportKey: the names of its outer chain from the component down to the object, InNamesOutermostFirst
	 * (the component's name first), joined by '.'.
	 *
	 * One function, as the record writer (Record::CollectLiveExportClasses), the package scan and the lookups (FindComponentClass,
	 * FindSubObjectExportClass) must build the same key for the same object.
	 *
	 * Example: a mesh component Body holding a material wrapper TanWrapper_0: "Body" for Body, "Body.TanWrapper_0" for the wrapper.
	 */
	ENTITY_API static FString MakeExportKey(TConstArrayView<FName> InNamesOutermostFirst);
};

/** What a record's values are relative to (FEntityMetaDataSavedRecord::Base). */
UENUM()
enum class EEntityMetaDataRecordBase : uint8
{
	/**
	 * Everything relative to class defaults and assets: the entity has nothing to inherit from. Example: a prefab P_Truck's own root, an
	 * entity authored in place in a map, or a child entity added at its level.
	 */
	ClassDefaults,

	/**
	 * Only what this level overrode on top of a prefab. Example: Truck_1, an instance of a prefab P_Truck, or a prefab P_TruckLite deriving
	 * from P_Truck (each holds only what it overrode on P_Truck).
	 */
	Prefab,
};

/**
 * The record's decoded values (FEntityMetaDataSavedRecord::Decoded). Its members are not the saved layout: none is saved as a field. When
 * the record is read, each is either decoded from the saved NameLists bytes or found from the record's package (its export table):
 *   - the two name lists and bOwnedEntitiesWhole: decoded from NameLists on read (PrepareLoadedRecord); on write, the writer's input,
 *     filled by BuildEntityRecord from the live entity and encoded into NameLists;
 *   - ExportClasses: found on read only, from the package's export table (the package scan); BuildEntityRecord leaves it unset.
 *
 * Why apart: FEntityMetaDataSavedRecord's other fields are then exactly the saved layout, so a reader sees at once which members come from
 * the bytes as saved and which were decoded or found when the record was read or written.
 *
 * RemovedEntities, ComponentsReplacingInherited and bOwnedEntitiesWhole are saved inside FEntityMetaDataSavedRecord::NameLists, not as
 * fields: filled by BuildEntityRecord, and by PrepareLoadedRecord from NameLists.
 */
USTRUCT()
struct FEntityMetaDataRecordDecoded
{
	GENERATED_BODY()

	/**
	 * The inherited template child entities this level deleted, by object name. Read when enumerating the entity's children
	 * (UE::EntityMetaData::Read::GetResolvedChildren).
	 *
	 * Why a list on the parent's record: a child entity is not an entry of its parent's record (a child with a record has its own), and a
	 * deleted child has nothing of its own left to say it is gone.
	 *
	 * Example: a prefab P_Truck whose template has a child entity Trailer, and Truck_1, an instance of P_Truck that deletes Trailer:
	 * Truck_1's record has [Trailer].
	 *
	 * Edge case: empty for an entity that saves its owned entities in their own packages: its package saves none of its removals, each being
	 * its own placeholder package, read when the package is scanned (RecordLoadingRules::SavesOwnedEntityRemovals).
	 */
	UPROPERTY(Transient)
	TArray<FName> RemovedEntities;

	/**
	 * The names under which this level put its own component, of another class, in place of the inherited component of that name. Filled
	 * when the level is saved: a name is listed only if the inherited level has a component of that name at that moment.
	 *
	 * Why: when this level's record adds a component under a name the inherited record also has, with another class, the delta (one Add per
	 * name) does not say which of two cases it is, and loading builds them differently (RecordLoadingRules::DecideComponentClassConflict).
	 * Listed: the level replaced the inherited component; not listed: the inherited level got the name after this level was saved.
	 *
	 * 2 examples, with a prefab P_Truck and Truck_1, an instance of P_Truck. In both, Truck_1's record adds a component that P_Truck's record
	 * also has, with another class:
	 *
	 * Example 1 - code deletes Truck_1's mesh component Body (inherited from P_Truck) and adds an armored mesh component named Body, then
	 *   Truck_1 is saved: Truck_1's ComponentsReplacingInherited is { Body } (P_Truck had a Body when Truck_1 was saved). Loading gives
	 *   Truck_1 one Body, the armored one.
	 *
	 * Example 2 - Truck_1 adds the class siren_component of a Verse package PackageB, named siren_component_0 by the editor, and is saved;
	 *   later P_Truck adds the class siren_component of another Verse package PackageA, also named siren_component_0 (the name holds only the
	 *   class's short name): Truck_1's ComponentsReplacingInherited is empty (P_Truck had no siren_component_0 when Truck_1 was saved).
	 *   Loading keeps P_Truck's siren_component_0 under the name and renames Truck_1's out of the way, with its values.
	 *
	 * How Example 1 happens in the editor: the editor names a new component after its class's short name and the first free index, and the
	 * package of the class is not part of the name. Two classes of the same short name in different packages therefore get the same name.
	 * Example: P_Truck has siren_component_0, of the class siren_component of a Verse package PackageA. Truck_1 deletes it in the editor
	 * and adds the class siren_component of another Verse package PackageB: the new component is named siren_component_0 too, so Truck_1's
	 * ComponentsReplacingInherited is { siren_component_0 } (measured: Parity.ComponentClassConflict). Two mesh assets of the same folder path
	 * in two plugins give two mesh classes of the same short name in the same way. Code naming a component itself produces it with any two
	 * classes. Empty almost always.
	 */
	UPROPERTY(Transient)
	TArray<FName> ComponentsReplacingInherited;

	/**
	 * This level's array of owned entities is overridden whole (RecordLoadingRules::IsOwnedEntitiesArrayOverriddenWhole): loading takes the
	 * array as saved, so the entity's children are exactly the ones its package saved, and a child its template gains or loses later changes
	 * nothing (measured: Parity.EntityOverriddenWhole).
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child entity Cab, pasted from a copy made while overridden whole,
	 * and saved in a map M; P_Truck later deletes Cab and adds Siren: Truck_1 loads with its Cab and without a Siren.
	 */
	UPROPERTY(Transient)
	bool bOwnedEntitiesWhole = false;

	/**
	 * The class of each object of this entity's components that the record's package saves (its export), from the package's export table.
	 * Unset: not filled (the record was read from its bytes alone, and compose refuses it, ComposeEntityRecordLevel). Set and empty: filled,
	 * and the level's package saves no object of this entity.
	 *
	 * Why compose needs the classes:
	 *   - the classes of the components and subobjects this level created: the only source of them (FindComponentClass when composing,
	 *     FEntityMetaDataComponentHeader::SubObjectClasses);
	 *   - on an instance level, the class an inherited subobject keeps over the one the parent level now gives the subobject of its name:
	 *     loading creates the instance's saved subobject with its saved class (RecordLoadingRules::KeepsExportSubObjectClass,
	 *     KEB_InstanceSubObjectKeepsSavedClass).
	 *
	 * 2 examples, with Truck_1, an instance of a prefab P_Truck placed in a map M:
	 *
	 * Example 1 - the scan reads Truck_1's record from map M's package: set (the scan copies the export classes of Truck_1's objects).
	 *
	 * Example 2 - a tool deserializes Truck_1's record bytes alone: unset (no export table was read), and ComposeEntityRecordLevel refuses the
	 * record.
	 *
	 * Set on read only, by the package scan from the export table; BuildEntityRecord leaves it unset, as nothing the save writes reads it. A
	 * test that composes a record it built fills it from the live objects (Tests::Hooks::BuildEntityRecordWithClasses). Never saved.
	 */
	UPROPERTY(Transient)
	TOptional<FEntityMetaDataExportClasses> ExportClasses;
};

/**
 * What one inheritance level of one entity says: one record per entity per level, in the package that saves that level, with the level's
 * components as generated-struct deltas. Only what the level saves, plus the decoded members (Decoded: the two name lists decoded from
 * NameLists, and the classes the package saves, found from its export table).
 *
 * The two name lists (Decoded.RemovedEntities, Decoded.ComponentsReplacingInherited) are not part of ComponentsDelta: a removed child
 * entity is not an entry of the components map (each child has its own record), and the components delta gives one Add per name, which
 * cannot tell a component that replaced the inherited one of its name from one whose name the parent level gained later.
 *
 * What compose builds from the levels is an unrelated type, FEntityMetaDataComposedRecord, so one cannot be passed where the other is
 * expected.
 *
 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M that changes Truck_1's mesh component Body: Truck_1's record in map M
 * has ClassPath P_Truck_C (Truck_1's class), Base Prefab (Truck_1 inherits from P_Truck), and ComponentsDelta { Body: Modified }.
 *
 * Edge case: a level that changes nothing writes no record, unless the entity was created at that level or is not representable.
 */
USTRUCT()
struct FEntityMetaDataSavedRecord
{
	GENERATED_BODY()

	/**
	 * The shape this record was written in; see CurrentFormatVersion. A record of any other version is dropped when its package is read
	 * (PrepareLoadedRecord): its entity reads EIssue::MetaDataUnreadable (every reader returns Unavailable) until its package is saved again.
	 */
	UPROPERTY()
	int32 FormatVersion = 0;

	/**
	 * The FormatVersion every record is written with.
	 *
	 * Not bumped while the feature is unreleased: a change of this format of our own (what the record and its bytes hold) regenerates the
	 * test and gym content instead, so no saved record of an older shape is kept. Once released, a change bumps it: the records of the older
	 * version then read MetaDataUnreadable until their packages are saved again (PrepareLoadedRecord).
	 */
	static constexpr int32 CurrentFormatVersion = 0;

	/** The entity's class, after class redirects (PrepareLoadedRecord). Example: P_Truck_C for Truck_1, an instance of a prefab P_Truck. */
	UPROPERTY()
	FTopLevelAssetPath ClassPath;

	/**
	 * Whether this entity was created at this level, rather than inherited from a prefab (from its counterpart template entity in the prefab
	 * of an instance around it).
	 *
	 * Why: loading always creates an entity created at a level, but an inherited entity only while the prefab still has a child of that name
	 * in its template (KEB_InheritedChildNeedsTemplateChild). The reader needs this flag to apply that rule.
	 *
	 * 3 examples, with a prefab P_Truck whose template has a child entity Wheel, and a map M:
	 *
	 * Example 1 - the entity Truck_1, an instance of P_Truck placed in map M: true (map M created it).
	 *
	 * Example 2 - Truck_1's child Wheel, which comes from P_Truck's template: false (inherited from P_Truck).
	 *   If P_Truck's template later deletes Wheel, loading map M no longer creates Truck_1's Wheel.
	 *
	 * Example 3 - a child entity Light that the user added under Truck_1 in map M: true (map M created it).
	 *
	 * How it is decided: the entity's archetype is a class default object (Truck_1's archetype is P_Truck's class default object; Wheel's is
	 * the Wheel entity in P_Truck's template).
	 *
	 * Stored on the entity's own record, not as a list in its parent's, so a map's root entity record need not list every entity placed in
	 * the map. An entity created at its level always writes a record, even an otherwise empty one, so the flag is never missing.
	 */
	UPROPERTY()
	bool bCreatedAtThisLevel = false;

	/**
	 * What the record's values are relative to: a prefab (only what this level overrode on top of the prefab) or class defaults (everything).
	 * Prefab when the entity has a metadata base (UE::EntityMetaData::Write::HasMetaDataBase) at the save.
	 *
	 * Why: a reader that cannot find the prefab of a record relative to one flags the entity (EIssue::BaseUnavailable) instead of composing
	 * its overrides onto nothing. Recorded at write time, the only moment it is known: a record naming only what it has reads the same either
	 * way.
	 *
	 * Edge case: a ClassDefaults record still composes over an inherited entity of its name when a parent level gained one after the record
	 * was saved and loading makes that entity its archetype (SelectInheritedRecord).
	 */
	UPROPERTY()
	EEntityMetaDataRecordBase Base = EEntityMetaDataRecordBase::ClassDefaults;

	/**
	 * Whether loading builds part of this level in a way the record does not represent: a marker the writer sets at save time.
	 *
	 * Why: a record that left such a part out would read as "this level changes nothing there", a wrong value read as Valid. With the marker
	 * set, compose gives the entity EIssue::NotRepresentable, and every reader of the entity returns Unavailable.
	 *
	 * Set by the writer when:
	 *   - a part of the level could not be written (a component's values, the components map);
	 *   - an array of subobjects read without defaults holds an element the package does not save, which loading replaces with class
	 *     defaults (RecordLoadingRules::IsElementDefaultConstructedOnLoad).
	 * Compose also finds parts it does not represent: see FEntityMetaDataComposedRecord::Issues.
	 *
	 * Saved, so a level that says nothing else still writes a record.
	 */
	UPROPERTY()
	bool bNotRepresentable = false;

	/**
	 * What this level did to the components it inherits: the engine's own delta of an FEntityMetaDataSavedComponentLevelMap over the inherited
	 * components' names (EncodeStructDelta). Per name:
	 *   - Add: created at this level;
	 *   - Modified: an inherited component that overrode something, written whole;
	 *   - Remove: deleted at this level.
	 * Empty when this level did none of these.
	 *
	 * Kept as saved; decoded at each compose (DecodeComponentsDelta) over the names the inherited record resolves to, which drops the entries
	 * of components no parent level has any more, as loading does.
	 *
	 * Edge case: a level whose Components array is overridden whole (RecordLoadingRules::IsComponentsArrayOverriddenWhole) writes the map
	 * whole: every component it lists is an Add, and every inherited name it does not list reads as removed, even one a parent level gains
	 * after the save (loading takes the array as saved).
	 */
	UPROPERTY()
	FEntityMetaDataBytes ComponentsDelta;

	/**
	 * The record's two plain name lists, as saved (Record::EncodeRecordNameLists): Decoded.RemovedEntities (the child entities this level
	 * removed inline) and Decoded.ComponentsReplacingInherited (the names under which this level replaced an inherited component with one of
	 * another class); and, when set, Decoded.bOwnedEntitiesWhole (the level's owned entities array overridden whole). Every other name of a
	 * record already lives inside its encoded bytes (the components map, each component's header and payload). Each name is an index into
	 * NameTable (FRecordTables). Empty when both lists are empty and the flag is not set.
	 *
	 * Why in the bytes rather than two name fields: inside the bytes the lists' names are indices into NameTable, like every other name of
	 * the record, so a name the lists share with another block of the record's bytes is stored once.
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child entity Trailer, deletes Trailer: Truck_1's NameLists holds
	 * the name Trailer (an index into NameTable), and PrepareLoadedRecord reads it back into Decoded.RemovedEntities as [Trailer].
	 */
	UPROPERTY()
	FEntityMetaDataBytes NameLists;

	/**
	 * The record's name table: the names its bytes (ComponentsDelta, NameLists, and every component's header and payload) refer to by index.
	 *
	 * Why: size. Every name the bytes use goes here, stored once, and the bytes hold its index instead of a string; reading gives the same
	 * name either way. The package's structured metadata writer stores the table's names as name map indices: the save harvests them as
	 * package header names (FPackageHarvester::HarvestPackageStructuredMetadata). The bytes never hold a name as a string (FRecordTables).
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck, turns off CastShadow on its mesh component Body: Truck_1's name table holds the name
	 * CastShadow and the component map's field name "Components", and the bytes hold their indices.
	 */
	UPROPERTY()
	TArray<FName> NameTable;

	/**
	 * The record's asset path table: the asset paths its bytes refer to by index (the asset paths of Verse asset wrappers: meshes, materials,
	 * textures).
	 *
	 * Why: the package's exports reference these paths themselves, and the package's structured metadata writer stores them as soft object
	 * path table indices, which the asset header patcher rewrites with the rest of the table, so the record follows a rename without its
	 * bytes changing.
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck, sets the material /Game/Materials/M_Tan.M_Tan in a slot of its mesh component:
	 * Truck_1's record refers to that path by index 0. Once M_Tan is renamed to M_Tan2 with redirector fixup, the record reads M_Tan2 (the
	 * patcher rewrote the table entry; the bytes did not change).
	 */
	UPROPERTY()
	TArray<FSoftObjectPath> AssetPathTable;

	/**
	 * The record's decoded members, not the saved layout: the two name lists decoded from the saved NameLists bytes, and the classes of the
	 * objects the record's package saves, found from the package's export table. The name lists are filled by the writer (BuildEntityRecord)
	 * and decoded on read (PrepareLoadedRecord); the classes are found on read only (the package scan). Never saved.
	 */
	UPROPERTY(Transient)
	FEntityMetaDataRecordDecoded Decoded;

	bool IsEmpty() const
	{
		return ComponentsDelta.IsEmpty() && Decoded.ComponentsReplacingInherited.IsEmpty() && Decoded.RemovedEntities.IsEmpty() && !Decoded.bOwnedEntitiesWhole;
	}
};

/**
 * An entity of one inheritance level with every level folded: what compose builds from the saved records (FEntityMetaDataSavedRecord), and
 * what the readers read. Never saved.
 *
 * Held by the store next to the level's own saved record (FMetadataPool::ComposedStorage), and read by the next level's compose: a level is
 * composed over its parent level's composed record.
 *
 * Example: a prefab P_Truck with components Body and Headlight, and Truck_1, an instance of P_Truck placed in a map M that turns off
 * Body's CastShadow and deletes Headlight: Truck_1's composed record has Components = { Body (P_Truck's values, with CastShadow off) } and
 * RemovedComponents [Headlight].
 *
 * Edge case: a level that composes over nothing (its base cannot be read, EIssue::BaseUnavailable) has an empty composed record.
 */
USTRUCT()
struct FEntityMetaDataComposedRecord
{
	GENERATED_BODY()

	/**
	 * The components resolved over every level (UE::EntityMetaData::Compose::ComposeEntityRecordLevel): what an entity of this level holds
	 * once initialized, one component per key type (KEB_OneComponentPerKeyTypeAfterLoad). Keyed by the component's object name, as
	 * FEntityMetaDataSavedComponentLevelMap::Components.
	 */
	UPROPERTY(Transient)
	TMap<FName, FEntityMetaDataComposedComponent> Components;

	/**
	 * Components in this prefab level's data that loading hides, because another component of the same key type wins.
	 *
	 * Why: after loading, an entity keeps only one component per key type (the later one in its Components array; entity::Initialize,
	 * KEB_OneComponentPerKeyTypeAfterLoad); the others are still saved in the prefab, whose default object is never initialized. A derived
	 * level is loaded over that default object: if it removes the winner, loading shows the hidden component again, so the composed record
	 * keeps it here.
	 *
	 * Example: a prefab P_Lamp with two light components of the same key type, LightA then LightB, and a prefab P_LampDim deriving from
	 * P_Lamp that removes LightB:
	 *   - an instance of P_Lamp: only LightB exists (the later one wins). LightA is listed here, in P_Lamp's composed record.
	 *   - loading P_LampDim shows LightA (LightB is gone, so nothing hides LightA). P_LampDim's compose finds LightA here.
	 *
	 * Keyed by the component's object name. Always empty in world stores; used by the next level's compose in class stores (no level is
	 * composed over a world store's entity: an instance is initialized after load, and only class template stores are composed over).
	 */
	UPROPERTY(Transient)
	TMap<FName, FEntityMetaDataComposedComponent> ShadowedComponents;

	/**
	 * The components the levels name but compose could not resolve (FEntityMetaDataUncomposedComponent): this level's and the parent levels',
	 * unless a level removed or resolved them since. While this is not empty, a reader that does not find its component cannot say it is
	 * absent (the same for bComponentListUnknown).
	 */
	UPROPERTY(Transient)
	TArray<FEntityMetaDataUncomposedComponent> UncomposedComponents;

	/**
	 * Whether this level's component list, or a parent level's, could not be read: any component a level added may be missing from
	 * Components and from UncomposedComponents.
	 *
	 * When it is set:
	 *   - a record that lists components was read without its package's export classes (FEntityMetaDataRecordDecoded::ExportClasses):
	 *     only a test or a misuse reads a record that way;
	 *   - the level's components delta (FEntityMetaDataSavedRecord::ComponentsDelta) could not be decoded;
	 *   - the entity's compose found a stale record that names no entity class (UE::EntityMetaData::Compose::Private::ComposeRecord): what
	 *     the record wrote is unknown;
	 *   - the inherited composed record has it.
	 * In the first two cases the level is resolved as inheriting every component, with no operation of its own.
	 *
	 * What readers do with it: the same as with an uncomposed entry. A reader that does not find its component answers Unavailable instead
	 * of NotPresent, and a reader that finds it answers Stale instead of Valid (another component may replace it).
	 *
	 * Carried down to the derived levels, like the inherited uncomposed entries: the component a parent level added exists on load whatever
	 * the derived levels do. A derived level never clears it. On a derived level, a component it adds under a name no inherited component
	 * has stays unknown: loading may fold it onto a component the parent level added.
	 *
	 * Example: a prefab P_Truck adds a mesh component Body, and P_Truck's components delta cannot be decoded. P_Truck's composed record has
	 * no Body and bComponentListUnknown set. Truck_1, an instance of P_Truck, adds a component Body: Truck_1's composed record also has
	 * bComponentListUnknown set, lists Body uncomposed (loading folds Truck_1's Body onto P_Truck's, whose values the record lacks), and the
	 * mesh readers of Truck_1 answer Unavailable.
	 *
	 * Never saved.
	 */
	UPROPERTY(Transient)
	bool bComponentListUnknown = false;

	/**
	 * The components in the order of the entity's Components array once loaded: the names of Components and ShadowedComponents, the parent
	 * levels' components in their order, then the ones this level added.
	 *
	 * Why: when two components share a key type, loading keeps only the later one in that array. Components (a map) has no order, so it is
	 * kept here for the next level's compose to build on.
	 *
	 * Example: a prefab P_Lamp whose components are LightA then LightB, of the same key type: LightB wins (the later one). A prefab P_LampDim
	 * deriving from P_Lamp adds LightC, of that key type too: P_LampDim's compose starts from [LightA, LightB], appends LightC, and LightC
	 * wins.
	 *
	 * Always empty in world stores; used by the next level's compose in class stores.
	 */
	UPROPERTY(Transient)
	TArray<FName> ComponentOrder;

	/**
	 * The inherited components this level deleted, by object name: the Remove entries of its record's ComponentsDelta whose name the parent
	 * levels still have, as decoded when the record is composed.
	 *
	 * Why kept: the only place a level's own component removals survive (the delta decodes only over the inherited names); read for the
	 * union of removals over the levels (GetComposedRemovedSubObjects).
	 */
	UPROPERTY(Transient)
	TArray<FName> RemovedComponents;

	/**
	 * The entity issues compose decided for this record at this level:
	 *   - NotRepresentable, when loading builds part of the entity in a way no level's record represents:
	 *       - this level's record says so (FEntityMetaDataSavedRecord::bNotRepresentable);
	 *       - the inherited composed record has it;
	 *       - a class redirect with value changes renames an object of this level's package on load;
	 *       - an instance-only class redirect removes the class of a component this level modified;
	 *       - a subobject starts from its class defaults, whose class default subobjects the record lacks
	 *         (RecordLoadingRules::HasClassDefaultSubObject);
	 *   - StaleRecord: never set by ComposeEntityRecordLevel itself; its caller in the store sets it when ComposeEntityRecordLevel returns
	 *     false (a component of this level could not be resolved, or holds a value the record rules record since the level was saved).
	 *
	 * Compose adds them to the entity in its store, where the readers read them; the next level's compose reads only the NotRepresentable bit
	 * of its inherited composed record.
	 *
	 * Example: a prefab P_Truck whose record is saved with bNotRepresentable, and Truck_1, an instance of P_Truck: P_Truck's composed record
	 * and Truck_1's both have NotRepresentable (Truck_1 inherits the part no record represents), and every reader of Truck_1 answers
	 * Unavailable.
	 *
	 * Not a UPROPERTY: a plain bitmask, no reference to report.
	 */
	UE::EntityMetaData::EIssue Issues = UE::EntityMetaData::EIssue::None;

	/**
	 * The component of Components whose class has InKeyClass's key type (verse::component::GetComponentKeyType), or null. A composed record
	 * holds at most one per key type.
	 */
	ENTITY_API const FEntityMetaDataComposedComponent* FindComponentOfKeyType(const UClass& InKeyClass) const;

	/**
	 * FindComponentOfKeyType for the component class T, or null.
	 *
	 * Example: FindComponentOfKeyType<verse::mesh_component>() gives the record's mesh component, whatever mesh class it has (a cube, a
	 * capsule): every mesh component class has the key type of verse::mesh_component.
	 */
	template <typename T>
	const FEntityMetaDataComposedComponent* FindComponentOfKeyType() const
	{
		return FindComponentOfKeyType(*T::StaticClass());
	}
};

/**
 * The mark of a package saved with entity metadata on (UE::EntityMetaData::Write::ContributeEntityMetaData), on its outermost entities.
 *
 * Why: an entity that changes nothing writes no record ("inherits everything"), and a package saved with metadata off has no records
 * either; without this mark its entities would wrongly read as inheriting everything.
 *
 * The reader flags MetaDataUnreadable every entity of a package that holds entities and no marker of CurrentVersion.
 *
 * Example: a map M saved with entity metadata off: map M has no records and no mark, so every entity of map M reads MetaDataUnreadable
 * (instead of a wrong "inherits everything").
 */
USTRUCT()
struct FEntityMetaDataPackageMarker
{
	GENERATED_BODY()

	/** The version the reader reads; a marker of another version counts as no marker. */
	static constexpr int32 CurrentVersion = 1;

	/** The version the marker was written with (CurrentVersion at the save). */
	UPROPERTY()
	int32 Version = 0;
};

namespace UE::EntityMetaData::Record
{

/**
 * Adds to Out the class of each component of InEntity, and of each object below it, that its package saves, by path relative to the entity
 * (FEntityMetaDataRecordDecoded::ExportClasses), from the live objects: what the scan reads from the package's export table.
 * InSaveContext: the save writing the record, which says which objects the save writes (RecordLoadingRules::IsSaved).
 * Not called by the save, whose record needs no classes: for the tests that compose a record they built (Tests::Hooks::BuildEntityRecordWithClasses).
 */
ENTITY_API void CollectLiveExportClasses(const FPackageStructuredMetadataContext& InSaveContext, const verse::entity& InEntity, FEntityMetaDataExportClasses& Out);

/**
 * Adds to Out the class of InComponent and of each object below it (its subobjects at any depth) that its package saves: the objects that
 * InSaveContext, the save writing the record, writes (RecordLoadingRules::IsSaved). For a record built from live objects,
 * this is what the export table gives for a package on disk (FEntityMetaDataRecordDecoded::ExportClasses).
 *
 * Keys are paths relative to the component's outer, the names of each object's outer chain: "<component>",
 * "<component>.<object>[.<object>...]".
 *
 * Example: a mesh component Body of class mesh_component whose material slot holds a wrapper TanWrapper_0 of class material_tan, both
 * saved by the package: Out gets "Body" -> mesh_component and "Body.TanWrapper_0" -> material_tan.
 *
 * Edge case: adds nothing when the package does not save InComponent.
 */
ENTITY_API void CollectLiveExportClasses(const FPackageStructuredMetadataContext& InSaveContext, const verse::component& InComponent, FEntityMetaDataExportClasses& Out);

/**
 * The class loading creates an object with that a package saves, other than a class default object (an instance level's entity, a prefab's
 * template child, a component, a subobject), from the class InClassPath its export table names: the instance-only class redirects
 * (RecordLoadingRules::GetExportClassPathOnLoad). InClassPath itself when none applies; the null path, with bOutDropped, when one removes the
 * class: loading never creates the object.
 *
 * Why a separate function: the rule is private to this module; this is its exported entry, for the EntityMetaData module's tree loading
 * rules. Inside this module, callers use RecordLoadingRules::GetExportClassPathOnLoad.
 */
ENTITY_API FTopLevelAssetPath GetExportClassPathOnLoad(const FTopLevelAssetPath& InClassPath, bool& bOutDropped);

/**
 * Whether loading renames, or removes, an object named InObjectName that a package saves with the class InClassPath, other than a class
 * default object: true when a class redirect with value changes lists InObjectName (RecordLoadingRules::FindExportRenameOnLoad), with
 * OutNewName the name loading gives it, None when loading removes it.
 *
 * Why a separate function: the rule is private to this module; this is its exported entry, for the EntityMetaData module's tree loading
 * rules (an entity export renamed on load, or the components of an entity without a record of its own). Inside this module, callers use
 * RecordLoadingRules::FindExportRenameOnLoad.
 */
ENTITY_API bool FindExportRenameOnLoad(const FTopLevelAssetPath& InClassPath, FName InObjectName, FName& OutNewName);

} // namespace UE::EntityMetaData::Record

#endif // WITH_EDITORONLY_DATA
