// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorValidatorBase.h"
#include "MaterialEditorValidation.h"

#include "MaterialValidators.generated.h"

/** Implementation of UEditorValidatorBase that applies validation for limiting the addition of material permutations from UMaterials. */
UCLASS()
class UEditorValidator_MaterialPermutation : public UEditorValidatorBase
{
	GENERATED_BODY()

	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) override;
};

/** Implementation of UEditorValidatorBase that applies validation for limiting the addition of material permutations from UMaterialInstances. */
UCLASS()
class UEditorValidator_MaterialInstancePermutation : public UEditorValidatorBase
{
	GENERATED_BODY()

	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) override;
};

/** Implementation of UMaterialEditorValidatorBase that applies validation for limiting the addition of material permutations. */
UCLASS()
class UMaterialEditorValidator_Permutation : public UMaterialEditorValidatorBase
{
	GENERATED_BODY()

	virtual bool Validate(UMaterialInterface* InMaterial, FMaterialEditorValidatorContext& InContext) const override;
};
