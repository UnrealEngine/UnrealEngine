// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"

#if WITH_EDITORONLY_DATA

#include "Algo/Sort.h"
#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Containers/StringConv.h"
#include "Entity.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "HAL/IConsoleManager.h"
#include "Hash/CityHash.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

namespace Generated
{

/**
 * The struct name in the tag of every nested struct value: one fixed name shared by every generated nested struct, whatever its fields.
 *
 * Why one shared name: tagged reading reads a saved struct value into a field only when the tag's struct name equals the field's
 * (FStructProperty::CanSerializeFromTypeName) or a Type_Struct core redirect maps it there (ApplyRedirectsToPropertyType). A field's
 * generated struct is made from a class and its subobjects (FGeneratedStructKey), which can differ between save and read (another
 * subobject set, a subobject class renamed or redirected), so a name of its own would fail that check and drop the value. With a shared
 * name the value is read property by property, by name: shared properties are read, saved ones the field lacks are skipped, missing ones
 * keep their default.
 *
 * Example: a subobject saved while its class had Color and Roughness, read after Roughness was removed: tag and field both name
 * EntityMetaDataGeneratedStruct_7C2E9A41, Color is read, Roughness skipped.
 *
 * Why the suffix: core redirects match by short name only, and the lookup is skipped when names already match; the fixed suffix keeps any
 * redirect registered elsewhere from mapping another name to this one (see IsNestedStructNameRedirected). A real struct of the same name
 * would not matter: the fields reading these values are always typed with the generated structs.
 */
static const TCHAR* const NestedStructName = TEXT("EntityMetaDataGeneratedStruct_7C2E9A41");

/**
 * Flags of a duplicated property that would keep tagged serialization from writing it, or that only mean something on an object.
 *
 * @todo_sg_metadata: post-v1, keep an allow-list instead of this list of cleared flags: CPF_ComputedFlags plus the flags the overridable
 * delta serializer needs.
 */
static constexpr EPropertyFlags ClearedFlags = CPF_Transient | CPF_DuplicateTransient | CPF_NonPIEDuplicateTransient | CPF_NonTransactional | CPF_Deprecated | CPF_DevelopmentAssets
	| CPF_SkipSerialization | CPF_Net | CPF_RepNotify | CPF_RepSkip | CPF_Config | CPF_GlobalConfig | CPF_PersistentInstance | CPF_InstancedReference | CPF_ExportObject
	| CPF_ExperimentalExternalObjects | CPF_SaveGame | CPF_EditorOnly;

} // namespace Generated

/** GetLookupCaches, first emptying the rules-derived caches when rules were registered since they were filled. */
static Generated::Private::FLookupCaches& GetLookupCachesForCurrentRules()
{
	Generated::Private::FLookupCaches& Caches = Generated::Private::GetLookupCaches();
	const uint32 Revision = Rules::GetComponentRecordRulesRevision();
	if (Caches.RulesRevision != Revision)
	{
		Generated::Private::ResetRulesDerivedCaches(Caches);
		Caches.RulesRevision = Revision;
	}
	return Caches;
}

/** FindClassFollowingRedirects without the cache: the class at the path after class redirects (RecordLoadingRules::RedirectClassPath). */
static UClass* LookUpClassFollowingRedirects(const FTopLevelAssetPath& InClassPath, FTopLevelAssetPath& OutRedirectedPath)
{
	OutRedirectedPath = RecordLoadingRules::RedirectClassPath(InClassPath);
	return OutRedirectedPath.IsNull() ? nullptr : FindObject<UClass>(OutRedirectedPath);
}

/**
 * Binds the reinstancing notification (NotifyObjectsReinstanced) when the first generated type is made.
 *
 * Why lazily: other modules' delegates are not safe to bind during static init.
 */
static void EnsureBoundToReinstancing()
{
	Generated::Private::FCache& Cache = Generated::Private::GetCache();
	if (!Cache.bBoundToReinstancing)
	{
		Cache.bBoundToReinstancing = true;
		FCoreUObjectDelegates::OnObjectsReinstanced.AddStatic(&Generated::NotifyObjectsReinstanced);
	}
}

/**
 * Whether InClass is its own current version. A replaced class counts as no class: loading takes the class at a path, and a rebuild moves
 * the replaced one off it in the same step. Never drops the generated structs: the caller may hold values or defaults of the current types
 * (ConvertPayload's parent level), which only a rebuild may replace (NotifyObjectsReinstanced).
 */
static bool IsCurrentClass(const UClass& InClass)
{
	return !InClass.HasAnyClassFlags(CLASS_NewerVersionExists);
}

/** The name loading reads a property saved as InSavedName into, for an object of InSourceClass; None when no property redirect renames it. */
static FName FindLoadingRedirect(const UClass& InSourceClass, FName InSavedName)
{
	for (const UStruct* CheckStruct = &InSourceClass; CheckStruct != nullptr; CheckStruct = CheckStruct->GetSuperStruct())
	{
		const FName NewName = FProperty::FindRedirectedPropertyName(CheckStruct, InSavedName);
		if (!NewName.IsNone())
		{
			return NewName;
		}
	}
	return NAME_None;
}

TArray<FName> Generated::Private::FindPreviousLoadingNames(const UClass& InSourceClass, FName InName)
{
	TArray<FName> Names;
	for (const UStruct* CheckStruct = &InSourceClass; CheckStruct != nullptr; CheckStruct = CheckStruct->GetSuperStruct())
	{
		const UPackage* Package = CheckStruct->GetOutermost();
		const FName OuterName = Package == CheckStruct->GetOuter() ? CheckStruct->GetFName() : FName(CheckStruct->GetPathName(Package));
		// No package redirects: they keep the property's name, and a Verse package has one per class
		TArray<FCoreRedirectObjectName> PreviousNames;
		FCoreRedirects::FindPreviousNames(ECoreRedirectFlags::Type_Property, FCoreRedirectObjectName(InName, OuterName, Package->GetFName()), PreviousNames,
			FCoreRedirects::EFindPreviousNamesFlags::SkipImplicitPackageRedirects);
		for (const FCoreRedirectObjectName& Previous : PreviousNames)
		{
			const FName OldName = Previous.ObjectName;
			if (OldName != InName && InSourceClass.FindPropertyByName(OldName) == nullptr && FindLoadingRedirect(InSourceClass, OldName) == InName)
			{
				Names.AddUnique(OldName);
			}
		}
	}
	return Names;
}

/**
 * The property redirects loading applies to an object of InSourceClass, mirrored onto InGeneratedStruct (a type generated from it).
 *
 * Why: the engine's tagged loading then applies them to InGeneratedStruct's bytes, converting values as for the class's objects. It looks a saved
 * name up among the redirects of the struct read and its supers (UStruct::SerializeVersionedTaggedProperties,
 * FProperty::FindRedirectedPropertyName), which for a generated struct (own name, no super) finds none of the class's.
 *
 * Mirrored:
 *   - each field a redirect of the class or a super renames, to its new name. A name the type has no field for drops the saved value, as
 *     loading drops it when the class has no such property;
 *   - each old name loading reads into a field, to that field;
 *   - an element field ("<field>[<element>]") takes the old names of its array field ("<old field>[<element>]").
 *
 * Example: a redirect Speed -> Velocity on the component class gives InGeneratedStruct Speed -> Velocity, so bytes saved with Speed read into
 * Velocity.
 *
 * Edge case: the engine skips the lookup when a saved name is the property it expects next (the type's field order here, the class's
 * order for loading). The orders agree for every redirect whose old name is no longer a property, see
 * KEB_RedirectFromLivePropertyDependsOnSavedOrder in EntityMetaDataKnownEngineBehaviors.h.
 */
