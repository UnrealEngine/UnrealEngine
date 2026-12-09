// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Wardrobe/Widgets/SCharacterWardrobeSection.h"

// Core
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"

// CoreUObject
#include "UObject/StrongObjectPtr.h"

// Engine
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Interfaces/Interface_AsyncCompilation.h"

// AssetRegistry
#include "AssetRegistry/AssetData.h"

// UnrealEd
#include "AssetThumbnail.h"

// EditorWidgets
#include "SAssetDropTarget.h"
#include "SDropTarget.h"

// SlateCore
#include "Layout/Margin.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Styling/AppStyle.h"
#include "Styling/StarshipCoreStyle.h"

// Slate
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STileView.h"

// CharacterEditToolsEditor
#include "Style/CharacterEditToolsEditorStyle.h"

// MetaHumanCharacterPalette
#include "MetaHumanWardrobeItem.h"

#include "Wardrobe/CharacterWardrobeTool.h"

#define LOCTEXT_NAMESPACE "SCharacterWardrobeSection"

FText FCharacterWardrobeSectionItem::GetDisplayName() const
{
	// Use the Wardrobe Item asset's own name; the palette's generated name is derived from the principal asset.
	if (const UMetaHumanWardrobeItem* WardrobeItem = PaletteItem.WardrobeItem.Get())
	{
		return FText::FromString(WardrobeItem->GetName());
	}

	return PaletteItem.GetOrGenerateDisplayName();
}

TSharedRef<FCharacterWardrobeItemDragDropOp> FCharacterWardrobeItemDragDropOp::New(FName InSourceSlotName, TWeakObjectPtr<const UObject> InSourceScope, const TArray<TSharedPtr<FCharacterWardrobeSectionItem>>& InItems)
{
	TSharedRef<FCharacterWardrobeItemDragDropOp> Operation = MakeShared<FCharacterWardrobeItemDragDropOp>();
	Operation->SourceSlotName = InSourceSlotName;
	Operation->SourceScope = InSourceScope;
	Operation->Items = InItems;
	Operation->CurrentHoverText = InItems.Num() == 1
		? InItems[0]->GetDisplayName()
		: FText::Format(LOCTEXT("DragMultipleItemsFormat", "{0} items"), FText::AsNumber(InItems.Num()));
	Operation->SetupDefaults();
	Operation->Construct();
	return Operation;
}

