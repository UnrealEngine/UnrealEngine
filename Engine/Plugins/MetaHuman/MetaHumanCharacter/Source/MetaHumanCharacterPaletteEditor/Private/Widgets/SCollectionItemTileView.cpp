// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SCollectionItemTileView.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPaletteEditorLog.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanPipelineSlotSelection.h"
#include "MetaHumanPipelineSlotSelectionData.h"
#include "MetaHumanWardrobeItem.h"

#include "Algo/RemoveIf.h"
#include "Algo/Transform.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Logging/StructuredLog.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPaletteEditor"

static constexpr float ItemTilePadding = 4.0f;
static constexpr float ItemTileThumbnailSize = 128.0f;
static constexpr float ItemTileViewItemWidth = ItemTileThumbnailSize + ItemTilePadding * 2;
static constexpr float ItemTileNameAreaHeight = 38.0f;
static constexpr float ItemTileViewItemHeight = ItemTileThumbnailSize + ItemTileNameAreaHeight + ItemTilePadding * 2;
static constexpr float ItemTileSlotColorBandHeight = 4.0f;

struct FCollectionItemTileData
{
	FCollectionItemTileData(const TSharedPtr<FMetaHumanCharacterPaletteItem>& InItem, FName InSlotName)
		: Item(InItem)
		, SlotName(InSlotName)
	{
	}

	TSharedPtr<FMetaHumanCharacterPaletteItem> Item;
	TSharedPtr<FAssetThumbnail> Thumbnail;
	FName SlotName;
};

// --------------------------------------------------------------------------------------------

/**
 * A simple widget that draws a dashed border rectangle around its content.
 * Used for the drop zone overlay in SCollectionItemTileView.
 */
class SDropZoneDashedBorder : public SBorder
{
public:
	SLATE_BEGIN_ARGS(SDropZoneDashedBorder)
		: _BorderColor(FLinearColor::White)
		, _DashLength(8.0f)
		, _GapLength(6.0f)
		, _BorderThickness(2.0f)
		, _Inset(3.0f)
	{}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_ARGUMENT(FLinearColor, BorderColor)
		SLATE_ARGUMENT(float, DashLength)
		SLATE_ARGUMENT(float, GapLength)
		SLATE_ARGUMENT(float, BorderThickness)
		SLATE_ARGUMENT(float, Inset)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		BorderColor = InArgs._BorderColor;
		DashLength = InArgs._DashLength;
		GapLength = InArgs._GapLength;
		BorderThickness = InArgs._BorderThickness;
		Inset = InArgs._Inset;

		SBorder::Construct(SBorder::FArguments()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor(InArgs._BorderColor)
			.Padding(FMargin(8.0f))
			[
				InArgs._Content.Widget
			]
		);
	}

	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		LayerId = SBorder::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

		// Draw dashed border
		const FVector2D LocalSize = AllottedGeometry.GetLocalSize();
		const float Left = Inset;
		const float Right = LocalSize.X - Inset;
		const float Top = Inset;
		const float Bottom = LocalSize.Y - Inset;

		struct FEdge { FVector2D Start; FVector2D End; };
		const FEdge Edges[4] = {
			{ FVector2D(Left, Top),     FVector2D(Right, Top) },
			{ FVector2D(Right, Top),    FVector2D(Right, Bottom) },
			{ FVector2D(Right, Bottom), FVector2D(Left, Bottom) },
			{ FVector2D(Left, Bottom),  FVector2D(Left, Top) },
		};

		// Use the same hue as the background but fully opaque for the border line
		const FLinearColor LineColor = FLinearColor(BorderColor.R, BorderColor.G, BorderColor.B, 1.0f);

		for (const FEdge& Edge : Edges)
		{
			const FVector2D Dir = Edge.End - Edge.Start;
			const float EdgeLength = Dir.Size();
			if (EdgeLength < UE_SMALL_NUMBER)
			{
				continue;
			}

			const FVector2D UnitDir = Dir / EdgeLength;
			float Cursor = 0.0f;

			while (Cursor < EdgeLength)
			{
				const float SegEnd = FMath::Min(Cursor + DashLength, EdgeLength);

				TArray<FVector2D> Points;
				Points.Add(Edge.Start + UnitDir * Cursor);
				Points.Add(Edge.Start + UnitDir * SegEnd);

				FSlateDrawElement::MakeLines(
					OutDrawElements,
					LayerId,
					AllottedGeometry.ToPaintGeometry(),
					Points,
					ESlateDrawEffect::None,
					LineColor,
					true,
					BorderThickness);

				Cursor = SegEnd + GapLength;
			}
		}

		return LayerId;
	}

