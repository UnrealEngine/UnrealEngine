// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/NotNull.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

// CoreUObject
#include "UObject/WeakObjectPtrTemplates.h"

// UnrealEd
#include "AssetThumbnail.h"

// Slate
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#include "Tools/Wardrobe/Widgets/CharacterWardrobeToolTypes.h"

#define UE_API CHARACTEREDITINTERACTIVETOOLS_API

class FAssetThumbnailPool;
class SVerticalBox;
class SWidget;
class FMenuBuilder;
class UCharacterWardrobeTool;
class UMetaHumanWardrobeItem;
struct FAssetData;
struct FCharacterWardrobeSectionItem;
struct FMetaHumanPaletteItemKey;

/**
 * Lets the host fix up a Wardrobe Item in place before it's added to a slot (e.g. switch it to a pipeline the
 * host's build supports). Returns false, with a user-facing reason, if the item can't be used in the slot.
 */
DECLARE_DELEGATE_RetVal_ThreeParams(bool, FOnPrepareCharacterWardrobeItem, FName /*SlotName*/, TNotNull<UMetaHumanWardrobeItem*> /*WardrobeItem*/, FText& /*OutFailureReason*/);

/**
 * A single toggleable item filter shown in the view-options cog menu (e.g. "Worn"). Filters are registered
 * in a list so new ones can be added without touching the menu or filtering code: give it an Id, a label /
 * tooltip, and a predicate. Tool-backed predicates (e.g. a future "Prepared") can capture the widget to query
 * the tool - the framework stays unchanged.
 */
struct FCharacterWardrobeItemFilter
{
	/** Stable identifier used to toggle / query the filter. */
	FName Id;

	/** Menu label and tooltip. */
	FText Label;
	FText Tooltip;

	/** Returns true if the item passes this filter. */
	TFunction<bool(const FCharacterWardrobeSectionItem&)> Passes;

	/** Whether the filter is currently applied. */
	bool bActive = false;
};

/**
 * Panel shown while the Wardrobe interactive tool is active. Renders one collapsible SCharacterWardrobeSection
 * per visible pipeline slot (built here from the tool's slot / item accessors); double-clicking a tile toggles whether
 * the item is worn, each section's "+" adds an asset to that slot (via a filtered asset picker), and a tile's
 * right-click Remove takes it out. It refreshes when the tool broadcasts OnChanged and remembers each section's
 * expansion state across those rebuilds.
 *
 * Framework-agnostic view over the tool's section model: it holds no collection/pipeline state of its own.
 */
class SCharacterWardrobeToolWidget : public SCompoundWidget
{
public:
	UE_API SCharacterWardrobeToolWidget();
	UE_API virtual ~SCharacterWardrobeToolWidget() override;

	SLATE_BEGIN_ARGS(SCharacterWardrobeToolWidget)
		{}

		/** Called on every Wardrobe Item the user adds, before it's handed to the tool. */
		SLATE_EVENT(FOnPrepareCharacterWardrobeItem, OnPrepareWardrobeItem)

	SLATE_END_ARGS()

	/**
	 * Constructs the widget around the host wardrobe model (may be null while it is unresolved). Default items
	 * come from the tool's config, shown alongside the edited Collection's own items; activating one copies it
	 * into the edited Collection.
	 */
	UE_API void Construct(const FArguments& InArgs, UCharacterWardrobeTool* InWardrobeTool);

	//~Begin SWidget interface
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~End SWidget interface

private:
	/** Rebuilds every section from the tool's current sections, restoring remembered expansion state. */
	void RebuildSections();

	/** Requests a deferred rebuild (safe to call from within a tile event); the actual rebuild runs on Tick. */
	void RequestRefresh();

	/** Live worn-state query bound into item visuals so a toggle repaints instead of rebuilding. */
	bool IsItemWorn(const FCharacterWardrobeSectionItem& InItem) const;

	/**
	 * Toggles whether the activated item is worn.
	 */
	void OnItemActivated(TSharedPtr<FCharacterWardrobeSectionItem> InItem);

	/** Removes every selected item from its slot in one batch; the single OnChanged drives one refresh. */
	void OnRemoveItems(const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems);

	/**
	 * Toggles the item's prepared state, i.e. its membership in the character's internal Collection: a browse-only
	 * catalog item is added (prepared without wearing), an item already in the Collection is removed (unprepared).
	 */
	void OnTogglePrepared(TSharedPtr<FCharacterWardrobeSectionItem> InItem);

	/** Validates the item's compatibility with its slot. Placeholder wired for later; only logs for now. */
	void OnValidateItem(TSharedPtr<FCharacterWardrobeSectionItem> InItem);

	/** Opens the item's Wardrobe Item asset in its editor. */
	void OnOpenAsset(TSharedPtr<FCharacterWardrobeSectionItem> InItem);

	/** Remembers a section's expansion state so it survives the next rebuild. */
	void OnSectionExpansionChanged(FName InSlotName, bool bInExpanded);

	/** Builds the "+" add menu for a slot: an asset picker filtered to assets compatible with that slot. */
	TSharedRef<SWidget> BuildAddAssetMenu(FName InSlotName);

	/** Asset-picker filter: returns true to EXCLUDE assets whose class is not compatible with the slot. */
	bool ShouldFilterAssetForSlot(const FAssetData& InAssetData, FName InSlotName) const;

