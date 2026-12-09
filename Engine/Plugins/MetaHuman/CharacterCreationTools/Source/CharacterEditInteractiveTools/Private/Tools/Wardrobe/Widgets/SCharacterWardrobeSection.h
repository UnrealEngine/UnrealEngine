// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

// AssetRegistry
#include "AssetRegistry/AssetData.h"

#include "Tools/Wardrobe/Widgets/CharacterWardrobeToolTypes.h"

// MetaHumanCharacterPalette
#include "MetaHumanCharacterPaletteItem.h"

// UnrealEd
#include "DragAndDrop/DecoratedDragDropOp.h"

// Slate
#include "Framework/SlateDelegates.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FAssetThumbnailPool;
class ITableRow;
class STableViewBase;
class SWidget;
class SBox;
class FDragDropEvent;
class UMetaHumanWardrobeItem;
template <typename ItemType> class SListView;

/** One item within a wardrobe section: a Collection palette item paired with its current worn state. */
struct FCharacterWardrobeSectionItem
{
	/** The item as stored in the Collection for its slot (carries the Wardrobe Item, key and display name). */
	FMetaHumanCharacterPaletteItem PaletteItem;

	/** True if this item is currently worn (selected in the Collection's default Instance). */
	bool bWorn = false;

	/**
	 * True if this item is prepared: present in the character's internal Collection. A worn item is also
	 * prepared, and shows both the prepared and worn badges together.
	 * This is stable across a worn toggle, so badges bind to it plus the live worn state without a rebuild.
	 */
	bool bPrepared = false;

	/** True if this item failed validation. */
	bool bInvalid = false;

	/**
	 * True if this is a default item offered from a browse-only catalog (the preview Collection) that is not
	 * yet part of the edited Collection. Activating it copies it into the edited Collection first (see
	 * SCharacterWardrobeToolWidget::OnItemActivated), rather than toggling worn state directly.
	 */
	bool bIsDefaultItem = false;

	/** The name to show for this item: the Wardrobe Item asset's name (not its principal asset). Falls back
	 * to the palette item's generated name when there is no Wardrobe Item. */
	FText GetDisplayName() const;
};

/**
 * One section of the wardrobe view: a visible pipeline slot and its items. Most items are currently in the
 * Collection for this slot, but browse-only catalog items not yet part of the Collection are also appended
 * (see bIsDefaultItem). Built purely from the Collection's pipeline specification.
 */
struct FCharacterWardrobeSection
{
	/** The pipeline slot this section represents. */
	FName SlotName;

	/** Label to show for the section. Derived from the slot name (the pipeline slot carries no label). */
	FText DisplayName;

	/** True if the slot allows more than one item to be worn at once. */
	bool bAllowsMultipleSelection = false;

	/** The items shown for this slot: Collection items plus any browse-only catalog defaults (bIsDefaultItem), each with its worn state. */
	TArray<FCharacterWardrobeSectionItem> Items;
};

/**
 * Drag payload for moving items already in the gallery from one slot to another. Distinct from an asset drag so
 * that dropping it on a section moves the items instead of adding the same assets again.
 */
class FCharacterWardrobeItemDragDropOp : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FCharacterWardrobeItemDragDropOp, FDecoratedDragDropOp)

	/**
	 * Creates the op for the given items, which must all come from SourceSlotName's section of the edit session
	 * identified by InSourceScope.
	 */
	static TSharedRef<FCharacterWardrobeItemDragDropOp> New(FName InSourceSlotName, TWeakObjectPtr<const UObject> InSourceScope, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems);

	/** The slot the dragged items currently belong to. */
	FName SourceSlotName;

	/**
	 * Identifies the edit session the items come from. Item keys are only unique within their own Collection, so
	 * only a section with the same scope may accept the drop.
	 */
	TWeakObjectPtr<const UObject> SourceScope;

	/** The dragged items. */
	TArray<TSharedPtr<FCharacterWardrobeSectionItem>> Items;
};