private:
	FLinearColor BorderColor;
	float DashLength;
	float GapLength;
	float BorderThickness;
	float Inset;
};

SCollectionItemTileView::SCollectionItemTileView()
	: FilteredItems(MakeShared<UE::Slate::Containers::TObservableArray<TSharedPtr<FCollectionItemTileData>>>())
	, AssetThumbnailPool(MakeShared<FAssetThumbnailPool>(256))
{
}

void SCollectionItemTileView::Construct(const FArguments& Args)
{
	check(Args._MetaHumanInstance);
	MetaHumanInstance = TStrongObjectPtr(Args._MetaHumanInstance);
	MetaHumanCollection = TStrongObjectPtr(Args._MetaHumanCollection);
	bIsCollectionEditable = Args._IsCollectionEditable;
	OnSelectionChangedDelegate = Args._OnSelectionChanged;
	OnMouseButtonDoubleClickDelegate = Args._OnMouseButtonDoubleClick;
	OnCollectionModifiedDelegate = Args._OnCollectionModified;

	if (!MetaHumanCollection)
	{
		MetaHumanCollection = TStrongObjectPtr(MetaHumanInstance->GetMetaHumanCollection());
		check(MetaHumanCollection);
	}

	// Set up context menu commands
	ContextMenuCommandList = MakeShareable(new FUICommandList);
	ContextMenuCommandList->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &SCollectionItemTileView::OnDeleteAction));

	// Populate items
	PopulateAllItems();

	// Build the UI
	this->ChildSlot
	[
		SNew(SVerticalBox)

		// Slot filter buttons
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 2.0f)
		[
			SAssignNew(SlotFilterBox, SWrapBox)
			.UseAllottedSize(true)
			.InnerSlotPadding(FVector2D(4.0f, 4.0f))
		]

		// Search box
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 2.0f)
		[
			SAssignNew(SearchBox, SSearchBox)
			.OnTextChanged(this, &SCollectionItemTileView::OnSearchTextChanged)
		]

		// Tile view (wrapped in overlay for drop zones)
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(4.0f, 2.0f)
		[
			SAssignNew(TileViewOverlay, SOverlay)

			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					SAssignNew(TileView, STileView<TSharedPtr<FCollectionItemTileData>>)
					.ListItemsSource(FilteredItems)
					.ItemWidth(ItemTileViewItemWidth)
					.ItemHeight(ItemTileViewItemHeight)
					.OnGenerateTile(this, &SCollectionItemTileView::OnGenerateTile)
					.OnSelectionChanged(this, &SCollectionItemTileView::OnTileViewSelectionChanged)
					.OnMouseButtonDoubleClick(this, &SCollectionItemTileView::OnTileViewDoubleClick)
					.OnContextMenuOpening(this, &SCollectionItemTileView::OnTileViewContextMenuOpening)
				]
			]
		]
	];

	BuildSlotFilterButtons();

	// Apply initial filter (show all)
	RebuildFilteredItems();
}