static TArray<FCoreRedirect> MakeMirroredRedirects(const UScriptStruct& InGeneratedStruct, const UClass& InSourceClass)
{
	const FName TypePackage = InGeneratedStruct.GetOutermost()->GetFName();
	TArray<FCoreRedirect> Redirects;
	TSet<FName> Mirrored;
	auto Mirror = [&Redirects, &Mirrored, &InGeneratedStruct, TypePackage](FName OldName, FName NewName)
	{
		Redirects.Emplace(ECoreRedirectFlags::Type_Property, FCoreRedirectObjectName(OldName, InGeneratedStruct.GetFName(), TypePackage), FCoreRedirectObjectName(NewName, InGeneratedStruct.GetFName(), TypePackage));
		Mirrored.Add(OldName);
	};

	for (TFieldIterator<FProperty> It(&InGeneratedStruct); It; ++It)
	{
		const FName NewName = FindLoadingRedirect(InSourceClass, It->GetFName());
		if (!NewName.IsNone())
		{
			Mirror(It->GetFName(), NewName);
		}
	}

	for (TFieldIterator<FProperty> It(&InGeneratedStruct); It; ++It)
	{
		const FEntityMetaDataRecordPathSegment Segment(It->GetFName());
		if (Segment.IsElement())
		{
			for (const FName OldField : Generated::Private::FindPreviousLoadingNames(InSourceClass, Segment.Field))
			{
				// An old segment too long for a name cannot be a saved field name: no mirror for it
				FName OldName;
				if (!FEntityMetaDataRecordPathSegment(OldField, Segment.Element).TryMakeName(OldName))
				{
					continue;
				}
				if (!Mirrored.Contains(OldName) && InGeneratedStruct.FindPropertyByName(OldName) == nullptr)
				{
					Mirror(OldName, It->GetFName());
				}
			}
			continue;
		}
		for (const FName OldName : Generated::Private::FindPreviousLoadingNames(InSourceClass, It->GetFName()))
		{
			if (!Mirrored.Contains(OldName) && InGeneratedStruct.FindPropertyByName(OldName) == nullptr)
			{
				Mirror(OldName, It->GetFName());
			}
		}
	}
	return Redirects;
}

/**
 * Records InGeneratedStruct, made from InSourceClass, in the generated structs cache (Generated::Private::FCache) and registers the
 * property redirects mirrored onto it (Generated::Private::SyncMirroredRedirects).
 */
static void RegisterGeneratedStruct(const UScriptStruct* InGeneratedStruct, const UClass& InSourceClass)
{
	Generated::Private::FCache& Cache = Generated::Private::GetCache();
	Cache.Classes.Add(&InSourceClass);
	Cache.Types.Add(const_cast<UScriptStruct*>(InGeneratedStruct));
	Cache.SourceClasses.Add(InGeneratedStruct, &InSourceClass);
	Generated::Private::SyncMirroredRedirects(*InGeneratedStruct, InSourceClass);
}

/**
 * The rules deciding a subobject class's generated struct fields: those registered for the component class, made with the registered
 * class's default object. What they select inside a subobject is shared by every component class they apply to, so one generated struct
 * serves them all.
 */
static TOptional<Rules::FComponentRecordRules> MakeSubObjectRules(const UClass& InComponentClass, const UClass*& OutRulesClass)
{
	const Rules::FComponentRecordRulesFactory* MakeRules = nullptr;
	OutRulesClass = Rules::FindComponentRecordRulesClass(InComponentClass, &MakeRules);
	if (OutRulesClass == nullptr || MakeRules == nullptr)
	{
		return {};
	}
	return (*MakeRules)(*OutRulesClass->GetDefaultObject());
}

/**
 * The field a generated struct holds for a recorded non-subobject property: the property duplicated.
 *
 * Example: a soft object reference (a Verse asset's AssetForEditor) is duplicated as is; the record's bytes refer to its path in the
 * record's asset paths, held by the package's soft object path table (FRecordTables).
 *
 * Null for:
 *   - a hard reference to a non-subobject (logged): the record would hold a path the package saves only as an import; the
 *     GeneratedRecordStructs validation rejects a rule selecting one, and such rules are refused (AreRecordRulesRefused);
 *   - a property whose value would still hold or serialize an object reference (warning): a struct or container of object references,
 *     an instanced struct, a field path, a delegate. A free struct cannot hold it.
 *
 * The refusal rule is CanHoldProperty's. Subobject fields and arrays, which it accepts, never reach MakeField (GetGeneratedStruct makes
 * their fields).
 *
 * @todo_sg_metadata: a hard reference is to be held through the package's import table, should a rule ever need one.
 */
static FProperty* MakeField(UScriptStruct& InOwner, const UClass& InClass, const FProperty& InProperty)
{
	if (!Generated::CanHoldProperty(InClass, InProperty))
	{
		if (CastField<FObjectPropertyBase>(&InProperty) != nullptr)
		{
			// Logged only: the rules selecting it are refused and the component's readers return Unavailable (AreRecordRulesRefused)
			UE_LOGF(LogEntity, Log, "Entity metadata generated structs cannot hold %ls.%ls (%ls): a hard reference to an object that is not a subobject.", *GetNameSafe(InProperty.GetOwnerStruct()), *InProperty.GetName(), *InProperty.GetCPPType());
		}
		else
		{
			UE_LOGF(LogEntity, Warning, "Entity metadata generated structs cannot hold %ls.%ls (%ls): it holds or serializes object references (inside a struct or container, or a type such as an instanced struct, a field path or a delegate).", *GetNameSafe(InProperty.GetOwnerStruct()), *InProperty.GetName(), *InProperty.GetCPPType());
		}
		return nullptr;
	}
	FProperty* Field = CastFieldChecked<FProperty>(FField::Duplicate(&InProperty, &InOwner, InProperty.GetFName()));
	Field->ClearPropertyFlags(Generated::ClearedFlags);
	return Field;
}

/** The field holding the element list of an array of subobjects: its elements' names, in order, under the array's own name. */
static FProperty* MakeElementListField(UScriptStruct& InOwner, const FProperty& InArrayProperty)
{
	FArrayProperty* List = new FArrayProperty(&InOwner, InArrayProperty.GetFName());
	List->AddCppProperty(new FNameProperty(List, InArrayProperty.GetFName()));
	return List;
}

static uint64 HashKey(FStringView InKey)
{
	const FString Lower = FString(InKey).ToLower();
	return CityHash64(reinterpret_cast<const char*>(*Lower), Lower.Len() * sizeof(TCHAR));
}

/**
 * The transient package, inside the generated structs package's path, that holds the generated structs of one layout (see GetGeneratedStruct).
 *
 * Lifetime: not rooted. It lives while a struct in it does (the garbage collector keeps an object's outer alive); once empty, a garbage
 * collection frees it, and the next struct of the layout makes it again.
 */
