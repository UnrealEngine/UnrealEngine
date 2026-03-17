// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemPipeline.h"
#include "MetaHumanPaletteItemKey.h"

#include "MetaHumanCrowdGroomPipeline.generated.h"

class UGroomBindingAsset;
class UMaterialInterface;
class USkeletalMesh;

USTRUCT(BlueprintType)
struct FMetaHumanCrowdGroomBuildData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TObjectPtr<UGroomBindingAsset> Binding;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<TObjectPtr<USkeletalMesh>> Cards;
};

USTRUCT()
struct FMetaHumanCrowdGroomBuildOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FMetaHumanCrowdGroomBuildData> Items;
};

USTRUCT()
struct FMetaHumanCrowdGroomAssemblyInput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const USkeletalMesh> TargetMesh;
};

USTRUCT(BlueprintType)
struct FMetaHumanCrowdGroomAssemblyOutput
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Build")
	FMetaHumanCrowdGroomBuildData Data;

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
