// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipeline.h"

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STileView.h"

class FAssetThumbnail;
class FAssetThumbnailPool;
struct FMetaHumanPaletteItemKey;
struct FPartsViewTileData;
class UMetaHumanCharacterInstance;
class UMetaHumanCollection;

/**
 * A Content Browser-like widget for displaying a collection of assets representing character parts.
 * 
 * Accepts assets dragged and dropped into it from a Content Browser.
 */
class METAHUMANCHARACTERPALETTEEDITOR_API SCharacterPartsView : public SCompoundWidget
{
public:
	typedef typename TSlateDelegates<TSharedPtr<FMetaHumanCharacterPaletteItem>>::FOnSelectionChanged FOnSelectionChanged;
	typedef typename TSlateDelegates<TSharedPtr<FMetaHumanCharacterPaletteItem>>::FOnMouseButtonDoubleClick FOnMouseButtonDoubleClick;
	typedef FSimpleDelegate FOnCollectionModified;

	SLATE_BEGIN_ARGS(SCharacterPartsView) {}
		SLATE_ARGUMENT(UMetaHumanCharacterInstance*, MetaHumanInstance)
		/**
		 * This widget supports editing a Collection that is different from the MetaHumanInstance's
		 * Collection.
		 *
		 * If this argument is null, the MetaHumanInstance's Collection will be used.
		 */
		SLATE_ARGUMENT_DEFAULT(UMetaHumanCollection*, MetaHumanCollection) = nullptr;
		/** True if this asset is allowed to edit the Collection, otherwise it will only view the Collection's contents */
		SLATE_ARGUMENT_DEFAULT(bool, IsCollectionEditable) = false;
		// TODO: Fix up any code that makes this non-optional, or change this to be non-optional
		/** Optional. If specified, this widget will only edit the given slot, otherwise it will show the contents of all slots. */
		SLATE_ARGUMENT(FName, VirtualSlotName)
		SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
		// TODO: Rename this to "OnSelectItemForSlot" or similar
		SLATE_EVENT(FOnMouseButtonDoubleClick, OnMouseButtonDoubleClick)
		SLATE_EVENT(FOnCollectionModified, OnCollectionModified)
	SLATE_END_ARGS()

	SCharacterPartsView();

	void Construct(const FArguments& Args);

	virtual bool SupportsKeyboardFocus() const override { return true; }

	// Begin SWidget interface
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	// End SWidget interface

private:
	void PopulateListItems();
	TSharedRef<ITableRow> OnGenerateTile(TSharedPtr<FPartsViewTileData> InItem, const TSharedRef<STableViewBase>& OwnerTable) const;
	void OnTileViewSelectionChanged(TSharedPtr<FPartsViewTileData> SelectedTile, ESelectInfo::Type SelectInfo);
	FLinearColor GetColorForTile(TSharedPtr<const FMetaHumanCharacterPaletteItem> Item) const;
	bool IsItemSelectable(TSharedPtr<const FMetaHumanCharacterPaletteItem> Item) const;
	void OnTileViewDoubleClick(TSharedPtr<FPartsViewTileData> SelectedTile);
	TSharedPtr<SWidget> OnTileViewContextMenuOpening();
	void OnDeleteAction();
	TArray<FName, TInlineAllocator<1>> GetTargetSlotNames() const;

	TStrongObjectPtr<UMetaHumanCharacterInstance> MetaHumanInstance;
	TStrongObjectPtr<UMetaHumanCollection> MetaHumanCollection;
	FOnSelectionChanged OnSelectionChangedDelegate;
	FOnMouseButtonDoubleClick OnMouseButtonDoubleClickDelegate;
	FOnCollectionModified OnCollectionModifiedDelegate;
	bool bIsCollectionEditable = false;
	FName VirtualSlotName;

	// Mirrors the list of parts on the Palette asset
	TSharedRef<UE::Slate::Containers::TObservableArray<TSharedPtr<FPartsViewTileData>>> ListItems;
	TSharedRef<FAssetThumbnailPool> AssetThumbnailPool;

	TSharedPtr<STileView<TSharedPtr<FPartsViewTileData>>> TileView;
	TSharedPtr<class FUICommandList> ContextMenuCommandList;
};