static UPackage* GetLayoutPackage(const FString& InLayoutName)
{
	const FString Name = FString(Generated::Private::PackageName) / InLayoutName;
	UPackage* Package = FindObject<UPackage>(nullptr, *Name);
	if (Package == nullptr)
	{
		Package = CreatePackage(*Name);
		Package->SetFlags(RF_Transient);
	}
	return Package;
}

/**
 * The package a new nested struct of layout InLayoutName goes in: GetLayoutPackage(InLayoutName), or, when that already holds a nested
 * struct generated since the last invalidation for another key (keys hashing alike, or a class collected and another loaded at its path),
 * the first free LayoutName_1, LayoutName_2... All nested struct types share one name, so the existing type would otherwise be renamed
 * away (MakeGeneratedStruct) while its key still uses it. The package is never saved (see SetSavedTypeName): its name need only be free
 * in memory.
 */
static UPackage* GetFreeLayoutPackage(const FString& InLayoutName)
{
	const Generated::Private::FCache& Cache = Generated::Private::GetCache();
	for (int32 Suffix = 0;; ++Suffix)
	{
		UPackage* Package = GetLayoutPackage(Suffix == 0 ? InLayoutName : FString::Printf(TEXT("%s_%d"), *InLayoutName, Suffix));
		const UScriptStruct* Existing = FindObjectFast<UScriptStruct>(Package, Generated::NestedStructName);
		if (Existing == nullptr || !Cache.SourceClasses.Contains(Existing))
		{
			if (Suffix > 0)
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata generated structs: layout '%ls' is taken by another key; the new type goes in '%ls'.", *InLayoutName, *Package->GetName());
			}
			return Package;
		}
	}
}

/**
 * Makes tagged saving write only InOutNestedGeneratedStruct's short name in its values' struct tags, without the layout package: a struct property
 * saves the struct's path unless the struct names an OriginalType (FStructProperty::SaveTypeName), saved instead; reading compares the
 * tag's name with the field's struct name or original type, the fixed name either way (FStructProperty::CanSerializeFromTypeName). The
 * saved bytes then hold no generated package path, which is transient and differs per layout.
 */
static void SetSavedTypeName(UScriptStruct& InOutNestedGeneratedStruct)
{
#if WITH_METADATA
	static const FName OriginalTypeKey(TEXT("OriginalType"));
	InOutNestedGeneratedStruct.SetMetaData(OriginalTypeKey, Generated::NestedStructName);
#endif
}

/** GetRecordedProperties without the cache. */
static TArray<const FProperty*> ComputeRecordedProperties(const UClass& InComponentClass)
{
	TArray<const FProperty*> Result;
	const Rules::FComponentRecordRulesFactory* MakeRules = nullptr;
	if (Rules::FindComponentRecordRulesClass(InComponentClass, &MakeRules) == nullptr || MakeRules == nullptr)
	{
		return Result;
	}
	const UObject& Defaults = *InComponentClass.GetDefaultObject();
	const Rules::FComponentRecordRules RecordRules = (*MakeRules)(Defaults);
	if (!RecordRules.ShouldRecord)
	{
		return Result;
	}
	for (TFieldIterator<FProperty> It(&InComponentClass); It; ++It)
	{
		if (RecordRules.ShouldRecord(Defaults, **It))
		{
			Result.Add(*It);
		}
	}
	return Result;
}

/**
 * GetRecordedProperties of a subobject (not cached): the properties of InSubObjectClass that the record rules of InComponentClass select,
 * the rules made from the rules class's default object and asked with InSubObjectClass's default object.
 *
 * Edge case: the asset path field of a Verse asset class is always included, whether or not the rules select it (GetAssetPathFieldName).
 */
static TArray<const FProperty*> ComputeRecordedSubObjectProperties(const UClass& InSubObjectClass, const UClass& InComponentClass)
{
	TArray<const FProperty*> Result;
	const UClass* RulesClass = nullptr;
	const TOptional<Rules::FComponentRecordRules> Rules = MakeSubObjectRules(InComponentClass, RulesClass);
	const UObject& Defaults = *InSubObjectClass.GetDefaultObject();
	for (TFieldIterator<FProperty> It(&InSubObjectClass); It; ++It)
	{
		// A Verse asset's effective path is always held (see GetAssetPathFieldName), whether or not the rules select it
		// @todo_sg_metadata: per-subobject-class record rules are to replace this class-specific branch (the subobject class's own rules
		// would select its asset path field)
		if (Generated::Private::IsAssetPathField(InSubObjectClass, **It) || (Rules.IsSet() && Rules->ShouldRecord && Rules->ShouldRecord(Defaults, **It)))
		{
			Result.Add(*It);
		}
	}
	return Result;
}

/**
 * The first property InComponentClass's rules select that is a hard reference to an object that is not a subobject, on InObject or,
 * recursively, its subobjects; null if none. OutWhere gets "<class>.<property>" for the log.
 *
 * Why it is refused: a record cannot hold such a reference. The level's package saves that object only as an import, and the record's bytes
 * refuse hard references (FRecordBytesArchive).
 *
 * Steps:
 *   1. InObject starts as the class default object InDefaults (InSubObjectPropertyPath None).
 *   2. Then the subobjects in its recorded subobject fields and arrays, at their subobject property paths.
 *   3. Only objects inside InDefaults are followed: a field naming another object holds no subobject of the component.
 *
 * Example: rules of a light component select a field Target that holds a hard reference to a mesh asset: Target is returned, OutWhere is
 * "<light class>.Target".
 *
 * Edge case: the walk starts from the class default object. A subobject of another class that only a level puts in a slot is not walked:
 * a hard reference its rules select is not found here (MakeField still leaves such a field out of the generated struct, logged).
 */
static const FProperty* FindRecordedHardReference(const UClass& InComponentClass, const UObject& InDefaults, const UObject& InObject, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, TSet<const UObject*>& InOutVisited, FString& OutWhere)
{
	if (InOutVisited.Contains(&InObject))
	{
		return nullptr;
	}
	InOutVisited.Add(&InObject);
	const UClass& Class = *InObject.GetClass();
	const TArray<const FProperty*> Recorded = Generated::GetRecordedProperties(InComponentClass, Class, InSubObjectPropertyPath);
	for (const FProperty* Property : Recorded)
	{
		const bool bSubObjectField = Generated::IsSubObjectField(Class, *Property);
		const bool bSubObjectArray = Generated::IsSubObjectArrayField(Class, *Property);
		if (CastField<FObjectPropertyBase>(Property) != nullptr && CastField<FSoftObjectProperty>(Property) == nullptr && !bSubObjectField && !bSubObjectArray)
		{
			OutWhere = Class.GetName() + TEXT(".") + Property->GetName();
			return Property;
		}
		// Each child with its subobject property path: "<field>" for a subobject field, "<array field>[<element name>]" for an element
		TArray<TPair<const UObject*, FEntityMetaDataRecordPath>> Children;
		if (bSubObjectField)
		{
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
			{
				Children.Emplace(ObjectProperty->GetObjectPropertyValue_InContainer(&InObject), InSubObjectPropertyPath.Join(Property->GetFName()));
			}
		}
		else if (bSubObjectArray)
		{
			const FArrayProperty* ArrayProperty = CastFieldChecked<FArrayProperty>(Property);
			const FObjectPropertyBase* Inner = CastFieldChecked<FObjectPropertyBase>(ArrayProperty->Inner);
			FScriptArrayHelper Elements(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(&InObject));
			for (int32 Index = 0; Index < Elements.Num(); ++Index)
			{
				const UObject* Element = Inner->GetObjectPropertyValue(Elements.GetRawPtr(Index));
				Children.Emplace(Element, Element != nullptr ? InSubObjectPropertyPath.Join(Property->GetFName(), Element->GetFName()) : FEntityMetaDataRecordPath());
			}
		}
		for (const TPair<const UObject*, FEntityMetaDataRecordPath>& Child : Children)
		{
			if (Child.Key != nullptr && Child.Key->IsIn(&InDefaults))
			{
				if (const FProperty* Found = FindRecordedHardReference(InComponentClass, InDefaults, *Child.Key, Child.Value, InOutVisited, OutWhere))
				{
					return Found;
				}
			}
		}
	}
	return nullptr;
}

