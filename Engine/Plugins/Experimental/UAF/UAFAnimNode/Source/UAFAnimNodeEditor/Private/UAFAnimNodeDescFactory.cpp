// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeDescFactory.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "Templates/SubclassOf.h"

namespace UE::UAF
{
TMap<FTopLevelAssetPath, FUAFAnimNodeDataFactory::FInitializerInfo> FUAFAnimNodeDataFactory::AssetInitializers;
TArray<FTopLevelAssetPath> FUAFAnimNodeDataFactory::AllSupportedObjectClassPaths;

const FUAFAnimNodeDataFactory::FInitializerInfo* FUAFAnimNodeDataFactory::FindAssetInitializer(const UClass* Class)
{
	check(Class != nullptr);
	FInitializerInfo* InitializerInfo;
	const UClass* SearchClass = Class;
	do
	{
		InitializerInfo = AssetInitializers.Find(SearchClass->GetClassPathName());
		SearchClass = SearchClass->GetSuperClass();
	}
	while (InitializerInfo == nullptr && SearchClass != nullptr);
	return InitializerInfo;
}

FTopLevelAssetPath FUAFAnimNodeDataFactory::RegisterAsset(TSubScriptStructOf<FUAFAnimNodeDesc> AnimNodeDataType, UClass* ObjectClass, FAssetInitializer&& Initializer)
{
	const FTopLevelAssetPath ClassPathName = ObjectClass->GetClassPathName();
	
	// todo: we may want to support this for licensee overrides
	checkf(AssetInitializers.Contains(ClassPathName) == false, TEXT("Attempting to register type %s in UAF::FUAFAnimNodeDataFactory twice"), *ObjectClass->GetFullName());

	AssetInitializers.Add(ClassPathName, FInitializerInfo(AnimNodeDataType, Initializer));
	AllSupportedObjectClassPaths.Add(ClassPathName);
	return ClassPathName;
}

TInstancedStruct<FUAFAnimNodeDesc> FUAFAnimNodeDataFactory::CreateUAFAnimNodeDataFromObject(UObject* Object)
{
	check(Object != nullptr);
	
	const FInitializerInfo* InitializerInfo = FindAssetInitializer(Object->GetClass());
	if (ensureMsgf(InitializerInfo != nullptr, TEXT("Unsupported object type (%s) passed to UAF::FAnimNodeFactory"), *Object->GetClass()->GetFullName()))
	{
		return InitializerInfo->Initializer(Object);
	}

	return TInstancedStruct<FUAFAnimNodeDesc>();
}

TInstancedStruct<FUAFAnimNodeDesc> FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectWithSettings(UObject* Asset, const TInstancedStruct<FUAFAnimNodeDesc>& CurrentDesc)
{
	TInstancedStruct<FUAFAnimNodeDesc> FromAsset = CreateUAFAnimNodeDataFromObject(Asset);

	const UScriptStruct* NewStruct = FromAsset.GetScriptStruct();

	// If the asset produces a different type (or there's no prior value), there's nothing to retain
	if (NewStruct == nullptr || !CurrentDesc.IsValid() || CurrentDesc.GetScriptStruct() != NewStruct)
	{
		return FromAsset;
	}

	// Copy over any non-default properties from Factory generated Desc to a copy of CurrentDesc
	TInstancedStruct<FUAFAnimNodeDesc> Result = CurrentDesc;
	TInstancedStruct<FUAFAnimNodeDesc> DefaultInstance;
	DefaultInstance.InitializeAsScriptStruct(NewStruct);

	uint8* ResultMemory = Result.GetMutableMemory();
	const uint8* AssetMemory = FromAsset.GetMemory();
	const uint8* DefaultMemory = DefaultInstance.GetMemory();

	for (TFieldIterator<FProperty> PropertyIt(NewStruct); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		if (!Property->Identical_InContainer(AssetMemory, DefaultMemory))
		{
			Property->CopyCompleteValue_InContainer(ResultMemory, AssetMemory);
		}
	}

	return Result;
}

void FUAFAnimNodeDataFactory::UnregisterAsset(const FTopLevelAssetPath& InObjectClassPath)
{
	check(InObjectClassPath.IsValid());

	int Removed = AssetInitializers.Remove(InObjectClassPath);
	ensure(Removed > 0);
	Removed = AllSupportedObjectClassPaths.Remove(InObjectClassPath);
	ensure(Removed > 0);
}

UAFANIMNODEEDITOR_API bool FUAFAnimNodeDataFactory::IsAssetRegistered(const UClass* AssetClass)
{
	return FindAssetInitializer(AssetClass) != nullptr;
}

TArray<UClass*> FUAFAnimNodeDataFactory::GetRegisteredObjectClasses()
{
	TArray<UClass*> AllSupportedObjectClasses;
	AllSupportedObjectClasses.Reserve(AllSupportedObjectClassPaths.Num());
	for (const FTopLevelAssetPath& ClassName : AllSupportedObjectClassPaths)
	{
		if (UClass* Class = FindObject<UClass>(nullptr, ClassName.ToString()))
		{
			AllSupportedObjectClasses.Add(Class);
		}
	}
	return AllSupportedObjectClasses;
}

TArray<UClass*> FUAFAnimNodeDataFactory::GetRegisteredObjectClasses(TSubScriptStructOf<FUAFAnimNodeDesc> BaseAssetType)
{
	TArray<UClass*> CompatibleClasses;
	CompatibleClasses.Reserve(AllSupportedObjectClassPaths.Num());

	for (auto Info : AssetInitializers)
	{
		if (Info.Value.AnimNodeDataType->IsChildOf(BaseAssetType.Get()))
		{
			if (UClass* Class = FindObject<UClass>(nullptr, Info.Key.ToString()))
			{
				CompatibleClasses.Add(Class);
			}
		}
	}

	return CompatibleClasses;
}
}


