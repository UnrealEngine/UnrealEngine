// Copyright Epic Games, Inc. All Rights Reserved.

#include "MutableAssetUserData.h"
#include "MuCO/CustomizableObjectUserDataAssetCollector.h"
#include "Engine/AssetUserData.h"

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