namespace UE::CharacterEditPipelineTools::Private
{
	/**
	 * Header bar for a wardrobe section. Mirrors the details-panel category row behaviour:
	 * hovering shows a highlight and a single left click (on release) toggles expansion.
	 */
	class SWardrobeSectionHeader : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SWardrobeSectionHeader) {}
			/** The content row (label + add button) placed to the right of the arrow. */
			SLATE_ARGUMENT(TSharedPtr<SWidget>, HeaderContent)
			/** Fired when the user left-clicks the header. */
			SLATE_EVENT(FSimpleDelegate, OnClicked)
			/** Live expanded state, drives the arrow direction. */
			SLATE_ATTRIBUTE(bool, IsExpanded)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			OnClickedDelegate = InArgs._OnClicked;

			ChildSlot
			[
				SNew(SBorder)
				// A white brush so the hover color comes entirely from the tint. A transparent brush would
				// swallow the tint (tint is multiplied with the brush color), never showing the highlight.
				.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(TAttribute<FSlateColor>::CreateSP(this, &SWardrobeSectionHeader::GetHeaderBackgroundColor))
				.Padding(0.0f)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 2.0f, 0.0f)
					[
						SNew(SImage)
						.Image(TAttribute<const FSlateBrush*>::Create(
							TAttribute<const FSlateBrush*>::FGetter::CreateLambda([IsExpanded = InArgs._IsExpanded]()
							{
								return IsExpanded.Get()
									? FAppStyle::Get().GetBrush(TEXT("TreeArrow_Expanded"))
									: FAppStyle::Get().GetBrush(TEXT("TreeArrow_Collapsed"));
							})))
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						InArgs._HeaderContent.ToSharedRef()
					]
				]
			];
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				// Capture the mouse so the matching button-up is delivered here; the toggle fires on release.
				return FReply::Handled().CaptureMouse(AsShared());
			}
			return FReply::Unhandled();
		}

		virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override
		{
			// A rapid second press arrives as a double-click instead of a button-down, and SWidget's default
			// implementation does not forward it. Treat it as another press so every click toggles.
			return OnMouseButtonDown(InMyGeometry, InMouseEvent);
		}

		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture())
			{
				// Only toggle if the release is still over the header, so dragging off cancels the click.
				if (MyGeometry.IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
				{
					OnClickedDelegate.ExecuteIfBound();
				}
				return FReply::Handled().ReleaseMouseCapture();
			}
			return FReply::Unhandled();
		}

	private:
		FSlateColor GetHeaderBackgroundColor() const
		{
			return IsHovered()
				? FAppStyle::GetSlateColor(TEXT("Colors.Header"))
				: FSlateColor(FLinearColor::Transparent);
		}

		FSimpleDelegate OnClickedDelegate;
	};

	/** Keeps a realized tile's principal asset resident while its Wardrobe Item thumbnail is rendered. */
	class SWardrobeItemThumbnail : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SWardrobeItemThumbnail)
			: _WardrobeItem(nullptr)
			, _ThumbnailSize(64)
			{
			}
			SLATE_ARGUMENT(UMetaHumanWardrobeItem*, WardrobeItem)
			SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)
			SLATE_ARGUMENT(int32, ThumbnailSize)
		SLATE_END_ARGS()

		virtual ~SWardrobeItemThumbnail() override
		{
			if (PrincipalAssetLoadHandle.IsValid())
			{
				PrincipalAssetLoadHandle->CancelHandle();
			}
			if (ThumbnailPool.IsValid())
			{
				ThumbnailPool->OnThumbnailRendered().Remove(ThumbnailRenderedHandle);
			}
		}

		void Construct(const FArguments& InArgs)
		{
			WardrobeItem.Reset(InArgs._WardrobeItem);
			ThumbnailPool = InArgs._ThumbnailPool;
			Thumbnail = MakeShared<FAssetThumbnail>(FAssetData(WardrobeItem.Get()), InArgs._ThumbnailSize, InArgs._ThumbnailSize, ThumbnailPool);

			ChildSlot
			[
				SNew(SBox)
				.WidthOverride(static_cast<float>(InArgs._ThumbnailSize))
				.HeightOverride(static_cast<float>(InArgs._ThumbnailSize))
				[
					Thumbnail->MakeThumbnailWidget()
				]
			];

			if (WardrobeItem.IsValid() && !WardrobeItem->PrincipalAsset.IsNull() && ThumbnailPool.IsValid())
			{
				ThumbnailRenderedHandle = ThumbnailPool->OnThumbnailRendered().AddSP(this, &SWardrobeItemThumbnail::OnThumbnailRendered);

				// Retain the handle even for already-loaded assets so GC cannot invalidate a queued render.
				PrincipalAssetLoadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
					WardrobeItem->PrincipalAsset.ToSoftObjectPath(),
					FStreamableDelegate::CreateSP(this, &SWardrobeItemThumbnail::OnPrincipalAssetLoaded));
			}
		}

	private:
		void OnPrincipalAssetLoaded()
		{
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SWardrobeItemThumbnail::RefreshThumbnailWhenReady));
		}

		EActiveTimerReturnType RefreshThumbnailWhenReady(double InCurrentTime, float InDeltaTime)
		{
			UObject* PrincipalAsset = PrincipalAssetLoadHandle.IsValid() ? PrincipalAssetLoadHandle->GetLoadedAsset() : nullptr;
			if (!PrincipalAsset)
			{
				return EActiveTimerReturnType::Stop;
			}

			// Loading can finish before a skeletal mesh's render data is compiled. The Wardrobe Item itself
			// does not expose that compilation state to the thumbnail pool, so wait here without blocking.
			if (const IInterface_AsyncCompilation* CompilingAsset = Cast<IInterface_AsyncCompilation>(PrincipalAsset))
			{
				if (CompilingAsset->IsCompiling())
				{
					return EActiveTimerReturnType::Continue;
				}
			}

			// The first pool update may use a saved image instead of rendering. Queue one more update
			// after it succeeds so an early load completion cannot leave that saved image in place.
			bRefreshAfterInitialRender = !bHasRenderedThumbnail;
			if (!bRefreshAfterInitialRender)
			{
				ThumbnailPool->OnThumbnailRendered().Remove(ThumbnailRenderedHandle);
				ThumbnailRenderedHandle.Reset();
			}
			Thumbnail->RefreshThumbnail();
			return EActiveTimerReturnType::Stop;
		}

		void OnThumbnailRendered(const FAssetData& InAssetData)
		{
			if (InAssetData == Thumbnail->GetAssetData())
			{
				bHasRenderedThumbnail = true;
				if (bRefreshAfterInitialRender)
				{
					bRefreshAfterInitialRender = false;
					ThumbnailPool->OnThumbnailRendered().Remove(ThumbnailRenderedHandle);
					ThumbnailRenderedHandle.Reset();
					Thumbnail->RefreshThumbnail();
				}
			}
		}

		TStrongObjectPtr<UMetaHumanWardrobeItem> WardrobeItem;
		TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
		TSharedPtr<FAssetThumbnail> Thumbnail;
		// An active streamable handle pins the loaded principal asset for the lifetime of this tile.
		TSharedPtr<FStreamableHandle> PrincipalAssetLoadHandle;
		FDelegateHandle ThumbnailRenderedHandle;
		bool bHasRenderedThumbnail = false;
		bool bRefreshAfterInitialRender = false;
	};

	/** Column identifiers for the Column (table) view. */
	static const FName WardrobeColumnName(TEXT("Name"));
	static const FName WardrobeColumnPrepared(TEXT("Prepared"));
	static const FName WardrobeColumnWorn(TEXT("Worn"));
	static const FName WardrobeColumnInvalid(TEXT("Invalid"));

	/** Fixed width, in pixels, of each single-letter state column (P / W / V). */
	static constexpr float WardrobeStateColumnWidth = 28.0f;

	/** Thumbnail edge size for the Column (table) view rows, in pixels. */
	static constexpr int32 WardrobeColumnThumbnailSize = 24;

	/** Height of a Grid tile's name area, in pixels (matches the content browser tile name area). */
	static constexpr int32 WardrobeTileTextHeight = 34;

	/** Builds the sized thumbnail widget for an item, showing the Wardrobe Item asset (not its principal). */
	static TSharedRef<SWidget> MakeItemThumbnailWidget(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem, const TSharedPtr<FAssetThumbnailPool>& InPool, int32 InSize)
	{
		return SNew(SWardrobeItemThumbnail)
			.WardrobeItem(InItem->PaletteItem.WardrobeItem.Get())
			.ThumbnailPool(InPool)
			.ThumbnailSize(InSize);
	}

	/**
	 * Builds a single wardrobe state badge: the state icon inside the shared dark rounded box, shown only while
	 * its live predicate is true. Used identically for a tile overlay badge and a Column-view cell so the two
	 * views stay visually consistent.
	 */
	static TSharedRef<SWidget> MakeStateBadge(const FSlateBrush* InIcon, const FSlateColor& InIconTint, const FText& InTooltip, const TAttribute<EVisibility>& InVisibility)
	{
		const float StateOverlayIconSize = FCharacterEditToolsEditorStyle::Get().GetFloat("CharacterEditTools.Wardrobe.StateOverlayIconSize");

		return SNew(SBorder)
			.BorderImage(FCharacterEditToolsEditorStyle::Get().GetBrush("CharacterEditTools.Wardrobe.StateOverlay"))
			.BorderBackgroundColor(FCharacterEditToolsEditorStyle::Get().GetColor("CharacterEditTools.Wardrobe.StateOverlayBackground"))
			.Padding(4.0f)
			.Visibility(InVisibility)
			[
				SNew(SBox)
				.WidthOverride(StateOverlayIconSize)
				.HeightOverride(StateOverlayIconSize)
				[
					SNew(SImage)
					.Image(InIcon)
					.ColorAndOpacity(InIconTint)
					.ToolTipText(InTooltip)
				]
			];
	}

	/** Live "worn" visibility: reflects the tool's current worn state so a toggle repaints without a rebuild. */
	static TAttribute<EVisibility> MakeWornBadgeVisibility(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem, const FCharacterWardrobeIsItemWorn& InIsWorn)
	{
		return TAttribute<EVisibility>::CreateLambda([InItem, InIsWorn]()
		{
			const bool bWorn = InIsWorn.IsBound() ? InIsWorn.Execute(*InItem) : InItem->bWorn;
			return bWorn ? EVisibility::Visible : EVisibility::Collapsed;
		});
	}

	/** Live "prepared" visibility: shown when the item is in the Collection, regardless of worn state. */
	static TAttribute<EVisibility> MakePreparedBadgeVisibility(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem)
	{
		return TAttribute<EVisibility>::CreateLambda([InItem]()
		{
			return InItem->bPrepared ? EVisibility::Visible : EVisibility::Collapsed;
		});
	}

	/** Live "invalid" visibility, read from the item each paint. */
	static TAttribute<EVisibility> MakeInvalidBadgeVisibility(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem)
	{
		return TAttribute<EVisibility>::CreateLambda([InItem]()
		{
			return InItem->bInvalid ? EVisibility::Visible : EVisibility::Collapsed;
		});
	}

	/** The "Worn" badge, live-bound to the tool's worn state. */
	static TSharedRef<SWidget> MakeWornBadge(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem, const FCharacterWardrobeIsItemWorn& InIsWorn)
	{
		return MakeStateBadge(
			FCharacterEditToolsEditorStyle::Get().GetBrush("CharacterEditTools.Wardrobe.WornState"),
			FLinearColor::White,
			LOCTEXT("WornBadgeTooltip", "Worn by the character."),
			MakeWornBadgeVisibility(InItem, InIsWorn));
	}

	/** The "Prepared" badge, live-bound to the item's prepared state. */
	static TSharedRef<SWidget> MakePreparedBadge(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem)
	{
		return MakeStateBadge(
			FCharacterEditToolsEditorStyle::Get().GetBrush("CharacterEditTools.Wardrobe.PreparedState"),
			FCharacterEditToolsEditorStyle::Get().GetColor("CharacterEditTools.Wardrobe.PreparedTint"),
			LOCTEXT("PreparedBadgeTooltip", "Prepared for the character."),
			MakePreparedBadgeVisibility(InItem));
	}

	/** The "Invalid" badge (engine warning icon), live-bound to the item's invalid state. */
	static TSharedRef<SWidget> MakeInvalidBadge(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem)
	{
		return MakeStateBadge(
			FStarshipCoreStyle::GetCoreStyle().GetBrush("Icons.WarningWithColor.Thumbnail"),
			FLinearColor::White,
			LOCTEXT("InvalidBadgeTooltip", "This item is not compatible with the slot."),
			MakeInvalidBadgeVisibility(InItem));
	}

	/**
	 * Wraps a state badge in a fixed-width, centered box for a Column-view cell. SMultiColumnTableRow sizes each
	 * cell to its content, so a collapsed (inactive) badge would otherwise report zero width and let the FillWidth
	 * Name column absorb the freed space, drifting the remaining badge out from under its header. Pinning the cell
	 * to the column width keeps every cell aligned with its header regardless of which badges are visible.
	 */
	static TSharedRef<SWidget> MakeStateColumnCell(const TSharedRef<SWidget>& InBadge)
	{
		return SNew(SBox)
			.WidthOverride(WardrobeStateColumnWidth)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				InBadge
			];
	}

	/**
	 * Builds a Grid tile thumbnail with a state overlay: the item thumbnail plus a bottom-left row of Prepared /
	 * Worn / Invalid badges (each an icon in a dark rounded box) whose visibility binds to its live predicate, so
	 * toggling a state repaints the tile instead of rebuilding it. Mirrors the reference editor's asset-tile state
	 * overlay.
	 */
	static TSharedRef<SWidget> MakeItemThumbnailWithStateOverlay(const TSharedPtr<FCharacterWardrobeSectionItem>& InItem, const TSharedPtr<FAssetThumbnailPool>& InPool, int32 InSize, const FCharacterWardrobeIsItemWorn& InIsWorn)
	{
		return SNew(SOverlay)

			// The item thumbnail.
			+ SOverlay::Slot()
			[
				MakeItemThumbnailWidget(InItem, InPool, InSize)
			]

			// State overlay badges, anchored bottom-left over the thumbnail. Each badge is an icon inside a dark
			// rounded box, live-bound to its state so a change repaints instead of rebuilding.
			+ SOverlay::Slot()
			.VAlign(VAlign_Bottom)
			.HAlign(HAlign_Left)
			.Padding(4.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakePreparedBadge(InItem)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				[
					MakeWornBadge(InItem, InIsWorn)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				[
					MakeInvalidBadge(InItem)
				]
			];
	}

}

