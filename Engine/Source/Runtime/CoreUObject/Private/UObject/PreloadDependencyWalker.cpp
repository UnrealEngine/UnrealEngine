// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/PreloadDependencyWalker.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

namespace UE::CoreUObject::Private
{
static bool GCookCacheLookups = false;
static FAutoConsoleVariableRef CVarCookCacheLookups(
	TEXT("save.CookCacheLookups"),
	GCookCacheLookups,
	TEXT("Cook only: cache archetype, archetype subobject and export preload dependency lookups for the rest of each save, and skip nested struct values that cannot hold a preload hook; output is identical."),
	ECVF_Default);

bool IsCookLookupCacheEnabled()
{
	return GCookCacheLookups && IsRunningCookCommandlet();
}

namespace PreloadDependencyWalker
{

/** The properties of one struct, including inherited ones, whose values can contain a struct with a preload hook. */
struct FStructPreloadInfo
{
	/** In TFieldIterator(IncludeSuper, IncludeDeprecated, ExcludeInterfaces) order. */
	TArray<const FProperty*> Properties;
};

/**
 * Results for compiled-in types only. Their property layout is fixed for the life of a commandlet (no hot reload or
 * live coding) and they are never garbage collected, so a UStruct* key can't be reused by a different type.
 * Blueprint classes, user defined structs and loaded Verse types can be relinked in place or destroyed, so they are
 * evaluated on every call.
 */
class FFixedLayoutInfoCache
{
public:
	const FStructPreloadInfo* Find(const UStruct* Struct)
	{
		// Every save thread looks up the same few types for each export; the thread-local map keeps them off the shared lock.
		thread_local TMap<const UStruct*, const FStructPreloadInfo*> ThreadInfos;
		if (const FStructPreloadInfo* const* ThreadInfo = ThreadInfos.Find(Struct))
		{
			return *ThreadInfo;
		}

		const FStructPreloadInfo* Info = nullptr;
		{
			FReadScopeLock ReadLock(Lock);
			if (const TUniquePtr<FStructPreloadInfo>* SharedInfo = Infos.Find(Struct))
			{
				Info = SharedInfo->Get();
			}
		}
		if (Info)
		{
			ThreadInfos.Add(Struct, Info);
		}
		return Info;
	}

	const FStructPreloadInfo& Add(const UStruct* Struct, TUniquePtr<FStructPreloadInfo> NewInfo)
	{
		FWriteScopeLock WriteLock(Lock);
		TUniquePtr<FStructPreloadInfo>& SharedInfo = Infos.FindOrAdd(Struct);
		if (!SharedInfo)
		{
			SharedInfo = MoveTemp(NewInfo);
		}
		return *SharedInfo;
	}

private:
	FRWLock Lock;
	TMap<const UStruct*, TUniquePtr<FStructPreloadInfo>> Infos;
};

FFixedLayoutInfoCache& GetFixedLayoutInfoCache()
{
	static FFixedLayoutInfoCache Cache;
	return Cache;
}

bool HasFixedLayout(const UStruct* Struct)
{
	if (Struct->HasAnyFlags(RF_WasLoaded))
	{
		return false;
	}
	if (const UClass* Class = Cast<UClass>(Struct))
	{
		return Class->HasAnyClassFlags(CLASS_Native);
	}
	if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(Struct))
	{
		return (ScriptStruct->StructFlags & STRUCT_Native) != 0;
	}
	return false;
}

bool HasPreloadHook(const UScriptStruct* StructType)
{
	const UScriptStruct::ICppStructOps* CppStructOps = StructType->GetCppStructOps();
	return CppStructOps && CppStructOps->HasGetPreloadDependencies();
}

/** Collects the struct types that FPropertyValueIterator (full recursion) matches directly through a value of Property. */
void CollectDirectStructTypes(const FProperty* Property, TArray<const UScriptStruct*, TInlineAllocator<4>>& OutStructTypes)
{
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		if (const UScriptStruct* StructType = StructProperty->Struct.Get())
		{
			OutStructTypes.Add(StructType);
		}
	}
	else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
	{
		CollectDirectStructTypes(ArrayProperty->Inner, OutStructTypes);
	}
	else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
	{
		CollectDirectStructTypes(SetProperty->ElementProp, OutStructTypes);
	}
	else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
	{
		CollectDirectStructTypes(MapProperty->KeyProp, OutStructTypes);
		CollectDirectStructTypes(MapProperty->ValueProp, OutStructTypes);
	}
	else if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		CollectDirectStructTypes(OptionalProperty->GetValueProperty(), OutStructTypes);
	}
}

/**
 * FInstancedStruct is treated as always containing a hook: the iterator descends into its runtime struct type,
 * which the static type graph can't see.
 */