/** Fired when a single item in the section is activated (double-clicked) or a per-item action is chosen. */
DECLARE_DELEGATE_OneParam(FOnCharacterWardrobeItemActivated, TSharedPtr<FCharacterWardrobeSectionItem> /*Item*/);

/** Fired when an action is chosen for a whole multi-selection at once (e.g. Remove), so the owner can batch it. */
DECLARE_DELEGATE_OneParam(FOnCharacterWardrobeItemsAction, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& /*Items*/);

/** Fired when the section's expander is opened or closed, so the owner can remember the state across rebuilds. */
DECLARE_DELEGATE_TwoParams(FOnCharacterWardrobeSectionExpansionChanged, FName /*SlotName*/, bool /*bExpanded*/);

/** Queries the owner for an item's live worn state, so item visuals can bind to it (no rebuild on toggle). */
DECLARE_DELEGATE_RetVal_OneParam(bool, FCharacterWardrobeIsItemWorn, const FCharacterWardrobeSectionItem& /*Item*/);

/** Asks the owner whether the dragged assets can be dropped into this section's slot. */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FCharacterWardrobeAreAssetsAcceptable, FName /*SlotName*/, TArrayView<FAssetData> /*Assets*/);

/** Notifies the owner that assets were dropped into this section's slot. */
DECLARE_DELEGATE_TwoParams(FOnCharacterWardrobeAssetsDropped, FName /*SlotName*/, TArrayView<FAssetData> /*Assets*/);

/** Asks the owner whether gallery items dragged from another slot can be moved into this section's slot. */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FCharacterWardrobeCanMoveItems, FName /*TargetSlotName*/, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& /*Items*/);

/** Notifies the owner that gallery items were dropped into this section's slot, to move them there. */
DECLARE_DELEGATE_TwoParams(FOnCharacterWardrobeItemsMoved, FName /*TargetSlotName*/, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& /*Items*/);

/**
 * One collapsible wardrobe section: a slot's items shown as either a grid of tiles or a multi-column table
 * inside a collapsible panel, with the slot's display name and item count in the header and a "+" button that
 * opens the owner-provided add menu. Items support multi-selection (Ctrl / Shift click); right-clicking offers
 * Worn / Prepared toggles, Validate and Remove, applied to every selected item at once.
 * Purely presentational - it forwards add / activation / worn / prepared / validate / expansion to its owner via
 * delegates (one call per selected item), and remove via a single delegate call carrying the whole selection
 * (so the owner can batch it into one transaction). Holds no tool or collection state. Right-clicking also
 * offers "Open Asset".
 */
