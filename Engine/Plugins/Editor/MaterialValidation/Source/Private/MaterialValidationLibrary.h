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
	 * Add UMaterials found in directories to a Material Validation Group.
	 *
	 * @param InGroup				The group to add materials to.
	 * @param InDirectoryPaths		The array of directories in which to find materials to add.
	 * @param bInUpdatePermutations	true to calculate and register all existing permutations for the materials (can be slow to load and analyze the tree of material instances).
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void AddMaterialsDirectoriesToGroup(UMaterialValidationGroup* InGroup, TArray<FString> const& InDirectoryPaths, bool bInUpdatePermutations);

	/**
	 * Recalculate and reregister all existing permutations for all the existing materials in a Material Validation Group (can be slow to load and analyze the tree of material instances).
	 *
	 * @param InGroup	The group to update 
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void UpdateAllMaterialsInGroup(UMaterialValidationGroup* InGroup);

	/**
	 * Find Material Instance assets with permutations that aren't registered with their materials in a Material Validation Group (can be slow to load and analyze the tree of material instances).
	 *
	 * @param InGroup				The group to update 
	 * @param OutMaterialInstances	Returned array of material instances that weren't marked as approved in the group.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void ValidateAllMaterialsInGroup(UMaterialValidationGroup* InGroup, TArray<UMaterialInstance*>& OutMaterialInstances);

	/**
	 * Add a material instance to a Material Validation Group.
	 * It will only be added if it's base material is already in the group.
	 *
	 * @param InGroup				The group to update 
	 * @param	InMaterialInstance	The material instance to add.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void AddMaterialInstanceToGroup(UMaterialValidationGroup* InGroup, UMaterialInstance* InMaterialInstance);

	/**
	 * Validate whether a material instance is approved.
	 * 
	 * @param	InGroup				The group to update 
	 * @param	InMaterialInstance	The material instance to validate.
	 * 
	 * @returns	false if the material instance belongs to the validation group, but is not in the approved list.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static bool ValidateMaterialInstanceInGroup(UMaterialValidationGroup const* InGroup, UMaterialInstance* InMaterialInstance);
};