namespace UE::CharacterEditPipelineTools::Private
{
	/**
	 * A single item row in the Column (table) view: a Name column (thumbnail + name) and three single-letter
	 * state columns (Prepared, Worn, Invalid). Uses the owning list view for double-click and context-menu
	 * handling, so it stays purely presentational.
	 */
	class SCharacterWardrobeItemRow : public SMultiColumnTableRow<TSharedPtr<FCharacterWardrobeSectionItem>>
	{
	public:
		SLATE_BEGIN_ARGS(SCharacterWardrobeItemRow) {}
			SLATE_ARGUMENT(TSharedPtr<FCharacterWardrobeSectionItem>, Item)
			SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)
			SLATE_EVENT(FCharacterWardrobeIsItemWorn, IsItemWorn)
			SLATE_EVENT(FOnDragDetected, OnDragDetected)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
		{
			Item = InArgs._Item;
			ThumbnailPool = InArgs._ThumbnailPool;
			IsItemWornDelegate = InArgs._IsItemWorn;
			SMultiColumnTableRow<TSharedPtr<FCharacterWardrobeSectionItem>>::Construct(FSuperRowType::FArguments().OnDragDetected(InArgs._OnDragDetected), InOwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override
		{
			if (!Item.IsValid())
			{
				return SNullWidget::NullWidget;
			}

			if (InColumnName == WardrobeColumnName)
			{
				const TSharedPtr<FCharacterWardrobeSectionItem> ItemPtr = Item;
				const FCharacterWardrobeIsItemWorn IsWorn = IsItemWornDelegate;
				const TAttribute<FSlateColor> NameColor = TAttribute<FSlateColor>::CreateLambda([ItemPtr, IsWorn]()
				{
					const bool bWorn = IsWorn.IsBound() ? IsWorn.Execute(*ItemPtr) : ItemPtr->bWorn;
					return bWorn ? FSlateColor(FCharacterEditToolsEditorStyle::Get().GetColor("CharacterEditTools.Wardrobe.WornTint")) : FSlateColor::UseForeground();
				});

				return SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(2.0f)
					[
						MakeItemThumbnailWidget(Item, ThumbnailPool, WardrobeColumnThumbnailSize)
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(Item->GetDisplayName())
						.ColorAndOpacity(NameColor)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					];
			}

			if (InColumnName == WardrobeColumnPrepared)
			{
				return MakeStateColumnCell(MakePreparedBadge(Item));
			}

			if (InColumnName == WardrobeColumnWorn)
			{
				return MakeStateColumnCell(MakeWornBadge(Item, IsItemWornDelegate));
			}

			if (InColumnName == WardrobeColumnInvalid)
			{
				return MakeStateColumnCell(MakeInvalidBadge(Item));
			}

			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<FCharacterWardrobeSectionItem> Item;
		TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
		FCharacterWardrobeIsItemWorn IsItemWornDelegate;
	};
}

void SCharacterWardrobeSection::Construct(const FArguments& InArgs, const FCharacterWardrobeSection& InSection)
{
	SlotName = InSection.SlotName;
	SlotDisplayName = InSection.DisplayName;
	MoveScope = InArgs._MoveScope;
	bSlotAllowsMultipleSelection = InSection.bAllowsMultipleSelection;
	ThumbnailPool = InArgs._ThumbnailPool;
	TileThumbnailSize = FMath::Max(InArgs._ThumbnailSize, 16);
	OnItemActivatedDelegate = InArgs._OnItemActivated;
	OnRemoveItemsDelegate = InArgs._OnRemoveItems;
	OnToggleWornDelegate = InArgs._OnToggleWorn;
	OnTogglePreparedDelegate = InArgs._OnTogglePrepared;
	OnValidateDelegate = InArgs._OnValidate;
	OnOpenAssetDelegate = InArgs._OnOpenAsset;
	OnExpansionChangedDelegate = InArgs._OnExpansionChanged;
	IsItemWornDelegate = InArgs._IsItemWorn;
	OnAreAssetsAcceptableDelegate = InArgs._OnAreAssetsAcceptable;
	OnAssetsDroppedDelegate = InArgs._OnAssetsDropped;
	OnCanMoveItemsDelegate = InArgs._OnCanMoveItems;
	OnItemsMovedDelegate = InArgs._OnItemsMoved;

	Items.Reserve(InSection.Items.Num());
	for (const FCharacterWardrobeSectionItem& Item : InSection.Items)
	{
		Items.Add(MakeShared<FCharacterWardrobeSectionItem>(Item));
	}

	// Header shows the slot's display name and its item count, e.g. "Hat (3)". While a search / filter is
	// narrowing the items, show the matching count over the unfiltered total instead, e.g. "Hat (2/10)".
	const FText HeaderText = InArgs._bFilterActive
		? FText::Format(LOCTEXT("SectionHeaderFilteredFormat", "{0} ({1}/{2})"), InSection.DisplayName, FText::AsNumber(Items.Num()), FText::AsNumber(InArgs._TotalItemCount))
		: FText::Format(LOCTEXT("SectionHeaderFormat", "{0} ({1})"), InSection.DisplayName, FText::AsNumber(Items.Num()));

	// The body is the items view (grid or table), or a muted empty-state line when the slot has no items yet.
	TSharedRef<SWidget> BodyContent = SNullWidget::NullWidget;
	if (Items.IsEmpty())
	{
		BodyContent = SNew(STextBlock)
			.Text(LOCTEXT("EmptySection", "No items."))
			.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground());
	}
	else if (InArgs._ViewMode == ECharacterWardrobeItemViewMode::Column)
	{
		const TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)

			+ SHeaderRow::Column(UE::CharacterEditPipelineTools::Private::WardrobeColumnName)
			.DefaultLabel(LOCTEXT("NameColumnLabel", "Name"))
			.FillWidth(1.0f)

			+ SHeaderRow::Column(UE::CharacterEditPipelineTools::Private::WardrobeColumnPrepared)
			.DefaultLabel(LOCTEXT("PreparedColumnLabel", "P"))
			.DefaultTooltip(LOCTEXT("PreparedColumnTooltip", "Prepared for the character."))
			.FixedWidth(UE::CharacterEditPipelineTools::Private::WardrobeStateColumnWidth)
			.HAlignHeader(HAlign_Center)
			.HAlignCell(HAlign_Center)

			+ SHeaderRow::Column(UE::CharacterEditPipelineTools::Private::WardrobeColumnWorn)
			.DefaultLabel(LOCTEXT("WornColumnLabel", "W"))
			.DefaultTooltip(LOCTEXT("WornColumnTooltip", "Worn by the character."))
			.FixedWidth(UE::CharacterEditPipelineTools::Private::WardrobeStateColumnWidth)
			.HAlignHeader(HAlign_Center)
			.HAlignCell(HAlign_Center)

			+ SHeaderRow::Column(UE::CharacterEditPipelineTools::Private::WardrobeColumnInvalid)
			.DefaultLabel(LOCTEXT("InvalidColumnLabel", "V"))
			.DefaultTooltip(LOCTEXT("InvalidColumnTooltip", "This item is not compatible with the slot."))
			.FixedWidth(UE::CharacterEditPipelineTools::Private::WardrobeStateColumnWidth)
			.HAlignHeader(HAlign_Center)
			.HAlignCell(HAlign_Center);

		BodyContent = SAssignNew(ItemsView, SListView<TSharedPtr<FCharacterWardrobeSectionItem>>)
			.ListItemsSource(&Items)
			.OnGenerateRow(this, &SCharacterWardrobeSection::OnGenerateTableRow)
			.OnMouseButtonDoubleClick(this, &SCharacterWardrobeSection::HandleItemDoubleClicked)
			.OnContextMenuOpening(this, &SCharacterWardrobeSection::BuildItemContextMenu)
			// Multi-select (Ctrl / Shift click) so a context-menu action can run on several items at once.
			.SelectionMode(ESelectionMode::Multi)
			.HeaderRow(HeaderRow);
	}
	else
	{
		BodyContent = SAssignNew(ItemsView, STileView<TSharedPtr<FCharacterWardrobeSectionItem>>)
			.ListItemsSource(&Items)
			.OnGenerateTile(this, &SCharacterWardrobeSection::OnGenerateItemTile)
			.OnMouseButtonDoubleClick(this, &SCharacterWardrobeSection::HandleItemDoubleClicked)
			.OnContextMenuOpening(this, &SCharacterWardrobeSection::BuildItemContextMenu)
			// Cell must fully contain the tile content (thumbnail + name area + the border/row padding),
			// otherwise the tile view leaves an uneven vertical gap between rows.
			.ItemWidth(static_cast<float>(TileThumbnailSize + 8))
			.ItemHeight(static_cast<float>(TileThumbnailSize + UE::CharacterEditPipelineTools::Private::WardrobeTileTextHeight + 8))
			// Multi-select (Ctrl / Shift click) so a context-menu action can run on several items at once.
			.SelectionMode(ESelectionMode::Multi);
	}

