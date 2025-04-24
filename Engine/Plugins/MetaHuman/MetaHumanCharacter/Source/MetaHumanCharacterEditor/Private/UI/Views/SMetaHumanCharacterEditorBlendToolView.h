// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SMetaHumanCharacterEditorToolView.h"

struct FMetaHumanCharacterAssetViewItem;
class SMetaHumanCharacterEditorBlendToolPanel;
class UMetaHumanCharacter;
class UMetaHumanCharacterEditorMeshBlendTool;

/** View for displaying the Blend Tool in the MetahHumanCharacter editor */
class SMetaHumanCharacterEditorBlendToolView
	: public SMetaHumanCharacterEditorToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorBlendToolView)
	{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool);

	/** Called when an item is dropped in the blend tool panel. */
	void OnBlendToolItemDropped(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent, int32 InItemIndex);

	/** Called when an item is deleted in the blend tool panel. */
	void OnBlendToolItemDeleted(int32 InItemIndex);

	/** Called when an item is double clicked in the presets of the blend tool panel. */
	void OnBlendToolItemActivated(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item);

protected:
	//~ Begin SMetaHumanCharacterEditorToolView interface
	virtual void MakeToolView() override;
	virtual UInteractiveToolPropertySet* GetToolProperties() const override;
	//~ End of SMetaHumanCharacterEditorToolView interface

	/** Creates the section widget for showing the Presets properties. */
	virtual TSharedRef<SWidget> CreateBlendToolViewBlendPanelSection() = 0;

	/** Called to override the item thumbnail brush. */
	virtual void OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item, UMetaHumanCharacter* Character) const = 0;

	/** Reference to the Blend Tool panel, used for handling preset blending. */
	TSharedPtr<SMetaHumanCharacterEditorBlendToolPanel> BlendToolPanel;
};

class SMetaHumanCharacterEditorHeadBlendToolView
	: public SMetaHumanCharacterEditorBlendToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorHeadBlendToolView)
		{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool);

protected:
	/** Creates the section widget for showing the head blend properties. */
	virtual TSharedRef<SWidget> CreateBlendToolViewBlendPanelSection() override;

	/** Called to override the item thumbnail brush. */
	virtual void OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item, UMetaHumanCharacter* Character) const override;
};

class SMetaHumanCharacterEditorBodyBlendToolView
	: public SMetaHumanCharacterEditorBlendToolView
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorBodyBlendToolView)
	{}

	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool);

protected:
	/** Creates the section widget for showing the head blend properties. */
	virtual TSharedRef<SWidget> CreateBlendToolViewBlendPanelSection() override;

	/** Called to override the item thumbnail brush. */
	virtual void OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item, UMetaHumanCharacter* Character) const override;

private:
	/** Gets the visibility for the fixed body warning. */
	EVisibility GetBodyBlendSubToolVisibility() const;

	/** Gets the visibility for the fixed body warning. */
	EVisibility GetFixedBodyWarningVisibility() const;

	/* Perform parameteric fit for fixed body types */
	FReply OnPerformParametricFitButtonClicked() const;
};