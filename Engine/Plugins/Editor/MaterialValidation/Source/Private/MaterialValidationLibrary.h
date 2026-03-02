// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MaterialValidationLibrary.generated.h"

struct FMaterialValidationAssetData_MaterialInstance;
class UMaterial;
class UMaterialInterface;
class UMaterialInstanceConstant;

/** Enumeration of material instance property types. */
UENUM(BlueprintType)
enum class EMaterialInstanceColumnType : uint8
{
	Default,
	StaticProperty,
	UsageFlag,
	StaticSwitch,
	ComponentMask,
	Count
};

/** 
 * Structure that collects all the resolved asset data for one material hierarchy in the material asset database. 
 * Typically this is extracted from the compact form stored in a UMaterialValidationGroup and used in UI views or for further analysis.
 */
USTRUCT(BlueprintType)
struct FMaterialDatabaseAssetHierarchyInfo
{
	GENERATED_BODY()

	/** Array of material asset paths. This includes the base UMaterial asset in the first entry, and the child UMaterialInstance assets after that. */
	UPROPERTY(BlueprintReadOnly, Category = Material)
	TArray<FSoftObjectPath> MaterialPaths;
	/** Array of asset data info. This is synced with the MaterialPaths array. */
	UPROPERTY()
	TArray<FMaterialValidationAssetData_MaterialInstance> MaterialAssetDatas;
	/** Array of all StaticSwitch names. This matches the layout of all StaticSwitchOverrideValues arrays in the MaterialAssetDatas. */
	UPROPERTY()
	TArray<FName> StaticSwitchNames;
	/** Array of all ComponentMask names. This matches the layout of all ComponentMaskOverrideValues arrays in the MaterialAssetDatas. */
	UPROPERTY()
	TArray<FName> ComponentMaskNames;
};

/** Description of a material property in the material asset database. */
USTRUCT(BlueprintType)
struct FMaterialDatabaseAssetPropertyDesc
{
	GENERATED_BODY()

	/** Id for the property. */
	UPROPERTY(BlueprintReadOnly, Category = Material)
	FName Id;
	/** Readable name for the property. */
	UPROPERTY(BlueprintReadOnly, Category = Material)
	FName Name;
	/** Category for the property. */
	UPROPERTY(BlueprintReadOnly, Category = Material)
	EMaterialInstanceColumnType Category = EMaterialInstanceColumnType::Default;
};

/** Description of a resolved material value in the material asset database. */
USTRUCT(BlueprintType)
struct FMaterialDatabaseAssetPropertyValue
{
	GENERATED_BODY()

	/** String value for the property. */
	UPROPERTY(BlueprintReadOnly, Category = Material)
	FString Value;
	/** true if the value for the property is different from the value on its parent material. */
	UPROPERTY(BlueprintReadOnly, Category = Material)
	bool bIsModifiedFromParent = false;
};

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
	 * Resolve a asset path string to a FSoftObjectPath while handling asset redirectors.
	 *
	 * @param	InAssetPath		A asset path.
	 *
	 * @returns	The FSoftObjectPath of the resolved asset.
	 */
	static FSoftObjectPath ResolveAssetPath(FString const& InAssetPath);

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

	/** 
	 * Get all of the material instance data for a single material hierarchy. 
	 *
	 * @param	InGroup				The group to use.
	 * @param	InBaseMaterialPath	The path of the base material to evaluate.
	 * @param	OutInfo				Returnsa an object containing all of the material instance data.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void GetMaterialHierarchyInfo(UMaterialValidationGroup const* InGroup, FSoftObjectPath const& InBaseMaterialPath, FMaterialDatabaseAssetHierarchyInfo& OutInfo);

	/**
	 * Get all the material properties for a material hierarchy.
	 *
	 * @param	InInfo			The full hierarchy info. This is typically resolved by first calling GetMaterialHierarchyInfo().
	 * @param	OutProperties	Returns an array of property descriptions.
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void GetMaterialProperties(FMaterialDatabaseAssetHierarchyInfo const& InInfo, TArray<FMaterialDatabaseAssetPropertyDesc>& OutProperties);
	
	/**
	 * Get all the material property values for a material instance in a material hierarchy
	 *
	 * @param	InInfo			The full hierarchy info. This is typically resolved by first calling GetMaterialHierarchyInfo().
	 * @param	InMaterialIndex	The index of the material instance in the hierarchy. The instances are in the order defined by FMaterialDatabaseAssetHierarchyInfo::MaterialPaths.
	 * @param	OutValues		Returns an array of property values, one for each of the material properties as returned by GetProperties().
	 */
	UFUNCTION(BlueprintCallable, Category = Material)
	static void GetMaterialPropertyValues(FMaterialDatabaseAssetHierarchyInfo const& InInfo, int32 InMaterialIndex, TArray<FMaterialDatabaseAssetPropertyValue>& OutValues);
};