bool IsHookOrDynamicStructType(const UScriptStruct* StructType)
{
	return StructType == TBaseStructure<FInstancedStruct>::Get() || HasPreloadHook(StructType);
}

/**
 * Returns true if a value of Root can contain, at any depth, a struct that has a preload hook. Root's own hook is
 * not considered. Reads only completed cache entries, so it is safe to call while an entry is being built,
 * including for self-referencing types.
 */
bool CanFieldsContainPreloadHook(const UStruct* Root, FFixedLayoutInfoCache& Cache)
{
	TArray<const UStruct*, TInlineAllocator<16>> PendingStructs;
	TSet<const UStruct*, DefaultKeyFuncs<const UStruct*>, TInlineSetAllocator<16>> VisitedStructs;
	TArray<const UScriptStruct*, TInlineAllocator<4>> StructTypes;
	PendingStructs.Add(Root);
	VisitedStructs.Add(Root);
	while (!PendingStructs.IsEmpty())
	{
		const UStruct* Struct = PendingStructs.Pop(EAllowShrinking::No);
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::IncludeDeprecated, EFieldIteratorFlags::ExcludeInterfaces); It; ++It)
		{
			StructTypes.Reset();
			CollectDirectStructTypes(*It, StructTypes);
			for (const UScriptStruct* StructType : StructTypes)
			{
				if (IsHookOrDynamicStructType(StructType))
				{
					return true;
				}
				if (HasFixedLayout(StructType))
				{
					if (const FStructPreloadInfo* KnownInfo = Cache.Find(StructType))
					{
						if (!KnownInfo->Properties.IsEmpty())
						{
							return true;
						}
						continue;
					}
				}
				bool bAlreadyVisited = false;
				VisitedStructs.Add(StructType, &bAlreadyVisited);
				if (!bAlreadyVisited)
				{
					PendingStructs.Add(StructType);
				}
			}
		}
	}
	return false;
}

const FStructPreloadInfo& FindOrBuildInfo(const UStruct* Struct, FFixedLayoutInfoCache& Cache);

/**
 * Returns true if a value of Property can contain a struct with a preload hook, including a struct held directly.
 * bAllowBuild must be false while an entry is being built, to avoid recursing into the same type.
 */
bool CanPropertyContainPreloadHook(const FProperty* Property, FFixedLayoutInfoCache& Cache, bool bAllowBuild)
{
	TArray<const UScriptStruct*, TInlineAllocator<4>> StructTypes;
	CollectDirectStructTypes(Property, StructTypes);
	for (const UScriptStruct* StructType : StructTypes)
	{
		if (IsHookOrDynamicStructType(StructType))
		{
			return true;
		}
		if (HasFixedLayout(StructType))
		{
			const FStructPreloadInfo* KnownInfo = bAllowBuild ? &FindOrBuildInfo(StructType, Cache) : Cache.Find(StructType);
			if (KnownInfo)
			{
				if (!KnownInfo->Properties.IsEmpty())
				{
					return true;
				}
				continue;
			}
		}
		if (CanFieldsContainPreloadHook(StructType, Cache))
		{
			return true;
		}
	}
	return false;
}

const FStructPreloadInfo& FindOrBuildInfo(const UStruct* Struct, FFixedLayoutInfoCache& Cache)
{
	if (const FStructPreloadInfo* KnownInfo = Cache.Find(Struct))
	{
		return *KnownInfo;
	}

	TUniquePtr<FStructPreloadInfo> NewInfo = MakeUnique<FStructPreloadInfo>();
	if (CanFieldsContainPreloadHook(Struct, Cache))
	{
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::IncludeDeprecated, EFieldIteratorFlags::ExcludeInterfaces); It; ++It)
		{
			if (CanPropertyContainPreloadHook(*It, Cache, /*bAllowBuild*/ false))
			{
				NewInfo->Properties.Add(*It);
			}
		}
	}
	return Cache.Add(Struct, MoveTemp(NewInfo));
}

/**
 * Visits values in the same pre-order as FPropertyValueIterator with FullRecursion and IncludeDeprecated, calling
 * the struct hook where that iterator would match an FStructProperty. A property is skipped only when nothing
 * reachable through it has a hook, so the hook calls, and therefore OutDeps, are unchanged.
 */
class FStructPreloadDependencyWalker
{
public:
	explicit FStructPreloadDependencyWalker(TArray<UObject*>& InOutDeps)
		: OutDeps(InOutDeps)
		, Cache(GetFixedLayoutInfoCache())
		, InstancedStructType(TBaseStructure<FInstancedStruct>::Get())
	{
	}

