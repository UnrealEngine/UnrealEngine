// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Templates/TypeHash.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GCObject.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"

class UClass;
class UScriptStruct;
class FProperty;
struct FEntityMetaDataComponentHeader;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Generated::Private
{

/**
 * The properties the record rules currently record on a component of InComponentClass with the subobjects InHeader names, at every
 * depth: key = HashPropertyPath of a property's path, value = its current path ("Field" or "<subobject property path>.Field"). Each path is
 * also hashed under its segments' old names from property redirects, so a value saved under an old name maps to the current path.
 *
 * Cached per payload struct: the reference is valid only until the next generated-structs lookup, compose, rules registration or
 * redirect refresh, so the one caller (CollectStaleFields) uses it at once. Not exported for that reason.
 */
const TMap<uint32, FEntityMetaDataRecordPath>& GetRecordedPathsByHash(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader);

/**
 * The previous names loading reads into property InName of InSourceClass: each old name a property redirect of InSourceClass or a super
 * gives that is not a property of InSourceClass and that loading redirects back to InName.
 *
 * Example: a redirect Speed -> Velocity on InSourceClass, which has no property Speed any more: { Speed } for Velocity.
 */
TArray<FName> FindPreviousLoadingNames(const UClass& InSourceClass, FName InName);

} // namespace UE::EntityMetaData::Generated::Private

namespace UE::EntityMetaData
{

namespace Generated::Private
{

/**
 * Keeps alive every type MakeGeneratedStruct made since the last invalidation. Types have no RF_Standalone and nothing else the GC sees
 * references them: an outer keeps no inner alive, and FCache holds raw pointers. Their packages are not rooted: the GC keeps an object's
 * outer alive, so a package lives while a type in it does, and an empty one is freed.
 * Emptied by InvalidateGeneratedStructs: a dropped type then lives only while values of it do (the stores report their values' types,
 * FEntityMetaDataStore::AddReferencedObjects), so a GC frees it once those values were composed again.
 */
class FGeneratedStructsKeeper : public FGCObject
{
public:
	TSet<TObjectPtr<UScriptStruct>> Types;

	virtual void AddReferencedObjects(FReferenceCollector& InCollector) override
	{
		InCollector.AddReferencedObjects(Types);
	}

	virtual FString GetReferencerName() const override
	{
		return TEXT("UE::EntityMetaData::Generated::Private::FGeneratedStructsKeeper");
	}
};

static const TCHAR* const PackageName = TEXT("/Temp/EntityMetaDataTypes");

/** A subobject nested in a generated struct's object, as FGeneratedStructKey lists it: where it is and its class. */
struct FNestedSubObjectClass
{
	/** The subobject's path relative to the generated struct's object: "Field", "Field.Sub" or "Field[Element]". */
	FEntityMetaDataRecordPath RelativePath;
	/** The subobject's class, by object key so a collected and reallocated class never matches. */
	TObjectKey<UClass> Class;

	bool operator==(const FNestedSubObjectClass& Other) const
	{
		return RelativePath == Other.RelativePath && Class == Other.Class;
	}
};

/**
 * What a generated struct is made from, by object key so a collected and reallocated class never matches: the class, its nested subobjects
 * (relative paths and classes), and whose record rules decide its fields: the component class for a payload struct (rules are asked with
 * its default object and may keep fields per component class), the record rules class for a nested struct (one struct serves every
 * component class of the type).
 */
struct FGeneratedStructKey
{
	TObjectKey<UClass> RulesOwner;
	TObjectKey<UClass> Class;
	bool bPayload = false;
	TArray<FNestedSubObjectClass, TInlineAllocator<4>> NestedSubObjectClasses;

	bool operator==(const FGeneratedStructKey& Other) const
	{
		return RulesOwner == Other.RulesOwner && Class == Other.Class && bPayload == Other.bPayload && NestedSubObjectClasses == Other.NestedSubObjectClasses;
	}

	friend uint32 GetTypeHash(const FGeneratedStructKey& InKey)
	{
		uint32 Hash = HashCombineFast(GetTypeHash(InKey.RulesOwner), GetTypeHash(InKey.Class));
		Hash = HashCombineFast(Hash, uint32(InKey.bPayload));
		for (const FNestedSubObjectClass& Entry : InKey.NestedSubObjectClasses)
		{
			Hash = HashCombineFast(Hash, HashCombineFast(GetTypeHash(Entry.RelativePath), GetTypeHash(Entry.Class)));
		}
		return Hash;
	}
};

/**
 * Every type generated since the last invalidation (kept alive by GetKeeper), with their source classes so reinstancing one of those
 * classes drops the types (NotifyObjectsReinstanced).
 */
struct FCache
{
	TMap<FGeneratedStructKey, const UScriptStruct*> GeneratedStructs;
	TMap<TObjectKey<UScriptStruct>, TObjectKey<UClass>> SourceClasses;
	/** The property redirects mirrored onto each type (see SyncMirroredRedirects), as registered with FCoreRedirects. */
	TMap<TObjectKey<UScriptStruct>, TArray<FCoreRedirect>> MirroredRedirects;
	TSet<TObjectKey<UClass>> Classes;
	TArray<TWeakObjectPtr<UScriptStruct>> Types;
	int32 NumInvalidations = 0;

