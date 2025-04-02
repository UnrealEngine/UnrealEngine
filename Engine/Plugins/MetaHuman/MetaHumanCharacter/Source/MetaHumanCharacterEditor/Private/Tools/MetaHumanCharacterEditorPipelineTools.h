// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterPipeline.h"
#include "Misc/Optional.h"
#include "BaseTools/SingleTargetWithSelectionTool.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "MetaHumanCharacterEditorPipelineTools.generated.h"

class UMetaHumanCharacter;
class UMetaHumanCollection;

UENUM()
enum class EMetaHumanCharacterPipelineEditingTool : uint8
{
	Pipeline
};

UCLASS()
class UMetaHumanCharacterEditorPipelineToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

	UPROPERTY()
	EMetaHumanCharacterPipelineEditingTool ToolType = EMetaHumanCharacterPipelineEditingTool::Pipeline;

protected:
	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

/**
 * Properties used to customize the pipeline UI and generate the parameters for a pipeline assembly
 * NOTE: this is transient and will reset when the tool closes, it is a temporary solution until we find a better solution
 */
UCLASS(Transient)
class UMetaHumanCharacterEditorPipelineToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = NoCategory)
	TObjectPtr<UMetaHumanCollection> Collection;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> Character;

	// Build params to set in the tool to pass to FMetaHumanCharacterEditorBuild::BuildMetaHumanCharacter()
	FMetaHumanCharacterEditorBuildParameters OverrideParams;
};

/**
 * Tool for manipulating the build pipeline.
 */
UCLASS()
class UMetaHumanCharacterEditorPipelineTool : public USingleTargetWithSelectionTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	//~End UInteractiveTool interface

	UMetaHumanCharacterEditorPipelineToolProperties* GetPipelineProperty() const { return PropertyObject; }

	bool CanBuild(FText& OutErrorMsg) const;
	void Build() const;

protected:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> Character;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineToolProperties> PropertyObject;
};