class SCharacterWardrobeSection : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCharacterWardrobeSection)
		: _bInitiallyExpanded(true)
		, _ViewMode(ECharacterWardrobeItemViewMode::Grid)
		, _ThumbnailSize(64)
		, _bFilterActive(false)
		, _TotalItemCount(0)
		{}

		/** Shared pool backing the item thumbnails (owned by the parent widget). */
		SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)

		/** Whether the section starts expanded (the owner restores the remembered state). */
		SLATE_ARGUMENT(bool, bInitiallyExpanded)

		/** Whether items are shown as a grid of tiles or a multi-column table. */
		SLATE_ARGUMENT(ECharacterWardrobeItemViewMode, ViewMode)

		/** Tile thumbnail edge size in pixels (Grid view only; the owner maps the chosen size to pixels). */
		SLATE_ARGUMENT(int32, ThumbnailSize)

		/** Whether a search / filter is currently narrowing the items; when true the header shows shown/total. */
		SLATE_ARGUMENT(bool, bFilterActive)

		/** The slot's unfiltered item count, shown as the denominator in the header while filtering. */
		SLATE_ARGUMENT(int32, TotalItemCount)

		/** Builds the menu content for the section's "+" add button (owner supplies the asset picker). */
		SLATE_EVENT(FOnGetContent, OnGetAddMenuContent)

		/** Called when an item is double-clicked. */
		SLATE_EVENT(FOnCharacterWardrobeItemActivated, OnItemActivated)

		/** Called when the Remove context-menu entry is chosen; receives every selected item so the owner can batch. */
		SLATE_EVENT(FOnCharacterWardrobeItemsAction, OnRemoveItems)

		/** Called when an item's "Worn" context-menu entry is chosen (toggles the worn state). */
		SLATE_EVENT(FOnCharacterWardrobeItemActivated, OnToggleWorn)

		/** Called when an item's "Prepared" context-menu entry is chosen (toggles the prepared state). */
		SLATE_EVENT(FOnCharacterWardrobeItemActivated, OnTogglePrepared)

		/** Called when an item's "Validate" context-menu entry is chosen. */
		SLATE_EVENT(FOnCharacterWardrobeItemActivated, OnValidate)

		/** Called when an item's "Open Asset" context-menu entry is chosen. */
		SLATE_EVENT(FOnCharacterWardrobeItemActivated, OnOpenAsset)

		/** Called when the section is expanded or collapsed. */
		SLATE_EVENT(FOnCharacterWardrobeSectionExpansionChanged, OnExpansionChanged)

		/** Queries an item's live worn state; item tints/badges bind to this so toggling doesn't rebuild. */
		SLATE_EVENT(FCharacterWardrobeIsItemWorn, IsItemWorn)

		/** Asks the owner whether assets dragged over the section can be dropped into its slot. */
		SLATE_EVENT(FCharacterWardrobeAreAssetsAcceptable, OnAreAssetsAcceptable)

		/** Notifies the owner that assets were dropped onto the section, to add them to its slot. */
		SLATE_EVENT(FOnCharacterWardrobeAssetsDropped, OnAssetsDropped)

		/** Identifies the edit session this section belongs to; move drags are only accepted from the same scope. */
		SLATE_ARGUMENT(TWeakObjectPtr<const UObject>, MoveScope)

		/** Asks the owner whether items dragged from another section can be moved into this one's slot. */
		SLATE_EVENT(FCharacterWardrobeCanMoveItems, OnCanMoveItems)

		/** Notifies the owner that items dragged from another section were dropped here, to move them to this slot. */
		SLATE_EVENT(FOnCharacterWardrobeItemsMoved, OnItemsMoved)

	SLATE_END_ARGS()

	/** Constructs the section from its model (slot name, display name, items + worn state). */
	void Construct(const FArguments& InArgs, const FCharacterWardrobeSection& InSection);

