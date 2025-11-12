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
	virtual void OnPostAssetValidation(TArray<TSharedRef<FTokenizedMessage>>& OutMessages) override;

private:
	/** Collected base materials for which to validate the full hierarchy after individual asset validation is complete. */
	UPROPERTY()
	TArray<TObjectPtr<class UMaterial>> BaseMaterials;
	/** Collected individual assets whose changes should be taken into account when doing full hierarchy validation. */
	UPROPERTY()
	TArray<TObjectPtr<class UMaterialInterface>> ModifiedObjects;
};

/** Implementation of UMaterialEditorValidatorBase that applies validation for limiting the addition of material permutations. */
UCLASS()
class UMaterialEditorValidator_Permutation : public UMaterialEditorValidatorBase
{
	GENERATED_BODY()

	virtual bool Validate(UMaterialInterface* InMaterial, FMaterialEditorValidatorContext& InContext) const override;
};