void SCollectionItemTileView::BuildSlotFilterButtons()
{
	check(SlotFilterBox.IsValid());

	// Clear existing buttons and cached colors
	SlotFilterBox->ClearChildren();
	SlotColors.Empty();

	const UMetaHumanCollectionPipeline* Pipeline = MetaHumanCollection->GetPipeline();
	if (!Pipeline)
	{
		return;
	}

	// Cache slot colors from the pipeline specification
	TNotNull<const UMetaHumanCharacterPipelineSpecification*> Spec = Pipeline->GetSpecification();
	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotPair : Spec->Slots)
	{
		SlotColors.Add(SlotPair.Key, SlotPair.Value.SlotColor);
	}

	// "All" button first
	SlotFilterBox->AddSlot()
	[
		SNew(SBox)
		.Padding(FMargin(0.0f))
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "DetailsView.SectionButton")
			.OnCheckStateChanged(this, &SCollectionItemTileView::OnSlotFilterChanged, FName("All"))
			.IsChecked(this, &SCollectionItemTileView::IsSlotFilterChecked, FName("All"))
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "SmallText")
				.Text(LOCTEXT("AllFilterButton", "All"))
			]
		]
	];

	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotPair : Spec->Slots)
	{
		if (!SlotPair.Value.bVisibleToUser)
		{
			continue;
		}

		SlotFilterBox->AddSlot()
		[
			SNew(SBox)
			.Padding(FMargin(0.0f))
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "DetailsView.SectionButton")
				.OnCheckStateChanged(this, &SCollectionItemTileView::OnSlotFilterChanged, SlotPair.Key)
				.IsChecked(this, &SCollectionItemTileView::IsSlotFilterChecked, SlotPair.Key)
				[
					SNew(STextBlock)
					.TextStyle(FAppStyle::Get(), "SmallText")
					.Text(FText::FromName(SlotPair.Key))
				]
			]
		];
	}
}

void SCollectionItemTileView::Refresh()
{
	ActiveSlotFilters.Reset();
	BuildSlotFilterButtons();
	PopulateAllItems();
	RebuildFilteredItems();
}

void SCollectionItemTileView::PopulateAllItems()
{
	AllItems.Reset();

	const UMetaHumanCollectionPipeline* Pipeline = MetaHumanCollection->GetPipeline();
	if (!Pipeline)
	{
		return;
	}

	TNotNull<const UMetaHumanCharacterPipelineSpecification*> Spec = Pipeline->GetSpecification();

	for (const FMetaHumanCharacterPaletteItem& Item : MetaHumanCollection->GetItems())
	{
		// Only include items whose slot is visible to the user
		const FMetaHumanCharacterPipelineSlot* SlotSpec = Spec->Slots.Find(Item.SlotName);
		if (SlotSpec && SlotSpec->bVisibleToUser)
		{
			AllItems.Add(MakeShared<FCollectionItemTileData>(
				MakeShared<FMetaHumanCharacterPaletteItem>(Item),
				Item.SlotName));
		}
	}
}

void SCollectionItemTileView::RebuildFilteredItems()
{
	FilteredItems->Reset(AllItems.Num());

	for (const TSharedPtr<FCollectionItemTileData>& TileData : AllItems)
	{
		if (!TileData.IsValid() || !TileData->Item.IsValid())
		{
			continue;
		}

		// Slot filter
		if (!ActiveSlotFilters.IsEmpty() && !ActiveSlotFilters.Contains(TileData->SlotName))
		{
			continue;
		}

		// Text search filter
		if (!SearchText.IsEmpty())
		{
			const FString DisplayName = TileData->Item->GetOrGenerateDisplayName().ToString();
			if (!DisplayName.Contains(SearchText))
			{
				continue;
			}
		}

		FilteredItems->Add(TileData);
	}

	if (TileView.IsValid())
	{
		TileView->RequestListRefresh();
	}
}

void SCollectionItemTileView::OnSlotFilterChanged(ECheckBoxState NewState, FName SlotName)
{
	const bool bIsControlDown = FSlateApplication::Get().GetModifierKeys().IsControlDown();

	if (SlotName == FName("All"))
	{
		// "All" always clears the filter set
		ActiveSlotFilters.Reset();
	}
	else if (NewState == ECheckBoxState::Unchecked)
	{
		if (bIsControlDown)
		{
			ActiveSlotFilters.Remove(SlotName);
		}
		else
		{
			ActiveSlotFilters.Reset();
			ActiveSlotFilters.Add(SlotName);
		}
	}
	else // Checked
	{
		if (!bIsControlDown)
		{
			ActiveSlotFilters.Reset();
		}
		ActiveSlotFilters.Add(SlotName);
	}

	RebuildFilteredItems();
}

