// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SAssetView.h"
#include "Widgets/SCompoundWidget.h"

struct FAssetData;
class FAssetThumbnail;
class FAssetThumbnailPool;
struct FSlateBrush;
class UMetaHumanCharacter;

DECLARE_DELEGATE_ThreeParams(FMetaHumanCharacterOnItemDropped, const FGeometry&, const FDragDropEvent&, int32);
DECLARE_DELEGATE_OneParam(FMetaHumanCharacterOnItemDeleted, int32);

/** Widget used to display asset thumbnails for the Blend Tool. */
class SMetaHumanCharacterEditorBlendToolThumbnail : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorBlendToolThumbnail)
		{}

		/** Called when an item is dropped in this widget. */
		SLATE_EVENT(FMetaHumanCharacterOnItemDropped, OnItemDropped)
		
		/** Called when an item is deleted */
		SLATE_EVENT(FMetaHumanCharacterOnItemDeleted, OnItemDeleted)

	SLATE_END_ARGS()

	/** Constructs the widget. */
	void Construct(const FArguments& InArgs, int32 InItemIndex);

	/** Gets the asset data displayed by this widget. */
	FAssetData GetThumbnailAssetData() const;

protected:
	//~ Begin SWidget interface
	virtual void OnDragEnter(const FGeometry & MyGeometry, const FDragDropEvent & DragDropEvent) override;
	virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	//~ End SWidget interface

private:
	/** Called when the delete button is clicked. */
	FReply OnDeleteButtonClicked();

	/** Gets the visibility of the delete button. */
	EVisibility GetDeleteButtonVisibility() const;

	/** Gets the border brush of this widget. */
	const FSlateBrush* GetBorderBrush() const;

	/** Gets the thumbnail name label as a text. */
	FText GetThumbnailNameAsText() const;

	/** The delegate to execute when an item is dropped in this widget. */
	FMetaHumanCharacterOnItemDropped OnItemDroppedDelegate;

	/** The delegate to execute when an item is deleted in this widget. */
	FMetaHumanCharacterOnItemDeleted OnItemDeletedDelegate;

	/** The default brush used by this widget. */
	const FSlateBrush* DefaultBrush;

	/** The brush used when this widget is selected. */
	const FSlateBrush* SelectedBrush;

	/** True if a drag and drop operation is on. */
	bool bIsDragging = false;

	/** Reference to the thumbnail pool used by this widget thumbnail. */
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;

	/** Reference to the asset thumbnail displayed by this widget. */
	TSharedPtr<FAssetThumbnail> AssetThumbnail;

	/** Index of the thumbnail within the thumbnail panel */
	int32 ItemIndex;
};

/** Widget used to display the Blend Tool and its properties widgets in the MetaHumanCharacter editor. */
class SMetaHumanCharacterEditorBlendToolPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorBlendToolPanel)
		{}

		/** Called when an item is dropped in one of this panel's thumbnails. */
		SLATE_EVENT(FMetaHumanCharacterOnItemDropped, OnItemDropped)

		/** Called when panel's thumbnails is deleted. */
		SLATE_EVENT(FMetaHumanCharacterOnItemDeleted, OnItemDeleted)

		/** Called when an items is double-clicked */
		SLATE_EVENT(FOnContentBrowserItemsActivated, OnItemsActivated)

	SLATE_END_ARGS()

	/** Constructs the widget. */
	void Construct(const FArguments& InArgs, UMetaHumanCharacter* InCharacter);
	
	/** Gets the array of current blendable items displayed by this panel. */
	TArray<FAssetData> GetBlendableItems() const;

	/** The delegate to execute when an item is double clicked in this widget. */
	FOnContentBrowserItemsActivated OnItemsActivatedDelegate;

private:
	/** The array of available thumbnails in this panel. */
	TArray<TSharedPtr<SMetaHumanCharacterEditorBlendToolThumbnail>> BlendToolThumbnails;
};
