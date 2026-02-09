// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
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
	 * Add all UMaterials to the Material Validation Group which are found in its material search directories.
	 * This will only add materials, and not remove existing ones.
	 * Materials are not updated with their permutations, so that newly found materials will have no approved permutations.
	 *
	 * @param InGroup	The group to add materials to.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void AddMissingMaterialsToGroup(UMaterialValidationGroup* InGroup);

	/**
	 * Remove all UMaterials that no longer exist on disk from the Material Validation Group.
	 *
	 * @param InGroup	The group to update.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void RemoveInvalidMaterialsFromGroup(UMaterialValidationGroup* InGroup);

	/**
	 * Recalculate and reregister all existing permutations for all the existing materials in a Material Validation Group (can be slow to load and analyze the tree of material instances).
	 *
	 * @param InGroup	The group to update.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void UpdateMaterialPermutationsInGroup(UMaterialValidationGroup* InGroup);

	/**
	 * Get whether a material belongs to a group.
	 * 
	 * @param	InGroup				The group to use.
	 * @param	InMaterial			The material to validate.
	 * @param	bOutIsInGroupPath	Returns true if the material is in the validation group search path.
	 * @param	bOutIsInGroup		Returns true if the material is in the validation group material list.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void IsMaterialInGroup(UMaterialValidationGroup const* InGroup, UMaterial* InMaterial, bool& bOutIsInGroupPath, bool& bOutIsInGroup);

	/**
	 * Get whether a material instance belongs to the group and whether it has a known permutation.
	 * 
	 * @param	InGroup							The group to use.
	 * @param	InMaterialInstance				The material instance to validate.
	 * @param	bOutMaterialInGroup				Returns true if the base material is in the validation group material list.
	 * @param	bOutMaterialPermutationInGroup	Returns true if the material instance permutation is in the permutation list.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void IsMaterialInstanceInGroup(UMaterialValidationGroup const* InGroup, UMaterialInstanceConstant* InMaterialInstance, bool& bOutMaterialInGroup, bool& bOutMaterialPermutationInGroup);

	/**
	 * Get the number of shaders used by all permutations of a base material using only the information stored in the group.
	 *
	 * @param	InGroup					The group to use.
	 * @param	InMaterial				The base material to evaluate.
	 *
	 * @returns	The total number of shaders calculated at the last time we updated the group.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static int32 GetShaderCount(UMaterialValidationGroup const* InGroup, UMaterial* InMaterial);

	/**
	 * Get the number of shaders used by all permutations of a base material taking into account local changes in the materials.
	 *
	 * @param	InGroup				The group to use.
	 * @param	InMaterial			The base material to evaluate.
	 * @param	InModifiedObjects	The array of material and material instance objects that need evaluating with their local changes.
	 * 
	 * @returns	The total number of shaders. This value is the best estimate that we can give without triggering asset loads.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static int32 GetModifiedShaderCount(UMaterialValidationGroup const* InGroup, UMaterial* InMaterial, TArray<UMaterialInterface*>& InModifiedObjects);

	/** Get all of the material instance data for a single material. */
	static void GetMaterialInstanceAssetDatas(
		UMaterialValidationGroup const* InGroup,
		FString const& MaterialPath,
		TArray<FString>& OutMaterialInstancePaths,
		TArray<struct FMaterialValidationAssetData_MaterialInstance>& OutMaterialInstanceAssetDatas,
		TArray<FName>& OutStaticSwitchNames,
		TArray<FName>& OutComponentMaskNames);
};