/**
 * AreRecordRulesRefused without the cache: whether InComponentClass's record rules select a hard reference to an object that is not a
 * subobject (FindRecordedHardReference). Logs the refusal at Log level.
 *
 * Who reads the answer: the shared reader rules (EntityMetaDataReaders.cpp, SetComponentStatus) answer Unavailable with
 * EIssue::RecordRulesRefused, and the GeneratedRecordStructs record validation reports the same rule as an error.
 *
 * Example: rules of a light component select a field Target holding a hard reference to a mesh asset: refused, and every reader of a light
 * component answers Unavailable.
 */
static bool ComputeRecordRulesRefused(const UClass& InComponentClass)
{
	const UObject* Defaults = InComponentClass.GetDefaultObject(/*bCreateIfNeeded*/ false);
	if (Defaults == nullptr)
	{
		return false;
	}
	TSet<const UObject*> Visited;
	FString Where;
	if (FindRecordedHardReference(InComponentClass, *Defaults, *Defaults, FEntityMetaDataRecordPath(), Visited, Where) == nullptr)
	{
		return false;
	}
	// Editor code runs for UEFN creators: no error and no ensure; the readers say Unavailable
	UE_LOGF(LogEntity, Log, "Entity metadata record rules of %ls are refused: they select %ls, a hard reference to an object that is not a subobject, which a record cannot hold (its package saves that object only as an import). The readers of its components return Unavailable.", *InComponentClass.GetName(), *Where);
	return true;
}

/**
 * The class of the object at InSubObjectPropertyPath: the component's for the empty path, else the class the header's entry names (null when none
 * or not in memory).
 */
static const UClass* FindClassAtSubObjectPropertyPath(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	if (InSubObjectPropertyPath.IsEmpty())
	{
		return &InComponentClass;
	}
	return InHeader.FindSubObjectClass(InSubObjectPropertyPath);
}

/**
 * InHeader's entries nested in the object at InSubObjectPropertyPath, by relative path ("Field", "Field.Sub", "Field[Element]"), with their classes;
 * all of them for the component (the empty path). False when one of their classes is not in memory.
 */
static bool CollectNestedSubObjectClasses(const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, TArray<TPair<FEntityMetaDataRecordPath, const UClass*>>& Out)
{
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : InHeader.SubObjects)
	{
		if (!Pair.Key.IsUnder(InSubObjectPropertyPath))
		{
			continue;
		}
		const FEntityMetaDataRecordPath Relative = Pair.Key.RightChop(InSubObjectPropertyPath.Num());
		const UClass* Class = InHeader.FindSubObjectClass(Pair.Key);
		if (Class == nullptr)
		{
			const FSoftClassPath* ClassPath = InHeader.FindSubObjectClassPath(Pair.Key);
			UE_LOGF(LogEntity, Verbose, "Entity metadata: class '%ls' of subobject '%ls' is not in memory.", ClassPath != nullptr ? *ClassPath->ToString() : TEXT(""), *Pair.Key.ToString());
			return false;
		}
		Out.Emplace(Relative, Class);
	}
	return true;
}

/** The names a property had when loading: its own, then the previous names property redirects give for it (FindPreviousLoadingNames). */
static TArray<FName> GetLoadingNames(const UClass& InOwner, const FProperty& InProperty)
{
	TArray<FName> Names = { InProperty.GetFName() };
	for (const FName Previous : Generated::Private::FindPreviousLoadingNames(InOwner, InProperty.GetFName()))
	{
		Names.AddUnique(Previous);
	}
	return Names;
}

/**
 * For every property recorded on an object of InClass at InSubObjectPropertyPath, and recursively its subobjects, adds to OutPaths the hash of each
 * text its path had mapped to its current path (InSubObjectPropertyPath followed by the property).
 *
 * The texts: each of InPrefixes (one spelling of InSubObjectPropertyPath, each segment under its current or a previous loading name) followed
 * by each loading name of the property (GetLoadingNames), as the path's text (FEntityMetaDataRecordPath::ToString): exactly the text the
 * capture hashes (CollectUnrecordedSavedValues), with no length limit.
 *
 * Example: a mesh component's material slot field Tan, renamed from Paint by a property redirect, holds a wrapper whose field Dirt is
 * recorded: the hashes of "Tan.Dirt" and "Paint.Dirt" both map to the path "Tan.Dirt".
 */
static void AddRecordedPathHashes(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader, const UClass& InClass, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const TArray<FEntityMetaDataRecordPath>& InPrefixes, TMap<uint32, FEntityMetaDataRecordPath>& OutPaths)
{
	const TArray<const FProperty*> Recorded = Generated::GetRecordedProperties(InComponentClass, InClass, InSubObjectPropertyPath);
	for (const FProperty* Property : Recorded)
	{
		const FEntityMetaDataRecordPath CurrentPath = InSubObjectPropertyPath.Join(Property->GetFName());
		const TArray<FName> Names = GetLoadingNames(InClass, *Property);
		for (const FEntityMetaDataRecordPath& Prefix : InPrefixes)
		{
			for (const FName Name : Names)
			{
				OutPaths.FindOrAdd(Generated::HashPropertyPath(Prefix.Join(Name).ToString()), CurrentPath);
			}
		}

		// Each child's path: the property's own for a subobject field, one per element for a subobject array field
		TArray<FEntityMetaDataRecordPath> Children;
		if (Generated::IsSubObjectField(InClass, *Property))
		{
			Children.Add(CurrentPath);
		}
		else if (Generated::IsSubObjectArrayField(InClass, *Property))
		{
			// The elements directly under the owner, as GetGeneratedStruct finds them: one segment more than the owner, an element of this
			// field. The element's name is the key's
			for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : InHeader.SubObjects)
			{
				const FEntityMetaDataRecordPath& Key = Pair.Key;
				if (!Key.IsEmpty() && Key.GetParent() == InSubObjectPropertyPath && Key.GetLast().Field == Property->GetFName() && Key.GetLast().IsElement())
				{
					Children.Add(Key);
				}
			}
		}
		for (const FEntityMetaDataRecordPath& ChildPath : Children)
		{
			const UClass* ChildClass = InHeader.FindSubObjectClass(ChildPath);
			if (ChildClass == nullptr)
			{
				continue;
			}
			// Each spelling of the child's path: each prefix followed by each loading name of the property, with the child's element (None
			// for a field)
			TArray<FEntityMetaDataRecordPath> ChildPrefixes;
			for (const FEntityMetaDataRecordPath& Prefix : InPrefixes)
			{
				for (const FName Name : Names)
				{
					ChildPrefixes.Add(Prefix.Join(Name, ChildPath.GetLast().Element));
				}
			}
			AddRecordedPathHashes(InComponentClass, InHeader, *ChildClass, ChildPath, ChildPrefixes, OutPaths);
		}
	}
}

