// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintAssetPermissions.h"

FPathPermissionList& UBlueprintAssetPermissions::GetClassPermissions()
{
	static const FName NAME_AllowedClasses(TEXT("AllowedClasses"));
	return GetPathPermissionList(NAME_AllowedClasses);
}

FPathPermissionList& UBlueprintAssetPermissions::GetFunctionPermissions()
{
	static const FName NAME_AllowedFunctions(TEXT("AllowedFunctions"));
	return GetPathPermissionList(NAME_AllowedFunctions);
}

FPathPermissionList& UBlueprintAssetPermissions::GetStructPermissions()
{
	static const FName NAME_AllowedStructs(TEXT("AllowedStructs"));
	return GetPathPermissionList(NAME_AllowedStructs);
}

FPathPermissionList& UBlueprintAssetPermissions::GetEnumPermissions()
{
	static const FName NAME_AllowedEnums(TEXT("AllowedEnums"));
	return GetPathPermissionList(NAME_AllowedEnums);
}

FNamePermissionList& UBlueprintAssetPermissions::GetPinCategoryPermissions()
{
	static const FName NAME_AllowedPinCategories(TEXT("AllowedPinCategories"));
	return GetNamePermissionList(NAME_AllowedPinCategories);
}