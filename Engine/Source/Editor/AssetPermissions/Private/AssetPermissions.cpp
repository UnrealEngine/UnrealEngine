// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetPermissions.h"

bool UAssetPermissions::HasFiltering() const
{
	for (FNamePermissionLists::TConstIterator It(NamePermissionLists); It; ++It)
	{
		if (It->Value.HasFiltering())
		{
			return true;
		}
	}

	for (FPathPermissionLists::TConstIterator It(PathPermissionLists); It; ++It)
	{
		if (It->Value.HasFiltering())
		{
			return true;
		}
	}

	return false;
}

FNamePermissionList& UAssetPermissions::GetNamePermissionList(FName ListId)
{
	return NamePermissionLists.FindOrAdd(ListId);
}

FPathPermissionList& UAssetPermissions::GetPathPermissionList(FName ListId)
{
	return PathPermissionLists.FindOrAdd(ListId);
}

void UAssetPermissionsFactory::ClearAssetPermissions()
{
	AssetPermissionsObjects.Reset();
}

TObjectPtr<UAssetPermissions>& UAssetPermissionsFactory::GetTypedPermissionsObject(UClass* ForClass)
{
	TObjectPtr<UAssetPermissions>& AssetPermissionsObject = AssetPermissionsObjects.FindOrAdd(ForClass);
	if (!AssetPermissionsObject)
	{
		AssetPermissionsObject = NewObject<UAssetPermissions>(this, ForClass);
	}

	return AssetPermissionsObject;
}