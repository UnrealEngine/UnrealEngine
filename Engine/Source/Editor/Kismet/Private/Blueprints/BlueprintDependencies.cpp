// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprints/BlueprintDependencies.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookDependencyContext.h"
#include "Engine/Blueprint.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "HAL/FileManager.h"
#include "Hash/Blake3.h"
#include "IO/IoHash.h"
#include "JsonObjectConverter.h"
#include "JsonObjectGraph/Stringify.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Optional.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "UObject/ICookInfo.h"
#include "UObject/StructOnScope.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#if WITH_VERSE_VM
#include "UObject/VerseValueProperty.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Character.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/Package.h"
#endif

DEFINE_LOG_CATEGORY(LogCookBlueprint);

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlueprintDependencies)

/*
	BLUEPRINT DEPENDENCIES DESIGN

	This file is meant to capture external dependencies of a blueprint so that it can
	be reliably recooked when its (cook time) inputs change. Dependencies of the blueprint
	are categorized as (1) native classes, (2) native structures, or (3) assets. Native classes 
	and native structs are canonized as strings for the purpose of comparison. Asset dependencies 
	have their file contents hashed. There is ample opportunity for optimization here, but
	there is even more ample opportunity for false positives and negatives. The current emphasis
	is on simplicity, durability and correctness, at the possible expense of raw throughput.

	Some notes on engine facilities we cannot (yet?) use:
	::GetSchemaHash(UStruct*) does not include default values (for either scriptstructs or classes)
		nor does it include any detection of versioning logic in user's (C++) serialize(FArchive&) 
		routines
	FAssetPackageData::GetPackageSavedHash could be used for uasset based dependencies, but is hard to access
		and long term is imprecise (e.g. many changes to an asset do not have effects
		on dependents)

	@todo - include detection of custom object versions published by native class dependencies
	@todo - include detection of custom object versions published by native scriptstruct dependencies? The payoff here may be small
*/

#define UE_STORE_DEPENDENCY_SNAPSHOT 0

namespace UE::Private
{
constexpr int32 BlueprintCookDependenciesVersion = 8;

// Members tagged with this metadata hold unstable values that must not contribute to identity hashes.
static const FName NAME_IgnoreForMemberInitializationTest("IgnoreForMemberInitializationTest");

// gathering helpers:
static void GetAllImportedObjects(
	TConstArrayView<const UObject*> Roots, 
	TArray<const UObject*>& OutImports, 
	TSet<FName>& OutSoftImports,
	TSet<FName>& OutTagNames);

static void GetAllImportedObjects(const UBlueprint* ForBP, TArray<const UObject*>& OutImports, TSet<FName>& OutSoftImports, TSet<FName>& OutTagNames);

// helpers for handling transitiveness of dependencies (e.g. if i use a struct, i also depend on its member structs):
static void AddStructDependencyImpl(const UScriptStruct* Struct, TSet<const UScriptStruct*>& ReferencedStructs);
static void AddClassDependencyImpl(const UClass* Class, TSet<const UClass*>& ReferencedClasses);

// returns all the dependencies of a bp, for recording/generating a snapshot of dependencies:
static void GetAllDependencies(
	const UBlueprint* ForBP, 
	TArray<FName>& AssetDependencies, 
	TArray<const UClass*>& NativeClassDependencies,
	TArray<const UScriptStruct*>& NativeStructDependencies,
	TArray<const UEnum*>& NativeEnumDependencies,
	TArray<FName>& GameplayTagsArray);

// Native struct and class canonization:
static FString HashNativeStruct(const UScriptStruct* Struct);
static FString HashNativeEnum(const UEnum* Enum);
static FString HashNativeClass( const UClass* NativeClass);
// Signature functions outside the class that its delegate properties and function parameters use:
static void AddExternalDelegateSignatures(const UClass* NativeClass, TArray<const UObject*>& RootObjects);
// Asset canonization:
static FString HashPackageFile(FName PackageName);

// cache of dependency hashes, so they repeatedly recalculated:
struct FBPDependencyCacheEntry
{
	FString Hash;
#if UE_STORE_DEPENDENCY_SNAPSHOT
	FUtf8String Source;
#endif
};

class FBPDependencyCache
{
public:
	static bool TryGetCachedHash(const UClass* Class, FString& OutHash);
	static bool TryGetCachedHash(const UScriptStruct* Struct, FString& OutHash);
	static bool TryGetCachedHash(FName PackageName, FString& OutHash);

	static FString StoreHash(const UClass* Class, FString Hash, FUtf8String Source = {});
	static FString StoreHash(const UScriptStruct* Struct, FString Hash, FUtf8String Source = {});
	static FString StoreHash(FName PackageName, FString Hash, FUtf8String Source = {});

	// Serializes the hash COMPUTATION (the UE::JsonObjectGraph::Stringify in HashNativeClass/HashNativeStruct).
	// Stringify is not safe to run on multiple threads at once: it serializes UObject graphs, and
	// FText::SerializeText temporarily toggles a serialized FText's ETextFlag bits during save, so two threads
	// stringifying class/struct CDOs that reference common FText state race on those flags (confirmed by the
	// Windows race detector). Cache reads stay fully concurrent under CacheLock; callers take ComputeLock only on
	// a miss, re-check the cache, and single-flight the actual Stringify. Lock order is always ComputeLock then
	// CacheLock, never the reverse.
	static FCriticalSection ComputeLock;

	// Returns whether the key has a cached hash; bOutEqual is then whether it equals ExpectedHash.
	static bool TryCompareCachedHash(const UClass* Class, const FString& ExpectedHash, bool& bOutEqual);
	static bool TryCompareCachedHash(const UScriptStruct* Struct, const FString& ExpectedHash, bool& bOutEqual);
	static bool TryCompareCachedHash(FName PackageName, const FString& ExpectedHash, bool& bOutEqual);

private:
	static FRWLock CacheLock;

	static FBPDependencyCache& GetCache();
	static TUniquePtr<FBPDependencyCache> GBPDependencyCache;

	/** The cached hash of Key, or null if it has none. The caller holds CacheLock. */
	template <typename KeyType>
	static const FString* FindHashInLock(const TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key);
	template <typename KeyType>
	static bool TryGetHash(const TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key, FString& OutHash);
	// Compares under CacheLock, so a hit copies nothing.
	template <typename KeyType>
	static bool TryCompareHash(const TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key, const FString& ExpectedHash, bool& bOutEqual);
	template <typename KeyType>
	static FString StoreHash(TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key, FString&& Hash, FUtf8String&& Source);

	TMap<const UClass*, FBPDependencyCacheEntry> ClassToHash;
	TMap<const UScriptStruct*, FBPDependencyCacheEntry> StructToHash;
	TMap<FName, FBPDependencyCacheEntry> PackageToHash;
	bool bCacheDisabled = false;

#if WITH_DEV_AUTOMATION_TESTS
public:
	/**
	 * Turns the cache on where it is off (outside the cook commandlet). On destruction the cache is turned off again
	 * and what was stored meanwhile is dropped. Does nothing where the cache is on.
	 */
	class FScopedEnableForTest
	{
	public:
		FScopedEnableForTest();
		~FScopedEnableForTest();
		/** Whether the cache was off before this scope. */
		bool WasDisabled() const { return bWasDisabled; }

	private:
		bool bWasDisabled = false;
	};
#endif
};

// Filesystem helper:
static bool ReadBytesFromFile(const TCHAR* Filename, TArray64<uint8>& OutBytes);
// Fail caching helper:
static void NotCacheable(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context);
// Main implementation, validate and generate are pairs, as are load and save:
static void ValidateBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context);
static void GenerateBlueprintDependencies(const UBlueprint* ForBP, FBlueprintDependencies& OutDependencies);
static bool LoadBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context, FBlueprintDependencies& OutDependencies);
static void SaveBPCookDepenenciesImpl(FCbWriter& Writer, const FBlueprintDependencies& Dependencies);
}