Generated::Private::FCache& Generated::Private::GetCache()
{
	static FCache Cache;
	return Cache;
}

Generated::Private::FGeneratedStructsKeeper& Generated::Private::GetKeeper()
{
	static FGeneratedStructsKeeper Keeper;
	return Keeper;
}

void Generated::Private::RenameAway(UScriptStruct& InOutGeneratedStruct)
{
	const FName OldName = MakeUniqueObjectName(InOutGeneratedStruct.GetOuter(), UScriptStruct::StaticClass(), *(InOutGeneratedStruct.GetName() + TEXT("_Old")));
	InOutGeneratedStruct.Rename(*OldName.ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
}

Generated::Private::FLookupCaches& Generated::Private::GetLookupCaches()
{
	static FLookupCaches Caches;
	return Caches;
}

void Generated::Private::ResetRulesDerivedCaches(FLookupCaches& OutCaches)
{
	OutCaches.RecordedProperties.Reset();
	OutCaches.SubObjectFields.Reset();
	OutCaches.RulesRefused.Reset();
	OutCaches.RecordedPathsByHash.Reset();
}

void Generated::Private::ResetLookupCaches()
{
	FLookupCaches& Caches = GetLookupCaches();
	ResetRulesDerivedCaches(Caches);
	Caches.ClassesByPath.Reset();
	Caches.RedirectedClassPaths.Reset();
}

bool Generated::Private::SyncMirroredRedirects(const UScriptStruct& InGeneratedStruct, const UClass& InSourceClass)
{
	FCache& Cache = GetCache();
	TArray<FCoreRedirect> Redirects = MakeMirroredRedirects(InGeneratedStruct, InSourceClass);
	TArray<FCoreRedirect>* Previous = Cache.MirroredRedirects.Find(&InGeneratedStruct);
	if (Previous != nullptr ? *Previous == Redirects : Redirects.IsEmpty())
	{
		return false;
	}
	if (Previous != nullptr)
	{
		FCoreRedirects::RemoveRedirectList(*Previous, MirroredRedirectsSource);
		Cache.MirroredRedirects.Remove(&InGeneratedStruct);
	}
	if (!Redirects.IsEmpty())
	{
		FCoreRedirects::AddRedirectList(Redirects, MirroredRedirectsSource);
		Cache.MirroredRedirects.Add(&InGeneratedStruct, MoveTemp(Redirects));
	}
	return true;
}

bool Generated::Private::IsAssetPathField(const UClass& InClass, const FProperty& InProperty)
{
	return InClass.IsChildOf<UVerseAssetPtr>() && InProperty.GetFName() == Generated::GetAssetPathFieldName();
}

bool Generated::Private::HoldsObjectReference(const FProperty& InProperty)
{
	TArray<const FStructProperty*> EncounteredStructProps;
	return InProperty.ContainsObjectReference(EncounteredStructProps, EPropertyObjectReferenceType::Strong | EPropertyObjectReferenceType::Weak | EPropertyObjectReferenceType::Conservative);
}

FName Generated::GetAssetPathFieldName()
{
	return UVerseAssetPtr::GetSoftObjectPathPropertyName();
}

FName Generated::GetUnrecordedSavedValuesFieldName()
{
	return GET_MEMBER_NAME_CHECKED(FEntityMetaDataSavedComponentHeader, UnrecordedSavedValues);
}

uint32 Generated::HashPropertyPath(FStringView InPropertyPath)
{
	const FString Lower = FString(InPropertyPath).ToLower();
	// The hash is saved (FEntityMetaDataSavedComponentHeader::UnrecordedSavedValues), so it is taken over one fixed encoding, UTF-16, rather
	// than over TCHAR bytes, whose width is a build setting (an 8-bit TCHAR build would hash other bytes for the same path). Every build
	// today has a 16-bit TCHAR, where the conversion copies nothing and the bytes are those hashed before: no saved hash changes.
	const auto Utf16 = StringCast<UTF16CHAR>(*Lower, Lower.Len());
	return CityHash32(reinterpret_cast<const char*>(Utf16.Get()), Utf16.Length() * sizeof(UTF16CHAR));
}

uint32 Generated::GetNoRecordRulesMarker()
{
	// Hash of a path no property has (property names have no spaces); a real path colliding only flags a level stale more often, never
	// reads it wrong
	static const uint32 Marker = HashPropertyPath(TEXT("<no record rules>"));
	return Marker;
}

FString Generated::MakeGeneratedStructName(FStringView InKind, FStringView InKey)
{
	return FString::Printf(TEXT("EntityMetaData_%.*s_%016llx"), InKind.Len(), InKind.GetData(), HashKey(InKey));
}

FString Generated::MakeGeneratedStructName(FStringView InKind, FStringView InReadable, FStringView InKey)
{
	// The readable part is cut to a fixed length so that long class names cannot make a name past the FName limit (NAME_SIZE), which fails
	// when the struct or its layout package is named. Cutting is safe: the hash of the whole key keeps the names of different keys apart, and
	// these names are never saved (a record's bytes name only the shared nested struct name), so no reader depends on the full text.
	static constexpr int32 MaxReadableLength = 200;
	FString Readable(InReadable.Left(MaxReadableLength));
	for (TCHAR& Character : Readable)
	{
		if (!FChar::IsAlnum(Character) && Character != TEXT('_') && Character != TEXT('-'))
		{
			Character = TEXT('_');
		}
	}
	return FString::Printf(TEXT("EntityMetaData_%.*s_%s_%016llx"), InKind.Len(), InKind.GetData(), *Readable, HashKey(InKey));
}

FName Generated::GetNestedStructName()
{
	static const FName Name(Generated::NestedStructName);
	return Name;
}

UPackage* Generated::GetGeneratedStructsPackage()
{
	static TWeakObjectPtr<UPackage> Package;
	if (!Package.IsValid())
	{
		UPackage* NewPackage = FindObject<UPackage>(nullptr, Private::PackageName);
		if (NewPackage == nullptr)
		{
			NewPackage = CreatePackage(Private::PackageName);
			NewPackage->SetFlags(RF_Transient);
		}
		Package = NewPackage;
	}
	return Package.Get();
}

bool Generated::IsGeneratedStruct(const UScriptStruct& InType)
{
	const UPackage* Package = InType.GetPackage();
	return Package == GetGeneratedStructsPackage() || Package->GetName().StartsWith(FString(Private::PackageName) + TEXT("/"));
}

const UScriptStruct* Generated::MakeGeneratedStruct(const FString& InName, TFunctionRef<void(UScriptStruct& InOwner, TArray<FProperty*>& OutFields)> InMakeFields, UPackage* InPackage)
{
	check(IsInGameThread());
	// Every generated type is made here, and the reinstancing notification is only needed once a type exists to drop
	EnsureBoundToReinstancing();
	UPackage* Package = InPackage != nullptr ? InPackage : GetGeneratedStructsPackage();
	if (UScriptStruct* Previous = FindObjectFast<UScriptStruct>(Package, *InName))
	{
		Private::RenameAway(*Previous);
	}

	// Kept alive by the keeper until the next invalidation, then by the values of it the stores hold (FGeneratedStructsKeeper)
	UScriptStruct* GeneratedStruct = NewObject<UScriptStruct>(Package, *InName, RF_Public | RF_Transient);
	Private::GetKeeper().Types.Add(GeneratedStruct);
	TArray<FProperty*> Fields;
	InMakeFields(*GeneratedStruct, Fields);
	// AddCppProperty prepends to the property list
	for (int32 Index = Fields.Num() - 1; Index >= 0; --Index)
	{
		GeneratedStruct->AddCppProperty(Fields[Index]);
	}
	GeneratedStruct->SetSuperStruct(nullptr);
	GeneratedStruct->Bind();
	GeneratedStruct->StaticLink(/*bRelinkExistingProperties*/ true);
	return GeneratedStruct;
}

bool Generated::IsSubObjectField(const UClass& InClass, const FProperty& InProperty)
{
	const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(&InProperty);
	if (ObjectProperty == nullptr || CastField<FClassProperty>(&InProperty) != nullptr || InProperty.ArrayDim != 1)
	{
		return false;
	}
	if (InProperty.HasAnyPropertyFlags(CPF_InstancedReference | CPF_PersistentInstance))
	{
		return true;
	}
	const UObject* Defaults = InClass.GetDefaultObject();
	const UObject* Value = Defaults != nullptr && InProperty.GetOwnerStruct() != nullptr && InClass.IsChildOf(InProperty.GetOwnerStruct()) ? ObjectProperty->GetObjectPropertyValue_InContainer(Defaults) : nullptr;
	return Value != nullptr && Value->IsIn(Defaults);
}

bool Generated::IsSubObjectArrayField(const UClass& InClass, const FProperty& InProperty)
{
	const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty);
	const FObjectProperty* Inner = ArrayProperty != nullptr ? CastField<FObjectProperty>(ArrayProperty->Inner) : nullptr;
	if (Inner == nullptr || CastField<FClassProperty>(Inner) != nullptr || InProperty.ArrayDim != 1)
	{
		return false;
	}
	return Inner->HasAnyPropertyFlags(CPF_InstancedReference | CPF_PersistentInstance) || InClass.ShouldUseDynamicSubobjectInstancing();
}

