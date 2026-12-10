// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The record rules registry (which properties each component type records) and lookups between record keys, Verse names and properties.
 */

#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "EntityPrefab.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"

#if WITH_EDITORONLY_DATA

#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

namespace UE::EntityMetaData
{

namespace Rules
{

struct FComponentRulesEntry
{
	/** The registration's number (FComponentRecordRulesHandle::Id). */
	uint32 Id = 0;
	TFunction<const UClass*()> GetComponentClass;
	FComponentRecordRulesFactory MakeRules;
};

/**
 * Finds the property a metadata field names, by its Verse-declared name.
 *
 * When: game thread only, as all its callers (saves, readers and the record validations).
 *
 * Why the decode:
 *   - a Verse `var` is reflected under a mangled UE name, so FindPropertyByName on the declared name misses it (e.g. mesh_component's
 *     `var CastShadow<native><epic_internal>:logic` in MeshComponent.native.verse);
 *   - Verse::Names::UEPropToVerseFName decodes a reflected name and returns an unmangled one unchanged, so decoding and comparing every
 *     property covers both kinds in one pass;
 *   - a Verse accessor's value is in a backing property "<mangled public name>__Internal", found by the accessor's name in a second pass
 *     (GetVerseNameOfRecordKey), so that FindPropertyByVerseName(GetVerseNameOfRecordKey(P's name)) is P for every property P.
 *
 * Why the cache: the scan is linear, and saves, readers and the record validations look fields up for every component they visit.
 *
 * Why every compare is case-sensitive: a Verse name is case sensitive (a class may declare both Color and color, reflected under two mangled
 * names), while FName's == and its map hash ignore case. The editor keeps each name's case, so FName::IsEqual with ENameCase::CaseSensitive
 * tells them apart (this code is editor-only).
 */
class FVersePropertyCache
{
	/** The properties of one class, by Verse name, case-sensitively (TVerseNameKeyFuncs). */
	using FPropertiesByVerseName = TMap<FName, FProperty*, FDefaultSetAllocator, Rules::TVerseNameKeyFuncs<FProperty*>>;

public:
	static FProperty* Find(const UClass& InClass, const FName InVerseName)
	{
		check(IsInGameThread());
		if (const FPropertiesByVerseName* ClassProperties = Cache.Find(&InClass))
		{
			if (FProperty* const* Found = ClassProperties->Find(InVerseName))
			{
				return *Found;
			}
		}

		FProperty* Resolved = Resolve(InClass, InVerseName);
		Cache.FindOrAdd(&InClass).Add(InVerseName, Resolved);
		return Resolved;
	}

private:
	static FProperty* Resolve(const UClass& InClass, const FName InVerseName)
	{
		// A property declared in C++ rather than in Verse is reflected under its own name. FindPropertyByName ignores case: its result must
		// have the exact name
		if (FProperty* Direct = InClass.FindPropertyByName(InVerseName); Direct != nullptr && Direct->GetFName().IsEqual(InVerseName, ENameCase::CaseSensitive))
		{
			return Direct;
		}

		for (TFieldIterator<FProperty> It(&InClass, EFieldIterationFlags::IncludeSuper); It; ++It)
		{
			// Global scope: a UE::Verse namespace is also in scope here and would otherwise win the lookup. Case-sensitive: Color and color are
			// two Verse fields
			if (::Verse::Names::UEPropToVerseFName(It->GetFName()).IsEqual(InVerseName, ENameCase::CaseSensitive))
			{
				return *It;
			}
		}

		// Then a Verse accessor's backing property, by the name GetVerseNameOfRecordKey gives it (the accessor's), so that the two lookups are
		// inverses. Last: a property found above keeps winning over an accessor of the same Verse name.
		for (TFieldIterator<FProperty> It(&InClass, EFieldIterationFlags::IncludeSuper); It; ++It)
		{
			if (Rules::GetVerseNameOfRecordKey(It->GetFName()).IsEqual(InVerseName, ENameCase::CaseSensitive))
			{
				return *It;
			}
		}

		return nullptr;
	}