static void UE::Private::GetAllImportedObjects(
	TConstArrayView<const UObject*> Roots, 
	TArray<const UObject*>& OutImports, 
	TSet<FName>& OutSoftImports,
	TSet<FName>& OutTagNames)
{
	// This function just gathers all of the UObjects the Root objects (or their inners)
	// depend upon. Inners are not currently tested for reachability. Tautological self reference
	// (e.g. I depend on myself or I depend on my inner) are not reported - only external objects:
	struct FExternalReferenceFinder : public FArchiveUObject
	{
		FExternalReferenceFinder(const UObject* Obj, TSet<const UObject*>& InReferences, const TSet<const UObject*>& InRoots)
			: FArchiveUObject()
			, SearchRoots(InRoots)
			, References(InReferences)
		{
			SetIsPersistent(true); // to avoid transient properties - these often contain unstable caches which cannot be used in key calculation!
			SetIsSaving(true);
			SetShouldSkipCompilingAssets(true);
			SetWantBinaryPropertySerialization(true);
			SetUseUnversionedPropertySerialization(true);
			SetShouldSkipUpdateCustomVersion(true);
			ArIsModifyingWeakAndStrongReferences = true;
			ArIsObjectReferenceCollector = true;
			ArShouldSkipBulkData = true;
			if (Obj->HasAnyFlags(RF_ClassDefaultObject))
			{
				Obj->GetClass()->SerializeDefaultObject((UObject*)Obj, *this);
			}
			else
			{
				((UObject*)Obj)->Serialize(*this);
			}
		}

	private:
		bool ShouldTraverseProperty()
		{
			FProperty* SerializedProperty = GetSerializedProperty();
			if (!SerializedProperty || !SerializedProperty->HasAnyPropertyFlags(CPF_Transient))
			{
				return true;
			}
			return false;
		}

		// Skipping here prunes the property's whole value, including references nested in its containers and structs.
		virtual bool ShouldSkipProperty(const FProperty* InProperty) const override
		{
			return FArchiveUObject::ShouldSkipProperty(InProperty)
				// Transient data isn't saved and isn't part of the Blueprint's identity, so skip it in CDO defaults too.
				|| InProperty->HasAnyPropertyFlags(CPF_Transient)
				|| InProperty->HasMetaData(NAME_IgnoreForMemberInitializationTest);
		}

		virtual FArchive& operator<<(FLazyObjectPtr& Value) override { return ShouldTraverseProperty() ? FArchiveUObject::operator<<(Value) : *this; }
		virtual FArchive& operator<<(FObjectPtr& Value) override { return ShouldTraverseProperty() ? FArchiveUObject::operator<<(Value) : *this; }
		virtual FArchive& operator<<(FWeakObjectPtr& Value) override { return ShouldTraverseProperty() ? FArchiveUObject::operator<<(Value) : *this; }

		virtual FArchive& operator<<(UObject*& ObjRef) override
		{
			if (ShouldTraverseProperty() &&
				ObjRef != nullptr &&
				// uht objects are tagged as RF_Transient but they 'are native' 
				// so still referencable:
				(!ObjRef->HasAnyFlags(RF_Transient) || ObjRef->IsNative()) &&
				!ObjRef->IsA<UPackage>() &&
				!IsInRoots(ObjRef))
			{
				References.Add(ObjRef);
			}

			return *this;
		}

		bool IsInRoots(const UObject* Obj)
		{
			const UObject* Iter = Obj;
			while(Iter)
			{
				if(SearchRoots.Contains(Iter))
				{
					return true;
				}
				Iter = Iter->GetOuter();
			}
			return false;
		}

		const TSet<const UObject*>& SearchRoots;
		TSet<const UObject*>& References;
	};

	TSet<const UObject*> RootSet(Roots);
	TSet<const UObject*> Result;
	TArray<const UObject*> Objects;

	// The native classes in a blueprint's super chain reference the same objects for every blueprint, and serializing them
	// is a large part of gathering a blueprint's dependencies during a cook, so their references are gathered once per
	// class without roots and filtered against the roots of each blueprint. Like FBPDependencyCache this is only done
	// when cooking. The entries are weak because the class or a referenced object can be replaced and collected (e.g.
	// a CDO on hot reload); such an entry is gathered again.
	struct FNativeClassReferences
	{
		FWeakObjectPtr Class;
		TArray<FWeakObjectPtr> References;
	};
	static FRWLock NativeClassReferencesLock;
	static TMap<const UClass*, FNativeClassReferences> NativeClassReferences;
	static const bool bCacheNativeClassReferences = IsRunningCookCommandlet();
	const auto AppendNativeClassReferences = [&Result, &RootSet](const UClass* NativeClass)
	{
		if (!bCacheNativeClassReferences)
		{
			FExternalReferenceFinder References(NativeClass, Result, RootSet);
			return;
		}

		const auto AppendOutsideRoots = [&Result, &RootSet](const UObject* Reference)
		{
			for (const UObject* Iter = Reference; Iter; Iter = Iter->GetOuter())
			{
				if (RootSet.Contains(Iter))
				{
					return;
				}
			}
			Result.Add(Reference);
		};

		{
			FReadScopeLock ReadScope(NativeClassReferencesLock);
			const FNativeClassReferences* Cached = NativeClassReferences.Find(NativeClass);
			if (Cached && Cached->Class.Get() == NativeClass && Algo::AllOf(Cached->References, [](const FWeakObjectPtr& Reference) { return Reference.IsValid(); }))
			{
				for (const FWeakObjectPtr& Reference : Cached->References)
				{
					AppendOutsideRoots(Reference.Get());
				}
				return;
			}
		}

		TSet<const UObject*> ClassReferences;
		const TSet<const UObject*> NoRoots;
		FExternalReferenceFinder References(NativeClass, ClassReferences, NoRoots);
		FNativeClassReferences Entry{ .Class = NativeClass };
		Entry.References.Reserve(ClassReferences.Num());
		for (const UObject* Reference : ClassReferences)
		{
			AppendOutsideRoots(Reference);
			Entry.References.Emplace(Reference);
		}
		FWriteScopeLock WriteScope(NativeClassReferencesLock);
		NativeClassReferences.Add(NativeClass, MoveTemp(Entry));
	};

	for(const UObject* Obj : Roots)
	{
		GetObjectsWithOuter(Obj, (TArray<UObject*>&)Objects, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
		Objects.Add(Obj);

		// include any class's super struct chain for reference finding,
		// I'm doing this specifically to gather inherited structure 
		// dependencies..
		if(const UClass* AsClass = Cast<UClass>(Obj))
		{
			const UClass* Iter = AsClass->GetSuperClass();
			while(Iter)
			{
				Objects.Add(Iter);
				Iter = Iter->GetSuperClass();
			}
		}
	}

	for(const UObject* Obj: Objects)
	{
		const UClass* AsClass = Cast<UClass>(Obj);
		if (AsClass && AsClass->HasAnyClassFlags(CLASS_Native) && AsClass->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn))
		{
			AppendNativeClassReferences(AsClass);
			continue;
		}

		FExternalReferenceFinder References(Obj, Result, RootSet);

		if (const UK2Node_CallFunction* Node = Cast<UK2Node_CallFunction>(Obj))
		{
			int PinIndex = 0;
			while (const UEdGraphPin* Pin = Node->GetPinAt(PinIndex))
			{
				++PinIndex;

				const FEdGraphPinType& PinType = Pin->PinType;
				const UScriptStruct* PinStruct = Cast<UScriptStruct>(PinType.PinSubCategoryObject);
				
				if(PinStruct != FGameplayTag::StaticStruct())
				{
					continue;
				}

				FString DefaultValue = Pin->GetDefaultAsString();

				if (DefaultValue.IsEmpty())
				{
					continue;
				}
				
				FGameplayTag Tag;
				PinStruct->ImportText(*DefaultValue, &Tag, nullptr, 0, nullptr, PinStruct->GetName(), false);
				OutTagNames.Add(Tag.GetTagName());
			}
		}
	}
	
	OutImports = Result.Array();
}

static void UE::Private::GetAllImportedObjects( const UBlueprint* ForBP, TArray<const UObject*>& OutImports, TSet<FName>& OutSoftImports, TSet<FName>& OutTagNames)
{
	return GetAllImportedObjects({ForBP, ForBP->GeneratedClass, ForBP->GeneratedClass->GetDefaultObject(false) }, OutImports, OutSoftImports, OutTagNames);
}

static void UE::Private::AddStructDependencyImpl(const UScriptStruct* Struct, TSet<const UScriptStruct*>& ReferencedStructs)
{
	bool bWasAlreadyPresent = false;
	ReferencedStructs.Add(Struct, &bWasAlreadyPresent);
	if(bWasAlreadyPresent)
	{
		return;
	}
	
	// add aggregate structs, and their aggregate structs - and their super structs
	for (TFieldIterator<FStructProperty> It(Struct, EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		AddStructDependencyImpl(It->Struct, ReferencedStructs);
	}

	const UScriptStruct* Super = Cast<UScriptStruct>(Struct->GetSuperStruct()); // can't be castchecked only because we may have a null super
	if(Super)
	{
		AddStructDependencyImpl(Super, ReferencedStructs);
	}
}

static void UE::Private::AddClassDependencyImpl(const UClass* Class, TSet<const UClass*>& ReferencedClasses)
{
	const UClass* Iter = Class;
	while (Iter)
	{
		bool bWasAlreadyPresent = false;
		ReferencedClasses.Add(Iter, &bWasAlreadyPresent);
		if (bWasAlreadyPresent)
		{
			return;
		}

		Iter = Iter->GetSuperClass();
	}
}

static void UE::Private::GetAllDependencies(
	const UBlueprint* ForBP,
	TArray<FName>& AssetDependencies, 
	TArray<const UClass*>& NativeClassDependencies,
	TArray<const UScriptStruct*>& NativeStructDependencies,
	TArray<const UEnum*>& NativeEnumDependencies,
	TArray<FName>& GameplayTagsArray)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::GetAllDependencies);

	// gather all references in the BP, its class, and the CDO, along with any subobjects:
	TArray<const UObject*> ImportedObjects;
	TSet<FName> ReferencedAssets;
	TSet<FName> TagNames;
	GetAllImportedObjects(ForBP, ImportedObjects, ReferencedAssets, TagNames);

	// honor transitive dependencies - e.g. inherited classes, inherited structs, aggregate structs
	// for now all class and struct references are fully transitive:
	TSet<const UScriptStruct*> ReferencedStructs;
	TSet<const UClass*> ReferencedClasses;
	for(const UObject* Object : ImportedObjects)
	{
		const UPackage* Package = Object->GetPackage();
		if(const UClass* AsClass = Cast<UClass>(Object))
		{
			AddClassDependencyImpl(AsClass, ReferencedClasses);
		}
		else if(const UScriptStruct* AsStruct = Cast<UScriptStruct>(Object))
		{
			AddStructDependencyImpl(AsStruct, ReferencedStructs);
		}
		else if(const UFunction* AsFunction = Cast<UFunction>(Object))
		{
			AddClassDependencyImpl(AsFunction->GetOwnerClass(), ReferencedClasses);
		}
		else if(const UEnum* AsEnum = Cast<UEnum>(Object))
		{
			// Enum entries are baked into bytecode as literals, so a native enum is a dependency in its own right
			if (Package->HasAnyPackageFlags(PKG_CompiledIn))
			{
				NativeEnumDependencies.AddUnique(AsEnum);
			}
			else
			{
				ReferencedAssets.Add(Package->GetFName());
			}
		}
		else if (!Package->HasAnyPackageFlags(PKG_CompiledIn))
		{
			ReferencedAssets.Add(Package->GetFName());
		}
	}

	// process classes and structs, categorize them as native or asset:
	for(const UClass* Class : ReferencedClasses)
	{
		if (Class->HasAnyClassFlags(CLASS_Native))
		{
			NativeClassDependencies.Add(Class);
		}
		else
		{
			ReferencedAssets.Add(Class->GetPackage()->GetFName());
		}
	}

	for(const UScriptStruct* Struct : ReferencedStructs)
	{
		if(Struct->StructFlags & STRUCT_Native)
		{
			NativeStructDependencies.Add(Struct);
		}
		else
		{
			ReferencedAssets.Add(Struct->GetPackage()->GetFName());
		}
	}
	
	AssetDependencies = ReferencedAssets.Array();

	// give the arrays stable order - noisey arrays will be obnoxious for
	// memoization/distribution:
	const auto SortTopLevelObject = [](const UObject& ObjA, const UObject& ObjB)
	{
		ensure(ObjA.GetOuter()->IsA<UPackage>());
		ensure(ObjB.GetOuter()->IsA<UPackage>());
		// sort by packagename/objectname:
		const FName PackageNameA = ObjA.GetOuter()->GetFName();
		const FName PackageNameB = ObjB.GetOuter()->GetFName();
		if(PackageNameA == PackageNameB)
		{
			return ObjA.GetFName().LexicalLess(ObjB.GetFName());
		}
		else
		{
			return PackageNameA.LexicalLess(PackageNameB);
		}
	};
	NativeStructDependencies.Sort(SortTopLevelObject);
	NativeClassDependencies.Sort(SortTopLevelObject);
	NativeEnumDependencies.Sort(SortTopLevelObject);
	AssetDependencies.Sort([](FName A, FName B)
	{
		return A.LexicalLess(B);
	});

	GameplayTagsArray = TagNames.Array();
	GameplayTagsArray.Sort(FNameLexicalLess());
}

static FString UE::Private::HashNativeEnum(const UEnum* Enum)
{
	FBlake3 Hasher;
	for (int32 Index = 0; Index < Enum->NumEnums(); ++Index)
	{
		const FString EntryName = Enum->GetNameStringByIndex(Index);
		const int64 EntryValue = Enum->GetValueByIndex(Index);
		// The terminator frames each name so two entry lists cannot share a byte stream
		Hasher.Update(*EntryName, EntryName.NumBytesWithNull());
		Hasher.Update(&EntryValue, sizeof(EntryValue));
	}
	return LexToString(Hasher.Finalize());
}