	bExpanded = InArgs._bInitiallyExpanded;

	// Header content: label + item count + add button. SWardrobeSectionHeader wraps this with
	// the expansion arrow and the hover-sensitive background.
	const TSharedRef<SWidget> HeaderRowContent = SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(HeaderText)
			.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.BoldFont"))
		]

		// "+" opens the owner-provided add menu (an asset picker filtered to this slot).
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.HasDownArrow(false)
			.OnGetMenuContent(InArgs._OnGetAddMenuContent)
			.ToolTipText(LOCTEXT("AddItemTooltip", "Add an item to this slot."))
			.ButtonContent()
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];

	// The whole section is a drop target: dragging Wardrobe Item assets onto it adds them to this slot
	// (subject to the owner's acceptance check), mirroring the "+" add menu.
	ChildSlot
	[
		SNew(SDropTarget)
		// The drag's acceptance is cached per drag: it asks the owner, which resolves asset classes.
		.bUseAllowDropCache(true)
		.OnAllowDrop(SDropTarget::FVerifyDrag::CreateSP(this, &SCharacterWardrobeSection::IsMoveDragAcceptable))
		.OnIsRecognized(SDropTarget::FVerifyDrag::CreateSP(this, &SCharacterWardrobeSection::IsMoveDragRecognized))
		.OnDragEnter(SDropTarget::FOnDragAction::CreateSP(this, &SCharacterWardrobeSection::HandleMoveDragEnter))
		.OnDragLeave(SDropTarget::FOnDragAction::CreateSP(this, &SCharacterWardrobeSection::HandleMoveDragLeave))
		.OnDropped(this, &SCharacterWardrobeSection::HandleMoveDropped)
		[
			SNew(SAssetDropTarget)
			.bSupportsMultiDrop(true)
			.OnAreAssetsAcceptableForDrop(this, &SCharacterWardrobeSection::HandleAreAssetsAcceptable)
			.OnAssetsDropped(this, &SCharacterWardrobeSection::HandleAssetsDropped)
			[
				SNew(SVerticalBox)

				// Header: hover-highlight + click-to-toggle, arrow driven by bExpanded.
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(UE::CharacterEditPipelineTools::Private::SWardrobeSectionHeader)
					.HeaderContent(HeaderRowContent)
					.OnClicked(this, &SCharacterWardrobeSection::HandleExpansionToggled)
					.IsExpanded(TAttribute<bool>::CreateSP(this, &SCharacterWardrobeSection::IsExpanded))
				]

				// Body: items view (or empty-state label), shown only while expanded.
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(BodyBox, SBox)
					.Visibility(bExpanded ? EVisibility::Visible : EVisibility::Collapsed)
					// Cap the body height so a section with many items scrolls (via the items view's own scrollbar)
					// instead of growing without bound; shorter sections still size to their content.
					.MaxDesiredHeight(FCharacterEditToolsEditorStyle::Get().GetFloat("CharacterEditTools.Wardrobe.SectionBodyMaxHeight"))
					.Padding(4.0f)
					[
						BodyContent
					]
				]
			]
		]
	];
}

