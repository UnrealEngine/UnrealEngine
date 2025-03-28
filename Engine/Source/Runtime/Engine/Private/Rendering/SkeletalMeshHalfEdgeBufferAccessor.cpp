// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rendering/SkeletalMeshHalfEdgeBufferAccessor.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetData.h"

FName SkeletalMeshHalfEdgeBufferAccessor::GetHalfEdgeRequirementAssetTagName()
{
	static FName Tag("bRequiresSkeletalMeshHalfEdgeBuffer");
	return Tag;
}

bool SkeletalMeshHalfEdgeBufferAccessor::IsHalfEdgeRequired(TSoftObjectPtr<UObject> InAssetSoftPtr)
{
	if (InAssetSoftPtr.IsNull())
	{
		return false;
	}
	
	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");	

	FAssetData AssetData;
	AssetRegistryModule.TryGetAssetByObjectPath(InAssetSoftPtr.ToSoftObjectPath(), AssetData);

	
	// if (AssetData.GetClass()->ImplementsInterface(USkeletalMeshHalfEdgeBufferAccessor::StaticClass()))
	{
		bool bIsHalfEdgeRequired = false;
		if (AssetData.GetTagValue<bool>(GetHalfEdgeRequirementAssetTagName(), bIsHalfEdgeRequired))
		{
			if (bIsHalfEdgeRequired)
			{
				return true;
			}
		}
		else
		{
			// Fallback path
			// Older assets may not have this tag serialized yet, lets trigger a load and query it directly
			// However this isn't bulletproof since loading new assets isn't allowed when this function is called by certain loaders (ZenLoader)
			if (ISkeletalMeshHalfEdgeBufferAccessor* HalfEdgeBufferAccessor = Cast<ISkeletalMeshHalfEdgeBufferAccessor>(InAssetSoftPtr.LoadSynchronous()))
			{
				if (HalfEdgeBufferAccessor->IsSkeletalMeshHalfEdgeBufferRequired())
				{
					return true;
				}
			}
		}
	}

	return false;
}