static FString UE::Private::HashNativeStruct(const UScriptStruct* Struct)
{
	// The hash calculated in this function is cached. So only the first package asking for it calculates it
	// Other packages will retrieve the cached value. To calculate the hash we might go through pointers
	// and this will be detected by the package tracker and create package dependencies. But only the first package
	// calculating the hash will have those dependencies and since the first package doing the calculation is not always
	// the same we end up with non deterministic dependencies.
	// If accessing the dereferenced object is relevant, the hash should change so tracking those dependencies is useless anyway.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::HashNativeStruct);
	// Read-locked fast path: concurrent cache hits never block each other.
	FString CachedHash;
	if (FBPDependencyCache::TryGetCachedHash(Struct, CachedHash))
	{
		return CachedHash;
	}

	FScopeLock ComputeScope(&FBPDependencyCache::ComputeLock);
	if (FBPDependencyCache::TryGetCachedHash(Struct, CachedHash))
	{
		return CachedHash;
	}

	check(Struct->StructFlags & STRUCT_Native);
	FUtf8String StringifiedStruct = UE::JsonObjectGraph::Stringify(
		{Struct}, 
		FJsonStringifyOptions(EJsonStringifyFlags::FilterEditorOnlyData));

	// JsonObjectGraph doesn't support const UStruct*/void* pairs,
	// so use another json routine to get identity for default values
	// shortcomings here are that we aren't getting much info about 
	// native serialize overrides (inc. custom version bumps)

	// Filter out IgnoreForMemberInitializationTest as we know those values
	// will change every time the structure is reconstructed - without this
	// then types that have side effects in their ctor will always report
	// as changed:
	FJsonObjectConverter::CustomExportCallback ExportCb = FJsonObjectConverter::CustomExportCallback::CreateLambda(
		[](FProperty* Prop, const void* Data) -> TSharedPtr<FJsonValue>
		{
			if (Prop->HasMetaData(NAME_IgnoreForMemberInitializationTest))
			{
				return MakeShared<FJsonValueString>(TEXT("")); // export unstable members as the empty string
			}

			return {};
		});
	FStructOnScope Defaults(Struct);
	FString DefaultValues;
	FJsonObjectConverter::UStructToJsonObjectString(Struct, Defaults.GetStructMemory(), DefaultValues,
		/*CheckFlags = */ 0, 
		/*SkipFlags =*/ 0, 
		/*int32 Indent =*/ 0, 
		&ExportCb);
	StringifiedStruct.Append(DefaultValues);

	FBlake3 Hash;
	Hash.Update(*StringifiedStruct, StringifiedStruct.NumBytesWithNull());
	FString Result = LexToString(Hash.Finalize());

	return FBPDependencyCache::StoreHash(Struct, MoveTemp(Result), MoveTemp(StringifiedStruct));
}

namespace UE::Private
{
// Stringify runs saving Serialize on the live default object and its subobjects, and some overrides write state when
// saving (USplineComponent::LastAuthority). Subclass hashes are delta encoded against these objects, so the values the
// stringify changed are written back before the hash is published.
class FDefaultObjectSnapshot
{
public:
	explicit FDefaultObjectSnapshot(const UObject* InDefaultObject);
	~FDefaultObjectSnapshot();
	UE_NONCOPYABLE(FDefaultObjectSnapshot);

	/**
	 * Writes back every property whose value changed since the snapshot. Changes that cannot be undone are warnings.
	 * @return The number of values that could not be restored.
	 */
	int32 Restore(const UClass* HashedClass) const;

private:
	struct FSavedValue
	{
		UObject* Object = nullptr;
		const FProperty* Property = nullptr;
		void* Value = nullptr;
		/** Text of the live value when the snapshot was taken. Empty for values compared by bytes. */
		FString Text;
	};

	static bool ShouldSnapshotProperty(const FProperty* Property);
	static bool IsComparedByBytes(const FProperty* Property);
	static FString ExportValue(const FProperty* Property, const void* Value);
	static bool HasChanged(const FSavedValue& SavedValue);

	const UObject* DefaultObject = nullptr;
	int32 NumSubobjects = 0;
	TArray<FSavedValue> SavedValues;
};

// Stringify writes sparse class data only if it exists, and loading a blueprint child creates it for its native parent.
// The cook creates it up front on the game thread, because UClass::CreateSparseClassData is not thread safe.
static bool NeedsSparseClassDataCreation(const UClass* Class);
static void CreateSparseClassDataForNativeClasses();
static bool bCookSparseClassDataCreated = false;
}

UE::Private::FDefaultObjectSnapshot::FDefaultObjectSnapshot(const UObject* InDefaultObject)
	: DefaultObject(InDefaultObject)
{
	if (!DefaultObject)
	{
		return;
	}

	TArray<UObject*> Objects;
	GetObjectsWithOuter(DefaultObject, Objects, EGetObjectsFlags::IncludeNestedObjects);
	NumSubobjects = Objects.Num();
	Objects.Add(const_cast<UObject*>(DefaultObject));
	for (UObject* Object : Objects)
	{
		for (TFieldIterator<FProperty> PropertyIt(Object->GetClass()); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (ShouldSnapshotProperty(Property))
			{
				const void* LiveValue = Property->ContainerPtrToValuePtr<void>(Object);
				void* Value = Property->AllocateAndInitializeValue();
				Property->CopyCompleteValue(Value, LiveValue);
				SavedValues.Add({ Object, Property, Value, IsComparedByBytes(Property) ? FString() : ExportValue(Property, LiveValue) });
			}
		}
	}
}

UE::Private::FDefaultObjectSnapshot::~FDefaultObjectSnapshot()
{
	for (const FSavedValue& SavedValue : SavedValues)
	{
		SavedValue.Property->DestroyAndFreeValue(SavedValue.Value);
	}
}

bool UE::Private::FDefaultObjectSnapshot::ShouldSnapshotProperty(const FProperty* Property)
{
	// Serialize cannot change delegate bindings and the hash does not depend on them. Verse VM properties do not
	// support ExportText.
#if WITH_VERSE_VM
	if (IsVerseProperty(Property))
	{
		return false;
	}
#endif
	return !Property->IsA<FDelegateProperty>() && !Property->IsA<FMulticastDelegateProperty>();
}

bool UE::Private::FDefaultObjectSnapshot::IsComparedByBytes(const FProperty* Property)
{
	// Bitfield bools share storage with other members.
	return Property->HasAnyPropertyFlags(CPF_IsPlainOldData) && !Property->IsA<FBoolProperty>();
}

FString UE::Private::FDefaultObjectSnapshot::ExportValue(const FProperty* Property, const void* Value)
{
	// The ExportText test FJsonStringifyImpl::WriteIdentifierAndValueToJson uses for deltas.
	FString Text;
	for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
	{
		const uint8* Element = static_cast<const uint8*>(Value) + Index * Property->GetElementSize();
		Property->ExportText_Direct(Text, Element, Element, nullptr, PPF_ForDiff);
	}
	return Text;
}

bool UE::Private::FDefaultObjectSnapshot::HasChanged(const FSavedValue& SavedValue)
{
	const FProperty* Property = SavedValue.Property;
	const void* LiveValue = Property->ContainerPtrToValuePtr<void>(SavedValue.Object);
	if (IsComparedByBytes(Property))
	{
		return FMemory::Memcmp(SavedValue.Value, LiveValue, Property->GetSize()) != 0;
	}

	// Compared with the live text from the snapshot, not with the copy: a struct copy assignment can skip members that
	// identify the containing object (FDataflowInstance::Owner), so the copy does not export the same text as the original.
	return !ExportValue(Property, LiveValue).Equals(SavedValue.Text, ESearchCase::CaseSensitive);
}

int32 UE::Private::FDefaultObjectSnapshot::Restore(const UClass* HashedClass) const
{
	int32 NumNotRestored = 0;
	for (const FSavedValue& SavedValue : SavedValues)
	{
		if (!HasChanged(SavedValue))
		{
			continue;
		}

		// This also reverts a write made by another thread during the stringify. Default objects are not written
		// during a cook save, and the game thread is either hashing or waiting on the hashing ParallelFor.
		SavedValue.Property->CopyCompleteValue(SavedValue.Property->ContainerPtrToValuePtr<void>(SavedValue.Object), SavedValue.Value);
		if (HasChanged(SavedValue))
		{
			UE_LOGF(LogCookBlueprint, Warning, "Could not restore %ls.%ls after hashing native class %ls.",
				*SavedValue.Object->GetPathName(), *SavedValue.Property->GetName(), *HashedClass->GetPathName());
			++NumNotRestored;
		}
		else
		{
			UE_LOGF(LogCookBlueprint, Verbose, "Restored %ls.%ls after hashing native class %ls.",
				*SavedValue.Object->GetPathName(), *SavedValue.Property->GetName(), *HashedClass->GetPathName());
		}
	}

	if (DefaultObject)
	{
		TArray<UObject*> Objects;
		GetObjectsWithOuter(DefaultObject, Objects, EGetObjectsFlags::IncludeNestedObjects);
		UE_CLOGF(Objects.Num() > NumSubobjects, LogCookBlueprint, Warning, "Hashing native class %ls created subobjects (%d), which cannot be undone.",
			*HashedClass->GetPathName(), Objects.Num() - NumSubobjects);
	}
	return NumNotRestored;
}

bool UE::Private::NeedsSparseClassDataCreation(const UClass* Class)
{
	// The condition under which GetSparseClassData(ArchetypeIfNull) creates the data instead of returning the archetype's:
	const UScriptStruct* SparseClassDataStruct = Class->GetSparseClassDataStruct();
	return SparseClassDataStruct
		&& SparseClassDataStruct != Class->GetSparseClassDataArchetypeStruct()
		&& !const_cast<UClass*>(Class)->GetSparseClassData(EGetSparseClassDataMethod::ReturnIfNull);
}

void UE::Private::CreateSparseClassDataForNativeClasses()
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::CreateSparseClassDataForNativeClasses);

	int32 NumCreated = 0;
	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		// Creating a class's data creates its supers' missing data first, so it copies from supers in their final state.
		if (ClassIt->HasAnyClassFlags(CLASS_Native) && NeedsSparseClassDataCreation(*ClassIt))
		{
			ClassIt->GetSparseClassData(EGetSparseClassDataMethod::ArchetypeIfNull);
			++NumCreated;
		}
	}
	UE_CLOGF(NumCreated > 0, LogCookBlueprint, Verbose, "Created sparse class data for %d native classes.", NumCreated);
}

