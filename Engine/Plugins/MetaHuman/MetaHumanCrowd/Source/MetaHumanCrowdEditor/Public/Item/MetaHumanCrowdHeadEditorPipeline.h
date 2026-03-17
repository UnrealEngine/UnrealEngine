// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanItemEditorPipeline.h"

#include "MetaHumanCrowdHeadEditorPipeline.generated.h"

USTRUCT()
struct FMetaHumanCrowdHeadBuildInput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	bool bGenerateNaniteMeshes = false;
};

UCLASS(EditInlineNew)
class UMetaHumanCrowdHeadEditorPipeline : public UMetaHumanItemEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdHeadEditorPipeline();

	virtual void BuildItem(const FBuildItemParams& Params, const FOnBuildComplete& OnComplete) const override;

	virtual TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
