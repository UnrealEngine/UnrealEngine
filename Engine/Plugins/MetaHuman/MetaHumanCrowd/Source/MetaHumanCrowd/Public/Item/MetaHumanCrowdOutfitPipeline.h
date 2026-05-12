// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemPipeline.h"
#include "MetaHumanPaletteItemKey.h"
#include "MetaHumanGeometryRemovalTypes.h"
#include "MetaHumanCrowdTypes.h"

#include "Item/MetaHumanMaterialPipelineCommon.h"

#include "MetaHumanCrowdOutfitPipeline.generated.h"

struct FPrimitiveInstanceId;
class USkeletalMesh;

USTRUCT()
struct FMetaHumanCrowdOutfitBuildOutput
{
	GENERATED_BODY()

public:
	// This data is to be consumed by the Collection pipeline and not stored in the Collection built data

	/** Keyed by body item key -> geometry bundle for the fitted outfit. */
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdMeshGeometryBundle> BodyToOutfitGeometryMap;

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
	/** MID overrides for actor mesh components, keyed by material slot name. */
	UPROPERTY()
	TMap<FName, TObjectPtr<UMaterialInterface>> MeshComponentOverrideMaterials;

	/** Per-slot ISKM material and custom data for instanced meshes. */
	UPROPERTY()
	TMap<FName, FMetaHumanCrowdInstancedMeshMaterialData> InstancedMaterialData;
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
	
	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TObjectPtr<const UMetaHumanWardrobeItem> SourceOutfitItem;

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