static void CollectExternalDelegateSignatures(const FProperty* Property, const UClass* NativeClass, TArray<const UObject*>& OutSignatures)
{
	const UFunction* Signature = nullptr;
	if (const FDelegateProperty* DelegateProperty = CastField<FDelegateProperty>(Property))
	{
		Signature = DelegateProperty->SignatureFunction;
	}
	else if (const FMulticastDelegateProperty* MulticastProperty = CastField<FMulticastDelegateProperty>(Property))
	{
		Signature = MulticastProperty->SignatureFunction;
	}
	else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		CollectExternalDelegateSignatures(ArrayProperty->Inner, NativeClass, OutSignatures);
	}
	else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
	{
		CollectExternalDelegateSignatures(SetProperty->ElementProp, NativeClass, OutSignatures);
	}
	else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
	{
		CollectExternalDelegateSignatures(MapProperty->KeyProp, NativeClass, OutSignatures);
		CollectExternalDelegateSignatures(MapProperty->ValueProp, NativeClass, OutSignatures);
	}
	else if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		CollectExternalDelegateSignatures(OptionalProperty->GetValueProperty(), NativeClass, OutSignatures);
	}

	if (Signature && !Signature->IsIn(NativeClass))
	{
		OutSignatures.AddUnique(Signature);
	}
}

static void UE::Private::AddExternalDelegateSignatures(const UClass* NativeClass, TArray<const UObject*>& RootObjects)
{
	// A dynamic delegate declared at file scope is a UDelegateFunction of the script package, so the stringify of the
	// class writes only its path; a Blueprint event bound to the delegate takes its parameters from that signature.
	TArray<const UObject*> Signatures;
	for (TFieldIterator<FProperty> PropertyIt(NativeClass, EFieldIteratorFlags::ExcludeSuper); PropertyIt; ++PropertyIt)
	{
		CollectExternalDelegateSignatures(*PropertyIt, NativeClass, Signatures);
	}
	for (TFieldIterator<UFunction> FunctionIt(NativeClass, EFieldIteratorFlags::ExcludeSuper); FunctionIt; ++FunctionIt)
	{
		for (TFieldIterator<FProperty> ParameterIt(*FunctionIt); ParameterIt; ++ParameterIt)
		{
			CollectExternalDelegateSignatures(*ParameterIt, NativeClass, Signatures);
		}
	}
	Signatures.Sort([](const UObject& A, const UObject& B) { return A.GetPathName() < B.GetPathName(); });
	RootObjects.Append(Signatures);
}

static FString UE::Private::HashNativeClass( const UClass* NativeClass)
{
	// The hash calculated in this function is cached. So only the first package asking for it calculates it
	// Other packages will retrieve the cached value. To calculate the hash we might go through pointers
	// and this will be detected by the package tracker and create package dependencies. But only the first package
	// calculating the hash will have those dependencies and since the first package doing the calculation is not always
	// the same we end up with non deterministic dependencies.
	// If accessing the dereferenced object is relevant, the hash should change so tracking those dependencies is useless anyway.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::HashNativeClass);
	FString CachedHash;
	if (FBPDependencyCache::TryGetCachedHash(NativeClass, CachedHash))
	{
		return CachedHash;
	}

	FScopeLock ComputeScope(&FBPDependencyCache::ComputeLock);
	if (FBPDependencyCache::TryGetCachedHash(NativeClass, CachedHash))
	{
		return CachedHash;
	}

	// We're using UE::JsonObjectGraph because it is robust compared to ExportText and
	// the other core level facilities. Exporting a class to text using ExportText has
	// always produced an empty object, which is not meaningful. JsonObjectGraph::Stringify
	// will provide identity for the UClass:
	const UObject* DefaultObject = nullptr;
	// Sparse class data is created lazily, the first time a child class (e.g. a Blueprint class) is constructed in
	// this process, and Stringify only writes it when it exists. Create it up front so the hash does not depend on
	// whether a child class happened to load before the first request for this class's hash.
	if (NativeClass->GetSparseClassDataStruct())
	{
		const_cast<UClass*>(NativeClass)->GetOrCreateSparseClassData();
	}

	TArray<const UObject*> RootObjects;
	if(NativeClass->HasAnyClassFlags(CLASS_Transient))
	{
		RootObjects = {NativeClass};
	}
	else
	{
		DefaultObject = NativeClass->GetDefaultObject(false);
		RootObjects = {NativeClass, DefaultObject};

		// Stringify writes only what the roots reference, and a default subobject a constructor creates without storing it
		// in a property is referenced by nothing, yet every child class default object instances it and the cooked child
		// exports it. The subobjects are roots of their own so adding or removing one changes the hash. Editor-only ones never
		// reach a cooked child, and one a constructor destroyed is garbage until the next purge, so neither takes part. A
		// subobject a property does reference is written a second time as a root; the hash is computed once per class.
		if (DefaultObject)
		{
			TArray<UObject*> DefaultSubobjects;
			GetObjectsWithOuter(DefaultObject, DefaultSubobjects, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
			DefaultSubobjects.RemoveAll([](const UObject* Subobject) { return IsEditorOnlyObject(Subobject); });
			DefaultSubobjects.Sort([](const UObject& A, const UObject& B) { return A.GetPathName() < B.GetPathName(); });
			RootObjects.Append(DefaultSubobjects);
		}
	}
	AddExternalDelegateSignatures(NativeClass, RootObjects);

	// A cook created this data at CookStarted; this covers hashing outside a cook and classes registered off the game thread.
	for (const UClass* Class = NativeClass; Class; Class = Class->GetSuperClass())
	{
		if (!NeedsSparseClassDataCreation(Class))
		{
			continue;
		}
		if (IsInGameThread())
		{
			const_cast<UClass*>(Class)->GetSparseClassData(EGetSparseClassDataMethod::ArchetypeIfNull);
		}
		else
		{
			UE_LOGF(LogCookBlueprint, Warning, "Native class %ls has no sparse class data while hashing %ls off the game thread; it cannot be created there.",
				*Class->GetPathName(), *NativeClass->GetPathName());
		}
	}

	// The live defaults are stringified because a copy would change paths and archetypes, and with them the hash.
	const FDefaultObjectSnapshot Snapshot(DefaultObject);

	// FilterUnstableMemberInitialization for the same reason HashNativeStruct filters the tag by
	// hand: a CDO holding a member whose constructor mints a fresh value (FGuid::NewGuid()) hashes
	// differently in every process, so the class reports as changed on every cook forever.
	FUtf8String StringifiedClass = UE::JsonObjectGraph::Stringify(
		RootObjects,
		FJsonStringifyOptions(EJsonStringifyFlags::FilterEditorOnlyData | EJsonStringifyFlags::FilterUnstableMemberInitialization));
	Snapshot.Restore(NativeClass);

	static FString ClassToDump;
	static bool bDumpNativeClass = FParse::Value(FCommandLine::Get(), TEXT("-DumpBPNativeClassSerialization="), ClassToDump);
	static FName ClassNameToDump(ClassToDump);

	if (bDumpNativeClass && NativeClass->GetFName() == ClassNameToDump)
	{
		UE_LOGF(LogCookBlueprint, Display, "---Start Blueprint native class serialization---");
		UE_LOGF(LogCookBlueprint, Display, "%ls", *ClassToDump);
		UE_LOGF(LogCookBlueprint, Display, "%s", *StringifiedClass);
		UE_LOGF(LogCookBlueprint, Display, "---End---");
	}

	FBlake3 Hash;
	Hash.Update(*StringifiedClass, StringifiedClass.NumBytesWithNull());
	FString Result = LexToString(Hash.Finalize());

	return FBPDependencyCache::StoreHash(NativeClass, MoveTemp(Result), MoveTemp(StringifiedClass));
}

namespace UE::Private
{
// Validation runs on many threads, and FindObjectFast serializes them on the UObject hash table lock. During a cook
// this caches the native types that validation resolves, keyed by package name and object name. Entries are weak, and
// a hit is revalidated against class and path, so a type that is destroyed, or renamed away and replaced (e.g.
// Verse's VERSE_DEAD_ rename), falls through to a fresh lookup. Packages are not cached: they are only looked up when a
// type misses, which is rare. A hit takes one read lock, a miss at most one write lock, and no lock is held across
// FindObjectFast.
class FBPNativeTypeLookupCache
{
public:
	// Finds the T named BPDep.NativeObjectName directly in the native package BPDep.PackageName. Logs an invalidation
	// and returns null if the package or the type is missing.
	template<typename T>
	static const T* FindNativeType(const FBlueprintDependency& BPDep, UE::Cook::FCookDependencyContext& Context)
	{
		const FTopLevelAssetPath Path(BPDep.PackageName, BPDep.NativeObjectName);
		if (const UObject* Cached = FindCached(T::StaticClass(), Path))
		{
			return static_cast<const T*>(Cached);
		}

		UPackage* Package = FindObjectFast<UPackage>(nullptr, BPDep.PackageName);
		if (!Package)
		{
			Context.LogInvalidated(FString::Printf(TEXT("Native Package Missing: %s"), *BPDep.PackageName.ToString()));
			return nullptr;
		}
		const T* Type = FindObjectFast<T>(Package, BPDep.NativeObjectName);
		if (!Type)
		{
			Context.LogInvalidated(FString::Printf(TEXT("Native %s Missing: %s"), *T::StaticClass()->GetName(),
				*BPDep.NativeObjectName.ToString()));
			return nullptr;
		}

		AddIfCacheable(Path, Type);
		return Type;
	}

	static void Reset()
	{
		FWriteScopeLock WriteScope(Lock);
		Types.Empty();
	}

private:
	static bool IsEnabled()
	{
		static const bool bIsCooking = IsRunningCookCommandlet();
		return bIsCooking;
	}

	// Returns the cached type only if a fresh lookup would find it: an object of Class named Path.GetAssetName()
	// directly in a package named Path.GetPackageName().
	static const UObject* FindCached(const UClass* Class, const FTopLevelAssetPath& Path)
	{
		if (!IsEnabled())
		{
			return nullptr;
		}
		FReadScopeLock ReadScope(Lock);
		const FWeakObjectPtr* Entry = Types.Find(Path);
		const UObject* Cached = Entry ? Entry->Get() : nullptr;
		return Cached && Cached->IsA(Class) && FTopLevelAssetPath(Cached) == Path ? Cached : nullptr;
	}

	// Only types in compiled-in packages are cached. Anything else could be unloaded and replaced while the cook runs.
	static void AddIfCacheable(const FTopLevelAssetPath& Path, const UObject* Type)
	{
		if (IsEnabled() && Type->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn))
		{
			FWriteScopeLock WriteScope(Lock);
			Types.Add(Path, FWeakObjectPtr(Type));
		}
	}

	static FRWLock Lock;
	static TMap<FTopLevelAssetPath, FWeakObjectPtr> Types;
};
}

static FDelayedAutoRegisterHelper GRegisterNativeClassHashCookDelegates(EDelayedRegisterRunPhase::ObjectSystemReady, []()
{
	UE::Cook::FDelegates::CookStarted.AddLambda([](UE::Cook::ICookInfo&)
	{
		UE::Private::bCookSparseClassDataCreated = true;
		UE::Private::CreateSparseClassDataForNativeClasses();
	});
	// Modules loaded during the cook (for example by game feature plugins) register their classes on the game thread.
	FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.AddLambda([](FName, ECompiledInUObjectsRegisteredStatus Status)
	{
		if (UE::Private::bCookSparseClassDataCreated && IsInGameThread()
			&& (Status == ECompiledInUObjectsRegisteredStatus::PostCDO || Status == ECompiledInUObjectsRegisteredStatus::SkippedCDO))
		{
			UE::Private::CreateSparseClassDataForNativeClasses();
		}
	});
	UE::Cook::FDelegates::CookFinished.AddLambda([](UE::Cook::ICookInfo&)
	{
		UE::Private::bCookSparseClassDataCreated = false;
		UE::Private::FBPNativeTypeLookupCache::Reset();
	});
});

