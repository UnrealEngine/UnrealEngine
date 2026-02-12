// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/UAFAssetFactory.h"

#include "UAF/UAFAssetData.h"
#include "Templates/SubclassOf.h"

namespace UE::UAF
{
TMap<FTopLevelAssetPath, FAssetDataFactory::FInitializerInfo> FAssetDataFactory::AssetInitializers;
TArray<FTopLevelAssetPath> FAssetDataFactory::AllSupportedObjectClassPaths;

const FAssetDataFactory::FInitializerInfo* FAssetDataFactory::FindAssetInitializer(const UClass* Class)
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

FTopLevelAssetPath FAssetDataFactory::RegisterAsset(TSubScriptStructOf<FUAFAssetData> AssetDataType, UClass* ObjectClass, FAssetInitializer&& Initializer)
{
	const FTopLevelAssetPath ClassPathName = ObjectClass->GetClassPathName();
	checkf(AssetInitializers.Contains(ClassPathName) == false, TEXT("Attempting to register type %s in UAF::FAssetFactory twice"), *ObjectClass->GetFullName());

	AssetInitializers.Add(ClassPathName, FInitializerInfo(AssetDataType, Initializer));
	AllSupportedObjectClassPaths.Add(ClassPathName);
	return ClassPathName;
}

TInstancedStruct<FUAFAssetData> FAssetDataFactory::CreateUAFAssetDataFromObject(const UObject* Object)
{
	check(Object != nullptr);
	
	const FInitializerInfo* InitializerInfo = FindAssetInitializer(Object->GetClass());
	if (ensureMsgf(InitializerInfo != nullptr, TEXT("Unsupported object type (%s) passed to UAF::FAssetFactory"), *Object->GetClass()->GetFullName()))
	{
		return InitializerInfo->Initializer(Object);
	}

	return TInstancedStruct<FUAFAssetData>();
}

void FAssetDataFactory::UnregisterAsset(const FTopLevelAssetPath& InObjectClassPath)
{
	check(InObjectClassPath.IsValid());

	int Removed = AssetInitializers.Remove(InObjectClassPath);
	check(Removed > 0);
	Removed = AllSupportedObjectClassPaths.Remove(InObjectClassPath);
	check(Removed > 0);
}

TArray<UClass*> FAssetDataFactory::GetRegisteredObjectClasses()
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

TArray<UClass*> FAssetDataFactory::GetRegisteredObjectClasses(TSubScriptStructOf<FUAFAssetData> BaseAssetType)
{
	TArray<UClass*> CompatibleClasses;
	CompatibleClasses.Reserve(AllSupportedObjectClassPaths.Num());

	for (auto Info : AssetInitializers)
	{
		if (Info.Value.AssetDataType->IsChildOf(BaseAssetType.Get()))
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


