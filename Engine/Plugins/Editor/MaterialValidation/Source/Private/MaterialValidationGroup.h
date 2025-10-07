// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "MaterialValidationGroup.generated.h"

class UMaterial;

/** Description of validation setup for a single UMaterial. */
USTRUCT(MinimalAPI)
struct FMaterialValidationDesc
{
	GENERATED_BODY()

	/** Array of currently approved material permutations. */
	UPROPERTY(VisibleAnywhere, Category = Material)
	TArray<uint32> ApprovedPermutationHashes;
};

/** Data Asset containing the validation setup for a group of UMaterials. */
UCLASS(MinimalAPI)
class UMaterialValidationGroup : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Array of users that are approved to modify the Material assets in Materials and under the MaterialPaths. */
	UPROPERTY(EditAnywhere, Category = Material)
	TArray<FString> Approvers;

	/** Array of directory paths where UMaterial creation requires approval. */
	UPROPERTY(EditAnywhere, Category = Material)
	TArray<FDirectoryPath> MaterialPaths;

	/** Map of UMaterial assets to validation descriptions. */
	UPROPERTY(EditAnywhere, Category = Material, meta = (DisplayThumbnail = False, HidePinAssetPicker = True))
	TMap<TSoftObjectPtr<UMaterial>, FMaterialValidationDesc> Materials;

	/** 
	 * Add all Material assets found under the MaterialPaths.
	 * The new material assets will have empty approved permutation lists.
	 */
	UFUNCTION(CallInEditor, Category = Actions, meta = (DisplayName = "Update From Material Paths"))
	void UpdateFromPaths();

	/** 
	 * Update current state of all Materials.
	 * For each material this will traverse the material instance hierachy and add all existing permutations to the approved permutation list.
	 */
	UFUNCTION(CallInEditor, Category = Actions, meta = (DisplayName = "Update Approved Lists"))
	void Update();

protected:
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
};
