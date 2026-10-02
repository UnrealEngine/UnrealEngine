// Copyright Epic Games, Inc. All Rights Reserved.

#include "MutableAssetUserData.h"
#include "MuCO/CustomizableObjectUserDataAssetCollector.h"
#include "Engine/AssetUserData.h"
#include "UObject/StrongObjectPtrTemplates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MutableAssetUserData)

void FMutableAssetUserData::CollectAssets(TAdderReserverRef<FSoftObjectPath> Adder) const
{
	if (const ICustomizableObjectUserDataAssetCollector* AssetCollector = 
			Cast<ICustomizableObjectUserDataAssetCollector>(AssetUserData))
	{
		AssetCollector->CollectAssets(Adder);
	}
}


void FMutableAssetUserData::CollectObjects(TArray<TStrongObjectPtr<UObject>>& Objects) const
{
	Objects.Add(TStrongObjectPtr<UObject>(AssetUserData));	
}
