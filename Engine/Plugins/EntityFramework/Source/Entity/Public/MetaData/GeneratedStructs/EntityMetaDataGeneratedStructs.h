// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"

struct FOverriddenPropertySet;
class FProperty;
class UClass;
class UObject;
class UPackage;
class UScriptStruct;
struct FEntityMetaDataSavedComponentHeader;
struct FEntityMetaDataComponentHeader;
struct FEntityMetaDataSavedComponentSubObjectEntry;
struct FSoftClassPath;

#if WITH_EDITORONLY_DATA

/**
 * Struct types generated from component classes, for the records that store a component's recorded properties as the engine serializes
 * them: tagged, as overrides of the parent level (FOverridableManager::SerializeStruct).
 *
 * Why generated: the engine's own delta serialization then writes and reads the record, with its rules for property changes, redirects
 * and operations, instead of a format of ours.
 *
 * The record rules the component type registered (RegisterComponentRecordRules), asked with the class default object, decide which
 * properties a type holds at every depth (the component's and its subobjects'). The generator only turns them into a struct:
 *   - a property is duplicated as is, natively serialized structs included (then written whole);
 *   - a soft object reference (a Verse asset's AssetForEditor) is duplicated too: the bytes refer to its path in the record's asset paths
 *     (FRecordTables), held by the package's soft object path table;
 *   - a hard reference to a non-subobject has no field (a record would hold a path its package saves only as an import), so no generated
 *     struct ever holds an object property;
 *   - a subobject field (IsSubObjectField: an instanced subobject whose class can differ per level, a material slot, a Verse class-typed
 *     field) becomes a field of the subobject class's generated struct, for the subobject the header names at its path;
 *   - an array of subobjects (IsSubObjectArrayField) becomes the list of its elements' names, and one struct per element (see below).
 *
 * Arrays of subobjects:
 *   - the list is a TArray<FName> under the field's name, carrying the operation the engine recorded on the array: a level that saved the
 *     array whole replaces the list, otherwise the parent level's list applies;
 *   - each element is a struct named "<field>[<element name>]" (FEntityMetaDataRecordPathSegment::TryMakeName), of the element class's generated
 *     struct. Elements are keyed by name, as loading pairs them with their archetypes.
 *
 * The generated struct of a Verse asset class (UVerseAssetPtr) always holds its AssetForEditor soft object reference (GetAssetPathValue).
 *
 * Two kinds of types:
 *   - Header: FEntityMetaDataSavedComponentHeader, one fixed type: which subobject is at each subobject property path. Read first, as it says which
 *     generated structs the payload is made of.
 *   - Value: one recursive kind, for the component (the payload, GetPayloadStruct) and each subobject (nested in its owner's value).
 *     Generated per class and per set of subobjects below it (their paths and classes).
 *
 * Names: generated structs are named after their key, never their layout.
 *   - Why: a class whose properties changed keeps its type names, so bytes written before the change load into the new type the way a
 *     package saved before a property change loads (tagged loading drops, converts or keeps each property).
 *   - A payload struct is named after the component class and the paths and classes below it. Its name is never saved: the payload is read
 *     with its type given.
 *   - Every nested struct has one fixed name (GetNestedStructName). Why: its name is saved in its struct tag, and tagged loading compares it
 *     with the field's struct by name. A nested struct is then read by field name into the type of the class the header names at its path,
 *     as loading reads a subobject's saved properties by name into the object of the class it creates there.
 *
 * Which class a value was saved for is the header's to say (class, name and bValuesOnly of each entry), never the tag's. No saved type
 * name holds a class path, so a class rename or a moved package changes no saved name.
 *
 * Example: a mesh component Body, of the class mesh_component, whose material slot Tan holds a wrapper of the material class material_tan.
 * Body's payload struct is named after mesh_component and "Tan" -> material_tan; Tan's nested struct is saved under the fixed nested name.
 * After material_tan gains a property, Tan's saved bytes still read into the new nested type, by field name.
 *
 * Packages: the nested struct layouts (one per class and set of subobjects below) share the name, each in its own transient package that
 * no saved byte names (a nested type's struct tag holds only its short name, see SetSavedTypeName in EntityMetaDataGeneratedStructs.cpp).
 * Property redirects are mirrored onto every generated struct (RefreshMirroredPropertyRedirects), keyed by the type's name and package, so
 * each layout has its own.
 *
 * Types are cached by key. Game thread only: types are created with NewObject.
 */
