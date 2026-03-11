// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanCrowdGroomEditorPipeline.generated.h"

class UMetaHumanCharacter;
class USkeletalMesh;

USTRUCT()
struct FMetaHumanCrowdGroomBuildInput
{
	GENERATED_BODY()

public:
	// Mapping from head character to the head mesh to bind the groom to
	UPROPERTY()
	TMap<TSoftObjectPtr<UMetaHumanCharacter>, TObjectPtr<USkeletalMesh>> BindingMeshes;
};

UCLASS(EditInlineNew)
class UMetaHumanCrowdGroomEditorPipeline : public UMetaHumanItemEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdGroomEditorPipeline();

	virtual void BuildItem(const FBuildItemParams& Params, const FOnBuildComplete& OnComplete) const override;

	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;

	UPROPERTY(EditAnywhere, Category = "Outfit")
	TArray<TSoftObjectPtr<UMetaHumanCharacter>> CompatibleHeads;
	
private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
