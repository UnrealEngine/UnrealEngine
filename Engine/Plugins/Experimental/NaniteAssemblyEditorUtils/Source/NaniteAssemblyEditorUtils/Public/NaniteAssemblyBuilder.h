// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NaniteAssemblyDataBuilder.h"

#include "NaniteAssemblyBuilder.generated.h"

UENUM(BlueprintType)
enum class ENaniteAssemblyPartMaterialMerge : uint8
{
	/**
	 * Will remap the part mesh's material slots to material slots with identical materials and will only 
	 * create new material slots for those that are unmatched.
	 */
	MergeIdenticalMaterials,
	/**
	 * Will remap the part mesh's material slots to material slots with identical slot names and will only 
	 * create new material slots for those that are unmatched.
	 */
	MergeIdenticalSlotNames,
	/**
	 * Will remap the part mesh's material slots to material slots in the group by their index, and will
	 * only create new slots if the part mesh has more materials than is currently in the slot group.
	 */
	MergeMaterialIndices
};

USTRUCT(BlueprintType)
struct FNaniteAssemblyCreateNewParameters
{
	GENERATED_BODY()

	/** The content directory in which to store the new mesh asset */
	UPROPERTY(EditAnywhere, Category = Default, meta = (RelativePath, ContentDir))
	FDirectoryPath TargetDirectory;

	/**
	 * The desired name of the new asset.
	 * NOTE: Will be amended if bOverwriteExisting=false
	 */
	UPROPERTY(EditAnywhere, Category = Default)
	FString AssetName;

	/** Whether or not to overwrite the asset if it doesn't exist */
	UPROPERTY(EditAnywhere, Category = Default)
	bool bOverwriteExisting = false;
};

UCLASS(Abstract)
class NANITEASSEMBLYEDITORUTILS_API UNaniteAssemblyBuilder : public UObject
{
	GENERATED_BODY()

public:
	UNaniteAssemblyBuilder(const FObjectInitializer& Initializer);

	/**
	 * Creates a new material slot group on the builder, which allows you to be selective about which assembly
	 * parts' materials can be merged together. Use the return value when adding a part to the assembly.
	 */
	UFUNCTION(BlueprintCallable, Category = "Materials")
	int32 AddMaterialSlotGroup() { return Builder.AddMaterialSlotGroup(); }
	
	/**
	 * Creates a material slot in the specified material slot group with a given material. If the slot name
	 * provided is "None", the resulting material slot will take the name of the material.
	 */
	UFUNCTION(BlueprintCallable, Category = "Materials")
	int32 AddMaterialSlot(UMaterialInterface* Material, int32 MaterialSlotGroup = 0, FName SlotName = NAME_None);

protected:
	struct FAddPartsResult
	{
		int32 PartIndex;
		int32 FirstNodeIndex;
		bool bNewPart;
	};

	void Reset() { Builder.Reset(); }
	FAddPartsResult AddParts(
		FSoftObjectPath MeshObjectPath,
		int32 MaterialSlotGroup,
		TArrayView<const FTransform> LocalTransforms
	);
	int32 MergeMaterialSlot(
		int32 SourceSlotIndex,
		const FNaniteAssemblyDataBuilder::FMaterialSlot& Slot,
		ENaniteAssemblyPartMaterialMerge MergeOption
	);

protected:
	FNaniteAssemblyDataBuilder Builder;
};