bool Generated::CanHoldProperty(const UClass& InOwnerClass, const FProperty& InProperty)
{
	if (IsSubObjectField(InOwnerClass, InProperty) || IsSubObjectArrayField(InOwnerClass, InProperty))
	{
		return true;
	}
	if (CastField<FSoftObjectProperty>(&InProperty) != nullptr)
	{
		return true;
	}
	return !Private::HoldsObjectReference(InProperty);
}

TArray<const FProperty*> Generated::GetRecordedProperties(const UClass& InComponentClass)
{
	// The lookup caches are the game thread's, as every reader and writer of records
	check(IsInGameThread());
	TMap<TObjectKey<UClass>, TArray<const FProperty*>>& Cache = GetLookupCachesForCurrentRules().RecordedProperties;
	if (const TArray<const FProperty*>* Found = Cache.Find(&InComponentClass))
	{
		return *Found;
	}
	return Cache.Add(&InComponentClass, ComputeRecordedProperties(InComponentClass));
}

bool Generated::AreRecordRulesRefused(const UClass& InComponentClass)
{
	check(IsInGameThread());
	TMap<TObjectKey<UClass>, bool>& Cache = GetLookupCachesForCurrentRules().RulesRefused;
	if (const bool* Found = Cache.Find(&InComponentClass))
	{
		return *Found;
	}
	// Undecided until the class has a default object: not cached, decided again once it exists
	if (InComponentClass.GetDefaultObject(/*bCreateIfNeeded*/ false) == nullptr)
	{
		return false;
	}
	const bool bRefused = ComputeRecordRulesRefused(InComponentClass);
	GetLookupCachesForCurrentRules().RulesRefused.Add(&InComponentClass, bRefused);
	return bRefused;
}

TArray<const FProperty*> Generated::GetRecordedProperties(const UClass& InComponentClass, const UClass& InObjectClass, const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	// The path decides, not the class: a subobject of its component's class is still a subobject
	if (InSubObjectPropertyPath.IsEmpty())
	{
		ensureMsgf(&InObjectClass == &InComponentClass, TEXT("Entity metadata: the recorded properties of a %s component asked for the class %s."), *InComponentClass.GetName(), *InObjectClass.GetName());
		return GetRecordedProperties(InComponentClass);
	}
	return ComputeRecordedSubObjectProperties(InObjectClass, InComponentClass);
}

TArray<const FProperty*> Generated::GetSubObjectFieldsOf(const UClass& InComponentClass, const UClass& InObjectClass, const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	TArray<const FProperty*> Result;
	const TArray<const FProperty*> Recorded = GetRecordedProperties(InComponentClass, InObjectClass, InSubObjectPropertyPath);
	for (const FProperty* Property : Recorded)
	{
		if (IsSubObjectField(InObjectClass, *Property) || IsSubObjectArrayField(InObjectClass, *Property))
		{
			Result.Add(Property);
		}
	}
	return Result;
}

TArray<const FProperty*> Generated::GetSubObjectFields(const UClass& InComponentClass)
{
	check(IsInGameThread());
	if (const TArray<const FProperty*>* Found = GetLookupCachesForCurrentRules().SubObjectFields.Find(&InComponentClass))
	{
		return *Found;
	}
	// Computing fills RecordedProperties but empties no cache: the lookup above synced the rules revision, and computing registers no rules
	TArray<const FProperty*> Fields = GetSubObjectFieldsOf(InComponentClass, InComponentClass, FEntityMetaDataRecordPath());
	GetLookupCachesForCurrentRules().SubObjectFields.Add(&InComponentClass, Fields);
	return Fields;
}

const UScriptStruct* Generated::GetHeaderStruct()
{
	return FEntityMetaDataSavedComponentHeader::StaticStruct();
}