namespace UE::EntityMetaData::Generated
{

/**
 * The header struct: FEntityMetaDataSavedComponentHeader, the same for every component class. The schema of a level's Header bytes: the
 * deltas run on it, also over a folded header (its base).
 */
ENTITY_API const UScriptStruct* GetHeaderStruct();

/**
 * The generated struct of the object at InSubObjectPropertyPath of a component of InComponentClass, for the subobjects InHeader names at and below
 * that path.
 *
 * InSubObjectPropertyPath: None for the component itself (see FEntityMetaDataSavedComponentHeader::SubObjects).
 *
 * Null when:
 *   - InHeader names no subobject at InSubObjectPropertyPath;
 *   - a class InHeader names at or below InSubObjectPropertyPath is not in memory;
 *   - InComponentClass is replaced by a newer version (FindClassFollowingRedirects).
 */
ENTITY_API const UScriptStruct* GetGeneratedStruct(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

/** GetGeneratedStruct of the component itself: the payload struct of a component of InComponentClass whose subobjects InHeader names. */
ENTITY_API const UScriptStruct* GetPayloadStruct(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader);

/**
 * The properties the record rules of InComponentClass record on the object of InObjectClass at InSubObjectPropertyPath of a component of
 * InComponentClass: the one lookup for the component and its subobjects, which of the two the path alone decides.
 *
 * InSubObjectPropertyPath: None for the component itself (InObjectClass is then InComponentClass), as for GetGeneratedStruct. The component's
 * properties are its rules asked with its class default object, cached per class; a subobject's are the same rules, made from the rules
 * class's default object, asked with InObjectClass's default object: the same rules decide at every depth. Empty for a class with no rules.
 *
 * Why the path, not the class: a subobject may be of its component's class, and its properties are still a subobject's.
 *
 * Example: with rules registered for a class T that make their rules from the object they are given, a component of T's subclass
 * FastT whose subobject Inner is a FastT too: the component's properties are asked of rules made from FastT's default object, Inner's of
 * rules made from T's default object.
 *
 * Edge case: on a subobject of a Verse asset class, the asset path field is always included, whether or not the rules select it
 * (GetAssetPathFieldName).
 */
ENTITY_API TArray<const FProperty*> GetRecordedProperties(const UClass& InComponentClass, const UClass& InObjectClass, const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

/** GetRecordedProperties of the component itself: the properties of InComponentClass that its record rules select. */
ENTITY_API TArray<const FProperty*> GetRecordedProperties(const UClass& InComponentClass);

/**
 * Whether the record rules of InComponentClass are refused: they select a hard reference to a non-subobject (on the component or on a
 * subobject its class default object holds).
 *
 * Why: a record cannot hold such a reference, so the class's records would silently keep that property at its class default; instead the
 * readers of the class's components return Unavailable (EIssue::RecordRulesRefused).
 *
 * Reporting:
 *   - logged once at Log level: editor code runs for UEFN creators, so no error and no ensure;
 *   - the GeneratedRecordStructs record validation reports the same rule as an error.
 *
 * Decided per class once per rules revision, and again once the generated structs were dropped (InvalidateGeneratedStructs: a rebuild may
 * have changed the subobject classes the answer was decided from).
 */
ENTITY_API bool AreRecordRulesRefused(const UClass& InComponentClass);

/**
 * Whether InProperty of InClass holds a subobject whose class can differ per level: an object property holding an instanced subobject.
 * Decided by the property's flags or, since dynamic subobject instancing clears those, by its class default object owning the value.
 *
 * Example: a mesh component's material slot field, holding a material wrapper.
 */
ENTITY_API bool IsSubObjectField(const UClass& InClass, const FProperty& InProperty);

/**
 * Whether InProperty of InClass is an array of subobjects: an array of object references whose elements are instanced. Decided by the
 * inner property's flags, or by dynamic subobject instancing (UClass::ShouldUseDynamicSubobjectInstancing), under which an object's
 * elements in its own object graph are its subobjects (FArrayProperty::InstanceSubobjects).
 *
 * Edge case: elements that are not subobjects of their owner (null, or another object) are listed without a value.
 */
ENTITY_API bool IsSubObjectArrayField(const UClass& InClass, const FProperty& InProperty);

/**
 * Whether a record can hold InProperty of InOwnerClass, as the generated structs are made: the one rule for the type builder and for the
 * validations that check what record rules and payload mappings select.
 *
 * Can hold:
 *   - a subobject field or an array of subobjects (an entry of the header, and the subobject's own value);
 *   - a soft object reference (its path, in the record's asset paths);
 *   - a value holding no object reference at any depth (maps, sets and natively serialized structs included).
 *
 * Cannot hold (the generated structs have no field for those):
 *   - a hard reference to a non-subobject;
 *   - a struct or container holding an object reference.
 */
ENTITY_API bool CanHoldProperty(const UClass& InOwnerClass, const FProperty& InProperty);

/** The subobject fields and arrays of subobjects among InComponentClass's recorded properties (IsSubObjectField, IsSubObjectArrayField). */
ENTITY_API TArray<const FProperty*> GetSubObjectFields(const UClass& InComponentClass);

/**
 * The subobject fields and arrays of subobjects among GetRecordedProperties(InComponentClass, InObjectClass, InSubObjectPropertyPath): those of the
 * component itself for a None InSubObjectPropertyPath (InObjectClass is then InComponentClass), else those of its subobject of InObjectClass at
 * InSubObjectPropertyPath, at any depth.
 */
ENTITY_API TArray<const FProperty*> GetSubObjectFieldsOf(const UClass& InComponentClass, const UClass& InObjectClass, const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

/**
 * InOutHeader's paths read under the names loading now reads their properties under: a segment naming a property that no longer exists
 * under that name, but that a property redirect of its owner's class (or a super) renames, is renamed, as loading reads the saved
 * property into the renamed one.
 *
 * Why: the header keys are strings, and the engine never redirects them. So the engine's redirect table is reused
 * (FindLoadingRedirect), walked one segment at a time, because each segment's class comes from the header. Paths are
 * redirected shallow first: owners before the subobjects under them ("Tan" before "Tan.Dirt").
 *
 * Example: a property redirect on mesh_component renames the material slot field Tan to Beige: a header entry "Tan" is read as "Beige".
 *
 * Edge cases:
 *   - an entry the level's own delta wrote (an operation in InOwnOverrides, when given) wins over an entry already under the new path;
 *   - segments naming no property are kept: their values are not read, as loading drops a property it cannot find.
 *
 * Each entry moves with its class (FEntityMetaDataComponentHeader::SubObjectClasses).
 */
ENTITY_API void RedirectSubObjectPropertyPaths(const UClass& InComponentClass, FEntityMetaDataComponentHeader& InOutHeader, const FOverriddenPropertySet* InOwnOverrides = nullptr);

/**
 * InSubObjectPropertyPath read under its current names as RedirectSubObjectPropertyPaths reads a header's paths, the classes along it taken
 * from InHeader.
 */
ENTITY_API FEntityMetaDataRecordPath RedirectSubObjectPropertyPath(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataRecordPath& InSubObjectPropertyPath);

/** Name of the field of a Verse asset's generated struct that holds its effective asset path. */
ENTITY_API FName GetAssetPathFieldName();

/** FEntityMetaDataSavedComponentHeader::UnrecordedSavedValues, by name. */
ENTITY_API FName GetUnrecordedSavedValuesFieldName();

/**
 * The hash a record keeps for a property's path: "<property>" on a component, "<subobject property path>.<property>" on a subobject at any depth.
 * From the properties' names: case-insensitive, and the same on every machine and build, whatever its TCHAR width (CityHash32 of the
 * lowercased path's UTF-16 bytes).
 */
ENTITY_API uint32 HashPropertyPath(FStringView InPropertyPath);

/**
 * The value a header's unrecorded saved values hold, alone, for a component whose class had no record rules when its level was saved and
 * whose level saved editable values.
 *
 * Why one value instead of one per property: a class without rules records nothing, so every edit would be listed. Should the class have
 * rules since, the level is stale (CollectStaleFields).
 */
ENTITY_API uint32 GetNoRecordRulesMarker();

/** "EntityMetaData_" + InKind + "_" + a 64-bit hash of the lowercased InKey (class paths, and the subobject property paths of a generated struct). */
ENTITY_API FString MakeGeneratedStructName(FStringView InKind, FStringView InKey);

/**
 * MakeGeneratedStructName with InReadable before the hash: "EntityMetaData_" + InKind + "_" + InReadable + "_" + the hash of InKey. Every
 * character of InReadable other than a letter, a digit, '_' or '-' becomes '_', and only its first 200 characters are kept, so the name stays
 * under the FName length limit. The hash alone keeps names of different keys apart.
 *
 * Why: InReadable names the classes a generated struct is made from, so a debugger's row tells which component or subobject it is for.
 *
 * Example: the payload struct of a transform_component is "EntityMetaData_V_transform_component_<hash>".
 */
ENTITY_API FString MakeGeneratedStructName(FStringView InKind, FStringView InReadable, FStringView InKey);

/**
 * The name of every nested struct (a subobject's generated struct, nested in its owner's value), saved in each nested struct's tag:
 * "EntityMetaDataGeneratedStruct_" with a fixed suffix that no other struct name or struct redirect is expected to have.
 */
ENTITY_API FName GetNestedStructName();

/**
 * The transient package generated structs live in: payload structs and test types.
 *
 * Edge case: each layout's nested structs (a class with a set of subobjects below it) live in their own transient package under the
 * generated structs package's path, since every nested struct has the same name (GetNestedStructName).
 *
 * Lifetime: not rooted. It lives while a struct in it does (the garbage collector keeps an object's outer alive); once empty, a garbage
 * collection frees it, and the next call makes it again.
 */
ENTITY_API UPackage* GetGeneratedStructsPackage();

/** Whether InType is a generated struct: in the generated structs package or in one of the layout packages under that package's path. */
ENTITY_API bool IsGeneratedStruct(const UScriptStruct& InType);

/**
 * Makes the struct named InName in InPackage (the generated structs package when null), with the fields InMakeFields creates (owned by the
 * struct, in order). A type already named InName there is renamed away first (see InvalidateGeneratedStructs), so the name always
 * designates the type made last.
 *
 * Not cached: the getters above cache what they make with it. The type is kept alive until the next InvalidateGeneratedStructs, then only
 * by the values of it the entity metadata stores hold.
 *
 * Why exposed: tests need a type whose layout changes under one name, which no class does in place.
 */
ENTITY_API const UScriptStruct* MakeGeneratedStruct(const FString& InName, TFunctionRef<void(UScriptStruct& InOwner, TArray<FProperty*>& OutFields)> InMakeFields, UPackage* InPackage = nullptr);

/** Number of generated structs cached. RegisterComponentRecordRules uses it to tell whether types exist to invalidate; tests read it too. */
ENTITY_API int32 GetNumCachedGeneratedStructs();

/**
 * The class a cached generated struct was generated from: a payload struct's component class, a nested generated struct's subobject class.
 * Null for any other struct, and for a type dropped by InvalidateGeneratedStructs.
 */
ENTITY_API const UClass* GetGeneratedStructSourceClass(const UScriptStruct& InType);

/**
 * The class at InClassPath after class redirects, as a record's reader resolves a class the record names.
 *
 * OutRedirectedPath receives the path after redirects: InClassPath when none applies, None for None.
 *
 * Null when:
 *   - no class is at that path in memory;
 *   - the class is replaced by a newer version (CLASS_NewerVersionExists). Why it counts as no class: loading takes the class at the path,
 *     and a rebuild moves the replaced class off its path in the same step it flags it.
 */
ENTITY_API UClass* FindClassFollowingRedirects(const FTopLevelAssetPath& InClassPath, FTopLevelAssetPath& OutRedirectedPath);

/**
 * FindClassFollowingRedirects of the class InClassPath names (cached per path there): the class of a header entry
 * (FEntityMetaDataComponentHeader::FindSubObjectClass) or of an object a package saves.
 *
 * Edge case: null for an empty path. Game thread only.
 */
ENTITY_API const UClass* FindClassOfPath(const FSoftClassPath& InClassPath);

} // namespace UE::EntityMetaData::Generated

#endif // WITH_EDITORONLY_DATA