bool SCharacterWardrobeSection::HandleAreAssetsAcceptable(TArrayView<FAssetData> InAssets) const
{
	return OnAreAssetsAcceptableDelegate.IsBound() && OnAreAssetsAcceptableDelegate.Execute(SlotName, InAssets);
}

void SCharacterWardrobeSection::HandleAssetsDropped(const FDragDropEvent& InDragDropEvent, TArrayView<FAssetData> InAssets)
{
	OnAssetsDroppedDelegate.ExecuteIfBound(SlotName, InAssets);
}

FReply SCharacterWardrobeSection::HandleItemDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent, TSharedPtr<FCharacterWardrobeSectionItem> InItem)
{
	// Catalog items are browse-only and tied to the slot that offers them, so they can't be moved.
	if (!InItem.IsValid() || InItem->bIsDefaultItem || !InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return FReply::Unhandled();
	}

	TArray<TSharedPtr<FCharacterWardrobeSectionItem>> DraggedItems = GetSelectedItems();
	if (DraggedItems.Contains(InItem))
	{
		DraggedItems.RemoveAll([](const TSharedPtr<FCharacterWardrobeSectionItem>& InSelectedItem)
		{
			return InSelectedItem->bIsDefaultItem;
		});
	}
	else
	{
		DraggedItems = { InItem };
	}

	return FReply::Handled().BeginDragDrop(FCharacterWardrobeItemDragDropOp::New(SlotName, MoveScope, DraggedItems));
}

