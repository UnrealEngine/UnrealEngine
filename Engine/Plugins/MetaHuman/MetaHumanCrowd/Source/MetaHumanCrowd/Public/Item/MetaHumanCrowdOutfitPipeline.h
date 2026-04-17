// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemPipeline.h"
#include "MetaHumanPaletteItemKey.h"
#include "MetaHumanGeometryRemovalTypes.h"

#include "Item/MetaHumanMaterialPipelineCommon.h"

#include "MetaHumanCrowdOutfitPipeline.generated.h"

struct FPrimitiveInstanceId;
class USkeletalMesh;

USTRUCT()
struct FMetaHumanCrowdOutfitBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, TObjectPtr<USkeletalMesh>> BodyToOutfitMeshMap;

	UPROPERTY()
	UE::MetaHuman::GeometryRemoval::FHiddenFaceMapTexture BodyHiddenFaceMap;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdOutfitAssemblyInput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FMetaHumanPaletteItemKey BodyItem;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdOutfitCustomDataFormat
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 CustomDataOffset = INDEX_NONE;

	UPROPERTY()
	uint8 bUseChannelR : 1 = true;
	
	UPROPERTY()
	uint8 bUseChannelG : 1 = true;

	UPROPERTY()
	uint8 bUseChannelB : 1 = true;

	UPROPERTY()
	uint8 bUseChannelA : 1 = true;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdOutfitInstancedMaterial
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UMaterialInterface> InstancedComponentMaterial;

	UPROPERTY()
	TMap<FName, FMetaHumanCrowdOutfitCustomDataFormat> InstanceParameterNameToCustomDataFormat;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdOutfitAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<USkeletalMesh> OutfitMesh;

	UPROPERTY()
	TMap<FName, TObjectPtr<UMaterialInterface>> MeshComponentOverrideMaterials;
};

UCLASS(Blueprintable, EditInlineNew)
class UMetaHumanCrowdOutfitPipeline : public UMetaHumanItemPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdOutfitPipeline();

#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;

	virtual const UMetaHumanItemEditorPipeline* GetEditorPipeline() const override;
#endif

	virtual void AssembleItem(const FAssembleItemParams& Params, const FOnAssemblyComplete& OnComplete) const override;
	
	virtual void SetPostAssemblyParameters(const FSetPostAssemblyParametersParams& Params, FInstancedStruct& InOutItemAssemblyOutput) const override;

	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override;
	
	UFUNCTION(BlueprintCallable, Category = "MetaHuman|Pipeline")
	static void ApplyCrowdOutfitAssemblyOutputToMeshComponent(const FMetaHumanCrowdOutfitAssemblyOutput& OutfitAssemblyOutput, USkeletalMeshComponent* Component);

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TObjectPtr<UMetaHumanWardrobeItem> SourceOutfitItem;

	// Key is material slot name
	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TMap<FName, FMetaHumanCrowdOutfitInstancedMaterial> InstancedComponentOverrideMaterials;

private:
#if WITH_EDITOR
	TSubclassOf<UMetaHumanItemEditorPipeline> GetEditorPipelineClass() const;
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Pipeline", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanCrowdEditor.MetaHumanCrowdOutfitEditorPipeline"))
	TObjectPtr<UMetaHumanItemEditorPipeline> EditorPipeline;
#endif

	UPROPERTY(Transient)
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};