ECheckBoxState SCollectionItemTileView::IsSlotFilterChecked(FName SlotName) const
{
	if (SlotName == FName("All"))
	{
		return ActiveSlotFilters.IsEmpty() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	return ActiveSlotFilters.Contains(SlotName) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCollectionItemTileView::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText.ToString();
	RebuildFilteredItems();
}

TSharedRef<ITableRow> SCollectionItemTileView::OnGenerateTile(
	TSharedPtr<FCollectionItemTileData> InItem,
	const TSharedRef<STableViewBase>& OwnerTable) const
{
	if (!InItem.IsValid() || !InItem->Item.IsValid())
	{
		return SNew(STableRow<TSharedPtr<FCollectionItemTileData>>, OwnerTable);
	}

	// Resolve thumbnail if not yet created
	if (!InItem->Thumbnail.IsValid())
	{
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		check(AssetRegistry);

		if (InItem->Item->WardrobeItem)
		{
			const FSoftObjectPath PrincipalAssetPath = InItem->Item->WardrobeItem->PrincipalAsset.ToSoftObjectPath();

			FAssetData PrincipalAssetData;
			if (AssetRegistry->TryGetAssetByObjectPath(PrincipalAssetPath, PrincipalAssetData) == UE::AssetRegistry::EExists::Exists)
			{
				InItem->Thumbnail = MakeShared<FAssetThumbnail>(PrincipalAssetData, ItemTileThumbnailSize, ItemTileThumbnailSize, AssetThumbnailPool);
			}
		}
	}

	const FLinearColor TileSlotColor = GetSlotColorForItem(InItem);
	const FLinearColor TileTint = GetTintColorForTile(InItem);

	// Use a dynamic attribute so the eye icon updates when slot selections change
	TWeakPtr<const FCollectionItemTileData> WeakTileData = InItem;
	TAttribute<EVisibility> ActiveIconVisibility = TAttribute<EVisibility>::CreateLambda(
		[this, WeakTileData]()
		{
			TSharedPtr<const FCollectionItemTileData> PinnedData = WeakTileData.Pin();
			if (PinnedData.IsValid() && IsItemActive(PinnedData))
			{
				return EVisibility::HitTestInvisible;
			}
			return EVisibility::Collapsed;
		});

	// Build the thumbnail content
	TSharedRef<SWidget> ThumbnailContent = InItem->Thumbnail.IsValid()
		? InItem->Thumbnail->MakeThumbnailWidget()
		: StaticCastSharedRef<SWidget>(
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(InItem->Item->GetOrGenerateDisplayName())
			]
		);

	return SNew(STableRow<TSharedPtr<FCollectionItemTileData>>, OwnerTable)
		.Padding(FMargin(4.0f, 6.0f))
		.Content()
		[
			SNew(SBox)
			.WidthOverride(ItemTileViewItemWidth)
			.HeightOverride(ItemTileViewItemHeight)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("NoBorder"))
				.ColorAndOpacity(TileTint)
				.Padding(FMargin(ItemTilePadding))
				[
					SNew(SVerticalBox)

					// Thumbnail area with overlays
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBox)
						.HeightOverride(ItemTileThumbnailSize)
						[
							SNew(SOverlay)

							// Thumbnail image
							+ SOverlay::Slot()
							[
								ThumbnailContent
							]

							// Slot color band at bottom of thumbnail
							+ SOverlay::Slot()
							.VAlign(VAlign_Bottom)
							[
								SNew(SBorder)
								.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
								.BorderBackgroundColor(TileSlotColor)
								.Padding(0.0f)
								[
									SNew(SBox)
									.HeightOverride(ItemTileSlotColorBandHeight)
								]
							]

							// Active (eye) icon overlay — bottom right
							+ SOverlay::Slot()
							.HAlign(HAlign_Right)
							.VAlign(VAlign_Bottom)
							.Padding(FMargin(0.0f, 0.0f, 4.0f, ItemTileSlotColorBandHeight + 4.0f))
							[
								SNew(SBorder)
								.BorderImage(FAppStyle::GetBrush("Menu.Background"))
								.Padding(FMargin(3.0f))
								.Visibility(ActiveIconVisibility)
								[
									SNew(SImage)
									.Image(FAppStyle::GetBrush("Icons.Visible"))
									.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
								]
							]
						]
					]

					// Name area
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.VAlign(VAlign_Center)
					.Padding(0.0f, 2.0f, 0.0f, 2.0f)
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(InItem->Item->GetOrGenerateDisplayName())
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(FText::FromName(InItem->SlotName))
							.TextStyle(FAppStyle::Get(), "SmallText")
							.ColorAndOpacity(FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f)))
						]
					]
				]
			]
		];
}