bool SCharacterWardrobeSection::IsMoveDragAcceptable(TSharedPtr<FDragDropOperation> InDragDropOp) const
{
	if (!IsMoveDragRecognized(InDragDropOp))
	{
		return false;
	}

	const TSharedPtr<FCharacterWardrobeItemDragDropOp> MoveOperation = StaticCastSharedPtr<FCharacterWardrobeItemDragDropOp>(InDragDropOp);
	return OnCanMoveItemsDelegate.IsBound() && OnCanMoveItemsDelegate.Execute(SlotName, MoveOperation->Items);
}

bool SCharacterWardrobeSection::IsMoveDragRecognized(TSharedPtr<FDragDropOperation> InDragDropOp) const
{
	if (!InDragDropOp.IsValid() || !InDragDropOp->IsOfType<FCharacterWardrobeItemDragDropOp>())
	{
		return false;
	}

	const TSharedPtr<FCharacterWardrobeItemDragDropOp> MoveOperation = StaticCastSharedPtr<FCharacterWardrobeItemDragDropOp>(InDragDropOp);

	// Dropping on the slot the items came from is a no-op, and items from another edit session can't be moved
	// into this one, so those sections show no drop hint at all.
	return MoveOperation->SourceSlotName != SlotName
		&& MoveOperation->SourceScope.IsValid()
		&& MoveOperation->SourceScope == MoveScope;
}

void SCharacterWardrobeSection::HandleMoveDragEnter(const FDragDropEvent& InDragDropEvent)
{
	const TSharedPtr<FDragDropOperation> Operation = InDragDropEvent.GetOperation();
	if (!IsMoveDragRecognized(Operation))
	{
		return;
	}

	const bool bCanMove = IsMoveDragAcceptable(Operation);
	StaticCastSharedPtr<FCharacterWardrobeItemDragDropOp>(Operation)->SetToolTip(
		bCanMove
			? FText::Format(LOCTEXT("MoveToSlotFormat", "Move to {0}"), SlotDisplayName)
			: FText::Format(LOCTEXT("CannotMoveToSlotFormat", "{0} doesn't accept this item"), SlotDisplayName),
		FAppStyle::GetBrush(bCanMove ? TEXT("Graph.ConnectorFeedback.OK") : TEXT("Graph.ConnectorFeedback.Error")));
}

