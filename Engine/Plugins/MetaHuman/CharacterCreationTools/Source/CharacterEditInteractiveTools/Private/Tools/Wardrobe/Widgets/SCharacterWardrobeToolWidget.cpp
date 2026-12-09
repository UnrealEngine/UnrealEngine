// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Wardrobe/Widgets/SCharacterWardrobeToolWidget.h"
#include "Tools/Wardrobe/Widgets/SCharacterWardrobeSection.h"

// Core
#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Logging/MessageLog.h"
#include "Modules/ModuleManager.h"

// AssetRegistry
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"

// ContentBrowser
#include "IContentBrowserSingleton.h"

// SlateCore
#include "Styling/AppStyle.h"

// Slate
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/SlateDelegates.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

// UnrealEd
#include "AssetThumbnail.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"

// OutputLog
#include "OutputLogModule.h"

// MetaHumanCharacterPalette
#include "MetaHumanPaletteItemKey.h"
#include "MetaHumanWardrobeItem.h"

// CharacterEditTools
#include "CharacterCreationMessageLog.h"
#include "CharacterEditToolsLog.h"
#include "Wardrobe/CharacterWardrobeTool.h"

#include "Tools/Wardrobe/Widgets/SCharacterWardrobeSection.h"

#define LOCTEXT_NAMESPACE "SCharacterWardrobeToolWidget"

SCharacterWardrobeToolWidget::SCharacterWardrobeToolWidget() = default;

namespace UE::CharacterEditPipelineTools::Private
{
	/** Minimum capacity for the shared thumbnail pool; larger wardrobes grow it on rebuild. */
	static constexpr int32 WardrobeMinimumThumbnailPoolSize = 32;

	/** Size of the add-asset picker popup, in pixels. */
	static constexpr float WardrobeAddPickerWidth = 400.0f;
	static constexpr float WardrobeAddPickerHeight = 500.0f;

	/** The thumbnail sizes offered in the cog menu, in display order (mirrors the asset picker). */
	static constexpr EThumbnailSize WardrobeThumbnailSizes[] =
	{
		EThumbnailSize::Tiny,
		EThumbnailSize::Small,
		EThumbnailSize::Medium,
		EThumbnailSize::Large,
		EThumbnailSize::XLarge,
		EThumbnailSize::Huge,
	};

	/** Maps a thumbnail size to a tile edge size in pixels. */
	static int32 ThumbnailSizeToPixels(EThumbnailSize InSize)
	{
		switch (InSize)
		{
		case EThumbnailSize::Tiny:
			return 32;
		case EThumbnailSize::Small:
			return 48;
		case EThumbnailSize::Medium:
			return 64;
		case EThumbnailSize::Large:
			return 96;
		case EThumbnailSize::XLarge:
			return 128;
		case EThumbnailSize::Huge:
			return 160;
		default:
			return 64;
		}
	}

	/** Returns the menu label for a thumbnail size. */
	static FText ThumbnailSizeLabel(EThumbnailSize InSize)
	{
		switch (InSize)
		{
		case EThumbnailSize::Tiny:
			return NSLOCTEXT("SCharacterWardrobeToolWidget", "ThumbTiny", "Tiny");
		case EThumbnailSize::Small:
			return NSLOCTEXT("SCharacterWardrobeToolWidget", "ThumbSmall", "Small");
		case EThumbnailSize::Medium:
			return NSLOCTEXT("SCharacterWardrobeToolWidget", "ThumbMedium", "Medium");
		case EThumbnailSize::Large:
			return NSLOCTEXT("SCharacterWardrobeToolWidget", "ThumbLarge", "Large");
		case EThumbnailSize::XLarge:
			return NSLOCTEXT("SCharacterWardrobeToolWidget", "ThumbXLarge", "Extra Large");
		case EThumbnailSize::Huge:
			return NSLOCTEXT("SCharacterWardrobeToolWidget", "ThumbHuge", "Huge");
		default:
			return FText::GetEmpty();
		}
	}

