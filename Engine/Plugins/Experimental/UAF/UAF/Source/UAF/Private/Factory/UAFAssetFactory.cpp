// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/UAFAssetFactory.h"

#include "UAF/UAFAssetData.h"
#include "Templates/SubclassOf.h"

namespace UE::UAF
{
TMap<UClass*, FAssetDataFactory::FInitializerInfo> FAssetDataFactory::AssetInitializers;
TArray<UClass*> FAssetDataFactory::AllSupportedObjectClasses;

const FAssetDataFactory::FInitializerInfo* FAssetDataFactory::FindAssetInitializer(const UClass* Class)
{
	check(Class != nullptr);
	FInitializerInfo* InitializerInfo;
	const UClass* SearchClass = Class;
	do
	{
		InitializerInfo = AssetInitializers.Find(SearchClass);
		SearchClass = SearchClass->GetSuperClass();
	}
	while (InitializerInfo == nullptr && SearchClass != nullptr);
	return InitializerInfo;
}

void FAssetDataFactory::RegisterAsset(TSubScriptStructOf<FUAFAssetData> AssetDataType, UClass* ObjectClass, FAssetInitializer&& Initializer)
{
	checkf(AssetInitializers.Contains(ObjectClass) == false, TEXT("Attempting to register type %s in UAF::FAssetFactory twice"), *ObjectClass->GetFullName());

	AssetInitializers.Add(ObjectClass, FInitializerInfo(AssetDataType, Initializer));
	AllSupportedObjectClasses.Add(ObjectClass);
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

void FAssetDataFactory::UnregisterAsset(TSubScriptStructOf<FUAFAssetData> AssetDataType, UClass* ObjectClass)
{
	check(ObjectClass != nullptr);
	check(AssetDataType != nullptr);

	int Removed = AssetInitializers.Remove(ObjectClass);
	check(Removed > 0);
	Removed = AllSupportedObjectClasses.Remove(ObjectClass);
	check(Removed > 0);
}

TConstArrayView<UClass*> FAssetDataFactory::GetRegisteredObjectClasses()
{
	return AllSupportedObjectClasses;
}

TArray<UClass*> FAssetDataFactory::GetRegisteredObjectClasses(TSubScriptStructOf<FUAFAssetData> BaseAssetType)
{
	TArray<UClass*> CompatibleClasses;
	CompatibleClasses.Reserve(AllSupportedObjectClasses.Num());

	for (auto Info : AssetInitializers)
	{
		if (Info.Value.AssetDataType->IsChildOf(BaseAssetType.Get()))
		{
			CompatibleClasses.Add(Info.Key);
		}
	}

	return CompatibleClasses;
}
}


