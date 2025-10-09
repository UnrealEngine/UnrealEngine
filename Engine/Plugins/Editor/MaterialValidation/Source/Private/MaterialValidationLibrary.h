// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "MaterialValidationLibrary.generated.h"

class UMaterial;
class UMaterialInterface;
class UMaterialInstanceConstant;

/** Material validation functionality exposed as a library of Blueprint functions. */
UCLASS(MinimalAPI, meta = (ScriptName = "MaterialValidationLibrary"))
class UMaterialValidationLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_UCLASS_BODY()

	/** 
	 * Get all configured Material Validation Groups.
	 * 
	 * @param OutGroups		The returned array of groups.
	 * @param bInSyncLoad	Whether to sync load the group assets. When false we don't return unloaded group objects, but we do trigger async loading for them.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void GetAllGroups(TArray<UMaterialValidationGroup*>& OutGroups, bool bInSyncLoad);

	/**
	 * Remove all UMaterials from a Material Validation Group.
	 * 
	 * @param InGroup	The group to reset.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void ResetGroup(UMaterialValidationGroup* InGroup);

	/** 
	 * Add UMaterials to a Material Validation Group.
	 *
	 * @param InGroup				The group to add materials to.
	 * @param InMaterials			The array of materials to add.
	 * @param bInUpdatePermutations	true to calculate and register all existing permutations for the materials (can be slow to load and analyze the tree of material instances).
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void AddMaterialsToGroup(UMaterialValidationGroup* InGroup, TArray<UMaterial*> const& InMaterials, bool bInUpdatePermutations);

	/**
	 * Add all UMaterials to the Material Validation Group which are found in its material search directories.
	 * This will only add materials, and not remove existing ones.
	 * Materials are not updated with their permutations, so that newly found materials will have no approved permutations.
	 *
	 * @param InGroup				The group to add materials to.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void AddMaterialsFromGroupDirectoryPaths(UMaterialValidationGroup* InGroup);

	/**
	 * Remove all UMaterials that no longer exist on disk from the Material Validation Group.
	 *
	 * @param InGroup	The group to update
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void RemoveMissingMaterialsFromGroup(UMaterialValidationGroup* InGroup);

	/**
	 * Recalculate and reregister all existing permutations for all the existing materials in a Material Validation Group (can be slow to load and analyze the tree of material instances).
	 *
	 * @param InGroup	The group to update.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void UpdateAllMaterialsInGroup(UMaterialValidationGroup* InGroup);

	/**
	 * Find Material Instance assets with permutations that aren't registered with their materials in a Material Validation Group (can be slow to load and analyze the tree of material instances).
	 *
	 * @param InGroup				The group to update.
	 * @param OutMaterialInstances	Returned array of material instances that weren't marked as approved in the group.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void ValidateAllMaterialsInGroup(UMaterialValidationGroup* InGroup, TArray<UMaterialInstance*>& OutMaterialInstances);

	/**
	 * Add a material instance to a Material Validation Group.
	 * It will only be added if it's base material is already in the group.
	 *
	 * @param InGroup				The group to update.
	 * @param	InMaterialInstance	The material instance to add.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void AddMaterialInstanceToGroup(UMaterialValidationGroup* InGroup, UMaterialInstance* InMaterialInstance);

	/**
	 * Validate whether a material instance is approved.
	 * 
	 * @param	InGroup				The group to use.
	 * @param	InMaterialInstance	The material instance to validate.
	 * 
	 * @returns	false if the material instance belongs to the validation group, but is not in the approved list.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static bool ValidateMaterialInstanceInGroup(UMaterialValidationGroup const* InGroup, UMaterialInstance* InMaterialInstance);

	/**
	 * Validate whether a material is approved.
	 * 
	 * @param	InGroup		The group to use.
	 * @param	InMaterial	The material to validate.
	 * 
	 * @returns	false if the material is in the validation group search path, but is not in the material list.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static bool ValidateMaterialInGroup(UMaterialValidationGroup const* InGroup, UMaterial* InMaterial);

	/**
	 * Get the number of approved permutations for a given UMaterial.
	 * This gets the result directly from the available Material Validation Group data and
	 * doesn't load or interrogate any material instances.
	 * 
	 * @param	InMaterial	The material to get the result for.
	 * 
	 * @returns	The number of approved permutations found. This may be less than the number of actual permutations.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static int32 GetApprovedPermutationCount(TSoftObjectPtr<UMaterial> InMaterial);
};