	/**
	 * Builds one FCharacterWardrobeSection per visible pipeline slot from the tool's raw data accessors, then
	 * appends the tool config's default items for each slot (externally-authored items not already
	 * present in the edited Collection), marked as default items.
	 */
	TArray<FCharacterWardrobeSection> BuildSections(const UCharacterWardrobeTool* Tool)
	{
		TArray<FCharacterWardrobeSection> Sections;
		if (!Tool)
		{
			return Sections;
		}

		const TArray<FName> VisibleSlots = Tool->GetVisibleSlots();
		Sections.Reserve(VisibleSlots.Num());

		for (const FName SlotName : VisibleSlots)
		{
			FCharacterWardrobeSection& Section = Sections.AddDefaulted_GetRef();
			Section.SlotName = SlotName;
			Section.DisplayName = FText::FromName(SlotName);
			Section.bAllowsMultipleSelection = Tool->DoesSlotAllowMultipleSelection(SlotName);

			const TArray<FMetaHumanCharacterPaletteItem> SlotItems = Tool->GetSlotItems(SlotName);
			Section.Items.Reserve(SlotItems.Num());
			for (const FMetaHumanCharacterPaletteItem& PaletteItem : SlotItems)
			{
				FCharacterWardrobeSectionItem& Entry = Section.Items.AddDefaulted_GetRef();
				Entry.PaletteItem = PaletteItem;
				Entry.bWorn = Tool->IsWorn(SlotName, PaletteItem.GetItemKey());
				// Every item the tool returns is in the character's internal Collection, so it is prepared.
				Entry.bPrepared = true;
			}

			// Offer the config's default items for this slot. The tool already dropped non-external items
			for (const FMetaHumanCharacterPaletteItem& DefaultItem : Tool->GetDefaultItemsForSlot(SlotName))
			{
				if (Tool->ContainsWardrobeItem(SlotName, DefaultItem.WardrobeItem))
				{
					continue;
				}

				FCharacterWardrobeSectionItem& Entry = Section.Items.AddDefaulted_GetRef();
				Entry.PaletteItem = DefaultItem;
				Entry.bIsDefaultItem = true;
			}
		}

		return Sections;
	}
}

SCharacterWardrobeToolWidget::~SCharacterWardrobeToolWidget()
{
	if (UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get())
	{
		Tool->OnChanged.Remove(OnChangedHandle);
	}
}

void SCharacterWardrobeToolWidget::Construct(const FArguments& InArgs, UCharacterWardrobeTool* InWardrobeTool)
{
	WardrobeToolWeak = InWardrobeTool;
	OnPrepareWardrobeItem = InArgs._OnPrepareWardrobeItem;

	BuildItemFilters();

	ChildSlot
	[
		SNew(SVerticalBox)

		// Toolbar: a search box to filter items and a cog with view options (like the asset picker).
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 2.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search"))
				.OnTextChanged(this, &SCharacterWardrobeToolWidget::OnSearchTextChanged)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				.HasDownArrow(false)
				.OnGetMenuContent(this, &SCharacterWardrobeToolWidget::BuildViewOptionsMenu)
				.ToolTipText(LOCTEXT("ViewOptionsTooltip", "View options"))
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SScrollBox)

			+ SScrollBox::Slot()
			[
				SAssignNew(SectionsBox, SVerticalBox)
			]
		]
	];

	// Refresh whenever the tool's state changes (wear / add / remove / undo). Deferred so a rebuild triggered
	// from within a tile's own event doesn't tear down the widget that is mid-handling it.
	if (InWardrobeTool)
	{
		OnChangedHandle = InWardrobeTool->OnChanged.AddSPLambda(this, [this](FConstStructView)
		{
			RequestRefresh();
		});
	}

	RebuildSections();
}

void SCharacterWardrobeToolWidget::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (bRefreshRequested)
	{
		bRefreshRequested = false;
		RebuildSections();
	}

	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
}

void SCharacterWardrobeToolWidget::RequestRefresh()
{
	// A worn toggle updates item visuals via their live-bound attributes, so it suppresses the structural
	// rebuild (which would recreate every thumbnail and flicker). Add / remove / undo still rebuild.
	if (bSuppressStructuralRefresh)
	{
		return;
	}

	bRefreshRequested = true;
}

bool SCharacterWardrobeToolWidget::IsItemWorn(const FCharacterWardrobeSectionItem& InItem) const
{
	const UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	return Tool ? Tool->IsWorn(InItem.PaletteItem.SlotName, InItem.PaletteItem.GetItemKey()) : InItem.bWorn;
}

