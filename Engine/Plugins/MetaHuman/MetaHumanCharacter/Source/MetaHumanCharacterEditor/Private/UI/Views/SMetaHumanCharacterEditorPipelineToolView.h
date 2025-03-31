// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotifyHook.h"
#include "SMetaHumanCharacterEditorToolView.h"

class FReply;
class IDetailsView;
class UMetaHumanCharacterEditorPipelineTool;

/** View for displaying the Pipeline Tool in the MetahHumanCharacter editor */
class SMetaHumanCharacterEditorPipelineToolView
	: public SMetaHumanCharacterEditorToolView
	, public FNotifyHook
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorToolView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorPipelineTool* InTool);

protected:
	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual UInteractiveToolPropertySet* GetToolProperties() const override;
	virtual void MakeToolView() override;
	//~ End of SMetaHumanCharacterEditorToolView interface

	//~ Begin FNotifyHook interface
	virtual void NotifyPreChange(FProperty* PropertyAboutToChange) override;
	virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	//~ End of FNotifyHook interface

private:
	TSharedRef<SWidget> CreatePipelineToolViewMainSection();
	TSharedRef<SWidget> CreatePipelineToolViewExportSection();

	void OnPropertySetsModified();
	bool IsAssembleButtonEnabled() const;
	FReply OnAssembleButtonClicked();

	EVisibility GetWarningVisibility() const;

	FText GetImportButtonText() const;

	TSharedPtr<IDetailsView> DetailsView;
	FText BuildErrorMsg;
};