void SCollectionItemTileView::OnTileViewSelectionChanged(
	TSharedPtr<FCollectionItemTileData> SelectedTile,
	ESelectInfo::Type SelectInfo)
{
	TSharedPtr<FMetaHumanCharacterPaletteItem> SelectedItem;

	if (SelectedTile.IsValid())
	{
		SelectedItem = SelectedTile->Item;
	}

	OnSelectionChangedDelegate.ExecuteIfBound(SelectedItem, SelectInfo);
}

void SCollectionItemTileView::OnTileViewDoubleClick(TSharedPtr<FCollectionItemTileData> SelectedTile)
{
	if (!SelectedTile.IsValid() || !SelectedTile->Item.IsValid())
	{
		return;
	}

	// If this item is already the active selection for its slot, double-clicking should deselect it
	if (IsItemActive(SelectedTile))
	{
		OnMouseButtonDoubleClickDelegate.ExecuteIfBound(nullptr, SelectedTile->SlotName);
		return;
	}

	if (!IsItemSelectable(SelectedTile))
	{
		return;
	}

	OnMouseButtonDoubleClickDelegate.ExecuteIfBound(SelectedTile->Item, SelectedTile->SlotName);
}

TSharedPtr<SWidget> SCollectionItemTileView::OnTileViewContextMenuOpening()
{
	if (!bIsCollectionEditable)
	{
		return nullptr;
	}

	const TArray<TSharedPtr<FCollectionItemTileData>> SelectedTiles = TileView->GetSelectedItems();

	bool bAreAnyValidItemsSelected = false;
	for (const TSharedPtr<FCollectionItemTileData>& SelectedTile : SelectedTiles)
	{
		if (SelectedTile.IsValid() && SelectedTile->Item.IsValid())
		{
			bAreAnyValidItemsSelected = true;
			break;
		}
	}

	if (!bAreAnyValidItemsSelected)
	{
		return nullptr;
	}

	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, ContextMenuCommandList);

	FSlateIcon DummyIcon(NAME_None, NAME_None);
	MenuBuilder.AddMenuEntry(FGenericCommands::Get().Delete, NAME_None, TAttribute<FText>(), TAttribute<FText>(), DummyIcon);

	return MenuBuilder.MakeWidget();
}

void SCollectionItemTileView::OnDeleteAction()
{
	if (!bIsCollectionEditable
		|| !MetaHumanCollection->GetEditorPipeline())
	{
		return;
	}

	const TArray<TSharedPtr<FCollectionItemTileData>> SelectedTiles = TileView->GetSelectedItems();

	bool bWasCollectionModified = false;
	for (const TSharedPtr<FCollectionItemTileData>& SelectedTile : SelectedTiles)
	{
		if (!SelectedTile.IsValid() || !SelectedTile->Item.IsValid())
		{
			continue;
		}

		const FMetaHumanPaletteItemKey ItemKey = SelectedTile->Item->GetItemKey();

		if (MetaHumanCollection->TryRemoveItem(ItemKey))
		{
			bWasCollectionModified = true;
			AllItems.Remove(SelectedTile);
		}
		else
		{
			UE_LOGFMT(LogMetaHumanCharacterPaletteEditor, Warning,
				"Failed to remove item {ItemKey} from Collection {Collection}. View must be out of date.",
				ItemKey.ToDebugString(), MetaHumanCollection->GetPathName());
		}
	}

	if (bWasCollectionModified)
	{
		RebuildFilteredItems();
		OnCollectionModifiedDelegate.ExecuteIfBound();
	}
}