void SCharacterWardrobeToolWidget::RebuildSections()
{
	if (!SectionsBox.IsValid())
	{
		return;
	}

	SectionsBox->ClearChildren();

	UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool)
	{
		SectionsBox->AddSlot()
			.AutoHeight()
			.Padding(4.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoWardrobeTool", "No wardrobe tool is available."))
			];
		return;
	}

	const FString SearchString = SearchText.ToString();
	const bool bAnyFilterActive = Algo::AnyOf(ItemFilters, &FCharacterWardrobeItemFilter::bActive);
	const bool bFilterActive = !SearchString.IsEmpty() || bAnyFilterActive;

	const TArray<FCharacterWardrobeSection> Sections = UE::CharacterEditPipelineTools::Private::BuildSections(Tool);

	// Budget for every item, including catalog items, so expanding sections or clearing filters cannot
	// exhaust the pool and recycle textures that other tiles still display. Textures are allocated on demand.
	int32 RequiredThumbnailPoolCapacity = 0;
	for (const FCharacterWardrobeSection& Section : Sections)
	{
		RequiredThumbnailPoolCapacity += Section.Items.Num();
	}
	RequiredThumbnailPoolCapacity = FMath::Max(RequiredThumbnailPoolCapacity, UE::CharacterEditPipelineTools::Private::WardrobeMinimumThumbnailPoolSize);

	// The old section widgets have been removed before replacing their pool. Keep sufficient capacity
	// across rebuilds rather than recreating the pool when items are filtered out or removed.
	if (!ThumbnailPool.IsValid() || ThumbnailPoolCapacity < RequiredThumbnailPoolCapacity)
	{
		ThumbnailPool = MakeShared<FAssetThumbnailPool>(RequiredThumbnailPoolCapacity);
		ThumbnailPoolCapacity = RequiredThumbnailPoolCapacity;
	}

	for (const FCharacterWardrobeSection& Section : Sections)
	{
		// Honour the per-slot visibility toggle (cog menu). Hidden slots are skipped entirely - independent of
		// the search text and item filters below.
		if (!IsSectionVisible(Section.SlotName))
		{
			continue;
		}

		// Apply the active filters and the search text to this slot's items.
		FCharacterWardrobeSection FilteredSection = Section;
		FilteredSection.Items.Reset();
		for (const FCharacterWardrobeSectionItem& Item : Section.Items)
		{
			if (!PassesActiveFilters(Item))
			{
				continue;
			}

			if (!SearchString.IsEmpty()
				&& !Item.GetDisplayName().ToString().Contains(SearchString))
			{
				continue;
			}

			FilteredSection.Items.Add(Item);
		}

		// While a filter is active, hide slots with no matching items to reduce clutter. With no filter, keep
		// every slot visible so its "+" add button remains available.
		if (bFilterActive && FilteredSection.Items.IsEmpty())
		{
			continue;
		}

		// Restore the remembered expansion state; sections default to expanded the first time they appear.
		const bool* RememberedExpanded = SectionExpansionBySlot.Find(Section.SlotName);
		const bool bInitiallyExpanded = RememberedExpanded ? *RememberedExpanded : true;

		SectionsBox->AddSlot()
			.AutoHeight()
			.Padding(4.0f, 2.0f)
			[
				SNew(SCharacterWardrobeSection, FilteredSection)
				.ThumbnailPool(ThumbnailPool)
				.bInitiallyExpanded(bInitiallyExpanded)
				.ViewMode(ItemViewMode)
				.ThumbnailSize(UE::CharacterEditPipelineTools::Private::ThumbnailSizeToPixels(ThumbnailSize))
				.bFilterActive(bFilterActive)
				.TotalItemCount(Section.Items.Num())
				.OnGetAddMenuContent(FOnGetContent::CreateSP(this, &SCharacterWardrobeToolWidget::BuildAddAssetMenu, Section.SlotName))
				.OnItemActivated(this, &SCharacterWardrobeToolWidget::OnItemActivated)
				.OnRemoveItems(this, &SCharacterWardrobeToolWidget::OnRemoveItems)
				// "Worn" reuses OnItemActivated - both toggle the item's worn state.
				.OnToggleWorn(this, &SCharacterWardrobeToolWidget::OnItemActivated)
				.OnTogglePrepared(this, &SCharacterWardrobeToolWidget::OnTogglePrepared)
				.OnValidate(this, &SCharacterWardrobeToolWidget::OnValidateItem)
				.OnOpenAsset(this, &SCharacterWardrobeToolWidget::OnOpenAsset)
				.OnExpansionChanged(this, &SCharacterWardrobeToolWidget::OnSectionExpansionChanged)
				.IsItemWorn(FCharacterWardrobeIsItemWorn::CreateSP(this, &SCharacterWardrobeToolWidget::IsItemWorn))
				.OnAreAssetsAcceptable(this, &SCharacterWardrobeToolWidget::AreAssetsAcceptableForSlot)
				.OnAssetsDropped(this, &SCharacterWardrobeToolWidget::OnAssetsDroppedOnSlot)
				.MoveScope(WardrobeToolWeak)
				.OnCanMoveItems(FCharacterWardrobeCanMoveItems::CreateSP(this, &SCharacterWardrobeToolWidget::CanMoveItemsToSlot))
				.OnItemsMoved(this, &SCharacterWardrobeToolWidget::OnItemsMovedToSlot)
			];
	}
}

