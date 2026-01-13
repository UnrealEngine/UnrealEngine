// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanGeometryRemovalTypes.h"
#include "MetaHumanItemPipeline.h"
#include "MetaHumanPaletteItemKey.h"
#include "Item/MetaHumanMaterialPipelineCommon.h"

#include "MetaHumanOutfitPipeline.generated.h"

class UChaosClothComponent;
class UChaosOutfitAsset;
class USkeletalMesh;
class USkinnedAsset;

USTRUCT()
struct FMetaHumanOutfitGeneratedAssets
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UChaosOutfitAsset> Outfit;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> OutfitMesh;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> CombinedBodyMesh;

	UPROPERTY()
	UE::MetaHuman::GeometryRemoval::FHiddenFaceMapTexture HeadHiddenFaceMap;

	UPROPERTY()
	UE::MetaHuman::GeometryRemoval::FHiddenFaceMapTexture BodyHiddenFaceMap;

	// The source sizes of the outfit that were available
	UPROPERTY()
	TArray<FName> AvailableSourceSizes;

	// The source size of the outfit that was auto-selected by the resizing graph
	UPROPERTY()
	FName AutoSelectedSourceSize;
};

USTRUCT()
struct FMetaHumanOutfitPipelineBuildOutput
{
	GENERATED_BODY()

public:
	/** 
	 * Map from Character item key to the fitted outfit for that Character.
	 * 
	 * If the outfit can't be fitted, this will just be a reference to the original outfit asset.
	 */
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanOutfitGeneratedAssets> CharacterAssets;
};

USTRUCT()
struct FMetaHumanOutfitPipelineAssemblyInput
{
	GENERATED_BODY()

public:
	
	UPROPERTY()
	FMetaHumanPaletteItemKey SelectedCharacter;
};

USTRUCT(BlueprintType)
struct FMetaHumanOutfitPipelineAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UChaosOutfitAsset> Outfit;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> OutfitMesh;

	UPROPERTY()
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;

	UPROPERTY()
	UE::MetaHuman::GeometryRemoval::FHiddenFaceMapTexture HeadHiddenFaceMap;

	UPROPERTY()
	UE::MetaHuman::GeometryRemoval::FHiddenFaceMapTexture BodyHiddenFaceMap;
};

USTRUCT()
struct FMetaHumanOutfitPipelineParameterContext
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FName, TObjectPtr<UMaterialInstanceDynamic>> MaterialSlotToMaterialInstance;

	UPROPERTY()
	TArray<FName> AvailableSlots;
};

UCLASS(Blueprintable, EditInlineNew)
class METAHUMANDEFAULTPIPELINE_API UMetaHumanOutfitPipeline : public UMetaHumanItemPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanOutfitPipeline();

#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;

	virtual const UMetaHumanItemEditorPipeline* GetEditorPipeline() const override;
#endif

	virtual void AssembleItem(
		const FMetaHumanPaletteItemPath& BaseItemPath,
		const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections,
		const FMetaHumanPaletteBuiltData& ItemBuiltData,
		const FInstancedStruct& AssemblyInput,
		TNotNull<UObject*> OuterForGeneratedObjects,
		const FOnAssemblyComplete& OnComplete) const override;

	virtual void SetInstanceParameters(const FInstancedStruct& ParameterContext, const FInstancedPropertyBag& Parameters) const override;

	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override;

	/**
	 * Used to expose Instance Parameters for the material parameters specified in 
	 * RuntimeMaterialParameters.
	 * 
	 * Call this from AssembleItem to set up the Instance Parameters, and then call 
	 * UE::MetaHuman::MaterialUtils::SetInstanceParameters from SetInstanceParameters to apply 
	 * values to them.
	 * 
	 * MaterialSource is used to fetch the original materials. Material Instance Dynamics will be 
	 * generated for these materials if they're not already MIDs.
	 * 
	 * OutOverrideMaterials will be populated with the new MIDs for each material slot, and they'll
	 * be added to OutNewMaterialMetadata as well.
	 * 
	 * The out parameters will only be appended to, so any existing data will be left untouched 
	 * unless there's a conflict with an existing key, for example.
	 */
	void GenerateInstanceParameters(
		TNotNull<const USkinnedAsset*> MaterialSource,
		TNotNull<UObject*> OuterForGeneratedObjects,
		FInstancedPropertyBag& OutInstanceParameters,
		FMetaHumanOutfitPipelineParameterContext& OutParameterContext,
		TMap<FName, TObjectPtr<UMaterialInterface>>& OutOverrideMaterials,
		TArray<FMetaHumanGeneratedAssetMetadata>& OutNewMaterialMetadata) const;

	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Pipeline")
	static void ApplyOutfitAssemblyOutputToClothComponent(const FMetaHumanOutfitPipelineAssemblyOutput& InOutfitAssemblyOutput, UChaosClothComponent* InClothComponent);

	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Pipeline")
	static void ApplyOutfitAssemblyOutputToMeshComponent(const FMetaHumanOutfitPipelineAssemblyOutput& InOutfitAssemblyOutput, USkeletalMeshComponent* InMeshComponent, bool bUpdateSkelMesh = false);

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TArray<FMetaHumanMaterialParameter> RuntimeMaterialParameters;

private:
#if WITH_EDITOR
	TSubclassOf<UMetaHumanItemEditorPipeline> GetEditorPipelineClass() const;
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Pipeline", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanDefaultEditorPipeline.MetaHumanOutfitEditorPipeline"))
	TObjectPtr<UMetaHumanItemEditorPipeline> EditorPipeline;
#endif

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};