const UScriptStruct* Generated::GetGeneratedStruct(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	check(IsInGameThread());
	const UClass* Class = FindClassAtSubObjectPropertyPath(InComponentClass, InHeader, InSubObjectPropertyPath);
	// A replaced component class has no type, like a class not in memory (the header never names replaced subobject classes:
	// FEntityMetaDataComponentHeader::FindSubObjectClass returns none)
	if (Class == nullptr || !IsCurrentClass(*Class))
	{
		return nullptr;
	}
	TArray<TPair<FEntityMetaDataRecordPath, const UClass*>> NestedSubObjectClasses;
	if (!CollectNestedSubObjectClasses(InHeader, InSubObjectPropertyPath, NestedSubObjectClasses))
	{
		return nullptr;
	}

	Private::FCache& Cache = Private::GetCache();
	const UClass* RulesClass = Rules::FindComponentRecordRulesClass(InComponentClass);
	const bool bPayload = InSubObjectPropertyPath.IsEmpty();
	Private::FGeneratedStructKey Key;
	Key.RulesOwner = bPayload ? &InComponentClass : RulesClass;
	Key.Class = Class;
	Key.bPayload = bPayload;
	// In the order of the relative paths' texts: the order of the cache key, the layout key and the element fields (the order of their tagged
	// properties in the saved bytes). An element's segment text ends with ']', so its order is the same as the joined names' lexical order
	NestedSubObjectClasses.Sort([](const TPair<FEntityMetaDataRecordPath, const UClass*>& A, const TPair<FEntityMetaDataRecordPath, const UClass*>& B) { return FEntityMetaDataRecordPath::LessByText(A.Key, B.Key); });
	for (const TPair<FEntityMetaDataRecordPath, const UClass*>& Entry : NestedSubObjectClasses)
	{
		Key.NestedSubObjectClasses.Add(Generated::Private::FNestedSubObjectClass{ Entry.Key, Entry.Value });
	}
	if (const UScriptStruct* const* Found = Cache.GeneratedStructs.Find(Key))
	{
		return *Found;
	}

	// The layout: the record rules class (the component class for a payload), the class, then each subobject below and its class
	TMap<FEntityMetaDataRecordPath, const UClass*> NestedSubObjectClassesByPath;
	for (const TPair<FEntityMetaDataRecordPath, const UClass*>& Entry : NestedSubObjectClasses)
	{
		NestedSubObjectClassesByPath.Add(Entry.Key, Entry.Value);
	}
	FString LayoutKey = GetPathNameSafe(bPayload ? &InComponentClass : RulesClass) + TEXT("|") + Class->GetPathName();
	for (const TPair<FEntityMetaDataRecordPath, const UClass*>& Entry : NestedSubObjectClasses)
	{
		LayoutKey += FString::Printf(TEXT("|%s=%s"), *Entry.Key.ToString(), *Entry.Value->GetPathName());
	}
	// The layout's name holds its classes, so a debugger's row tells what a struct is for: the component class for a payload
	// ("EntityMetaData_V_<component class>_<hash>"), the record rules class and the subobject class for a nested struct's layout package
	// ("EntityMetaData_N_<rules class>_<subobject class>_<hash>"). Neither name is saved: a record holds its values as bytes, whose struct
	// tags name only a nested struct's type name (SetSavedTypeName), and the package's structured metadata names the record's own struct
	const FString Readable = bPayload ? InComponentClass.GetName() : GetNameSafe(RulesClass) + TEXT("_") + Class->GetName();
	const FString LayoutName = MakeGeneratedStructName(bPayload ? TEXT("V") : TEXT("N"), Readable, LayoutKey);
	// A nested struct's type name is saved in its struct tag: all nested structs share one name, whatever their class and subobjects, so a
	// value is read by field names as loading reads a subobject, the header alone saying which class it is. Each layout's nested struct
	// lives in its own package. A payload struct's name is never saved.
	const FString TypeName = bPayload ? LayoutName : GetNestedStructName().ToString();
	// Null for a payload struct, which MakeGeneratedStruct puts in the shared package (GetGeneratedStructsPackage); a nested struct gets its
	// layout's own package, since every nested struct has the same name (GetNestedStructName)
	UPackage* NestedLayoutPackage = bPayload ? nullptr : GetFreeLayoutPackage(LayoutName);

	// An element segment too long for a field name: no struct can hold the layout (the level reads not representable at capture, a decode
	// fails)
	for (const TPair<FEntityMetaDataRecordPath, const UClass*>& Entry : NestedSubObjectClasses)
	{
		if (Entry.Key.Num() == 1 && !Entry.Key[0].FitsInName())
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata: the array element '%ls' under '%ls' has a segment too long for a field name: no generated struct.", *Entry.Key.ToString().Left(200), *InSubObjectPropertyPath.ToString());
			return nullptr;
		}
	}
	const UScriptStruct* GeneratedStruct = MakeGeneratedStruct(TypeName, [&](UScriptStruct& InOwner, TArray<FProperty*>& OutFields)
	{
		const TArray<const FProperty*> Recorded = GetRecordedProperties(InComponentClass, *Class, InSubObjectPropertyPath);
		for (const FProperty* Property : Recorded)
		{
			if (IsSubObjectField(*Class, *Property))
			{
				// The subobject the header names at its path; none for an empty field
				const FEntityMetaDataRecordPath ChildPath = InSubObjectPropertyPath.Join(Property->GetFName());
				if (const UScriptStruct* ChildGeneratedStruct = NestedSubObjectClassesByPath.Contains(Property->GetFName()) ? GetGeneratedStruct(InComponentClass, InHeader, ChildPath) : nullptr)
				{
					FStructProperty* Field = new FStructProperty(&InOwner, Property->GetFName());
					Field->Struct = const_cast<UScriptStruct*>(ChildGeneratedStruct);
					OutFields.Add(Field);
				}
				continue;
			}
			if (IsSubObjectArrayField(*Class, *Property))
			{
				OutFields.Add(MakeElementListField(InOwner, *Property));
				// One field per element the header names directly under the array, keyed by element name; deeper entries belong to their
				// elements
				for (const TPair<FEntityMetaDataRecordPath, const UClass*>& Entry : NestedSubObjectClasses)
				{
					const FEntityMetaDataRecordPath& Relative = Entry.Key;
					if (Relative.Num() != 1)
					{
						continue;
					}
					if (Relative[0].Field != Property->GetFName() || !Relative[0].IsElement())
					{
						continue;
					}
					// The element's field is named after its whole segment ("Details[D0]"); every element segment of the layout fits a name,
					// checked before the struct is made
					FName ElementFieldName;
					if (!Relative[0].TryMakeName(ElementFieldName))
					{
						continue;
					}
					if (const UScriptStruct* ElementGeneratedStruct = GetGeneratedStruct(InComponentClass, InHeader, InSubObjectPropertyPath.Join(Relative)))
					{
						FStructProperty* ElementField = new FStructProperty(&InOwner, ElementFieldName);
						ElementField->Struct = const_cast<UScriptStruct*>(ElementGeneratedStruct);
						OutFields.Add(ElementField);
					}
				}
				continue;
			}
			if (FProperty* Field = MakeField(InOwner, *Class, *Property))
			{
				OutFields.Add(Field);
			}
		}
	}, NestedLayoutPackage);
	if (!bPayload)
	{
		SetSavedTypeName(*const_cast<UScriptStruct*>(GeneratedStruct));
	}
	Cache.GeneratedStructs.Add(Key, GeneratedStruct);
	RegisterGeneratedStruct(GeneratedStruct, *Class);
	for (const TPair<FEntityMetaDataRecordPath, const UClass*>& Entry : NestedSubObjectClasses)
	{
		Cache.Classes.Add(Entry.Value);
	}
	return GeneratedStruct;
}

const UScriptStruct* Generated::GetPayloadStruct(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader)
{
	return GetGeneratedStruct(InComponentClass, InHeader, FEntityMetaDataRecordPath());
}