void SCharacterWardrobeToolWidget::OnItemActivated(TSharedPtr<FCharacterWardrobeSectionItem> InItem)
{
	UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool || !InItem.IsValid())
	{
		return;
	}

	// Nothing the tool records reaches the undo buffer unless a transaction is already open, and one activation can
	// be two mutations: a catalog item is added to the Collection and then worn. One transaction around both keeps
	// that a single undo step rather than two.
	const FScopedTransaction Transaction(LOCTEXT("SetWardrobeItemWorn", "Set Wardrobe Item Worn"));

	// A default (catalog) item is browse-only and not yet part of the edited Collection, so its key can't be
	// worn directly. Copy it into the edited Collection first, then wear the resulting item. This is a
	// structural change (a new item appears, the catalog entry drops out on rebuild), so let the OnChanged from
	// AddWardrobeItem drive a full rebuild rather than suppressing it.
	if (InItem->bIsDefaultItem)
	{
		UMetaHumanWardrobeItem* WardrobeItem = InItem->PaletteItem.WardrobeItem;
		if (!WardrobeItem)
		{
			return;
		}

		FMetaHumanPaletteItemKey NewKey;
		if (AddWardrobeItemToSlot(WardrobeItem, InItem->PaletteItem.SlotName, NewKey))
		{
			Tool->SetWorn(InItem->PaletteItem.SlotName, NewKey, true);
		}

		return;
	}

	// ToggleWorn commits and broadcasts OnChanged. The item tints/badges are bound to live worn state, so
	// suppress the structural rebuild (avoids recreating thumbnails / flicker) and just repaint.
	bSuppressStructuralRefresh = true;
	Tool->ToggleWorn(InItem->PaletteItem.SlotName, InItem->PaletteItem.GetItemKey());
	bSuppressStructuralRefresh = false;

	Invalidate(EInvalidateWidgetReason::Paint);
}

void SCharacterWardrobeToolWidget::OnRemoveItems(const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems)
{
	UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool || InItems.IsEmpty())
	{
		return;
	}

	// Removing the whole selection is one user action, so it is one transaction.
	const FScopedTransaction Transaction(LOCTEXT("RemoveWardrobeItems", "Remove Wardrobe Items"));

	TArray<FMetaHumanPaletteItemKey> Keys;
	Keys.Reserve(InItems.Num());
	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		if (Item.IsValid())
		{
			Keys.Add(Item->PaletteItem.GetItemKey());
		}
	}

	// RemoveItems commits and broadcasts OnChanged once, which requests a single refresh of this view.
	Tool->RemoveItems(Keys);
}

void SCharacterWardrobeToolWidget::OnTogglePrepared(TSharedPtr<FCharacterWardrobeSectionItem> InItem)
{
	UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool || !InItem.IsValid())
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetWardrobeItemPrepared", "Set Wardrobe Item Prepared"));

	// Preparing an item means adding it to the character's internal Collection; unpreparing means removing it.
	// This is a structural change (a new item appears, or a catalog item takes its place on removal), so let the
	// OnChanged broadcast drive a full rebuild rather than suppressing it.
	if (InItem->bIsDefaultItem)
	{
		// Browse-only catalog item, not yet in the Collection: prepare it (add without wearing).
		UMetaHumanWardrobeItem* WardrobeItem = InItem->PaletteItem.WardrobeItem;
		if (WardrobeItem)
		{
			FMetaHumanPaletteItemKey NewKey;
			AddWardrobeItemToSlot(WardrobeItem, InItem->PaletteItem.SlotName, NewKey);
		}
	}
	else
	{
		// Already in the Collection (prepared or worn): unprepare it (remove; a worn item is unworn as a result).
		Tool->RemoveItem(InItem->PaletteItem.GetItemKey());
	}
}

void SCharacterWardrobeToolWidget::OnValidateItem(TSharedPtr<FCharacterWardrobeSectionItem> InItem)
{
	if (!InItem.IsValid())
	{
		return;
	}

	// TODO: Run the slot compatibility check and reflect the result on the item's invalid state / Message Log.
	UE_LOGF(LogCharacterEditTools, Log, "SCharacterWardrobeToolWidget: Validate requested for '%ls' (not yet supported)",
		*InItem->GetDisplayName().ToString());
}