static FString UE::Private::HashPackageFile(FName PackageName)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::HashPackage);
	// See HashNativeStruct: read-locked fast path, then compute + publish on a miss.
	FString CachedHash;
	if (FBPDependencyCache::TryGetCachedHash(PackageName, CachedHash))
	{
		return CachedHash;
	}

	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	TOptional<FAssetPackageData> PackageData = AssetRegistry.GetAssetPackageDataCopy(PackageName);
	if (!PackageData)
	{
		return FString();
	}
	FIoHash PackageHash = PackageData->GetPackageSavedHash();
	FString Result = LexToString(PackageHash);

	return FBPDependencyCache::StoreHash(PackageName, MoveTemp(Result), FUtf8String("File hashed on disk"));
}

template <typename KeyType>
const FString* UE::Private::FBPDependencyCache::FindHashInLock(const TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key)
{
	const FBPDependencyCacheEntry* Entry = Map.Find(Key);
	return Entry && Entry->Hash.Len() > 0 ? &Entry->Hash : nullptr;
}

template <typename KeyType>
bool UE::Private::FBPDependencyCache::TryGetHash(const TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key, FString& OutHash)
{
	// Take CacheLock shared (the caller must not already hold it). Copy the hash out while we still hold the lock
	// so the returned string is independent of the entry (a later StoreHash on another thread may rehash the map).
	FReadScopeLock ReadLock(CacheLock);
	if (const FString* Hash = FindHashInLock(Map, Key))
	{
		OutHash = *Hash;
		return true;
	}
	return false;
}

template <typename KeyType>
bool UE::Private::FBPDependencyCache::TryCompareHash(const TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key, const FString& ExpectedHash, bool& bOutEqual)
{
	FReadScopeLock ReadLock(CacheLock);
	if (const FString* Hash = FindHashInLock(Map, Key))
	{
		bOutEqual = Hash->Equals(ExpectedHash);
		return true;
	}
	return false;
}

template <typename KeyType>
FString UE::Private::FBPDependencyCache::StoreHash(TMap<KeyType, FBPDependencyCacheEntry>& Map, const KeyType& Key, FString&& Hash, FUtf8String&& Source)
{
	// Re-check under the exclusive lock: another thread may have published this key between our read-lock miss
	// and now. The hashes are deterministic, so when that happens we keep the existing value and drop ours.
	FWriteScopeLock WriteLock(CacheLock);
	FBPDependencyCacheEntry& Entry = Map.FindOrAdd(Key);
	if (Entry.Hash.Len() == 0)
	{
		Entry.Hash = MoveTemp(Hash);
#if UE_STORE_DEPENDENCY_SNAPSHOT
		Entry.Source = MoveTemp(Source);
#endif
	}
#if !UE_STORE_DEPENDENCY_SNAPSHOT
	(void)Source;
#endif
	return Entry.Hash;
}

bool UE::Private::FBPDependencyCache::TryGetCachedHash(const UClass* Class, FString& OutHash)
{
	FBPDependencyCache& Cache = GetCache();
	// Caching disabled (non-cook editor): always report a miss so callers recompute, which surfaces unstable
	// native constructors.
	return !Cache.bCacheDisabled && TryGetHash(Cache.ClassToHash, Class, OutHash);
}

bool UE::Private::FBPDependencyCache::TryGetCachedHash(const UScriptStruct* Struct, FString& OutHash)
{
	FBPDependencyCache& Cache = GetCache();
	return !Cache.bCacheDisabled && TryGetHash(Cache.StructToHash, Struct, OutHash);
}

bool UE::Private::FBPDependencyCache::TryGetCachedHash(FName PackageName, FString& OutHash)
{
	FBPDependencyCache& Cache = GetCache();
	return !Cache.bCacheDisabled && TryGetHash(Cache.PackageToHash, PackageName, OutHash);
}

bool UE::Private::FBPDependencyCache::TryCompareCachedHash(const UClass* Class, const FString& ExpectedHash, bool& bOutEqual)
{
	FBPDependencyCache& Cache = GetCache();
	return !Cache.bCacheDisabled && TryCompareHash(Cache.ClassToHash, Class, ExpectedHash, bOutEqual);
}

bool UE::Private::FBPDependencyCache::TryCompareCachedHash(const UScriptStruct* Struct, const FString& ExpectedHash, bool& bOutEqual)
{
	FBPDependencyCache& Cache = GetCache();
	return !Cache.bCacheDisabled && TryCompareHash(Cache.StructToHash, Struct, ExpectedHash, bOutEqual);
}

bool UE::Private::FBPDependencyCache::TryCompareCachedHash(FName PackageName, const FString& ExpectedHash, bool& bOutEqual)
{
	FBPDependencyCache& Cache = GetCache();
	return !Cache.bCacheDisabled && TryCompareHash(Cache.PackageToHash, PackageName, ExpectedHash, bOutEqual);
}

FString UE::Private::FBPDependencyCache::StoreHash(const UClass* Class, FString Hash, FUtf8String Source)
{
	FBPDependencyCache& Cache = GetCache();
	if (Cache.bCacheDisabled)
	{
		return Hash; // disabled: never store, just hand back the freshly computed value
	}
	return StoreHash(Cache.ClassToHash, Class, MoveTemp(Hash), MoveTemp(Source));
}

FString UE::Private::FBPDependencyCache::StoreHash(const UScriptStruct* Struct, FString Hash, FUtf8String Source)
{
	FBPDependencyCache& Cache = GetCache();
	if (Cache.bCacheDisabled)
	{
		return Hash;
	}
	return StoreHash(Cache.StructToHash, Struct, MoveTemp(Hash), MoveTemp(Source));
}

FString UE::Private::FBPDependencyCache::StoreHash(FName PackageName, FString Hash, FUtf8String Source)
{
	FBPDependencyCache& Cache = GetCache();
	if (Cache.bCacheDisabled)
	{
		return Hash;
	}
	return StoreHash(Cache.PackageToHash, PackageName, MoveTemp(Hash), MoveTemp(Source));
}

TUniquePtr<UE::Private::FBPDependencyCache> UE::Private::FBPDependencyCache::GBPDependencyCache;
FRWLock UE::Private::FBPDependencyCache::CacheLock;
FCriticalSection UE::Private::FBPDependencyCache::ComputeLock;
FRWLock UE::Private::FBPNativeTypeLookupCache::Lock;
TMap<FTopLevelAssetPath, FWeakObjectPtr> UE::Private::FBPNativeTypeLookupCache::Types;
UE::Private::FBPDependencyCache& UE::Private::FBPDependencyCache::GetCache()
{
	static bool bInitialized = []()
	{
		GBPDependencyCache = MakeUnique<FBPDependencyCache>();
		// increase testability - avoid caching native dependencies when not running
		// the cook commandlet. This allows us to find e.g. unstable native
		// constructors:
		if(!IsRunningCookCommandlet())
		{
			GBPDependencyCache->bCacheDisabled = true;
		}
		return true;
	}();
	(void)bInitialized;
	return *GBPDependencyCache;
}

#if WITH_DEV_AUTOMATION_TESTS
UE::Private::FBPDependencyCache::FScopedEnableForTest::FScopedEnableForTest()
{
	FBPDependencyCache& Cache = GetCache();
	FWriteScopeLock WriteLock(CacheLock);
	bWasDisabled = Cache.bCacheDisabled;
	Cache.bCacheDisabled = false;
}

UE::Private::FBPDependencyCache::FScopedEnableForTest::~FScopedEnableForTest()
{
	if (bWasDisabled)
	{
		FBPDependencyCache& Cache = GetCache();
		FWriteScopeLock WriteLock(CacheLock);
		Cache.bCacheDisabled = true;
		Cache.ClassToHash.Empty();
		Cache.StructToHash.Empty();
		Cache.PackageToHash.Empty();
	}
}
#endif // WITH_DEV_AUTOMATION_TESTS

static bool UE::Private::ReadBytesFromFile(const TCHAR* Filename, TArray64<uint8>& OutBytes)
{
	OutBytes.Reset();
	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileReader(Filename));
	if(FileArchive == TUniquePtr<FArchive>())
	{
		return false;
	}
	
	const int64 TotalSize = FileArchive->TotalSize();
	if(TotalSize <= 0)
	{
		return false;
	}
	
	OutBytes.AddUninitialized(TotalSize);
	FileArchive->Serialize(OutBytes.GetData(), TotalSize);
	return true;
}

void UE::Private::NotCacheable(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context)
{	
	Context.LogInvalidated(
		TEXT("Package is not yet cacheable"));
}
UE_COOK_DEPENDENCY_FUNCTION(NotCacheable, UE::Private::NotCacheable);