FEntityMetaDataRecordPath Generated::RedirectSubObjectPropertyPath(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	const UClass* Owner = &InComponentClass;
	FEntityMetaDataRecordPath Result;
	bool bChanged = false;
	for (FEntityMetaDataRecordPathSegment Segment : InSubObjectPropertyPath)
	{
		// The owner's class knows the property: an element segment is redirected by its array field's name, its element name kept
		if (Owner != nullptr && Owner->FindPropertyByName(Segment.Field) == nullptr)
		{
			const FName NewField = FindLoadingRedirect(*Owner, Segment.Field);
			if (!NewField.IsNone())
			{
				Segment.Field = NewField;
				bChanged = true;
			}
		}
		Result = Result.Join(Segment);
		Owner = InHeader.FindSubObjectClass(Result);
	}
	return bChanged ? Result : InSubObjectPropertyPath;
}

void Generated::RedirectSubObjectPropertyPaths(const UClass& InComponentClass, FEntityMetaDataComponentHeader& InOutHeader, const FOverriddenPropertySet* InOwnOverrides)
{
	if (InOutHeader.SubObjects.IsEmpty())
	{
		return;
	}
	// Shallow first: owners before the subobjects under them ("Tan" before "Tan.Dirt"), so each path's owners are already under their new
	// paths; a fixed order among siblings (LessByDepthThenText), whatever the map's order
	TArray<FEntityMetaDataRecordPath> SubObjectPropertyPaths;
	InOutHeader.SubObjects.GetKeys(SubObjectPropertyPaths);
	Algo::Sort(SubObjectPropertyPaths, &FEntityMetaDataRecordPath::LessByDepthThenText);
	const FMapProperty* MapProperty = CastFieldChecked<FMapProperty>(FEntityMetaDataSavedComponentHeader::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FEntityMetaDataSavedComponentHeader, SubObjects)));
	const FOverriddenPropertyNode* MapNode = InOwnOverrides != nullptr ? InOwnOverrides->GetRootOverriddenPropertyNode().FindNode(FOverriddenPropertyNodeID(MapProperty)) : nullptr;
	auto HasOwnOperation = [MapNode, MapProperty](const FEntityMetaDataRecordPath& Path)
	{
		const FOverriddenPropertyNode* Node = MapNode != nullptr ? MapNode->FindNode(FOverriddenPropertyNodeID::FromMapKey(MapProperty->KeyProp, &Path)) : nullptr;
		return Node != nullptr && Node->GetOperation() != EOverriddenPropertyOperation::None;
	};
	for (const FEntityMetaDataRecordPath& Path : SubObjectPropertyPaths)
	{
		const FEntityMetaDataRecordPath NewPath = RedirectSubObjectPropertyPath(InComponentClass, InOutHeader, Path);
		if (NewPath == Path)
		{
			continue;
		}
		FEntityMetaDataSavedComponentSubObjectEntry Entry = InOutHeader.SubObjects.FindAndRemoveChecked(Path);
		FSoftClassPath EntryClass;
		const bool bHasClass = InOutHeader.SubObjectClasses.RemoveAndCopyValue(Path, EntryClass);
		if (!InOutHeader.SubObjects.Contains(NewPath) || HasOwnOperation(Path))
		{
			InOutHeader.SubObjects.Add(NewPath, MoveTemp(Entry));
			// The entry moves with its class
			if (bHasClass)
			{
				InOutHeader.SubObjectClasses.Add(NewPath, MoveTemp(EntryClass));
			}
			else
			{
				InOutHeader.SubObjectClasses.Remove(NewPath);
			}
		}
	}
}

const UClass* Generated::GetGeneratedStructSourceClass(const UScriptStruct& InType)
{
	const TObjectKey<UClass>* Class = Private::GetCache().SourceClasses.Find(&InType);
	return Class != nullptr ? Class->ResolveObjectPtr() : nullptr;
}

const TMap<uint32, FEntityMetaDataRecordPath>& Generated::Private::GetRecordedPathsByHash(const UClass& InComponentClass, const FEntityMetaDataComponentHeader& InHeader)
{
	check(IsInGameThread());
	static const TMap<uint32, FEntityMetaDataRecordPath> Empty;
	const UScriptStruct* PayloadStruct = GetPayloadStruct(InComponentClass, InHeader);
	if (PayloadStruct == nullptr)
	{
		return Empty;
	}
	TMap<TObjectKey<UScriptStruct>, TMap<uint32, FEntityMetaDataRecordPath>>& Cache = GetLookupCachesForCurrentRules().RecordedPathsByHash;
	if (const TMap<uint32, FEntityMetaDataRecordPath>* Found = Cache.Find(PayloadStruct))
	{
		return *Found;
	}

	TMap<uint32, FEntityMetaDataRecordPath> PropertyPathsByHash;
	AddRecordedPathHashes(InComponentClass, InHeader, InComponentClass, FEntityMetaDataRecordPath(), { FEntityMetaDataRecordPath() }, PropertyPathsByHash);
	// Same cache as above: GetLookupCachesForCurrentRules synced the rules revision, and computing registers no rules
	return GetLookupCachesForCurrentRules().RecordedPathsByHash.Add(PayloadStruct, MoveTemp(PropertyPathsByHash));
}

UClass* Generated::FindClassFollowingRedirects(const FTopLevelAssetPath& InClassPath, FTopLevelAssetPath& OutRedirectedPath)
{
	if (InClassPath.IsNull())
	{
		OutRedirectedPath = FTopLevelAssetPath();
		return nullptr;
	}
	check(IsInGameThread());

	TMap<FTopLevelAssetPath, TPair<FTopLevelAssetPath, TWeakObjectPtr<UClass>>>& Cache = Private::GetLookupCaches().ClassesByPath;
	if (const TPair<FTopLevelAssetPath, TWeakObjectPtr<UClass>>* Found = Cache.Find(InClassPath))
	{
		// A class replaced by a Verse rebuild no longer sits at its path: looked up again below
		UClass* Class = Found->Value.Get();
		if (Class != nullptr && IsCurrentClass(*Class))
		{
			OutRedirectedPath = Found->Key;
			return Class;
		}
	}

	UClass* Class = LookUpClassFollowingRedirects(InClassPath, OutRedirectedPath);
	Private::GetLookupCaches().RedirectedClassPaths.Add(InClassPath, OutRedirectedPath);
	if (Class != nullptr && IsCurrentClass(*Class))
	{
		Cache.Add(InClassPath, TPair<FTopLevelAssetPath, TWeakObjectPtr<UClass>>(OutRedirectedPath, Class));
		return Class;
	}
	Cache.Remove(InClassPath);
	return nullptr;
}

int32 Generated::GetNumCachedGeneratedStructs()
{
	return Private::GetCache().GeneratedStructs.Num();
}

} // namespace UE::EntityMetaData

const UClass* UE::EntityMetaData::Generated::FindClassOfPath(const FSoftClassPath& InClassPath)
{
	if (InClassPath.IsNull())
	{
		return nullptr;
	}
	// A class path names a top-level object: no subobject path. Never a class replaced by a newer version: FindClassFollowingRedirects
	// returns none
	ensureMsgf(InClassPath.GetSubPathString().IsEmpty(), TEXT("Entity metadata: the class path '%s' names a subobject."), *InClassPath.ToString());
	FTopLevelAssetPath RedirectedPath;
	return FindClassFollowingRedirects(InClassPath.GetAssetPath(), RedirectedPath);
}

#endif // WITH_EDITORONLY_DATA