void SCharacterWardrobeToolWidget::OnOpenAsset(TSharedPtr<FCharacterWardrobeSectionItem> InItem)
{
	if (!InItem.IsValid() || !GEditor)
	{
		return;
	}

	UMetaHumanWardrobeItem* WardrobeItem = InItem->PaletteItem.WardrobeItem.Get();
	if (!IsValid(WardrobeItem))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "SCharacterWardrobeToolWidget: Open Asset requested for '%ls' but its Wardrobe Item is not available",
			*InItem->GetDisplayName().ToString());
		return;
	}

	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(WardrobeItem);
}

void SCharacterWardrobeToolWidget::OnSectionExpansionChanged(FName InSlotName, bool bInExpanded)
{
	SectionExpansionBySlot.Add(InSlotName, bInExpanded);
}

void SCharacterWardrobeToolWidget::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText;
	RequestRefresh();
}

TSharedRef<SWidget> SCharacterWardrobeToolWidget::BuildViewOptionsMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, /*InCommandList*/ nullptr);

	MenuBuilder.BeginSection("WardrobeViewType", LOCTEXT("ViewTypeHeading", "View Type"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("GridViewLabel", "Grid"),
			LOCTEXT("GridViewTooltip", "Show items as a grid of thumbnail tiles."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::SetViewMode, ECharacterWardrobeItemViewMode::Grid),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SCharacterWardrobeToolWidget::IsViewMode, ECharacterWardrobeItemViewMode::Grid)),
			NAME_None,
			EUserInterfaceActionType::RadioButton);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("ColumnViewLabel", "Column"),
			LOCTEXT("ColumnViewTooltip", "Show items in a single column."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::SetViewMode, ECharacterWardrobeItemViewMode::Column),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SCharacterWardrobeToolWidget::IsViewMode, ECharacterWardrobeItemViewMode::Column)),
			NAME_None,
			EUserInterfaceActionType::RadioButton);
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("WardrobeThumbnail", LOCTEXT("ThumbnailsHeading", "Thumbnails"));
	{
		MenuBuilder.AddSubMenu(
			LOCTEXT("ThumbnailSizeSubMenu", "Thumbnail Size"),
			LOCTEXT("ThumbnailSizeSubMenuTooltip", "Choose the tile thumbnail size (Grid view)."),
			FNewMenuDelegate::CreateSP(this, &SCharacterWardrobeToolWidget::BuildThumbnailSizeMenu));
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("WardrobeFilters", LOCTEXT("FiltersHeading", "Filters"));
	{
		// One toggle per registered filter; adding a filter in BuildItemFilters shows up here automatically.
		for (const FCharacterWardrobeItemFilter& Filter : ItemFilters)
		{
			const FName FilterId = Filter.Id;
			MenuBuilder.AddMenuEntry(
				Filter.Label,
				Filter.Tooltip,
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::ToggleFilter, FilterId),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SCharacterWardrobeToolWidget::IsFilterActive, FilterId)),
				NAME_None,
				EUserInterfaceActionType::ToggleButton);
		}
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection(TEXT("WardrobeSections"), LOCTEXT("SectionsHeading", "Sections"));
	{
		MenuBuilder.AddSubMenu(
			LOCTEXT("SectionVisibilitySubMenu", "Sections"),
			LOCTEXT("SectionVisibilitySubMenuTooltip", "Choose which wardrobe slots are shown."),
			FNewMenuDelegate::CreateSP(this, &SCharacterWardrobeToolWidget::BuildSectionVisibilityMenu));
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SCharacterWardrobeToolWidget::SetViewMode(ECharacterWardrobeItemViewMode InViewMode)
{
	if (ItemViewMode == InViewMode)
	{
		return;
	}

	ItemViewMode = InViewMode;
	RequestRefresh();
}

bool SCharacterWardrobeToolWidget::IsViewMode(ECharacterWardrobeItemViewMode InViewMode) const
{
	return ItemViewMode == InViewMode;
}

void SCharacterWardrobeToolWidget::BuildThumbnailSizeMenu(FMenuBuilder& InMenuBuilder)
{
	// Radio list of sizes; only affects the Grid view (the Column view uses a fixed small thumbnail).
	for (const EThumbnailSize Size : UE::CharacterEditPipelineTools::Private::WardrobeThumbnailSizes)
	{
		InMenuBuilder.AddMenuEntry(
			UE::CharacterEditPipelineTools::Private::ThumbnailSizeLabel(Size),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::SetThumbnailSize, Size),
				FCanExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::IsViewMode, ECharacterWardrobeItemViewMode::Grid),
				FIsActionChecked::CreateSP(this, &SCharacterWardrobeToolWidget::IsThumbnailSize, Size)),
			NAME_None,
			EUserInterfaceActionType::RadioButton);
	}
}