void SCharacterWardrobeSection::HandleMoveDragLeave(const FDragDropEvent& InDragDropEvent)
{
	if (const TSharedPtr<FCharacterWardrobeItemDragDropOp> MoveOperation = InDragDropEvent.GetOperationAs<FCharacterWardrobeItemDragDropOp>())
	{
		MoveOperation->ResetToDefaultToolTip();
	}
}

FReply SCharacterWardrobeSection::HandleMoveDropped(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent)
{
	const TSharedPtr<FCharacterWardrobeItemDragDropOp> MoveOperation = InDragDropEvent.GetOperationAs<FCharacterWardrobeItemDragDropOp>();
	if (!MoveOperation.IsValid() || !OnItemsMovedDelegate.IsBound())
	{
		return FReply::Unhandled();
	}

	MoveOperation->ResetToDefaultToolTip();
	OnItemsMovedDelegate.Execute(SlotName, MoveOperation->Items);
	return FReply::Handled();
}

TSharedRef<ITableRow> SCharacterWardrobeSection::OnGenerateItemTile(TSharedPtr<FCharacterWardrobeSectionItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable)
{
	using FItemRow = STableRow<TSharedPtr<FCharacterWardrobeSectionItem>>;

	if (!InItem.IsValid())
	{
		return SNew(FItemRow, InOwnerTable);
	}

	const FText DisplayName = InItem->GetDisplayName();

	// Border tint binds to live worn state so toggling repaints the tile instead of rebuilding it (no flicker).
	const FCharacterWardrobeIsItemWorn IsWorn = IsItemWornDelegate;

	return SNew(FItemRow, InOwnerTable)
		.Padding(2.0f)
		.OnDragDetected(FOnDragDetected::CreateSP(this, &SCharacterWardrobeSection::HandleItemDragDetected, InItem))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
			.BorderBackgroundColor(TAttribute<FSlateColor>::CreateLambda([IsWorn, InItem]()
			{
				const bool bWorn = IsWorn.IsBound() ? IsWorn.Execute(*InItem) : InItem->bWorn;
				return FSlateColor(FCharacterEditToolsEditorStyle::Get().GetColor(bWorn
					? "CharacterEditTools.Wardrobe.WornTint"
					: "CharacterEditTools.Wardrobe.UnwornTileTint"));
			}))
			.Padding(2.0f)
			.ToolTipText(DisplayName)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					UE::CharacterEditPipelineTools::Private::MakeItemThumbnailWithStateOverlay(InItem, ThumbnailPool, TileThumbnailSize, IsWorn)
				]

				// Name area: a fixed-height bar with its own background and the large tile-name font, matching the
				// content browser's asset tiles.
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(static_cast<float>(UE::CharacterEditPipelineTools::Private::WardrobeTileTextHeight))
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::Get().GetBrush("ContentBrowser.AssetTileItem.AssetContent"))
						.Padding(FMargin(4.0f, 2.0f))
						.VAlign(VAlign_Top)
						[
							SNew(STextBlock)
							.Text(DisplayName)
							.OverflowPolicy(ETextOverflowPolicy::MultilineEllipsis)
							.Font(FAppStyle::Get().GetFontStyle("ContentBrowser.AssetTileViewNameFont"))
						]
					]
				]
			]
		];
}

TSharedRef<ITableRow> SCharacterWardrobeSection::OnGenerateTableRow(TSharedPtr<FCharacterWardrobeSectionItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable)
{
	return SNew(UE::CharacterEditPipelineTools::Private::SCharacterWardrobeItemRow, InOwnerTable)
		.Item(InItem)
		.ThumbnailPool(ThumbnailPool)
		.IsItemWorn(IsItemWornDelegate)
		.OnDragDetected(FOnDragDetected::CreateSP(this, &SCharacterWardrobeSection::HandleItemDragDetected, InItem));
}

void SCharacterWardrobeSection::HandleItemDoubleClicked(TSharedPtr<FCharacterWardrobeSectionItem> InItem)
{
	OnItemActivatedDelegate.ExecuteIfBound(InItem);
}

void SCharacterWardrobeSection::HandleExpansionToggled()
{
	bExpanded = !bExpanded;

	if (BodyBox.IsValid())
	{
		BodyBox->SetVisibility(bExpanded ? EVisibility::Visible : EVisibility::Collapsed);
	}

	OnExpansionChangedDelegate.ExecuteIfBound(SlotName, bExpanded);
}

bool SCharacterWardrobeSection::IsExpanded() const
{
	return bExpanded;
}