	/** Adds the picked asset to the slot and dismisses the picker menu. */
	void OnAddAssetSelected(const FAssetData& InAssetData, FName InSlotName);

	/** Adds a single asset as a Wardrobe Item to the slot (shared by the add menu and drag-and-drop). */
	bool AddWardrobeAssetToSlot(const FAssetData& InAssetData, FName InSlotName);

	/**
	 * Adds a Wardrobe Item to the slot. Every add goes through here (drops, the add menu and catalog items) so
	 * the host's OnPrepareWardrobeItem always runs first; failures are reported to the Character Creation Message Log.
	 */
	bool AddWardrobeItemToSlot(UMetaHumanWardrobeItem* InWardrobeItem, FName InSlotName, FMetaHumanPaletteItemKey& OutKey);

	/** Drop-target query: true if at least one dragged asset can be added to the slot. */
	bool AreAssetsAcceptableForSlot(FName InSlotName, TArrayView<FAssetData> InAssets) const;

	/** Drop-target handler: adds every compatible, not-yet-present dragged asset to the slot. */
	void OnAssetsDroppedOnSlot(FName InSlotName, TArrayView<FAssetData> InAssets);

	/** Drop-target query: true if at least one dragged item can be moved into the slot. */
	bool CanMoveItemsToSlot(FName InSlotName, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems) const;

	/** Drop-target handler: moves every dragged item the slot accepts into it, as one undoable action. */
	void OnItemsMovedToSlot(FName InSlotName, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems);

	/** Filters the displayed items by name as the user types in the search box. */
	void OnSearchTextChanged(const FText& InText);

	/** Builds the cog "view options" menu: the tile/list layout choice and the Worn / Prepared / Invalid filters. */
	TSharedRef<SWidget> BuildViewOptionsMenu();

	/** Sets the item layout (grid or column) for every section, remembering it across rebuilds. */
	void SetViewMode(ECharacterWardrobeItemViewMode InViewMode);
	bool IsViewMode(ECharacterWardrobeItemViewMode InViewMode) const;

	/** Builds the "Thumbnail Size" submenu (radio list of sizes). */
	void BuildThumbnailSizeMenu(FMenuBuilder& InMenuBuilder);

	/** Builds the "Sections" submenu: a "Show All" entry followed by a live per-slot visibility toggle. */
	void BuildSectionVisibilityMenu(FMenuBuilder& InMenuBuilder);

	/** Toggles / queries whether a slot's section is shown. Unknown slots default to visible. */
	void ToggleSectionVisibility(FName InSlotName);
	bool IsSectionVisible(FName InSlotName) const;

	/** Sets the visibility of every current section at once (drives Show All / Hide All). */
	void SetAllSectionsVisible(bool bInVisible);

	/** Sets / queries the Grid view tile thumbnail size (mirrors the asset picker's size options). */
	void SetThumbnailSize(EThumbnailSize InThumbnailSize);
	bool IsThumbnailSize(EThumbnailSize InThumbnailSize) const;

	/** Populates the registered item filters (Worn, etc.). Add new filters here - the menu and filtering pick
	 * them up automatically. */
	void BuildItemFilters();

	/** Toggles / queries a registered filter by Id. */
	void ToggleFilter(FName InFilterId);
	bool IsFilterActive(FName InFilterId) const;

	/** True if the item passes every currently-active filter. */
	bool PassesActiveFilters(const FCharacterWardrobeSectionItem& InItem) const;

	/** The host-owned wardrobe model this view edits. Weak: the interactive tool owns its lifetime. */
	TWeakObjectPtr<UCharacterWardrobeTool> WardrobeToolWeak;

	/** Host hook run on added Wardrobe Items before they reach the tool. Optional. */
	FOnPrepareCharacterWardrobeItem OnPrepareWardrobeItem;

	/** Handle for the tool's OnChanged binding, removed on destruction. */
	FDelegateHandle OnChangedHandle;

	/** Shared pool backing the item thumbnails across all sections. */
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;

	/** High-water capacity retained across section rebuilds to avoid replacing a sufficient pool. */
	int32 ThumbnailPoolCapacity = 0;

	/** Container holding one section widget per slot; rebuilt by RebuildSections. */
	TSharedPtr<SVerticalBox> SectionsBox;

	/** Remembered expansion state per slot (absent = default expanded), preserved across rebuilds. */
	TMap<FName, bool> SectionExpansionBySlot;

	/** Remembered per-slot visibility (absent = visible by default), preserved across rebuilds. */
	TMap<FName, bool> SectionVisibilityBySlot;

	/** How items are laid out in every section (grid or column), preserved across rebuilds. */
	ECharacterWardrobeItemViewMode ItemViewMode = ECharacterWardrobeItemViewMode::Grid;

	/** Grid view tile thumbnail size, preserved across rebuilds. */
	EThumbnailSize ThumbnailSize = EThumbnailSize::Large;

	/** Current search-box text; items whose name doesn't contain it are hidden. */
	FText SearchText;

	/** The registered item filters shown in the cog menu, applied (AND) to every item when active. */
	TArray<FCharacterWardrobeItemFilter> ItemFilters;

	/** Set by RequestRefresh, consumed on the next Tick to rebuild once at a safe point. */
	bool bRefreshRequested = false;

	/** While true, RequestRefresh() skips the structural rebuild (used around worn toggles). */
	bool bSuppressStructuralRefresh = false;
};

#undef UE_API