	/**
	 * The found properties, keyed by class identity (object index and serial number), not address.
	 *
	 * Why not the address:
	 *   - readers use this outside saves too;
	 *   - a class replaced by a Verse rebuild can be collected and its memory reused by a new class, which must never find the old class's
	 *     properties.
	 *
	 * Edge cases:
	 *   - entries of replaced classes are never matched again; they are only memory.
	 */
	static TMap<TObjectKey<UClass>, FPropertiesByVerseName> Cache;
};

TMap<TObjectKey<UClass>, FVersePropertyCache::FPropertiesByVerseName> FVersePropertyCache::Cache;

} // namespace Rules

/**
 * The registered rules, in registration order (the first registered wins a tie, see FindComponentRecordRulesClass).
 *
 * Why each entry is allocated separately: it keeps its address while others are added or removed, so the factory
 * FindComponentRecordRulesClass hands out stays valid until its own entry is removed.
 */
static TArray<TUniquePtr<Rules::FComponentRulesEntry>>& GetComponentRules()
{
	static TArray<TUniquePtr<Rules::FComponentRulesEntry>> Entries;
	return Entries;
}

/** See GetComponentRecordRulesRevision. Rules are registered during static initialization and on the game thread. */
static uint32 GComponentRecordRulesRevision = 0;

/** The number of the last registration (FComponentRecordRulesHandle::Id); numbers are never reused. */
static uint32 GLastComponentRulesId = 0;

/**
 * Drops any generated structs (made from the record rules) so the next types follow the rules changed since.
 *
 * When:
 *   - none exist during static initialization, where most rules are registered;
 *   - once some exist, rules change only on the game thread (a module loaded later, a test), never inside a compose.
 */
static void DropTypesMadeFromPreviousRules()
{
	if (Generated::GetNumCachedGeneratedStructs() > 0)
	{
		Generated::InvalidateGeneratedStructs();
	}
}

Rules::FComponentRecordRulesHandle Rules::RegisterComponentRecordRules(TFunction<const UClass*()> InGetComponentClass, FComponentRecordRulesFactory InMakeRules)
{
	// Report rules for a class that already has rules: they are never used (FindComponentRecordRulesClass keeps the first). Classes are
	// resolved only once generated structs exist, since Verse classes are bound after static initialization
	const bool bTypesExist = Generated::GetNumCachedGeneratedStructs() > 0;
	if (const UClass* NewClass = bTypesExist && InGetComponentClass ? InGetComponentClass() : nullptr)
	{
		for (const TUniquePtr<Rules::FComponentRulesEntry>& Entry : GetComponentRules())
		{
			if (Entry->GetComponentClass && Entry->GetComponentClass() == NewClass)
			{
				UE_LOGF(LogEntity, Warning, "Entity metadata: record rules registered again for %ls, which already has rules; the new rules are ignored.", *NewClass->GetPathName());
				break;
			}
		}
	}
	// 0 names no registration (FComponentRecordRulesHandle::IsValid)
	if (++GLastComponentRulesId == 0)
	{
		++GLastComponentRulesId;
	}
	const uint32 Id = GLastComponentRulesId;
	// The entry, the revision bump and the type drop all wait for entity metadata's release (UE::EntityMetaData::Generated::IsMetaDataInUse),
	// as for UnregisterComponentRecordRules: a reader in progress sees one set of rules, the one its types were made under, whether it looks
	// the rules up (FindComponentRecordRulesClass) or uses the types it made. The handle is valid at once; an unregister in the same scope
	// waits behind this registration (deferred work runs in order), so it still removes the entry.
	// Edge case: a second registration for the same class made in the same scope is not reported above (the first is not in the list yet).
	Generated::DeferWhileMetaDataInUse([Entry = Rules::FComponentRulesEntry{ Id, MoveTemp(InGetComponentClass), MoveTemp(InMakeRules) }]() mutable
	{
		GetComponentRules().Add(MakeUnique<Rules::FComponentRulesEntry>(MoveTemp(Entry)));
		++GComponentRecordRulesRevision;
		DropTypesMadeFromPreviousRules();
	});
	return FComponentRecordRulesHandle{ Id };
}

void Rules::UnregisterComponentRecordRules(FComponentRecordRulesHandle InHandle)
{
	if (!InHandle.IsValid())
	{
		return;
	}
	// The entry, the revision bump and the type drop all wait for entity metadata's release: a reader in progress may hold the entry's
	// factory (FindComponentRecordRulesClass) and keeps the rules its types were made under
	Generated::DeferWhileMetaDataInUse([Id = InHandle.Id]()
	{
		// RemoveAll keeps the order of the entries left, which decides ties (FindComponentRecordRulesClass)
		const int32 NumRemoved = GetComponentRules().RemoveAll([Id](const TUniquePtr<Rules::FComponentRulesEntry>& Entry) { return Entry->Id == Id; });
		if (NumRemoved > 0)
		{
			++GComponentRecordRulesRevision;
			DropTypesMadeFromPreviousRules();
		}
	});
}

uint32 Rules::GetComponentRecordRulesRevision()
{
	return GComponentRecordRulesRevision;
}

#if WITH_DEV_AUTOMATION_TESTS
void Tests::Hooks::NotifyComponentRecordRulesChanged()
{
	// As for a registration: deferred while entity metadata is in use, with the drop of the types
	Generated::DeferWhileMetaDataInUse([]()
	{
		++GComponentRecordRulesRevision;
		Generated::InvalidateGeneratedStructs();
	});
}
#endif

const UClass* Rules::FindComponentRecordRulesClass(const UClass& InComponentClass, const FComponentRecordRulesFactory** OutMakeRules)
{
	const Rules::FComponentRulesEntry* Best = nullptr;
	const UClass* BestClass = nullptr;
	int32 BestDepth = -1;
	for (const TUniquePtr<Rules::FComponentRulesEntry>& EntryPtr : GetComponentRules())
	{
		const Rules::FComponentRulesEntry& Entry = *EntryPtr;
		const UClass* RegisteredClass = Entry.GetComponentClass ? Entry.GetComponentClass() : nullptr;
		if (RegisteredClass == nullptr || !InComponentClass.IsChildOf(RegisteredClass))
		{
			continue;
		}

		int32 Depth = 0;
		for (const UStruct* Super = RegisteredClass->GetSuperStruct(); Super != nullptr; Super = Super->GetSuperStruct())
		{
			++Depth;
		}
		if (Depth > BestDepth)
		{
			Best = &Entry;
			BestClass = RegisteredClass;
			BestDepth = Depth;
		}
	}
	if (OutMakeRules != nullptr)
	{
		*OutMakeRules = Best != nullptr ? &Best->MakeRules : nullptr;
	}
	return BestClass;
}

TArray<const UClass*> Rules::GetComponentRecordRulesClasses()
{
	TArray<const UClass*> Classes;
	for (const TUniquePtr<Rules::FComponentRulesEntry>& Entry : GetComponentRules())
	{
		if (!Entry->GetComponentClass)
		{
			continue;
		}
		if (const UClass* RegisteredClass = Entry->GetComponentClass())
		{
			Classes.AddUnique(RegisteredClass);
		}
	}
	return Classes;
}

FName Rules::GetVerseNameOfRecordKey(FName InKey)
{
	// A Verse accessor's value lives in a generated backing property named "<mangled public name>__Internal"; the Verse name is the
	// accessor's: the public name, unmangled. VerseMaterialReflection's GetAccessorStoragePublicName gives the same name, except for an
	// accessor implementing an interface member: it also decodes the interface-qualified name and drops the qualifier, which this key-only
	// function leaves encoded (it has no property to call that function with, and the decode is private to Verse).
	// FindPropertyByVerseName finds the backing property again from the name given here.
	// The key alone cannot tell an accessor's backing property from a plain Verse field whose own name ends in "__Internal": such a field
	// gets the shorter name, and a payload lookup by its declared Verse name (FPayloadSourceValues, FindPayloadValue) misses it.
	// @todo_sg_metadata decide accessor or plain field from the property (whether the class has the accessor's public member), with a
	// property-aware variant for the callers that hold the FProperty, keeping this key-only function for bare keys. Not reachable today: no
	// record rule records a Verse field named "...__Internal" (the rules record fixed visualization names, slot fields and material parameter
	// fields, none of them so named).
	FString Name = InKey.ToString();
	if (Name.RemoveFromEnd(TEXT("__Internal"), ESearchCase::CaseSensitive))
	{
		bool bWasMangled = false;
		const FString PublicName = ::Verse::Names::UEPropToVerseName(Name, &bWasMangled);
		if (bWasMangled)
		{
			return FName(PublicName);
		}
	}

	return ::Verse::Names::UEPropToVerseFName(InKey);
}

FProperty* Rules::FindPropertyByVerseName(const UClass& InClass, FName InVerseName)
{
	return Rules::FVersePropertyCache::Find(InClass, InVerseName);
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
