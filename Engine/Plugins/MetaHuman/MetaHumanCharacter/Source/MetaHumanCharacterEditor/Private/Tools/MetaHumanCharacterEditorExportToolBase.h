// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "SingleSelectionTool.h"

#include "MetaHumanCharacterEditorExportToolBase.generated.h"

/**
 * Shared builder for all Export tools. Set ToolClass to the specific export tool subclass to create.
 */
UCLASS()
class UMetaHumanCharacterEditorExportToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

	UPROPERTY()
	TSubclassOf<class UMetaHumanCharacterEditorExportToolBase> ToolClass;

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};

/**
 * Abstract base class for all Export tools. Subclasses provide their own property set
 * and optionally override CanExport/Export/GetExportButtonText for custom export behavior.
 */
UCLASS(Abstract)
class UMetaHumanCharacterEditorExportToolBase : public USingleSelectionTool
{
	GENERATED_BODY()

public:

	//~Begin USingleSelectionTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;

	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	//~End USingleSelectionTool interface

	/** Returns the active export property set. */
	UInteractiveToolPropertySet* GetExportProperties() const { return ExportProperties; }

	/** Returns true if the export can proceed. Override in subclasses for tool-specific validation. */
	virtual bool CanExport(FText& OutErrorMsg) const;

	/** Performs the export. Override in subclasses for tool-specific export logic. */
	virtual void Export() const;

	/** Returns the text to display on the Export button. */
	virtual FText GetExportButtonText() const;

protected:

	/** Creates the property set for this export tool. Must be implemented by subclasses. */
	virtual UInteractiveToolPropertySet* CreateExportProperties() PURE_VIRTUAL(UMetaHumanCharacterEditorExportToolBase::CreateExportProperties, return nullptr;);

	/** Returns the display name for this export tool. Must be implemented by subclasses. */
	virtual FText GetExportToolDisplayName() const PURE_VIRTUAL(UMetaHumanCharacterEditorExportToolBase::GetExportToolDisplayName, return FText::GetEmpty(););

	UPROPERTY()
	TObjectPtr<UInteractiveToolPropertySet> ExportProperties;
};
