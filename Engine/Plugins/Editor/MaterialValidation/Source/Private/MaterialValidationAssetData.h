// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialInstanceBasePropertyOverrides.h"
#include "MaterialValidationAssetData.generated.h"

/** 
 * Extracted data from UMaterial to be used for predicting the shader permutation ID of UMaterial and child UMaterialInstances. 
 * This is intended for storage external to the UMaterial so that we don't need to load it.
 * In future this may be better in the AssetData, but we will need to resave all assets before we can rely on that.
 */
USTRUCT(MinimalAPI)
struct FMaterialValidationAssetData_Material
{
	GENERATED_BODY()

	UPROPERTY()
	FMaterialInstanceBasePropertyOverrides BaseProperties;
	UPROPERTY()
 	TArray<uint32> StaticSwitchValues;
 	UPROPERTY()
 	TArray<uint32> ComponentMaskValues;
	UPROPERTY()
	uint32 StaticPropertyLayoutHash;
	UPROPERTY()
	uint32 MaterialLayerHash;
	UPROPERTY()
	uint32 PermutationHash;
	UPROPERTY()
	int32 ShaderCount;
};

/**
 * Extracted data from UMaterialInstance to be used for predicting the shader permutation.
 * This is intended for storage external to the UMaterialInstance so that we don't need to load it.
 * In future this may be better in the AssetData, but we will need to resave all assets before we can rely on that.
 */
USTRUCT(MinimalAPI)
struct FMaterialValidationAssetData_MaterialInstance
{
	GENERATED_BODY()

	UPROPERTY()
	FMaterialInstanceBasePropertyOverrides BasePropertyOverrides;
 	UPROPERTY()
 	TArray<uint32> StaticSwitchOverrideMask;
 	UPROPERTY()
 	TArray<uint32> StaticSwitchOverrideValues;
 	UPROPERTY()
 	TArray<uint32> ComponentMaskOverrideMask;
 	UPROPERTY()
 	TArray<uint32> ComponentMaskOverrideValues;
	UPROPERTY()
	uint32 MaterialLayerHash;
	UPROPERTY()
	uint32 PermutationHash;
	UPROPERTY()
	int32 ShaderCount;
};
