// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotifyHook.h"
#include "SMetaHumanCharacterEditorToolView.h"

class FReply;
class IDetailsView;
class UMetaHumanCharacterEditorMeshImportTool;

/** View for displaying the Mesh Import Tool in the MetaHumanCharacter editor */
class SMetaHumanCharacterEditorMeshImportToolView
	: public SMetaHumanCharacterEditorToolView
	, public FNotifyHook
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorToolView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshImportTool* InTool);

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
	/** True if the Body Solve Step button is enabled. */
	bool IsBodySolveStepButtonEnabled() const;

	/** Called when the Body Solve Step button is clicked. */
	FReply OnBodySolveStepButtonClicked();

	/** Gets the displayed text of the Body Solve Step button. */
	FText GetBodySolveStepButtonText() const;
	
	/** True if the Face Solve Step button is enabled. */
	bool IsFaceSolveStepButtonEnabled() const;

	/** Called when the Face Solve Step button is clicked. */
	FReply OnFaceSolveStepButtonClicked();

	/** Gets the displayed text of the Face Solve Step button. */
	FText GetFaceSolveStepButtonText() const;
	
	/** True if the Auto Solve button is enabled. */
	bool IsAutoSolveButtonEnabled() const;

	/** Called when the Solve button is clicked. */
	FReply OnAutoSolveButtonClicked();

	/** Gets the displayed text of the Solve button. */
	FText GetAutoSolveButtonText() const;
	
	/** True if the Refine Vertices button is enabled. */
	bool IsRefineVerticesButtonEnabled() const;
	
	/** Called when the Refine Vertices button is clicked. */
	FReply OnRefineVerticesButtonClicked();
	
	/** Gets the displayed text of the Refine Vertices button. */
	FText GetRefineVerticesButtonText() const;
	
	/** True if the Track face button is enabled. */
	bool IsTrackFaceButtonEnabled() const;
	
	/** Called when the Track Face button is clicked. */
	FReply OnTrackFaceButtonClicked();
	
	/** Gets the displayed text of the track face button. */
	FText GetTrackFaceButtonText() const;
	
	/** Called when the Reset button is clicked. */
	FReply OnResetButtonClicked();
	
	/** Gets the displayed text of the reset button. */
	FText GetResetButtonText() const;

private:
	/** Creates the section widget for showing the import section. */
	TSharedRef<SWidget> CreateMeshImportToolViewImportSection();

	/** Reference to the Details View that displays tool properties. */
	TSharedPtr<IDetailsView> DetailsView;
};