private:
	/** Generates a thumbnail tile for an item (Grid view). */
	TSharedRef<ITableRow> OnGenerateItemTile(TSharedPtr<FCharacterWardrobeSectionItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable);

	/** Generates a multi-column table row for an item (Column view). */
	TSharedRef<ITableRow> OnGenerateTableRow(TSharedPtr<FCharacterWardrobeSectionItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable);

	/** Forwards a double-click to the owner. */
	void HandleItemDoubleClicked(TSharedPtr<FCharacterWardrobeSectionItem> InItem);

	/** Toggles expanded state, updates body visibility, and notifies the owner. */
	void HandleExpansionToggled();

	/** Returns the current expanded state (bound into the header arrow attribute). */
	bool IsExpanded() const;

	/** Drop-target query: asks the owner whether the dragged assets are acceptable for this slot. */
	bool HandleAreAssetsAcceptable(TArrayView<FAssetData> InAssets) const;

	/** Drop-target handler: forwards dropped assets (with this section's slot) to the owner. */
	void HandleAssetsDropped(const FDragDropEvent& InDragDropEvent, TArrayView<FAssetData> InAssets);

	/**
	 * Starts a move drag for an item. Drags the whole selection when the item is part of it, otherwise just the
	 * item. Catalog (browse-only) items aren't draggable; returns unhandled when nothing is.
	 */
	FReply HandleItemDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent, TSharedPtr<FCharacterWardrobeSectionItem> InItem);

	/** Drop-target query: true if the drag is a move drag from another slot whose items this section's slot accepts. */
	bool IsMoveDragAcceptable(TSharedPtr<FDragDropOperation> InDragDropOp) const;

	/** Drop-target query: true if the drag is a move drag from another slot of the same edit session, accepted or not (rejected ones show red when hovered). */
	bool IsMoveDragRecognized(TSharedPtr<FDragDropOperation> InDragDropOp) const;

	/** Shows whether the hovering move drag would be accepted here, in the drag's hover text and icon. */
	void HandleMoveDragEnter(const FDragDropEvent& InDragDropEvent);

	/** Restores the move drag's default hover text and icon. */
	void HandleMoveDragLeave(const FDragDropEvent& InDragDropEvent);

	/** Moves the dropped items into this section's slot. */
	FReply HandleMoveDropped(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent);

	/** Builds the right-click context menu for the current selection (>= 1 item), or null if nothing is selected. */
	TSharedPtr<SWidget> BuildItemContextMenu();

	/** Returns the currently selected, still-valid items (the set every context-menu action applies to). */
	TArray<TSharedPtr<FCharacterWardrobeSectionItem>> GetSelectedItems() const;

	/** Forwards the whole selection to the owner as a single batched Remove request. */
	void HandleRemoveItems(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems);

	/** Drives every selected item to a single worn target (worn unless all are already worn), via the owner. */
	void HandleToggleWorn(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems);

	/** Forwards a "toggle prepared" request to the owner for each selected item. */
	void HandleTogglePrepared(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems);

	/** Forwards a "validate" request to the owner for each selected item. */
	void HandleValidateItems(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems);

	/** Forwards an "open asset" request to the owner for each selected item. */
	void HandleOpenAssets(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems);

	/** Returns true if every given item is worn, driving the Worn entry's checkmark for a multi-selection. */
	bool AreAllItemsWorn(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems) const;

	/**
	 * Whether the "Worn" action may run for the given selection: always for a single item, but for several only
	 * when the slot permits more than one worn item (a single-selection slot cannot wear a multi-selection).
	 */
	bool CanToggleWornForSelection(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems) const;

	/** The pipeline slot this section represents (sent back with expansion changes). */
	FName SlotName;

	/** The slot's label, shown in move-drag feedback. */
	FText SlotDisplayName;

	/** The edit session this section belongs to; see FCharacterWardrobeItemDragDropOp::SourceScope. */
	TWeakObjectPtr<const UObject> MoveScope;

	/** The items shown in the view; owns the item source array. */
	TArray<TSharedPtr<FCharacterWardrobeSectionItem>> Items;

	/** Shared pool backing the item thumbnails. */
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;

	/** Tile thumbnail edge size in pixels for the Grid view. */
	int32 TileThumbnailSize = 64;

	/** The active items view - an STileView or SListView (both derive from SListView) - kept so the context
	 * menu can read the selected item. */
	TSharedPtr<SListView<TSharedPtr<FCharacterWardrobeSectionItem>>> ItemsView;

	/** Container for the body content; shown or hidden on expansion toggle. */
	TSharedPtr<SBox> BodyBox;

	/** Whether the section is currently expanded. */
	bool bExpanded = true;

	/** Whether this slot permits more than one worn item at once (gates the multi-select "Worn" action). */
	bool bSlotAllowsMultipleSelection = false;

	/** Owner callbacks. */
	FOnCharacterWardrobeItemActivated OnItemActivatedDelegate;
	FOnCharacterWardrobeItemsAction OnRemoveItemsDelegate;
	FOnCharacterWardrobeItemActivated OnToggleWornDelegate;
	FOnCharacterWardrobeItemActivated OnTogglePreparedDelegate;
	FOnCharacterWardrobeItemActivated OnValidateDelegate;
	FOnCharacterWardrobeItemActivated OnOpenAssetDelegate;
	FOnCharacterWardrobeSectionExpansionChanged OnExpansionChangedDelegate;
	FCharacterWardrobeIsItemWorn IsItemWornDelegate;
	FCharacterWardrobeAreAssetsAcceptable OnAreAssetsAcceptableDelegate;
	FOnCharacterWardrobeAssetsDropped OnAssetsDroppedDelegate;
	FCharacterWardrobeCanMoveItems OnCanMoveItemsDelegate;
	FOnCharacterWardrobeItemsMoved OnItemsMovedDelegate;
};