	/** Mirrors FPropertyValueIterator::FillStructProperties, then recurses into each value it would add. */
	void VisitFields(const UStruct* Struct, const void* StructValue)
	{
		if (Struct == InstancedStructType)
		{
			const FInstancedStruct* InstancedStruct = static_cast<const FInstancedStruct*>(StructValue);
			if (InstancedStruct->GetScriptStruct() && InstancedStruct->GetMemory())
			{
				StructValue = InstancedStruct->GetMemory();
				Struct = InstancedStruct->GetScriptStruct();
			}
		}

		// TFieldIterator with IncludeSuper visits each level's own properties, then GetInheritanceSuper()'s.
		for (const UStruct* Level = Struct; Level; Level = Level->GetInheritanceSuper())
		{
			if (HasFixedLayout(Level))
			{
				for (const FProperty* Property : FindOrBuildInfo(Level, Cache).Properties)
				{
					VisitPropertyValues(Property, StructValue);
				}
				return;
			}

			for (TFieldIterator<FProperty> It(Level, EFieldIteratorFlags::ExcludeSuper, EFieldIteratorFlags::IncludeDeprecated, EFieldIteratorFlags::ExcludeInterfaces); It; ++It)
			{
				if (CanPropertyContainPreloadHook(*It, Cache, /*bAllowBuild*/ true))
				{
					VisitPropertyValues(*It, StructValue);
				}
			}
		}
	}

private:
	void VisitPropertyValues(const FProperty* Property, const void* ContainerValue)
	{
		for (int32 StaticIndex = 0; StaticIndex < Property->ArrayDim; ++StaticIndex)
		{
			VisitValue(Property, Property->ContainerPtrToValuePtr<void>(ContainerValue, StaticIndex));
		}
	}

	/** Only called for properties that can contain a hook; for containers that means their element type can. */
	void VisitValue(const FProperty* Property, const void* PropertyValue)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			UScriptStruct* StructType = StructProperty->Struct;
			if (UScriptStruct::ICppStructOps* CppStructOps = StructType->GetCppStructOps())
			{
				CppStructOps->GetPreloadDependencies(const_cast<void*>(PropertyValue), OutDeps);
			}
			VisitFields(StructType, PropertyValue);
		}
		else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			FScriptArrayHelper Helper(ArrayProperty, PropertyValue);
			const int32 Num = Helper.Num();
			for (int32 DynamicIndex = 0; DynamicIndex < Num; ++DynamicIndex)
			{
				VisitValue(ArrayProperty->Inner, Helper.GetRawPtr(DynamicIndex));
			}
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
		{
			const bool bVisitKeys = CanPropertyContainPreloadHook(MapProperty->KeyProp, Cache, /*bAllowBuild*/ true);
			const bool bVisitValues = CanPropertyContainPreloadHook(MapProperty->ValueProp, Cache, /*bAllowBuild*/ true);
			FScriptMapHelper Helper(MapProperty, PropertyValue);
			for (FScriptMapHelper::FIterator It(Helper); It; ++It)
			{
				if (bVisitKeys)
				{
					VisitValue(MapProperty->KeyProp, Helper.GetKeyPtr(It));
				}
				if (bVisitValues)
				{
					VisitValue(MapProperty->ValueProp, Helper.GetValuePtr(It));
				}
			}
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			FScriptSetHelper Helper(SetProperty, PropertyValue);
			for (FScriptSetHelper::FIterator It(Helper); It; ++It)
			{
				VisitValue(SetProperty->ElementProp, Helper.GetElementPtr(It));
			}
		}
		else if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			if (const void* InnerValue = OptionalProperty->GetValuePointerForReadIfSet(PropertyValue))
			{
				VisitValue(OptionalProperty->GetValueProperty(), InnerValue);
			}
		}
	}

	TArray<UObject*>& OutDeps;
	FFixedLayoutInfoCache& Cache;
	const UScriptStruct* InstancedStructType;
};
} // namespace PreloadDependencyWalker

void GatherNestedStructPreloadDependencies(const UStruct* Struct, const void* StructValue, TArray<UObject*>& OutDeps)
{
	// The fixed-layout cache does not track hot reload, so only the cook commandlet uses the walker.
	if (IsCookLookupCacheEnabled())
	{
		PreloadDependencyWalker::FStructPreloadDependencyWalker Walker(OutDeps);
		Walker.VisitFields(Struct, StructValue);
		return;
	}

	// The iterator will recursively loop through all structs in structs/containers too.
	for (TPropertyValueIterator<FStructProperty> It(Struct, StructValue); It; ++It)
	{
		const UScriptStruct* StructType = It.Key()->Struct;
		if (UScriptStruct::ICppStructOps* CppStructOps = StructType->GetCppStructOps())
		{
			void* StructDataPtr = const_cast<void*>(It.Value());
			CppStructOps->GetPreloadDependencies(StructDataPtr, OutDeps);
		}
	}
}
} // namespace UE::CoreUObject::Private
