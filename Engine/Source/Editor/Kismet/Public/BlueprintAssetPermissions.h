// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetPermissions.h"

#include "BlueprintAssetPermissions.generated.h"

class UBlueprint;
class UClass;

UCLASS()
class KISMET_API UBlueprintAssetPermissions : public UAssetPermissions
{
	GENERATED_BODY()

public:
	FPathPermissionList& GetClassPermissions();
	FPathPermissionList& GetFunctionPermissions();
	FPathPermissionList& GetStructPermissions();
	FPathPermissionList& GetEnumPermissions();
	FNamePermissionList& GetPinCategoryPermissions();
};