void SCharacterWardrobeToolWidget::SetThumbnailSize(EThumbnailSize InThumbnailSize)
{
	if (ThumbnailSize == InThumbnailSize)
	{
		return;
	}

	ThumbnailSize = InThumbnailSize;
	RequestRefresh();
}

bool SCharacterWardrobeToolWidget::IsThumbnailSize(EThumbnailSize InThumbnailSize) const
{
	return ThumbnailSize == InThumbnailSize;
}

void SCharacterWardrobeToolWidget::BuildSectionVisibilityMenu(FMenuBuilder& InMenuBuilder)
{
	const UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool)
	{
		return;
	}

	// Show All restores every current section at once.
	InMenuBuilder.AddMenuEntry(
		LOCTEXT("ShowAllSectionsLabel", "Show All"),
		LOCTEXT("ShowAllSectionsTooltip", "Show every wardrobe slot."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::SetAllSectionsVisible, true)));

	InMenuBuilder.AddSeparator();

	// One toggle per visible slot, discovered live from the tool (the slot set is dynamic). Only the slot
	// names are needed here, so skip building sections (which would resolve the default-items catalog).
	for (const FName SlotName : Tool->GetVisibleSlots())
	{
		InMenuBuilder.AddMenuEntry(
			FText::FromName(SlotName),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SCharacterWardrobeToolWidget::ToggleSectionVisibility, SlotName),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SCharacterWardrobeToolWidget::IsSectionVisible, SlotName)),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);
	}
}

void SCharacterWardrobeToolWidget::ToggleSectionVisibility(FName InSlotName)
{
	const bool bVisible = IsSectionVisible(InSlotName);
	SectionVisibilityBySlot.Add(InSlotName, !bVisible);

	// Structural change (a section appears / disappears), so a full rebuild is required.
	RequestRefresh();
}

bool SCharacterWardrobeToolWidget::IsSectionVisible(FName InSlotName) const
{
	const bool* bVisible = SectionVisibilityBySlot.Find(InSlotName);
	return bVisible ? *bVisible : true;
}

void SCharacterWardrobeToolWidget::SetAllSectionsVisible(bool bInVisible)
{
	const UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool)
	{
		return;
	}

	// Only the slot set matters here, so skip building sections.
	for (const FName SlotName : Tool->GetVisibleSlots())
	{
		SectionVisibilityBySlot.Add(SlotName, bInVisible);
	}

	RequestRefresh();
}

void SCharacterWardrobeToolWidget::BuildItemFilters()
{
	ItemFilters.Reset();

	// Worn: show only items the character is currently wearing. Add more filters here - the cog menu and
	// RebuildSections pick them up automatically.
	ItemFilters.Add(FCharacterWardrobeItemFilter
					{
						.Id = TEXT("Worn"),
						.Label = LOCTEXT("WornFilterLabel", "Worn"),
						.Tooltip = LOCTEXT("WornFilterTooltip", "Show items currently worn by the character."),
						.Passes = [](const FCharacterWardrobeSectionItem& Item) { return Item.bWorn; },
					});

	ItemFilters.Add(FCharacterWardrobeItemFilter
					{
						.Id = TEXT("Prepared"),
						.Label = LOCTEXT("PreparedFilterLabel", "Prepared"),
						.Tooltip = LOCTEXT("PreparedFilterTooltip", "Show items prepared for the character but not currently worn."),
						.Passes = [](const FCharacterWardrobeSectionItem& Item) { return Item.bPrepared && !Item.bWorn; },
					});

	ItemFilters.Add(FCharacterWardrobeItemFilter
					{
						.Id = TEXT("Invalid"),
						.Label = LOCTEXT("InvalidFilterLabel", "Invalid"),
						.Tooltip = LOCTEXT("InvalidFilterTooltip", "Show invalid items"),
						.Passes = [](const FCharacterWardrobeSectionItem& Item) { return Item.bInvalid; },
					});
}

void SCharacterWardrobeToolWidget::ToggleFilter(FName InFilterId)
{
	FCharacterWardrobeItemFilter* Filter = Algo::FindBy(ItemFilters, InFilterId, &FCharacterWardrobeItemFilter::Id);

	if (!Filter)
	{
		return;
	}

	Filter->bActive = !Filter->bActive;
	RequestRefresh();
}