	/** See GetRecordReadRevision. */
	uint32 Revision = 0;

	bool bBoundToReinstancing = false;
};

FCache& GetCache();

/** Made on first use, by MakeGeneratedStruct on the game thread, once the garbage collector exists. */
FGeneratedStructsKeeper& GetKeeper();

/**
 * Renames a generated struct to the first free "<name>_Old_<n>" in its package, freeing the name for the next type; the renamed type is
 * otherwise untouched, so its values stay readable.
 */
void RenameAway(UScriptStruct& InOutGeneratedStruct);

/**
 * Per-class or per-path answers the readers would otherwise recompute for every component of every record. Game thread only: the
 * accessors check it. Dropped with the generated structs (InvalidateGeneratedStructs): a Verse rebuild replaces their classes.
 */
struct FLookupCaches
{
	/** GetRecordedProperties, per component class. Depends on the record rules: emptied when rules were registered since (RulesRevision). */
	TMap<TObjectKey<UClass>, TArray<const FProperty*>> RecordedProperties;

	/** GetSubObjectFields, per component class: derived from RecordedProperties and emptied with it. */
	TMap<TObjectKey<UClass>, TArray<const FProperty*>> SubObjectFields;

	/** AreRecordRulesRefused, per component class: derived from RecordedProperties and emptied with it. */
	TMap<TObjectKey<UClass>, bool> RulesRefused;

	/**
	 * GetRecordedPathsByHash, per payload struct (a component class with its subobjects). Derived from the record rules and property
	 * redirects: emptied with RecordedProperties and when the redirects are refreshed.
	 */
	TMap<TObjectKey<UScriptStruct>, TMap<uint32, FEntityMetaDataRecordPath>> RecordedPathsByHash;

	/** The record rules revision (GetComponentRecordRulesRevision) the caches derived from the rules were filled under (ResetRulesDerivedCaches). */
	uint32 RulesRevision = 0;

	/**
	 * FindClassFollowingRedirects, per record path: the redirected path and the class found there. Only found classes are kept (a class
	 * can load later at a path empty now). Also emptied by RefreshMirroredPropertyRedirects: a runtime redirect changes where a path leads.
	 */
	TMap<FTopLevelAssetPath, TPair<FTopLevelAssetPath, TWeakObjectPtr<UClass>>> ClassesByPath;

	/**
	 * Every class path FindClassFollowingRedirects was asked for on the game thread (found or not) and where redirects led it then; emptied
	 * only with the generated structs (ResetLookupCaches). RefreshMirroredPropertyRedirects compares it with where redirects lead now
	 * (UpdateRedirectedClassPaths); a change notifies whoever composed with the old answer (GetRecordReadRevision).
	 */
	TMap<FTopLevelAssetPath, FTopLevelAssetPath> RedirectedClassPaths;
};

FLookupCaches& GetLookupCaches();

/** Empties the caches derived from the record rules; shared by a rules change and the generated structs being dropped. */
void ResetRulesDerivedCaches(FLookupCaches& OutCaches);

/** Empties every lookup cache: the ones derived from the record rules (ResetRulesDerivedCaches), and the class lookups by path. */
void ResetLookupCaches();

/** Whether InProperty is the asset path field (GetAssetPathFieldName) of InClass, a Verse asset wrapper class (UVerseAssetPtr). */
bool IsAssetPathField(const UClass& InClass, const FProperty& InProperty);

static const TCHAR* const MirroredRedirectsSource = TEXT("EntityMetaDataGeneratedStructs");

/**
 * Brings the property redirects mirrored onto InGeneratedStruct up to date with the redirects registered now on InSourceClass and its supers.
 *
 * Example: a property redirect on vehicle_component renames Speed to Velocity. The redirect Speed -> Velocity is registered under
 * InGeneratedStruct's name too, so the engine's tagged loading reads a saved Speed into the struct's Velocity field. When the class's
 * redirect is removed, the mirrored one is removed too.
 *
 * @return Whether the redirects mirrored onto the type changed.
 */
bool SyncMirroredRedirects(const UScriptStruct& InGeneratedStruct, const UClass& InSourceClass);

/**
 * Whether a property, once in a generated struct, holds a reference the record's bytes cannot hold, anywhere inside structs and
 * containers (FRecordBytesArchive refuses hard, weak and lazy references).
 *
 * The engine's answer (FProperty::ContainsObjectReference), which also counts:
 *   - what natively serialized types write (an instanced struct's type, a field path's owner, a delegate's object);
 *   - with Conservative, a native serializer that does not declare what it writes.
 *
 * Edge cases:
 *   - A soft object pointer answers true (the engine counts it as weak): callers holding one at the top level check it first.
 *   - The engine walks linked properties: InProperty must belong to a linked struct or class (loaded classes and the engine structs
 *     generated structs duplicate fields from are).
 */
bool HoldsObjectReference(const FProperty& InProperty);

} // namespace Generated::Private

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
