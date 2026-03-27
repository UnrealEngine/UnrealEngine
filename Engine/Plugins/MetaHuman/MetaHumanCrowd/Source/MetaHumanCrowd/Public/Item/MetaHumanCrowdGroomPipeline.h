// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemPipeline.h"
#include "MetaHumanPaletteItemKey.h"

#include "MetaHumanCrowdGroomPipeline.generated.h"

class UGroomBindingAsset;
class UMaterialInterface;
class USkeletalMesh;

USTRUCT()
struct FMetaHumanCrowdGroomBuildData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<USkeletalMesh> CardsMesh;
};

USTRUCT()
struct FMetaHumanCrowdGroomBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FMetaHumanPaletteItemKey, FMetaHumanCrowdGroomBuildData> ItemToGroomData;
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
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<USkeletalMesh> CardsMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<FName, TObjectPtr<UMaterialInterface>> OverrideMaterials;
};

UCLASS(Blueprintable, EditInlineNew)
class UMetaHumanCrowdGroomPipeline : public UMetaHumanItemPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdGroomPipeline();

#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;

	virtual const UMetaHumanItemEditorPipeline* GetEditorPipeline() const override;
#endif

	virtual void AssembleItem(const FAssembleItemParams& Params, const FOnAssemblyComplete& OnComplete) const override;
	
	virtual void SetInstanceParameters(const FInstancedStruct& ParameterContext, const FInstancedPropertyBag& Parameters) const override;

	virtual TNotNull<const UMetaHumanCharacterPipelineSpecification*> GetSpecification() const override;

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	TObjectPtr<UMetaHumanWardrobeItem> SourceGroomItem;

private:
#if WITH_EDITOR
	TSubclassOf<UMetaHumanItemEditorPipeline> GetEditorPipelineClass() const;
#endif

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Pipeline", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanCrowdEditor.MetaHumanCrowdGroomEditorPipeline"))
	TObjectPtr<UMetaHumanItemEditorPipeline> EditorPipeline;
#endif

	UPROPERTY(Transient)
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};