bool SCollectionItemTileView::IsItemActive(TSharedPtr<const FCollectionItemTileData> TileData) const
{
	if (!TileData.IsValid() || !TileData->Item.IsValid() || !MetaHumanInstance.IsValid())
	{
		return false;
	}

	const FMetaHumanPaletteItemKey ItemKey = TileData->Item->GetItemKey();
	const FName SlotName = TileData->SlotName;

	for (const FMetaHumanPipelineSlotSelectionData& SelectionData : MetaHumanInstance->GetSlotSelectionData())
	{
		if (SelectionData.Selection.SlotName == SlotName
			&& SelectionData.Selection.SelectedItem == ItemKey)
		{
			return true;
		}
	}

	return false;
}

bool SCollectionItemTileView::IsItemSelectable(TSharedPtr<const FCollectionItemTileData> TileData) const
{
	if (!TileData.IsValid() || !TileData->Item.IsValid())
	{
		return false;
	}

	const UMetaHumanCollectionPipeline* Pipeline = MetaHumanCollection->GetPipeline();
	if (!Pipeline)
	{
		return false;
	}

	const FName VirtualSlotName = TileData->SlotName;
	const TOptional<FName> RealSlotNameMaybe = Pipeline->GetSpecification()->ResolveRealSlotName(VirtualSlotName);
	if (!RealSlotNameMaybe.IsSet())
	{
		return false;
	}

	const FName RealSlotName = RealSlotNameMaybe.GetValue();

	const TArray<FMetaHumanPipelineSlotSelectionData> RealSlotSelectionData = MetaHumanCollection->PropagateVirtualSlotSelections(MetaHumanInstance->GetSlotSelectionData());

	TArray<FMetaHumanPipelineSlotSelection> RealSlotSelections;
	{
		RealSlotSelections.Reserve(RealSlotSelectionData.Num());
		Algo::Transform(RealSlotSelectionData, RealSlotSelections, [](const FMetaHumanPipelineSlotSelectionData& Data) { return Data.Selection; });
	}

	// If this is a single-select slot, remove any existing selections for it
	if (!Pipeline->GetSpecification()->Slots[RealSlotName].bAllowsMultipleSelection)
	{
		const int32 NumToKeep = Algo::RemoveIf(RealSlotSelections,
			[RealSlotName](const FMetaHumanPipelineSlotSelection& Selection)
			{
				return Selection.SlotName == RealSlotName && Selection.ParentItemPath.IsEmpty();
			});
		RealSlotSelections.SetNum(NumToKeep);
	}

	// Add the proposed selection
	RealSlotSelections.Add(FMetaHumanPipelineSlotSelection(RealSlotName, TileData->Item->GetItemKey()));

	FText DisallowedReason;
	return Pipeline->AreSlotSelectionsAllowed(
		MetaHumanCollection.Get(),
		RealSlotSelections,
		DisallowedReason);
}

FLinearColor SCollectionItemTileView::GetSlotColorForItem(TSharedPtr<const FCollectionItemTileData> TileData) const
{
	if (!TileData.IsValid())
	{
		return FLinearColor::White;
	}

	const FLinearColor* FoundColor = SlotColors.Find(TileData->SlotName);
	return FoundColor ? *FoundColor : FLinearColor::White;
}

FLinearColor SCollectionItemTileView::GetTintColorForTile(TSharedPtr<const FCollectionItemTileData> TileData) const
{
	return IsItemSelectable(TileData) ? FLinearColor::White : FLinearColor(0.2f, 0.2f, 0.2f, 1.0f);
}

void SCollectionItemTileView::WriteItemToCollection(
	const FMetaHumanPaletteItemKey& OriginalItemKey,
	const TSharedRef<FMetaHumanCharacterPaletteItem>& ModifiedItem)
{
	if (!bIsCollectionEditable)
	{
		return;
	}

	if (!MetaHumanCollection->TryReplaceItem(OriginalItemKey, ModifiedItem.Get()))
	{
		UE_LOGFMT(LogMetaHumanCharacterPaletteEditor, Error,
			"Failed to update item {Key} in Collection {Collection}",
			OriginalItemKey.ToDebugString(), MetaHumanCollection->GetPathName());
		return;
	}

	OnCollectionModifiedDelegate.ExecuteIfBound();
}

