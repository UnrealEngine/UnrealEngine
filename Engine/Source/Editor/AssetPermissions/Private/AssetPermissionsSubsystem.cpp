// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetPermissionsSubsystem.h"
#include "AssetRegistry/AssetData.h"
#include "AssetPermissions.h"

void UAssetPermissionsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	DefaultAssetPermissionsFactory = NewObject<UAssetPermissionsFactory>(this, TEXT("DefaultAssetPermissionsFactory"));
}

void UAssetPermissionsSubsystem::Deinitialize()
{
	if (DefaultAssetPermissionsFactory)
	{
		DefaultAssetPermissionsFactory->MarkAsGarbage();
		DefaultAssetPermissionsFactory = nullptr;
	}
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::GetAssetPermissionsFactory(const UObject* ForObject) const
{
	if (!ForObject
		|| AssetPermissionsFactories.IsEmpty())
	{
		return DefaultAssetPermissionsFactory;
	}

	return GetAssetPermissionsFactory(FTopLevelAssetPath(ForObject).ToString());
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::GetAssetPermissionsFactory(const FAssetData& ForAsset) const
{
	if (!ForAsset.IsValid()
		|| AssetPermissionsFactories.IsEmpty())
	{
		return DefaultAssetPermissionsFactory;
	}

	return GetAssetPermissionsFactory(ForAsset.GetObjectPathString());
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::GetAssetPermissionsFactory(const FStringView ForContext) const
{
	if (ForContext.IsEmpty()
		|| AssetPermissionsFactories.IsEmpty())
	{
		return DefaultAssetPermissionsFactory;
	}
 
	//	If an object path itself is not explicitly registered, then we fall back to the next highest permission level that's set.
	//	@todo - Potentially store the map key differently to optimize for permissions set on different parts of an object path tree.
	const TObjectPtr<UAssetPermissionsFactory>* AssetPermissionsFactoryPtr = AssetPermissionsFactories.FindByHash(GetTypeHash(ForContext), ForContext);
	if (!AssetPermissionsFactoryPtr
		&& FPackageName::IsValidPath(ForContext))
	{
		FString PackageName = FTopLevelAssetPath(ForContext).GetPackageName().ToString();
		AssetPermissionsFactoryPtr = AssetPermissionsFactories.Find(PackageName);
		if (!AssetPermissionsFactoryPtr)
		{
			FString PackageRoot = FPackageName::GetPackageMountPoint(PackageName).ToString();
			AssetPermissionsFactoryPtr = AssetPermissionsFactories.Find(PackageRoot);
		}
	}

	if (AssetPermissionsFactoryPtr)
	{
		return *AssetPermissionsFactoryPtr;
	}

	return DefaultAssetPermissionsFactory;
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::FindOrAddAssetPermissionsFactory(const UObject* ForObject)
{
	if (!ForObject)
	{
		return DefaultAssetPermissionsFactory;
	}

	return FindOrAddAssetPermissionsFactory(FTopLevelAssetPath(ForObject).ToString());
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::FindOrAddAssetPermissionsFactory(const FAssetData& ForAsset)
{
	if (!ForAsset.IsValid())
	{
		return DefaultAssetPermissionsFactory;
	}

	return FindOrAddAssetPermissionsFactory(ForAsset.GetObjectPathString());
}

UAssetPermissionsFactory* UAssetPermissionsSubsystem::FindOrAddAssetPermissionsFactory(const FStringView ForContext)
{
	if (ForContext.IsEmpty())
	{
		return DefaultAssetPermissionsFactory;
	}

	return AssetPermissionsFactories.FindOrAdd(FString(ForContext), NewObject<UAssetPermissionsFactory>(this));
}

void UAssetPermissionsSubsystem::ClearAssetPermissions()
{
	AssetPermissionsFactories.Reset();
	DefaultAssetPermissionsFactory->ClearAssetPermissions();
}