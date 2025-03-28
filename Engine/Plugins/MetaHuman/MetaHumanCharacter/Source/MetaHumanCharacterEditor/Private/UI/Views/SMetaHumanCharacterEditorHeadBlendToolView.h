// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SMetaHumanCharacterEditorToolView.h"

class SMetaHumanCharacterEditorBlendToolPanel;
class UMetaHumanCharacterEditorMeshBlendTool;

/** View for displaying the Head Blend Tool in the MetahHumanCharacter editor */
class SMetaHumanCharacterEditorHeadBlendToolView
	: public SMetaHumanCharacterEditorToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorHeadBlendToolView)
		{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool);

protected:
	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual UInteractiveToolPropertySet* GetToolProperties() const override;
	virtual void MakeToolView() override;
	//~ End of SMetaHumanCharacterEditorToolView interface

private:
	/** Creates the section widget for showing the Presets properties. */
	TSharedRef<SWidget> CreateHeadBlendToolViewBlendPanelSection();

	/** Called when an item is dropped in the blend tool panel. */
	void OnBlendToolItemDropped(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent);

	/** Reference to the Blend Tool panel, used for handling preset blending. */
	TSharedPtr<SMetaHumanCharacterEditorBlendToolPanel> BlendToolPanel;
};