void SCollectionItemTileView::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (!bIsCollectionEditable || !TileViewOverlay.IsValid())
	{
		return;
	}

	// Only respond to asset drag operations
	TSharedPtr<FAssetDragDropOp> AssetDragDrop = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (!AssetDragDrop)
	{
		return;
	}

	const TArray<FName> CompatibleSlots = GetCompatibleSlotsForDrag(DragDropEvent);
	ShowDropZoneOverlay(CompatibleSlots);
}

void SCollectionItemTileView::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	HideDropZoneOverlay();
}

FReply SCollectionItemTileView::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (DropZoneOverlay.IsValid())
	{
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

FReply SCollectionItemTileView::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (DragCompatibleSlots.Num() == 0)
	{
		HideDropZoneOverlay();
		return FReply::Unhandled();
	}

	TSharedPtr<FAssetDragDropOp> AssetDragDrop = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (!AssetDragDrop)
	{
		HideDropZoneOverlay();
		return FReply::Unhandled();
	}

	// Determine which drop zone the mouse is in, using the overlay geometry
	const FGeometry OverlayGeometry = TileViewOverlay.IsValid()
		? TileViewOverlay->GetTickSpaceGeometry()
		: MyGeometry;
	const FVector2D LocalPos = OverlayGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition());
	const FVector2D LocalSize = OverlayGeometry.GetLocalSize();
	const int32 NumZones = DragCompatibleSlots.Num();
	const int32 ZoneIndex = (LocalSize.X > 0.0)
		? FMath::Clamp(static_cast<int32>(LocalPos.X / LocalSize.X * NumZones), 0, NumZones - 1)
		: 0;

	const FName TargetSlotName = DragCompatibleSlots[ZoneIndex];

	HideDropZoneOverlay();

	bool bWereAnyAssetsModified = false;
	for (const FAssetData& Asset : AssetDragDrop->GetAssets())
	{
		FMetaHumanPaletteItemKey NewItemKey;
		if (Asset.IsInstanceOf<UMetaHumanWardrobeItem>())
		{
			UMetaHumanWardrobeItem* LoadedWardrobeItem = Cast<UMetaHumanWardrobeItem>(Asset.GetAsset());
			if (!LoadedWardrobeItem
				|| !MetaHumanCollection->TryAddItemFromWardrobeItem(TargetSlotName, LoadedWardrobeItem, NewItemKey))
			{
				continue;
			}
		}
		else if (!MetaHumanCollection->TryAddItemFromPrincipalAsset(TargetSlotName, Asset.ToSoftObjectPath(), NewItemKey))
		{
			continue;
		}

		check(!NewItemKey.IsNull());

		if (!MetaHumanCollection->GetPipeline()->GetSpecification()->Slots[TargetSlotName].bAllowsMultipleSelection)
		{
			MetaHumanInstance->SetSingleSlotSelection(TargetSlotName, NewItemKey);
		}

		FMetaHumanCharacterPaletteItem NewItem;
		verify(MetaHumanCollection->TryFindItem(NewItemKey, NewItem));

		AllItems.Add(MakeShared<FCollectionItemTileData>(
			MakeShared<FMetaHumanCharacterPaletteItem>(NewItem),
			TargetSlotName));
		bWereAnyAssetsModified = true;
	}

	if (bWereAnyAssetsModified)
	{
		RebuildFilteredItems();
		OnCollectionModifiedDelegate.ExecuteIfBound();
	}

	return FReply::Handled();
}

TArray<FName> SCollectionItemTileView::GetTargetSlotNames() const
{
	check(MetaHumanCollection->GetPipeline());

	TArray<FName> SlotNames;
	MetaHumanCollection->GetPipeline()->GetSpecification()->Slots.GetKeys(SlotNames);
	return SlotNames;
}