// BEGIN PAIR VALIDATE/GENERATE
void UE::Private::ValidateBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context)
{
	// MUST MATCH UE::Private::GenerateBlueprintDependencies
	FBlueprintDependencies Dependencies;
	if(!LoadBPCookDependenciesImpl(Args, Context, Dependencies))
	{
		return;
	}
	
	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::ValidateBPCookDependenciesImpl);
	// confirm dependencies do/do not match the artifact - must correspond to 
	// GenerateBlueprintDependencies (hashpackage<->hashpackagefile, hashnative class, hashnative struct)
	for(const FBlueprintDependency& BPDep : Dependencies.BlueprintDependencies)
	{
		switch(BPDep.DependencyType)
		{
			case EBPDependencyType::Asset:
			{
				bool bHashEqual = false;
				if(!FBPDependencyCache::TryCompareCachedHash(BPDep.PackageName, BPDep.Hash, bHashEqual))
				{
					bHashEqual = BPDep.Hash.Equals(UE::Private::HashPackageFile(BPDep.PackageName));
				}
				if(!bHashEqual)
				{
					Context.LogInvalidated(FString::Printf(TEXT("Peer Package Changed: %s"), *BPDep.PackageName.ToString()));
					return;
				}
				break;
			}
			case EBPDependencyType::Struct:
			{
				const UScriptStruct* Struct = FBPNativeTypeLookupCache::FindNativeType<UScriptStruct>(BPDep, Context);
				if(!Struct)
				{
					return;
				}
				bool bHashEqual = false;
				if(!FBPDependencyCache::TryCompareCachedHash(Struct, BPDep.Hash, bHashEqual))
				{
					bHashEqual = BPDep.Hash.Equals(UE::Private::HashNativeStruct(Struct));
				}
				if(!bHashEqual)
				{
					Context.LogInvalidated(FString::Printf(TEXT("Native Struct Changed: %s"), *Struct->GetPathName()));
					return;
				}
				break;
			}
			case EBPDependencyType::Class:
			{
				const UClass* Class = FBPNativeTypeLookupCache::FindNativeType<UClass>(BPDep, Context);
				if(!Class)
				{
					return;
				}
				bool bHashEqual = false;
				if(!FBPDependencyCache::TryCompareCachedHash(Class, BPDep.Hash, bHashEqual))
				{
					bHashEqual = BPDep.Hash.Equals(UE::Private::HashNativeClass(Class));
				}
				if(!bHashEqual)
				{
					Context.LogInvalidated(FString::Printf(TEXT("Native Class Changed: %s"), *Class->GetPathName()));
					return;
				}
				break;
			}
			case EBPDependencyType::Enum:
			{
				const UEnum* Enum = FBPNativeTypeLookupCache::FindNativeType<UEnum>(BPDep, Context);
				if(!Enum)
				{
					return;
				}
				if(!BPDep.Hash.Equals(UE::Private::HashNativeEnum(Enum)))
				{
					Context.LogInvalidated(FString::Printf(TEXT("Native Enum Changed: %s"), *Enum->GetPathName()));
					return;
				}
				break;
			}
			case EBPDependencyType::GameplayTag:
			{
				FBlake3 Hasher;
				UGameplayTagsManager::Get().AppendDependencyHash(BPDep.NativeObjectName, Hasher);
				FBlake3Hash NewHash = Hasher.Finalize();

				FBlake3Hash OldHash(BPDep.Hash);
				if (NewHash != OldHash)
				{
					Context.LogInvalidated(FString::Printf(TEXT("Gameplay tag changed : %s"), *BPDep.NativeObjectName.ToString()));
					return;
				}
				break;
			}
			default:
			{
				// A type with no case here cannot have its hash checked, so the artifact cannot be trusted
				Context.LogInvalidated(FString::Printf(TEXT("Unknown dependency type %d : %s"), static_cast<int32>(BPDep.DependencyType), *BPDep.NativeObjectName.ToString()));
				return;
			}
		}
	}
}
UE_COOK_DEPENDENCY_FUNCTION(ValidateBPCookDependenciesImpl, UE::Private::ValidateBPCookDependenciesImpl);

void UE::Private::GenerateBlueprintDependencies(const UBlueprint* ForBP, FBlueprintDependencies& OutDependencies)
{
	TArray<FName> AssetDependencies;
	TArray<const UClass*> NativeClassDependencies;
	TArray<const UScriptStruct*> NativeStructDependencies;
	TArray<const UEnum*> NativeEnumDependencies;
	TArray<FName> GameplayTagsArray;
	UE::Private::GetAllDependencies(ForBP, AssetDependencies, NativeClassDependencies, NativeStructDependencies, NativeEnumDependencies, GameplayTagsArray);

	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::GenerateBlueprintDependencies);
	// MUST MATCH UE::Private::ValidateBPCookDependenciesImpl
	// gather dependencies on functions/structs/classes/objects:
	// treat class as transitive, in case we're using them for type comparisons:
	// treat struct dependencies as aggregate, in case inner structs change:
	for(FName PackageName : AssetDependencies)
	{
		FBlueprintDependency Dependency = {
			.DependencyType = EBPDependencyType::Asset,
			.PackageName = PackageName,
			.NativeObjectName = FName(),
			.Hash = UE::Private::HashPackageFile(PackageName)
		};
		
		OutDependencies.BlueprintDependencies.Emplace(
			MoveTemp(Dependency)
		);
	}
	for(const UClass* Class : NativeClassDependencies)
	{
		FBlueprintDependency Dependency = {
			.DependencyType = EBPDependencyType::Class,
			.PackageName = Class->GetPackage()->GetFName(),
			.NativeObjectName = Class->GetFName(),
			.Hash = UE::Private::HashNativeClass(Class)
		};
		
		OutDependencies.BlueprintDependencies.Emplace(
			MoveTemp(Dependency)
		);
	}
	for(const UScriptStruct* Struct : NativeStructDependencies)
	{
		FBlueprintDependency Dependency = {
			.DependencyType = EBPDependencyType::Struct,
			.PackageName = Struct->GetPackage()->GetFName(),
			.NativeObjectName = Struct->GetFName(),
			.Hash = UE::Private::HashNativeStruct(Struct)
		};
		
		OutDependencies.BlueprintDependencies.Emplace(
			MoveTemp(Dependency)
		);
	}

	for(const UEnum* Enum : NativeEnumDependencies)
	{
		FBlueprintDependency Dependency = {
			.DependencyType = EBPDependencyType::Enum,
			.PackageName = Enum->GetPackage()->GetFName(),
			.NativeObjectName = Enum->GetFName(),
			.Hash = UE::Private::HashNativeEnum(Enum)
		};

		OutDependencies.BlueprintDependencies.Emplace(
			MoveTemp(Dependency)
		);
	}

	for (const FName& SingleTagName : GameplayTagsArray)
	{
		FBlake3 Hasher;
		UGameplayTagsManager::Get().AppendDependencyHash(SingleTagName, Hasher);
		FBlake3Hash Hash = Hasher.Finalize();

		FBlueprintDependency Dependency = {
			.DependencyType = EBPDependencyType::GameplayTag,
			.PackageName = FName(),
			.NativeObjectName = SingleTagName,
			.Hash = LexToString(Hash)
		};

		OutDependencies.BlueprintDependencies.Emplace(MoveTemp(Dependency));
	}
}
// END PAIR VALIDATE/GENERATE

// BEGIN PAIR LOAD/SAVE
bool UE::Private::LoadBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context, FBlueprintDependencies& OutDependencies)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::LoadBPCookDependenciesImpl);
	// MUST MATCH UE::Private::SaveBPCookDepenenciesImpl:
	FCbFieldViewIterator ArgField(Args);
	const int32 ArgsVersion = (ArgField++).AsInt32(); // Writer << BlueprintCookDependenciesVersion;
	if (ArgsVersion != BlueprintCookDependenciesVersion)
	{
		Context.LogInvalidated(TEXT("Blueprint Cook Dependency Version Changed"));
		return false;
	}

	// Accessor errors are recorded on the field that was read, which ArgField++ returns as a copy, so each field is
	// checked rather than ArgField. Reading past the end of the range gives a field with no value, which also errors.
	FCbFieldView NumField = ArgField++;
	const int32 NumDependencies = NumField.AsInt32(); // Writer << Dependencies.BlueprintDependencies.Num();
	if (NumField.HasError() || NumDependencies < 0)
	{
		Context.LogError(TEXT("Could not load Blueprint dependencies: malformed dependency data"));
		return false;
	}

	// Each dependency is four fields of at least one byte, so a corrupt count cannot reserve more than the data holds.
	OutDependencies.BlueprintDependencies.Reserve(static_cast<int32>(FMath::Min<uint64>(NumDependencies, ArgField.GetRangeSize() / 4)));
	for (int32 Index = 0; Index < NumDependencies; ++Index)
	{
		FCbFieldView TypeField = ArgField++;
		FCbFieldView PackageNameField = ArgField++;
		FCbFieldView NativeObjectNameField = ArgField++;
		FCbFieldView HashField = ArgField++;

		FBlueprintDependency& Dependency = OutDependencies.BlueprintDependencies.AddDefaulted_GetRef();
		Dependency.DependencyType = static_cast<EBPDependencyType>(TypeField.AsInt32());
		Dependency.PackageName = FName(PackageNameField.AsString());
		Dependency.NativeObjectName = FName(NativeObjectNameField.AsString());
		Dependency.Hash = FString(HashField.AsString());
		if (TypeField.HasError() || PackageNameField.HasError() || NativeObjectNameField.HasError() || HashField.HasError())
		{
			Context.LogError(TEXT("Could not load Blueprint dependencies: malformed dependency data"));
			return false;
		}
	}

	return true;
}

void UE::Private::SaveBPCookDepenenciesImpl(FCbWriter& Writer, const FBlueprintDependencies& Dependencies)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BlueprintDependencies::SaveBPCookDepenenciesImpl);
	// MUST MATCH UE::Private::LoadBPCookDependenciesImpl
	// Written as plain fields rather than as ExportText of FBlueprintDependencies, which was a large part of recording
	// the dependencies of every blueprint saved by the cook.
	Writer << BlueprintCookDependenciesVersion;
	Writer << Dependencies.BlueprintDependencies.Num();
	for (const FBlueprintDependency& Dependency : Dependencies.BlueprintDependencies)
	{
		Writer << static_cast<int32>(Dependency.DependencyType);
		Writer << Dependency.PackageName;
		Writer << Dependency.NativeObjectName;
		Writer << Dependency.Hash;
	}
}
// END PAIR LOAD/SAVE

UE::Cook::FCookDependency UE::Private::BlueprintDependencies::RecordCookDependencies(const UBlueprint* BP)
{
	// Disable auto-dependencies in Blueprint compile functions; Blueprint dependency tracking handles them, and
	// auto-collected dependencies during compile are often nondeterministic because they scan the loaded packages.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	if(!BP->ParentClass || 
		!BP->GeneratedClass ||
		!BP->GeneratedClass->IsChildOf(UObject::StaticClass()) ||
		(BP->Status == BS_Error || BP->Status == BS_Unknown))
	{
		// blueprints without classes - malformed or some
		// kind of utility blueprint or in the error state, ignore them
		// blueprints in error state may not be able to report all of their
		// dependencies (e.g. because they've gone missing)
		return UE::Cook::FCookDependency::Function(
			UE_COOK_DEPENDENCY_FUNCTION_CALL(NotCacheable), FCbFieldIterator());
	}

	FBlueprintDependencies Deps;
	UE::Private::GenerateBlueprintDependencies(BP, Deps);

	FCbWriter Writer;
	UE::Private::SaveBPCookDepenenciesImpl(Writer, Deps);

	return UE::Cook::FCookDependency::Function(
		UE_COOK_DEPENDENCY_FUNCTION_CALL(ValidateBPCookDependenciesImpl), Writer.Save());
}

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Private::BlueprintDependenciesTests
{
static bool IsComparable(const FProperty* Property)
{
#if WITH_VERSE_VM
	if (IsVerseProperty(Property))
	{
		return false;
	}
#endif
	return !Property->IsA<FDelegateProperty>() && !Property->IsA<FMulticastDelegateProperty>();
}

/** Full ExportText of every reflected value of Root and its subobjects, keyed by object path and property. */
static TMap<FString, FString> ExportObjectTree(const UObject* Root)
{
	TArray<UObject*> Objects;
	GetObjectsWithOuter(Root, Objects, EGetObjectsFlags::IncludeNestedObjects);
	Objects.Add(const_cast<UObject*>(Root));

	TMap<FString, FString> Values;
	for (const UObject* Object : Objects)
	{
		for (TFieldIterator<FProperty> PropertyIt(Object->GetClass()); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (!IsComparable(Property))
			{
				continue;
			}
			for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
			{
				FString Value;
				Property->ExportText_InContainer(Index, Value, Object, nullptr, nullptr, PPF_None);
				Values.Add(FString::Printf(TEXT("%s.%s[%d]"), *Object->GetPathName(), *Property->GetName(), Index), MoveTemp(Value));
			}
		}
	}
	return Values;
}

static uint8 GetLastAuthority(const USplineComponent* Spline)
{
	const FEnumProperty* Property = FindFProperty<FEnumProperty>(USplineComponent::StaticClass(), FName("LastAuthority"));
	check(Property);
	return static_cast<uint8>(Property->GetUnderlyingProperty()->GetUnsignedIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Spline)));
}

