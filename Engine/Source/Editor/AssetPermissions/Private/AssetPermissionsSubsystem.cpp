// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetPermissionsSubsystem.h"
#include "AssetRegistry/AssetData.h"
#include "AssetPermissions.h"

UAssetPermissionsSubsystem::UAssetPermissionsSubsystem()
{
	DefaultAssetPermissionsFactory = CreateDefaultSubobject<UAssetPermissionsFactory>(TEXT("DefaultAssetPermissionsFactory"));
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::GetAssetPermissionsFactory(const UObject* ForObject)
{
	return GetAssetPermissionsFactory(FTopLevelAssetPath(ForObject).ToString());
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::GetAssetPermissionsFactory(const FAssetData& ForAsset)
{
	return GetAssetPermissionsFactory(ForAsset.GetObjectPathString());
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::GetAssetPermissionsFactory(const FStringView ForContext)
{
	if (ForContext.IsEmpty())
	{
		return DefaultAssetPermissionsFactory;
	}
 
	//	If an object path itself is not explicitly registered, then we fall back to the next highest permission level that's set.
	//	@todo - Potentially store the map key differently to optimize for permissions set on different parts of an object path tree.
	TObjectPtr<UAssetPermissionsFactory>* AssetPermissionsFactoryPtr = AssetPermissionsFactories.FindByHash(GetTypeHash(ForContext), ForContext);
	if (!AssetPermissionsFactoryPtr
		&& FPackageName::IsValidPath(ForContext))
	{
		FString PackageName = FTopLevelAssetPath(ForContext).GetPackageName().ToString();
		AssetPermissionsFactoryPtr = AssetPermissionsFactories.Find(PackageName);
		if (!AssetPermissionsFactoryPtr)
		{
			FString PackageRoot = FPackageName::GetPackageMountPoint(PackageName).ToString();
			AssetPermissionsFactoryPtr = AssetPermissionsFactories.Find(PackageRoot);
			if (!AssetPermissionsFactoryPtr)
			{
				return DefaultAssetPermissionsFactory;
			}
		}
	}

	if (AssetPermissionsFactoryPtr)
	{
		return *AssetPermissionsFactoryPtr;
	}

	return AssetPermissionsFactories.Add(FString(ForContext), NewObject<UAssetPermissionsFactory>(this));
}