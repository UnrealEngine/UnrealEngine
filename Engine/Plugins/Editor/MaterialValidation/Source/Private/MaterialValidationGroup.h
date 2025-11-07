// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "MaterialValidationAssetData.h"
#include "MaterialValidationGroup.generated.h"

class UMaterial;

/** Description of validation setup for a single UMaterial. */
USTRUCT(MinimalAPI)
struct FMaterialValidationDesc
{
	GENERATED_BODY()
	
	/** The approved base material permutation. */
	UPROPERTY()
	uint32 BaseMaterialHash;

	/** Array of currently approved material permutations not including the BaseMaterialHash. */
	UPROPERTY()
	TArray<uint32> ApprovedPermutationHashes;
};

/** Data Asset containing the validation setup for a group of UMaterials. */
UCLASS(MinimalAPI)
class UMaterialValidationGroup : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Array of explicit directory paths that we use when searching for UMaterial packages that need validating. */
	UPROPERTY(EditAnywhere, Category = Material)
	TArray<FDirectoryPath> MaterialPaths;

	/** Array of explicit directory paths that we exclude when searching for UMaterial packages that need validating. */
	UPROPERTY(EditAnywhere, Category = Material)
	TArray<FDirectoryPath> MaterialExcludePaths;

	/** Use the project content path in addition to MaterialPaths when searching for UMaterials. */
	UPROPERTY(EditAnywhere, Category = Material, meta = (DisplayName = "Include All Project Content"))
	bool bAddProjectPath;

	/** Use all project plugin content paths in addition to MaterialPaths when searching for UMaterials. */
	UPROPERTY(EditAnywhere, Category = Material, meta = (DisplayName = "Include All Project Plugin Content"))
	bool bAddProjectPluginPaths;

	/** Map of UMaterial asset paths to validation descriptions. Paths are FString to avoid references to the actual assets which would need managing on asset delete etc. */
	UPROPERTY(VisibleAnywhere, Category = Material)
	TMap<FString, FMaterialValidationDesc> Materials;

	/** Remove all Material assets that cannot be found on disk. */
	UFUNCTION(CallInEditor, Category = Actions, meta = (DisplayName = "Remove Missing Materials"))
	void RemoveMissing();

	/** 
	 * Add all Material assets found under the material search paths.
	 * The new material assets will have empty approved permutation lists.
	 */
	UFUNCTION(CallInEditor, Category = Actions, meta = (DisplayName = "Update From Material Paths"))
	void UpdateFromPaths();

	/** 
	 * Update current state of all Materials.
	 * For each material this will traverse the material instance hierarchy and add all existing permutations to the approved permutation list.
	 */
	UFUNCTION(CallInEditor, Category = Actions, meta = (DisplayName = "Update Approved Lists"))
	void Update();

protected:
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
};