bool SCharacterWardrobeToolWidget::IsFilterActive(FName InFilterId) const
{
	const FCharacterWardrobeItemFilter* Filter = Algo::FindBy(ItemFilters, InFilterId, &FCharacterWardrobeItemFilter::Id);
	return Filter && Filter->bActive;
}

bool SCharacterWardrobeToolWidget::PassesActiveFilters(const FCharacterWardrobeSectionItem& InItem) const
{
	for (const FCharacterWardrobeItemFilter& Filter : ItemFilters)
	{
		if (Filter.bActive && Filter.Passes && !Filter.Passes(InItem))
		{
			return false;
		}
	}

	return true;
}

TSharedRef<SWidget> SCharacterWardrobeToolWidget::BuildAddAssetMenu(FName InSlotName)
{
	FAssetPickerConfig PickerConfig;
	// Only offer Wardrobe Items for now.
	PickerConfig.Filter.ClassPaths.Add(UMetaHumanWardrobeItem::StaticClass()->GetClassPathName());
	PickerConfig.Filter.bRecursiveClasses = true;
	PickerConfig.SelectionMode = ESelectionMode::Single;
	PickerConfig.InitialAssetViewType = EAssetViewType::Tile;
	PickerConfig.bAllowNullSelection = false;
	PickerConfig.bAllowDragging = false;
	PickerConfig.bCanShowClasses = false;
	PickerConfig.bCanShowFolders = true;
	PickerConfig.bCanShowDevelopersFolder = true;
	PickerConfig.bForceShowEngineContent = false;	
	PickerConfig.OnShouldFilterAsset = FOnShouldFilterAsset::CreateSP(this, &SCharacterWardrobeToolWidget::ShouldFilterAssetForSlot, InSlotName);
	PickerConfig.OnAssetSelected = FOnAssetSelected::CreateSP(this, &SCharacterWardrobeToolWidget::OnAddAssetSelected, InSlotName);

	return SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Menu.Background"))
		.Padding(2.0f)
		[
			SNew(SBox)
			.WidthOverride(UE::CharacterEditPipelineTools::Private::WardrobeAddPickerWidth)
			.HeightOverride(UE::CharacterEditPipelineTools::Private::WardrobeAddPickerHeight)
			[
				IContentBrowserSingleton::Get().CreateAssetPicker(PickerConfig)
			]
		];
}

bool SCharacterWardrobeToolWidget::ShouldFilterAssetForSlot(const FAssetData& InAssetData, FName InSlotName) const
{
	const UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool)
	{
		return true;
	}

	// Only Wardrobe Items are offered for now (the picker Filter already restricts to this class; this guards
	// against anything slipping through).
	const UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(InAssetData.GetAsset());
	if (!WardrobeItem)
	{
		return true;
	}

	// Hide items already added to this slot so the picker only offers items not yet in the section.
	if (Tool->ContainsWardrobeItem(InSlotName, WardrobeItem))
	{
		return true;
	}

	// Keep only items whose principal asset's class is compatible with this slot. Resolve the class from the
	// asset registry so we don't load the (potentially heavy) principal asset just to filter.
	const FSoftObjectPath PrincipalPath = WardrobeItem->PrincipalAsset.ToSoftObjectPath();
	if (PrincipalPath.IsNull())
	{
		return true;
	}

	const FAssetData PrincipalAssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(PrincipalPath);
	const UClass* PrincipalClass = PrincipalAssetData.GetClass();
	return !Tool->IsPrincipalAssetCompatibleWithSlot(InSlotName, PrincipalClass);
}

void SCharacterWardrobeToolWidget::OnAddAssetSelected(const FAssetData& InAssetData, FName InSlotName)
{
	// Close the picker popup regardless of the outcome.
	FSlateApplication::Get().DismissAllMenus();

	// Transacted by the callers rather than by AddWardrobeAssetToSlot itself, so that dropping several assets at
	// once undoes as the one action the user performed.
	const FScopedTransaction Transaction(LOCTEXT("AddWardrobeItem", "Add Wardrobe Item"));

	AddWardrobeAssetToSlot(InAssetData, InSlotName);
}

bool SCharacterWardrobeToolWidget::AddWardrobeAssetToSlot(const FAssetData& InAssetData, FName InSlotName)
{
	// Only Wardrobe Items are offered for now, so add the asset as a Wardrobe Item (not a raw principal
	// asset).
	UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(InAssetData.GetAsset());
	if (!WardrobeItem)
	{
		return false;
	}

	FMetaHumanPaletteItemKey NewKey;
	return AddWardrobeItemToSlot(WardrobeItem, InSlotName, NewKey);
}