TSharedPtr<SWidget> SCharacterWardrobeSection::BuildItemContextMenu()
{
	const TArray<TSharedPtr<FCharacterWardrobeSectionItem>> SelectedItems = GetSelectedItems();
	if (SelectedItems.IsEmpty())
	{
		return nullptr;
	}

	// For a multi-selection, suffix each label with the count so the action's scope is obvious (e.g. "Remove (3)").
	const int32 NumSelected = SelectedItems.Num();
	auto MakeLabel = [NumSelected](const FText& InBase) -> FText
	{
		return NumSelected > 1
			? FText::Format(LOCTEXT("MultiActionLabelFormat", "{0} ({1})"), InBase, FText::AsNumber(NumSelected))
			: InBase;
	};

	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, /*InCommandList*/ nullptr);

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("ItemStateSection", "State"));
	{
		// "Worn" drives the whole selection to one state: checked (and "unwear all") only when every item is
		// already worn, otherwise it wears them all. The checkmark reflects the live worn state.
		MenuBuilder.AddMenuEntry(
			MakeLabel(LOCTEXT("ToggleWornItem", "Worn")),
			LOCTEXT("ToggleWornItemTooltip", "Toggle whether the character is wearing the selected item(s)."),
			FSlateIcon(FCharacterEditToolsEditorStyle::Get().GetStyleSetName(), "CharacterEditTools.Wardrobe.WornState"),
			FUIAction(
				FExecuteAction::CreateSP(this, &SCharacterWardrobeSection::HandleToggleWorn, SelectedItems),
				FCanExecuteAction::CreateSP(this, &SCharacterWardrobeSection::CanToggleWornForSelection, SelectedItems),
				FIsActionChecked::CreateSP(this, &SCharacterWardrobeSection::AreAllItemsWorn, SelectedItems)),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);

		// "Prepared" toggles each selected item's membership in the character's internal Collection (the owner
		// adds browse-only catalog items and removes items already present).
		MenuBuilder.AddMenuEntry(
			MakeLabel(LOCTEXT("TogglePreparedItem", "Prepared")),
			LOCTEXT("TogglePreparedItemTooltip", "Toggle whether the selected item(s) are prepared for the character."),
			FSlateIcon(FCharacterEditToolsEditorStyle::Get().GetStyleSetName(), "CharacterEditTools.Wardrobe.PreparedState"),
			FUIAction(FExecuteAction::CreateSP(this, &SCharacterWardrobeSection::HandleTogglePrepared, SelectedItems)));

		// "Validate" is a placeholder action wired for later compatibility checking.
		MenuBuilder.AddMenuEntry(
			MakeLabel(LOCTEXT("ValidateItem", "Validate")),
			LOCTEXT("ValidateItemTooltip", "Validate the selected item(s) compatibility with the slot."),
			FSlateIcon(FStarshipCoreStyle::GetCoreStyle().GetStyleSetName(), "Icons.WarningWithColor"),
			FUIAction(FExecuteAction::CreateSP(this, &SCharacterWardrobeSection::HandleValidateItems, SelectedItems)));
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("ItemActionsSection", "Actions"));
	{
		MenuBuilder.AddMenuEntry(
			MakeLabel(LOCTEXT("OpenAssetItem", "Open")),
			LOCTEXT("OpenAssetItemTooltip", "Open the selected item(s) Wardrobe Item asset in its editor."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "SystemWideCommands.SummonOpenAssetDialog"),
			FUIAction(FExecuteAction::CreateSP(this, &SCharacterWardrobeSection::HandleOpenAssets, SelectedItems)));

		MenuBuilder.AddMenuEntry(
			MakeLabel(LOCTEXT("RemoveItem", "Remove")),
			LOCTEXT("RemoveItemTooltip", "Remove the selected item(s) from the slot."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
			FUIAction(FExecuteAction::CreateSP(this, &SCharacterWardrobeSection::HandleRemoveItems, SelectedItems)));
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

TArray<TSharedPtr<FCharacterWardrobeSectionItem>> SCharacterWardrobeSection::GetSelectedItems() const
{
	TArray<TSharedPtr<FCharacterWardrobeSectionItem>> SelectedItems;
	if (ItemsView.IsValid())
	{
		SelectedItems = ItemsView->GetSelectedItems();
		SelectedItems.RemoveAll([](const TSharedPtr<FCharacterWardrobeSectionItem>& InItem)
								{
									return !InItem.IsValid();
								});
	}
	return SelectedItems;
}

void SCharacterWardrobeSection::HandleRemoveItems(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems)
{
	// Removal is batched at the owner / tool level so the whole selection is a single transaction and a single
	// view rebuild, rather than one per item.
	OnRemoveItemsDelegate.ExecuteIfBound(InItems);
}

void SCharacterWardrobeSection::HandleToggleWorn(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems)
{
	// Drive the whole selection to one target: unwear all when every item is already worn, otherwise wear all.
	// Only items not already at the target are toggled, so a mixed selection ends up uniform.
	const bool bTargetWorn = !AreAllItemsWorn(InItems);
	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		const bool bWorn = IsItemWornDelegate.IsBound() ? IsItemWornDelegate.Execute(*Item) : Item->bWorn;
		if (bWorn != bTargetWorn)
		{
			OnToggleWornDelegate.ExecuteIfBound(Item);
		}
	}
}

void SCharacterWardrobeSection::HandleTogglePrepared(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems)
{
	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		OnTogglePreparedDelegate.ExecuteIfBound(Item);
	}
}

void SCharacterWardrobeSection::HandleValidateItems(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems)
{
	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		OnValidateDelegate.ExecuteIfBound(Item);
	}
}

void SCharacterWardrobeSection::HandleOpenAssets(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems)
{
	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		OnOpenAssetDelegate.ExecuteIfBound(Item);
	}
}

bool SCharacterWardrobeSection::CanToggleWornForSelection(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems) const
{
	// A single-selection slot can only ever have one worn item, so wearing a multi-selection is not allowed there.
	return InItems.Num() <= 1 || bSlotAllowsMultipleSelection;
}

bool SCharacterWardrobeSection::AreAllItemsWorn(TArray<TSharedPtr<FCharacterWardrobeSectionItem>> InItems) const
{
	if (InItems.IsEmpty())
	{
		return false;
	}

	for (const TSharedPtr<FCharacterWardrobeSectionItem>& Item : InItems)
	{
		const bool bWorn = IsItemWornDelegate.IsBound() ? IsItemWornDelegate.Execute(*Item) : Item->bWorn;
		if (!bWorn)
		{
			return false;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