/** Engine classes are always present. The others hold spline or sparse class data and are tested when their module is loaded. */
static TArray<const UClass*> GetTestClasses(FAutomationTestBase& Test)
{
	TArray<const UClass*> Classes = { AActor::StaticClass(), ACharacter::StaticClass(), UStaticMeshComponent::StaticClass() };
	const TCHAR* OptionalClassPaths[] =
	{
		TEXT("/Script/CinematicCamera.CameraRig_Rail"),
		TEXT("/Script/PropertyEditor.TestSparseClassData"),
		TEXT("/Script/Water.WaterBody"),
		TEXT("/Script/Water.WaterBodyLake"),
	};
	for (const TCHAR* ClassPath : OptionalClassPaths)
	{
		if (const UClass* Class = FindObject<UClass>(nullptr, ClassPath))
		{
			Classes.Add(Class);
		}
		else
		{
			Test.AddInfo(FString::Printf(TEXT("%s is not loaded; skipped."), ClassPath));
		}
	}
	return Classes;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesSnapshotRestoresChangedValuesTest, "System.Core.Cooker.BlueprintDependencies.Snapshot.RestoresChangedValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintDependenciesSnapshotRestoresChangedValuesTest::RunTest(const FString& Parameters)
{
	USceneComponent* Root = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	USceneComponent* Subobject = NewObject<USceneComponent>(Root, NAME_None, RF_Transient);
	const FVector Location = Root->GetRelativeLocation();
	const bool bHiddenInGame = Root->bHiddenInGame;
	const EComponentMobility::Type Mobility = Root->Mobility;

	{
		const UE::Private::FDefaultObjectSnapshot Snapshot(Root);
		// Plain data, a bitfield bool, an enum, a container, and a value on a subobject:
		Root->SetRelativeLocation_Direct(Location + FVector(1.0, 2.0, 3.0));
		Root->bHiddenInGame = !bHiddenInGame;
		Root->Mobility = Mobility == EComponentMobility::Movable ? EComponentMobility::Static : EComponentMobility::Movable;
		Root->ComponentTags.Add(FName("Changed"));
		Subobject->ComponentTags.Add(FName("Changed"));
		Snapshot.Restore(USceneComponent::StaticClass());
	}

	TestEqual(TEXT("RelativeLocation"), Root->GetRelativeLocation(), Location);
	TestEqual(TEXT("bHiddenInGame"), static_cast<bool>(Root->bHiddenInGame), bHiddenInGame);
	TestTrue(TEXT("Mobility"), Root->Mobility == Mobility);
	TestEqual(TEXT("ComponentTags"), Root->ComponentTags.Num(), 0);
	TestEqual(TEXT("Subobject ComponentTags"), Subobject->ComponentTags.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesSnapshotWarnsOnNewSubobjectTest, "System.Core.Cooker.BlueprintDependencies.Snapshot.WarnsOnNewSubobject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintDependenciesSnapshotWarnsOnNewSubobjectTest::RunTest(const FString& Parameters)
{
	USceneComponent* Root = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	const UE::Private::FDefaultObjectSnapshot Snapshot(Root);
	NewObject<USceneComponent>(Root, NAME_None, RF_Transient);

	AddExpectedMessage(TEXT("created subobjects"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*IsRegex*/ false);
	Snapshot.Restore(USceneComponent::StaticClass());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesSnapshotRestoresPartialCopyStructTest, "System.Core.Cooker.BlueprintDependencies.Snapshot.RestoresPartialCopyStruct",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintDependenciesSnapshotRestoresPartialCopyStructTest::RunTest(const FString& Parameters)
{
	// FDataflowInstance copy assignment keeps the destination's Owner, so a copy of it never exports the same text as the original.
	const UClass* Class = FindObject<UClass>(nullptr, TEXT("/Script/GeometryCollectionEngine.GeometryCollection"));
	const FStructProperty* InstanceProperty = Class ? FindFProperty<FStructProperty>(Class, FName("DataflowInstance")) : nullptr;
	const FNameProperty* TerminalProperty = InstanceProperty ? FindFProperty<FNameProperty>(InstanceProperty->Struct, FName("DataflowTerminal")) : nullptr;
	if (!TerminalProperty)
	{
		AddInfo(TEXT("/Script/GeometryCollectionEngine.GeometryCollection is not loaded; skipped."));
		return true;
	}

	UObject* Object = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);
	FName* Terminal = TerminalProperty->ContainerPtrToValuePtr<FName>(InstanceProperty->ContainerPtrToValuePtr<void>(Object));
	const FName OriginalTerminal = *Terminal;
	{
		const UE::Private::FDefaultObjectSnapshot Snapshot(Object);
		TestEqual(TEXT("Values not restored without a change"), Snapshot.Restore(Class), 0);
	}
	{
		const UE::Private::FDefaultObjectSnapshot Snapshot(Object);
		*Terminal = FName("Changed");
		TestEqual(TEXT("Values not restored after a change"), Snapshot.Restore(Class), 0);
	}
	TestEqual(TEXT("DataflowTerminal"), *Terminal, OriginalTerminal);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesSnapshotRestoresSplineTest, "System.Core.Cooker.BlueprintDependencies.Snapshot.RestoresSplineLastAuthority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesSnapshotRestoresSplineTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::BlueprintDependenciesTests;

	USplineComponent* Spline = NewObject<USplineComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	const uint8 LastAuthority = GetLastAuthority(Spline);

	const UE::Private::FDefaultObjectSnapshot Snapshot(Spline);
	TArray<uint8> Bytes;
	FObjectWriter Writer(Spline, Bytes);
	if (GetLastAuthority(Spline) == LastAuthority)
	{
		AddInfo(TEXT("USplineComponent::Serialize no longer writes LastAuthority when saving; FDefaultObjectSnapshot may no longer be needed."));
	}

	Snapshot.Restore(USplineComponent::StaticClass());
	TestEqual(TEXT("LastAuthority"), GetLastAuthority(Spline), LastAuthority);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesNativeClassHashExternalDelegateSignaturesTest, "System.Core.Cooker.BlueprintDependencies.NativeClassHash.ExternalDelegateSignatures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesNativeClassHashExternalDelegateSignaturesTest::RunTest(const FString& Parameters)
{
	// K2_SetTimerDelegate takes a delegate declared at file scope; AActor's overlap events are sparse delegates whose
	// signatures also live in the script package rather than in the class.
	struct FCase
	{
		const UClass* Class;
		const TCHAR* SignaturePath;
	};
	const FCase Cases[] =
	{
		{ UKismetSystemLibrary::StaticClass(), TEXT("/Script/Engine.TimerDynamicDelegate__DelegateSignature") },
		{ AActor::StaticClass(), TEXT("/Script/Engine.ActorBeginOverlapSignature__DelegateSignature") },
	};
	for (const FCase& Case : Cases)
	{
		TArray<const UObject*> Roots;
		UE::Private::AddExternalDelegateSignatures(Case.Class, Roots);
		const UFunction* Signature = FindObject<UFunction>(nullptr, Case.SignaturePath);
		if (!TestNotNull(Case.SignaturePath, Signature))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s lists %s"), *Case.Class->GetName(), Case.SignaturePath), Roots.Contains(Signature));
		for (const UObject* Root : Roots)
		{
			TestTrue(FString::Printf(TEXT("%s is a function"), *Root->GetPathName()), Root->IsA<UFunction>());
			TestFalse(FString::Printf(TEXT("%s is outside %s"), *Root->GetPathName(), *Case.Class->GetName()), Root->IsIn(Case.Class));
		}
	}

	TArray<const UObject*> NoRoots;
	UE::Private::AddExternalDelegateSignatures(UObject::StaticClass(), NoRoots);
	TestEqual(TEXT("UObject adds no signatures"), NoRoots.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesNativeClassHashStableTest, "System.Core.Cooker.BlueprintDependencies.NativeClassHash.Stable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesNativeClassHashStableTest::RunTest(const FString& Parameters)
{
	// Outside the cook commandlet the hash cache is disabled, so every call stringifies again. The first call also
	// creates missing sparse class data, which must happen before the stringify for the two hashes to match.
	for (const UClass* Class : UE::Private::BlueprintDependenciesTests::GetTestClasses(*this))
	{
		const FString FirstHash = UE::Private::HashNativeClass(Class);
		const FString SecondHash = UE::Private::HashNativeClass(Class);
		TestFalse(FString::Printf(TEXT("%s hash is empty"), *Class->GetPathName()), FirstHash.IsEmpty());
		TestEqual(FString::Printf(TEXT("%s hash"), *Class->GetPathName()), SecondHash, FirstHash);
		for (const UClass* ChainClass = Class; ChainClass; ChainClass = ChainClass->GetSuperClass())
		{
			TestFalse(FString::Printf(TEXT("%s needs sparse class data after hashing"), *ChainClass->GetPathName()),
				UE::Private::NeedsSparseClassDataCreation(ChainClass));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesNativeClassHashLeavesDefaultsTest, "System.Core.Cooker.BlueprintDependencies.NativeClassHash.LeavesDefaultObjectsUnchanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesNativeClassHashLeavesDefaultsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::BlueprintDependenciesTests;

	for (const UClass* Class : GetTestClasses(*this))
	{
		const UObject* DefaultObject = Class->GetDefaultObject();
		const TMap<FString, FString> Before = ExportObjectTree(DefaultObject);
		UE::Private::HashNativeClass(Class);
		const TMap<FString, FString> After = ExportObjectTree(DefaultObject);

		TestEqual(FString::Printf(TEXT("%s value count"), *Class->GetPathName()), After.Num(), Before.Num());
		for (const TPair<FString, FString>& Entry : Before)
		{
			const FString* AfterValue = After.Find(Entry.Key);
			TestTrue(FString::Printf(TEXT("%s unchanged by hashing %s"), *Entry.Key, *Class->GetPathName()),
				AfterValue && AfterValue->Equals(Entry.Value, ESearchCase::CaseSensitive));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesNativeClassHashOrderTest, "System.Core.Cooker.BlueprintDependencies.NativeClassHash.IndependentOfHashOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesNativeClassHashOrderTest::RunTest(const FString& Parameters)
{
	// A subclass hash is delta encoded against its super's default subobjects, so hashing the super in between must
	// not change it. WaterBody creates a spline subobject that WaterBodyLake inherits.
	const TPair<const TCHAR*, const TCHAR*> SuperAndSubClassPaths[] =
	{
		{ TEXT("/Script/Engine.Actor"), TEXT("/Script/Engine.Character") },
		{ TEXT("/Script/Engine.PrimitiveComponent"), TEXT("/Script/Engine.StaticMeshComponent") },
		{ TEXT("/Script/Water.WaterBody"), TEXT("/Script/Water.WaterBodyLake") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& ClassPaths : SuperAndSubClassPaths)
	{
		const UClass* SuperClass = FindObject<UClass>(nullptr, ClassPaths.Key);
		const UClass* SubClass = FindObject<UClass>(nullptr, ClassPaths.Value);
		if (!SuperClass || !SubClass)
		{
			AddInfo(FString::Printf(TEXT("%s or %s is not loaded; skipped."), ClassPaths.Key, ClassPaths.Value));
			continue;
		}

		const FString SubHashBefore = UE::Private::HashNativeClass(SubClass);
		UE::Private::HashNativeClass(SuperClass);
		const FString SubHashAfter = UE::Private::HashNativeClass(SubClass);
		TestEqual(FString::Printf(TEXT("%s hash after hashing %s"), ClassPaths.Value, ClassPaths.Key), SubHashAfter, SubHashBefore);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesSparseClassDataTest, "System.Core.Cooker.BlueprintDependencies.SparseClassData.CreatedForAllNativeClasses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesSparseClassDataTest::RunTest(const FString& Parameters)
{
	// Same pass as CookStarted. It leaves sparse class data allocated for every native class in this process.
	UE::Private::CreateSparseClassDataForNativeClasses();
	int32 NumMissing = 0;
	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		if (ClassIt->HasAnyClassFlags(CLASS_Native) && UE::Private::NeedsSparseClassDataCreation(*ClassIt))
		{
			AddError(FString::Printf(TEXT("%s has no sparse class data."), *ClassIt->GetPathName()));
			++NumMissing;
		}
	}
	return NumMissing == 0;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesImportsExcludeCookedComponentDataTest, "System.Core.Cooker.BlueprintDependencies.Imports.ExcludeCookedComponentData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintDependenciesImportsExcludeCookedComponentDataTest::RunTest(const FString& Parameters)
{
	UBlueprintGeneratedClass* ParentClass = NewObject<UBlueprintGeneratedClass>(GetTransientPackage(), NAME_None, RF_Transient);
	UBlueprintGeneratedClass* ChildClass = NewObject<UBlueprintGeneratedClass>(GetTransientPackage(), NAME_None, RF_Transient);
	ChildClass->SetSuperStruct(ParentClass);
	ParentClass->CookedComponentInstancingData.Add(FName("Component")).ChangedPropertyList.AddDefaulted_GetRef().PropertyScope = TBaseStructure<FLinearColor>::Get();
	ChildClass->CookedComponentInstancingData.Add(FName("Component")).ChangedPropertyList.AddDefaulted_GetRef().PropertyScope = TBaseStructure<FColor>::Get();
	// An untagged reference, so the test cannot pass because nothing was gathered.
	ChildClass->ComponentClassOverrides.Emplace(FName("Component"), USceneComponent::StaticClass());

	TArray<const UObject*> Imports;
	TSet<FName> SoftImports;
	TSet<FName> TagNames;
	UE::Private::GetAllImportedObjects({ ChildClass }, Imports, SoftImports, TagNames);

	TestTrue(TEXT("Cooked component instancing data, which exists only while a class cooks, is not imported from the blueprint or its parent"),
		Imports.Contains(USceneComponent::StaticClass())
		&& !Imports.Contains(TBaseStructure<FColor>::Get())
		&& !Imports.Contains(TBaseStructure<FLinearColor>::Get()));

	ChildClass->MarkAsGarbage();
	ParentClass->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesImportsExcludeTransientDefaultsTest, "System.Core.Cooker.BlueprintDependencies.Imports.ExcludeTransientDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBlueprintDependenciesImportsExcludeTransientDefaultsTest::RunTest(const FString& Parameters)
{
	// CDOs serialize transient properties, and the elements of a transient array are not themselves flagged transient.
	UClass* TestClass = NewObject<UClass>(GetTransientPackage(), NAME_None, RF_Public | RF_Transient);
	TestClass->SetSuperStruct(UObject::StaticClass());
	FObjectProperty* ControlProperty = new FObjectProperty(TestClass, TEXT("Control"));
	ControlProperty->SetPropertyClass(UObject::StaticClass());
	FArrayProperty* TransientArrayProperty = new FArrayProperty(TestClass, TEXT("TransientArray"));
	TransientArrayProperty->SetPropertyFlags(CPF_Transient);
	FObjectProperty* TransientElementProperty = new FObjectProperty(TransientArrayProperty, TEXT("TransientArray"));
	TransientElementProperty->SetPropertyClass(UObject::StaticClass());
	TransientArrayProperty->AddCppProperty(TransientElementProperty);
	TestClass->AddCppProperty(TransientArrayProperty);
	TestClass->AddCppProperty(ControlProperty);
	TestClass->Bind();
	TestClass->StaticLink(/*bRelinkExistingProperties*/ true);
	TestClass->AssembleReferenceTokenStream();
	ON_SCOPE_EXIT
	{
		if (UObject* CreatedDefaultObject = TestClass->GetDefaultObject(/*bCreateIfNeeded*/ false))
		{
			CreatedDefaultObject->MarkAsGarbage();
		}
		TestClass->MarkAsGarbage();
	};

	UObject* DefaultObject = TestClass->GetDefaultObject();
	if (!TestNotNull(TEXT("Test class default object"), DefaultObject))
	{
		return false;
	}
	*ControlProperty->ContainerPtrToValuePtr<TObjectPtr<UObject>>(DefaultObject) = USceneComponent::StaticClass();
	TransientArrayProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UObject>>>(DefaultObject)->Add(TBaseStructure<FColor>::Get());

	TArray<const UObject*> Imports;
	TSet<FName> SoftImports;
	TSet<FName> TagNames;
	UE::Private::GetAllImportedObjects({ DefaultObject }, Imports, SoftImports, TagNames);

	TestTrue(TEXT("A non-transient default reference is imported"), Imports.Contains(USceneComponent::StaticClass()));
	TestFalse(TEXT("A reference inside a transient default is not imported"), Imports.Contains(TBaseStructure<FColor>::Get()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintDependenciesValidateRoundTripTest, "System.Core.Cooker.BlueprintDependencies.Validate.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintDependenciesValidateRoundTripTest::RunTest(const FString& Parameters)
{
	// Returns the message of the invalidation, or an empty string if the dependencies are valid.
	auto Validate = [](const FBlueprintDependencies& Dependencies)
	{
		FCbWriter Writer;
		UE::Private::SaveBPCookDepenenciesImpl(Writer, Dependencies);
		FBlake3 Hasher;
		FString InvalidatedMessage;
		UE::Cook::FCookDependencyContext Context(&Hasher,
			[&InvalidatedMessage](ELogVerbosity::Type Verbosity, FString&& Message, bool bInvalidated)
			{
				if (bInvalidated)
				{
					InvalidatedMessage = MoveTemp(Message);
				}
			},
			FName("/Temp/BlueprintDependenciesValidateRoundTripTest"));
		UE::Private::ValidateBPCookDependenciesImpl(Writer.Save(), Context);
		return InvalidatedMessage;
	};

	const UClass* Class = AActor::StaticClass();
	const UScriptStruct* Struct = TBaseStructure<FVector>::Get();
	const FName AssetPackageName("/Engine/EngineMaterials/DefaultMaterial");

	FBlueprintDependencies Dependencies;
	TArray<const TCHAR*> ChangedMessages;
	Dependencies.BlueprintDependencies.Add({
		.DependencyType = EBPDependencyType::Class,
		.PackageName = Class->GetPackage()->GetFName(),
		.NativeObjectName = Class->GetFName(),
		.Hash = UE::Private::HashNativeClass(Class)
	});
	ChangedMessages.Add(TEXT("Native Class Changed: "));
	Dependencies.BlueprintDependencies.Add({
		.DependencyType = EBPDependencyType::Struct,
		.PackageName = Struct->GetPackage()->GetFName(),
		.NativeObjectName = Struct->GetFName(),
		.Hash = UE::Private::HashNativeStruct(Struct)
	});
	ChangedMessages.Add(TEXT("Native Struct Changed: "));
	if (const UEnum* Enum = FindObject<UEnum>(nullptr, TEXT("/Script/Engine.ENetRole")))
	{
		Dependencies.BlueprintDependencies.Add({
			.DependencyType = EBPDependencyType::Enum,
			.PackageName = Enum->GetPackage()->GetFName(),
			.NativeObjectName = Enum->GetFName(),
			.Hash = UE::Private::HashNativeEnum(Enum)
		});
		ChangedMessages.Add(TEXT("Native Enum Changed: "));
	}
	else
	{
		AddInfo(TEXT("ENetRole is not loaded; enum dependency skipped."));
	}
	if (FString AssetHash = UE::Private::HashPackageFile(AssetPackageName); !AssetHash.IsEmpty())
	{
		Dependencies.BlueprintDependencies.Add({
			.DependencyType = EBPDependencyType::Asset,
			.PackageName = AssetPackageName,
			.NativeObjectName = FName(),
			.Hash = MoveTemp(AssetHash)
		});
		ChangedMessages.Add(TEXT("Peer Package Changed: "));
	}
	else
	{
		AddInfo(TEXT("DefaultMaterial is not in the AssetRegistry; asset dependency skipped."));
	}

	auto TestValidation = [this, &Validate, &Dependencies, &ChangedMessages](const TCHAR* Phase)
	{
		TestTrue(FString::Printf(TEXT("Dependencies with current hashes are valid (%s)"), Phase), Validate(Dependencies).IsEmpty());
		for (int32 Index = 0; Index < Dependencies.BlueprintDependencies.Num(); ++Index)
		{
			FBlueprintDependencies Changed = Dependencies;
			Changed.BlueprintDependencies[Index].Hash += TEXT("0");
			TestTrue(FString::Printf(TEXT("A different stored hash reports %s(%s)"), ChangedMessages[Index], Phase),
				Validate(Changed).StartsWith(ChangedMessages[Index]));
		}
	};

	// Outside the cook commandlet the cache is off and every validation recomputes.
	TestValidation(TEXT("cache as configured"));

	// With the cache on, the first pass stores the hashes and the second pass compares the stored ones.
	using UE::Private::FBPDependencyCache;
	FBPDependencyCache::FScopedEnableForTest EnableCache;
	TestValidation(TEXT("cache filling"));
	bool bHashEqual = false;
	TestTrue(TEXT("The native class hash is cached and equal"),
		FBPDependencyCache::TryCompareCachedHash(Class, UE::Private::HashNativeClass(Class), bHashEqual) && bHashEqual);
	TestTrue(TEXT("The native struct hash is cached and equal"),
		FBPDependencyCache::TryCompareCachedHash(Struct, UE::Private::HashNativeStruct(Struct), bHashEqual) && bHashEqual);
	TestValidation(TEXT("cache filled"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

#undef UE_STORE_DEPENDENCY_SNAPSHOT