bool SCharacterWardrobeToolWidget::AddWardrobeItemToSlot(UMetaHumanWardrobeItem* InWardrobeItem, FName InSlotName, FMetaHumanPaletteItemKey& OutKey)
{
	OutKey.Reset();

	UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool || !InWardrobeItem)
	{
		return false;
	}

	FText FailureReason;
	if (OnPrepareWardrobeItem.IsBound() && !OnPrepareWardrobeItem.Execute(InSlotName, InWardrobeItem, FailureReason))
	{
		FMessageLog CharacterCreationLog(UE::CharacterEditTools::CharacterCreationMessageLogName);
		CharacterCreationLog.Warning(FailureReason);
		CharacterCreationLog.Notify(LOCTEXT("AddWardrobeItemFailed", "Couldn't add Wardrobe Item"));
		return false;
	}

	// AddWardrobeItem commits and broadcasts OnChanged, which requests a refresh of this view.
	if (!Tool->AddWardrobeItem(InSlotName, InWardrobeItem, OutKey))
	{
		// The specific reason is only logged by the palette, so link straight to it.
		FMessageLog CharacterCreationLog(UE::CharacterEditTools::CharacterCreationMessageLogName);
		CharacterCreationLog.Warning(FText::Format(
			LOCTEXT("WardrobeItemAddFailed", "Couldn't add Wardrobe Item '{0}' to slot '{1}'. The item may have no principal asset, belong to another Collection, or not be supported by this slot. See the Output Log for the exact reason."),
			FText::FromString(InWardrobeItem->GetName()),
			FText::FromName(InSlotName)))
			->AddToken(FActionToken::Create(
				LOCTEXT("OpenOutputLog", "Open Output Log"),
				LOCTEXT("OpenOutputLogTooltip", "Opens the Output Log, which has the exact reason the item couldn't be added."),
				FOnActionTokenExecuted::CreateLambda([]()
				{
					if (FOutputLogModule* OutputLogModule = FOutputLogModule::TryGet())
					{
						OutputLogModule->FocusOutputLogAndScrollToEnd();
					}
				})));
		CharacterCreationLog.Notify(LOCTEXT("AddWardrobeItemFailed", "Couldn't add Wardrobe Item"));
		return false;
	}

	return true;
}

bool SCharacterWardrobeToolWidget::AreAssetsAcceptableForSlot(FName InSlotName, TArrayView<FAssetData> InAssets) const
{
	// Accept the drop if at least one dragged asset would be added; the drop handler skips the rest.
	return Algo::AnyOf(InAssets, [this, InSlotName](const FAssetData& AssetData)
		{
			return !ShouldFilterAssetForSlot(AssetData, InSlotName);
		});
}

void SCharacterWardrobeToolWidget::OnAssetsDroppedOnSlot(FName InSlotName, TArrayView<FAssetData> InAssets)
{
	const FScopedTransaction Transaction(LOCTEXT("AddWardrobeItems", "Add Wardrobe Items"));

	// Add every dragged asset that passes the slot's filter (compatible type and not already present).
	for (const FAssetData& AssetData : InAssets)
	{
		if (!ShouldFilterAssetForSlot(AssetData, InSlotName))
		{
			AddWardrobeAssetToSlot(AssetData, InSlotName);
		}
	}
}

bool SCharacterWardrobeToolWidget::CanMoveItemsToSlot(FName InSlotName, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems) const
{
	const UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool)
	{
		return false;
	}

	// Accept the drop if at least one dragged item would move; the drop handler skips the rest.
	return Algo::AnyOf(InItems, [Tool, InSlotName](const TSharedPtr<FCharacterWardrobeSectionItem>& Item)
		{
			return Item.IsValid() && Tool->CanMoveItemToSlot(Item->PaletteItem.GetItemKey(), InSlotName);
		});
}

void SCharacterWardrobeToolWidget::OnItemsMovedToSlot(FName InSlotName, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems)
{
	UCharacterWardrobeTool* Tool = WardrobeToolWeak.Get();
	if (!Tool)
	{
		return;
	}

	TArray<FMetaHumanPaletteItemKey> Keys;
	Keys.Reserve(InItems.Num());
	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		if (Item.IsValid())
		{
			Keys.Add(Item->PaletteItem.GetItemKey());
		}
	}

	// Moving the whole selection is one user action, so it is one transaction and one commit.
	const FScopedTransaction Transaction(LOCTEXT("MoveWardrobeItems", "Move Wardrobe Items"));
	Tool->MoveItemsToSlot(Keys, InSlotName);
}

#undef LOCTEXT_NAMESPACE
