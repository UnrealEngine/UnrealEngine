// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemPipeline.h"
#include "MetaHumanPaletteItemKey.h"
#include "MetaHumanCrowdTypes.h"
#include "Item/MetaHumanMaterialPipelineCommon.h"
#include "Item/MetaHumanCrowdOutfitPipeline.h"

#include "MetaHumanCrowdGroomPipeline.generated.h"

class UGroomBindingAsset;
class UMaterialInterface;
class USkeletalMesh;
class FObjectPreSaveContext;

USTRUCT()
struct FMetaHumanCrowdGroomBuildOutput
{
	GENERATED_BODY()

public:
	// This map is to be consumed by the Collection pipeline and not stored in the Collection built data in this format
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdMeshGeometryBundle> ItemToGroomGeometryMap;
};

USTRUCT()
struct FMetaHumanCrowdGroomAssemblyInput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FMetaHumanPaletteItemKey TargetItem;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdGroomAssemblyOutput
{
	GENERATED_BODY()

public:
	/** MID overrides for actor mesh components, keyed by material slot name. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;

	/** Per-slot ISKM material binding for instanced meshes. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> InstancedMaterialData;

	/**
	 * ISKM-wide per-instance custom data float buffer.
	 *
	 * Sized once during assembly to fit every slot's authored offsets. Slots write into this via
	 * absolute CustomDataOffset values that must not overlap across slots on the same ISKM.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<float> InstancedMeshCustomDataFloats;
};

UCLASS()
class UMetaHumanCrowdGroomPipelineMaterialParameters : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(meta = (MaterialParamName = "hairMelanin", Min = 0.0f, UIMin = 0.0f, Max = 1.0f, UIMax = 1.0f))
	float Melanin = 0.16f;

	UPROPERTY(meta = (MaterialParamName = "hairRedness", Min = 0.0f, UIMin = 0.0f, Max = 1.0f, UIMax = 1.0f))
	float Redness = 0.0f;

	UPROPERTY(meta = (MaterialParamName = "HairRoughness", Min = 0.0f, UIMin = 0.0f, Max = 1.0f, UIMax = 1.0f))
	float Roughness = 0.25f;

	UPROPERTY(meta = (MaterialParamName = "WhiteAmount", Min = 0.0f, UIMin = 0.0f, Max = 1.0f, UIMax = 1.0f))
	float Whiteness = 0.0f;

	UPROPERTY(meta = (MaterialParamName = "LightAmount", Min = 0.0f, UIMin = 0.0f, Max = 1.0f, UIMax = 1.0f))
	float Lightness = 0.0f;

	UPROPERTY(meta = (MaterialParamName = "HairDye"))
	FLinearColor DyeColor = FLinearColor::White;
};

UCLASS(Blueprintable, EditInlineNew)
class UMetaHumanCrowdGroomPipeline : public UMetaHumanItemPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdGroomPipeline();
	
	//~ Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	//~ End UObject interface

#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;

	virtual const UMetaHumanItemEditorPipeline* GetEditorPipeline() const override;
#endif

	virtual void AssembleItem(const FAssembleItemParams& Params, const FOnAssemblyComplete& OnComplete) const override;
	
	virtual void SetPostAssemblyParameters(const FSetPostAssemblyParametersParams& Params, FInstancedStruct& InOutItemAssemblyOutput) const override;
	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override;

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TObjectPtr<const UMetaHumanWardrobeItem> SourceGroomItem;

	// Key is material slot name
	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TMap<FName, FMetaHumanCrowdOutfitInstancedMaterial> InstancedComponentOverrideMaterials;

#if WITH_EDITORONLY_DATA
	/**
	 * When enabled, RuntimeMaterialParameters array can be edited manually. When disabled, the array is
	 * automatically populated from the declared material parameter properties and any manual edits are disabled.
	 */
	UPROPERTY(EditAnywhere, Category = "Material")
	bool bUseCustomRuntimeMaterialParameters = false;
#endif

	UPROPERTY(EditAnywhere, Category = "Material", meta = (EditCondition = "bUseCustomRuntimeMaterialParameters"))
	TArray<FMetaHumanMaterialParameter> RuntimeMaterialParameters;

private:
#if WITH_EDITOR
	void UpdateParameters();
	TSubclassOf<UMetaHumanItemEditorPipeline> GetEditorPipelineClass() const;
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Pipeline", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanCrowdEditor.MetaHumanCrowdGroomEditorPipeline"))
	TObjectPtr<UMetaHumanItemEditorPipeline> EditorPipeline;
#endif

	UPROPERTY(Transient)
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};
