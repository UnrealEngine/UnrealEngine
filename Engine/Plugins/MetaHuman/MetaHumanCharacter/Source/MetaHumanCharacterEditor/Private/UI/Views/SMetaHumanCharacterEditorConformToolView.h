// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotifyHook.h"
#include "SMetaHumanCharacterEditorToolView.h"

class FReply;
class IDetailsView;
class UMetaHumanCharacterEditorConformTool;

/** View for displaying the Conform Tool in the MetahHumanCharacter editor */
class SMetaHumanCharacterEditorConformToolView
	: public SMetaHumanCharacterEditorToolView
	, public FNotifyHook
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorToolView)
		{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorConformTool* InTool);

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
	/** Gets the Seam Properties from the conform tool this view is based on. */
	UInteractiveToolPropertySet* GetSeamProperties() const;

	/** Creates the section widget for showing the Warning panel. */
	TSharedRef<SWidget> CreateConformToolViewWariningSection();

	/** Creates the section widget for showing the Alignment properties. */
	TSharedRef<SWidget> CreateConformToolViewAlignmentSection();

	/** Creates the section widget for showing the Import properties. */
	TSharedRef<SWidget> CreateConformToolViewImportSection();

	/** Called when the property set of this tool has been modified. */
	void OnPropertySetsModified();

	/** True if the Import button is enabled. */
	bool IsImportButtonEnabled() const;

	/** Called when the Import button is clicked. */
	FReply OnImportButtonClicked();

	/** Gets the displayed text of the Import button. */
	FText GetImportButtonText() const;

	/** Gets the visibility of the warning panel, according to the Seam Alignment property value. */
	EVisibility GetSeamAlignmentWarningVisibility() const;

	/** Reference to the Details View used for showing import properties. */
	TSharedPtr<IDetailsView> DetailsView;
};
