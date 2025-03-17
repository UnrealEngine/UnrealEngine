// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPipeline.h"

#include "MetaHumanCharacterTestPipeline.generated.h"

class UMetaHumanCharacterPipelineSpecification;

USTRUCT()
struct FMetaHumanCharacterTestAssemblyOutput
{
	GENERATED_BODY()
};

/**
 * Runtime counterpart of UMetaHumanCharacterTestPipeline
 */
UCLASS()
class UMetaHumanCharacterTestPipeline : public UMetaHumanCharacterPipeline
{
	GENERATED_BODY()

public:
	void SetSpecification(UMetaHumanCharacterPipelineSpecification* InSpecification);

	// Begin UMetaHumanCharacterPipeline interface
#if WITH_EDITOR
	virtual void SetDefaultEditorPipeline() override;
	virtual const UMetaHumanCharacterEditorPipeline* GetEditorPipeline() const override;
#endif

	virtual TObjectPtr<const UMetaHumanCharacterPipelineSpecification> GetSpecification() const override;

	virtual void AssembleCharacterInstance(
		UMetaHumanCharacterInstance* CharacterInstance,
		const FOnAssemblyComplete& OnComplete) const override;

	virtual UScriptStruct* GetAssemblyOutputStruct() const override;

	virtual TSubclassOf<AActor> GetActorClass() const override;
	// End UMetaHumanCharacterPipeline interface

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, NoClear, Instanced, Category = "Character", meta = (FullyExpand, AllowedClasses = "/Script/MetaHumanCharacterPaletteEditor.MetaHumanCharacterTestEditorPipeline"))
	TObjectPtr<UMetaHumanCharacterEditorPipeline> EditorPipeline;
#endif

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterPipelineSpecification> Specification;
};
