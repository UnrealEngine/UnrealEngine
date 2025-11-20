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
	/** True if the Import button is enabled. */
	bool IsImportButtonEnabled() const;

	/** Called when the Import button is clicked. */
	FReply OnImportButtonClicked();

	/** Gets the displayed text of the Import button. */
	FText GetImportButtonText() const;

private:
	/** Creates the section widget for showing the import section. */
	TSharedRef<SWidget> CreateMeshImportToolViewImportSection();

	/** Reference to the Details View that displays tool properties. */
	TSharedPtr<IDetailsView> DetailsView;
};