TArray<FName> SCollectionItemTileView::GetCompatibleSlotsForDrag(const FDragDropEvent& DragDropEvent) const
{
	TArray<FName> CompatibleSlots;

	if (!bIsCollectionEditable || !MetaHumanCollection->GetEditorPipeline())
	{
		return CompatibleSlots;
	}

	TSharedPtr<FAssetDragDropOp> AssetDragDrop = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (!AssetDragDrop)
	{
		return CompatibleSlots;
	}

	const UMetaHumanCollectionEditorPipeline* EditorPipeline = MetaHumanCollection->GetEditorPipeline();
	TNotNull<const UMetaHumanCharacterPipelineSpecification*> Spec = MetaHumanCollection->GetPipeline()->GetSpecification();

	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotPair : Spec->Slots)
	{
		if (!SlotPair.Value.bVisibleToUser)
		{
			continue;
		}

		bool bSlotIsCompatible = false;
		for (const FAssetData& Asset : AssetDragDrop->GetAssets())
		{
			if (Asset.IsInstanceOf<UMetaHumanWardrobeItem>())
			{
				UMetaHumanWardrobeItem* LoadedWardrobeItem = Cast<UMetaHumanWardrobeItem>(Asset.GetAsset());
				if (LoadedWardrobeItem && EditorPipeline->TestWardrobeItemCompatibilityWithSlot(SlotPair.Key, LoadedWardrobeItem) != EMetaHumanWardrobeItemCompatibility::None)
				{
					bSlotIsCompatible = true;
					break;
				}
			}
			else
			{
				const UClass* AssetClass = Asset.GetClass(EResolveClass::Yes);
				if (AssetClass && EditorPipeline->IsPrincipalAssetClassCompatibleWithSlot(SlotPair.Key, AssetClass))
				{
					bSlotIsCompatible = true;
					break;
				}
			}
		}

		if (bSlotIsCompatible)
		{
			CompatibleSlots.Add(SlotPair.Key);
		}
	}

	return CompatibleSlots;
}

void SCollectionItemTileView::ShowDropZoneOverlay(const TArray<FName>& CompatibleSlots)
{
	if (!TileViewOverlay.IsValid())
	{
		return;
	}

	// Remove existing overlay if any
	HideDropZoneOverlay();

	DragCompatibleSlots = CompatibleSlots;

	TSharedRef<SWidget> OverlayContent = SNullWidget::NullWidget;

	if (CompatibleSlots.Num() > 0)
	{
		// Build drop zones — one per compatible slot
		const FLinearColor DropZoneColor = FStyleColors::Primary.GetSpecifiedColor();
		const FLinearColor DropZoneBgColor = FLinearColor(DropZoneColor.R, DropZoneColor.G, DropZoneColor.B, 0.6f);

		TSharedRef<SHorizontalBox> ZoneBox = SNew(SHorizontalBox);

		for (int32 Index = 0; Index < CompatibleSlots.Num(); ++Index)
		{
			const FName SlotName = CompatibleSlots[Index];

			ZoneBox->AddSlot()
			.FillWidth(1.0f)
			[
				SNew(SDropZoneDashedBorder)
				.BorderColor(DropZoneBgColor)
				[
					SNew(STextBlock)
					.Text(FText::FromName(SlotName))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16))
					.Justification(ETextJustify::Center)
					.ColorAndOpacity(FSlateColor(FLinearColor::White))
				]
			];
		}

		OverlayContent = ZoneBox;
	}
	else
	{
		// No compatible slots — show a grey "not allowed" overlay
		const FLinearColor GreyColor(0.3f, 0.3f, 0.3f, 0.6f);

		OverlayContent = SNew(SDropZoneDashedBorder)
			.BorderColor(GreyColor)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoCompatibleSlots", "No compatible slots"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 16))
				.Justification(ETextJustify::Center)
				.ColorAndOpacity(FSlateColor(FLinearColor::White))
			];
	}

	DropZoneOverlay = OverlayContent;

	TileViewOverlay->AddSlot()
	[
		OverlayContent
	];
}

void SCollectionItemTileView::HideDropZoneOverlay()
{
	DragCompatibleSlots.Reset();

	if (TileViewOverlay.IsValid() && DropZoneOverlay.IsValid())
	{
		TileViewOverlay->RemoveSlot(DropZoneOverlay.ToSharedRef());
		DropZoneOverlay.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
