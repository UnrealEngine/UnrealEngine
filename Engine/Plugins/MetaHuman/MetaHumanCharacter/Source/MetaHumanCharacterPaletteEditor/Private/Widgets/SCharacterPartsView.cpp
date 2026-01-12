// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SCharacterPartsView.h"

#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterPaletteEditorLog.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanWardrobeItem.h"

#include "Algo/RemoveIf.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetThumbnail.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Logging/StructuredLog.h"
#include "Styling/StyleColors.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPaletteEditor"

static constexpr float TileViewItemSize = 128.0f;

struct FPartsViewTileData
{
	FPartsViewTileData(const TSharedPtr<FMetaHumanCharacterPaletteItem>& InItem)
	: Item(InItem)
	{
	}

	TSharedPtr<FMetaHumanCharacterPaletteItem> Item;
	TSharedPtr<FAssetThumbnail> Thumbnail;
};

SCharacterPartsView::SCharacterPartsView()
: ListItems(MakeShared<UE::Slate::Containers::TObservableArray<TSharedPtr<FPartsViewTileData>>>())
// TODO: Find out what happens if this is too small
, AssetThumbnailPool(MakeShared<FAssetThumbnailPool>(128))
{
}

void SCharacterPartsView::Construct(const FArguments& Args)
{
	check(Args._MetaHumanInstance);
	MetaHumanInstance = TStrongObjectPtr(Args._MetaHumanInstance);
	bIsCollectionEditable = Args._IsCollectionEditable;
	VirtualSlotName = Args._VirtualSlotName;
	ActiveBuildQuality = Args._ActiveBuildQuality;
	OnSelectionChangedDelegate = Args._OnSelectionChanged;
	OnMouseButtonDoubleClickDelegate = Args._OnMouseButtonDoubleClick;
	OnCollectionModifiedDelegate = Args._OnCollectionModified;

	ContextMenuCommandList = MakeShareable(new FUICommandList);

	ContextMenuCommandList->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &SCharacterPartsView::OnDeleteAction));

	PopulateListItems();

	this->ChildSlot
	[
		SNew(SBorder)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SAssignNew(TileView, STileView<TSharedPtr<FPartsViewTileData>>)
			.ListItemsSource(ListItems)
			.ItemWidth(TileViewItemSize)
			.ItemHeight(TileViewItemSize)
			.OnGenerateTile(this, &SCharacterPartsView::OnGenerateTile)
			.OnSelectionChanged(this, &SCharacterPartsView::OnTileViewSelectionChanged)
			.OnMouseButtonDoubleClick(this, &SCharacterPartsView::OnTileViewDoubleClick)
			.OnContextMenuOpening(this, &SCharacterPartsView::OnTileViewContextMenuOpening)
		]
	];
}

void SCharacterPartsView::PopulateListItems()
{
	const UMetaHumanCollection* Collection = MetaHumanInstance->GetMetaHumanCollection();
	
	ListItems->Reset(Collection->GetItems().Num() + 1);

	if (VirtualSlotName != NAME_None)
	{
		// This null item will be the "None" option if the user doesn't want to select something for this slot
		ListItems->Add(MakeShared<FPartsViewTileData>(nullptr));
	}

	for (const FMetaHumanCharacterPaletteItem& Item : Collection->GetItems())
	{
		if (VirtualSlotName == NAME_None
			|| Item.SlotName == VirtualSlotName)
		{
			ListItems->Add(MakeShared<FPartsViewTileData>(MakeShared<FMetaHumanCharacterPaletteItem>(Item)));
		}
	}
}

TSharedRef<ITableRow> SCharacterPartsView::OnGenerateTile(TSharedPtr<FPartsViewTileData> InItem, const TSharedRef<STableViewBase>& OwnerTable) const
{
	const float PaddingSize = 10.0f;

	auto CreateTableRowFromText = [&OwnerTable, PaddingSize, this](TSharedPtr<const FMetaHumanCharacterPaletteItem> Item, const FText& Text)
	{
		return SNew(STableRow<TSharedPtr<FString>>, OwnerTable)
			.Padding(PaddingSize)
			.Content()
			[
				SNew(SBorder)
				.ColorAndOpacity(TAttribute<FLinearColor>::CreateSP(this, &SCharacterPartsView::GetColorForTile, Item))
				[
					SNew(SBox)
					.WidthOverride(TileViewItemSize)
					.HeightOverride(TileViewItemSize)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(Text)
					]
				]
			];
	};

	if (!InItem.IsValid())
	{
		// This shouldn't happen. Ensures will fire in the calling code if it does.
		return SNew(STableRow<TSharedPtr<FString>>, OwnerTable);
	}

	if (!InItem->Item.IsValid())
	{
		// This is the "None" option
		return CreateTableRowFromText(nullptr, LOCTEXT("NoneOptionName", "None"));
	}

	if (!InItem->Thumbnail.IsValid())
	{
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		check(AssetRegistry);

		if (InItem->Item->WardrobeItem)
		{
			const TSoftObjectPtr<UObject> PrincipalAsset = InItem->Item->WardrobeItem->PrincipalAsset;

			FAssetData PrincipalAssetData;
			if (AssetRegistry->TryGetAssetByObjectPath(PrincipalAsset.ToSoftObjectPath(), PrincipalAssetData) == UE::AssetRegistry::EExists::Exists)
			{
				InItem->Thumbnail = MakeShared<FAssetThumbnail>(PrincipalAssetData, TileViewItemSize, TileViewItemSize, AssetThumbnailPool);
			}
		}
	}

	if (!InItem->Thumbnail.IsValid())
	{
		return CreateTableRowFromText(InItem->Item, InItem->Item->GetOrGenerateDisplayName());
	}

	return SNew(STableRow<TSharedPtr<FString>>, OwnerTable)
		.Padding(PaddingSize)
		.Content()
		[
			SNew(SBorder)
			.ColorAndOpacity(TAttribute<FLinearColor>::CreateSP(this, &SCharacterPartsView::GetColorForTile, InItem->Item))
			[
				InItem->Thumbnail->MakeThumbnailWidget()
			]
		];
}

FLinearColor SCharacterPartsView::GetColorForTile(TSharedPtr<const FMetaHumanCharacterPaletteItem> Item) const
{
	// Unselectable items are faded out
	return IsItemSelectable(Item) ? FLinearColor::White : FLinearColor(0.2f, 0.2f, 0.2f, 1.0f);
}

bool SCharacterPartsView::IsItemSelectable(TSharedPtr<const FMetaHumanCharacterPaletteItem> Item) const
{
	const UMetaHumanCollection* Collection = MetaHumanInstance->GetMetaHumanCollection();

	const TOptional<FName> RealSlotNameMaybe = Collection->GetPipeline()->GetSpecification()->ResolveRealSlotName(VirtualSlotName);
	if (!RealSlotNameMaybe.IsSet())
	{
		return false;
	}

	const FName RealSlotName = RealSlotNameMaybe.GetValue();

	const TArray<FMetaHumanPipelineSlotSelectionData> RealSlotSelectionData = Collection->PropagateVirtualSlotSelections(MetaHumanInstance->GetSlotSelectionData());

	TArray<FMetaHumanPipelineSlotSelection> RealSlotSelections;
	{
		RealSlotSelections.Reserve(RealSlotSelectionData.Num());
		Algo::Transform(RealSlotSelectionData, RealSlotSelections, [](const FMetaHumanPipelineSlotSelectionData& Data) { return Data.Selection; });
	}

	// If this is a single-select slot, remove any existing selections for it
	if (!Collection->GetPipeline()->GetSpecification()->Slots[RealSlotName].bAllowsMultipleSelection)
	{
		const int32 NumToKeep = Algo::RemoveIf(RealSlotSelections, 
			[RealSlotName](const FMetaHumanPipelineSlotSelection& Selection) 
			{
				// Ignore sub-item selections for now, as this widget doesn't yet support them
				return Selection.SlotName == RealSlotName && Selection.ParentItemPath.IsEmpty();
			});
		RealSlotSelections.SetNum(NumToKeep);
	}

	// Add the proposed selection
	RealSlotSelections.Add(FMetaHumanPipelineSlotSelection(RealSlotName, Item.IsValid() ? Item->GetItemKey() : FMetaHumanPaletteItemKey()));

	// TODO: If the build is not valid for the active build quality, allow any selection instead of calling AreSlotSelectionsAllowed.
	FText DisallowedReason;
	return Collection->GetPipeline()->AreSlotSelectionsAllowed(
		Collection,
		ActiveBuildQuality.Get(),
		RealSlotSelections,
		DisallowedReason);
}

void SCharacterPartsView::OnTileViewSelectionChanged(TSharedPtr<FPartsViewTileData> SelectedTile, ESelectInfo::Type SelectInfo)
{
	TSharedPtr<FMetaHumanCharacterPaletteItem> SelectedItem;

	if (SelectedTile.IsValid())
	{
		SelectedItem = SelectedTile->Item;
	}

	OnSelectionChangedDelegate.ExecuteIfBound(SelectedItem, SelectInfo);
}

void SCharacterPartsView::OnTileViewDoubleClick(TSharedPtr<FPartsViewTileData> SelectedTile)
{
	TSharedPtr<FMetaHumanCharacterPaletteItem> SelectedItem;

	if (SelectedTile.IsValid())
	{
		SelectedItem = SelectedTile->Item;
	}

	if (IsItemSelectable(SelectedItem))
	{
		OnMouseButtonDoubleClickDelegate.ExecuteIfBound(SelectedItem);
	}
}

TSharedPtr<SWidget> SCharacterPartsView::OnTileViewContextMenuOpening()
{
	if (!bIsCollectionEditable)
	{
		return nullptr;
	}

	const TArray<TSharedPtr<FPartsViewTileData>> SelectedTiles = TileView->GetSelectedItems();

	bool bAreAnyValidItemsSelected = false;
	for (const TSharedPtr<FPartsViewTileData>& SelectedTile : SelectedTiles)
	{
		if (SelectedTile.IsValid()
			&& SelectedTile->Item.IsValid())
		{
			bAreAnyValidItemsSelected = true;
		}
	}
	
	if (!bAreAnyValidItemsSelected)
	{
		return nullptr;
	}

	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, ContextMenuCommandList);

	const FGenericCommands& GenericCommands = FGenericCommands::Get();

	FSlateIcon DummyIcon(NAME_None, NAME_None);
	MenuBuilder.AddMenuEntry(GenericCommands.Delete, NAME_None, TAttribute<FText>(), TAttribute<FText>(), DummyIcon);

	return MenuBuilder.MakeWidget();
}

void SCharacterPartsView::OnDeleteAction()
{
	UMetaHumanCollection* Collection = MetaHumanInstance->GetMetaHumanCollection();

	if (!bIsCollectionEditable
		|| !Collection->GetEditorPipeline())
	{
		return;
	}
	
	const TArray<TSharedPtr<FPartsViewTileData>> SelectedTiles = TileView->GetSelectedItems();

	bool bWasCollectionModified = false;
	for (const TSharedPtr<FPartsViewTileData>& SelectedTile : SelectedTiles)
	{
		if (!SelectedTile.IsValid()
			|| !SelectedTile->Item.IsValid())
		{
			continue;
		}

		const int32 TileIndex = ListItems->Find(SelectedTile);
		if (TileIndex == INDEX_NONE)
		{
			// Use an abundance of caution to avoid crashing the editor
			continue;
		}

		const FMetaHumanPaletteItemKey ItemKey = SelectedTile->Item->GetItemKey();

		if (Collection->TryRemoveItem(ItemKey))
		{
			bWasCollectionModified = true;
		}
		else
		{
			UE_LOGFMT(LogMetaHumanCharacterPaletteEditor, Warning, "Failed to remove item {ItemKey} from Collection {Collection}. View must be out of date.", 
				ItemKey.ToDebugString(), Collection->GetPathName());
		}

		ListItems->RemoveAt(TileIndex);
	}
		
	if (bWasCollectionModified)
	{
		OnCollectionModifiedDelegate.ExecuteIfBound();
	}
}

FReply SCharacterPartsView::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const UMetaHumanCollection* Collection = MetaHumanInstance->GetMetaHumanCollection();

	if (!bIsCollectionEditable
		|| !Collection->GetEditorPipeline())
	{
		return FReply::Unhandled();
	}

	// Is this an asset drop?
	if (TSharedPtr<FAssetDragDropOp> AssetDragDrop = DragDropEvent.GetOperationAs<FAssetDragDropOp>())
	{
		const TArray<FName, TInlineAllocator<1>> TargetSlotNames = GetTargetSlotNames();

		for (const FAssetData& Asset : AssetDragDrop->GetAssets())
		{
			for (const FName& SlotName : TargetSlotNames)
			{
				const UClass* AssetClass = Asset.GetClass(EResolveClass::Yes);
				if (!AssetClass)
				{
					continue;
				}

				if (Collection->GetEditorPipeline()->IsPrincipalAssetClassCompatibleWithSlot(SlotName, AssetClass))
				{
					return FReply::Handled();
				}
			}
		}
	}

	return FReply::Unhandled();
}

FReply SCharacterPartsView::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	UMetaHumanCollection* Collection = MetaHumanInstance->GetMetaHumanCollection();
	
	if (!bIsCollectionEditable
		|| !Collection->GetEditorPipeline())
	{
		return FReply::Unhandled();
	}

	TSharedPtr<FAssetDragDropOp> AssetDragDrop = DragDropEvent.GetOperationAs<FAssetDragDropOp>();

	if (!AssetDragDrop)
	{
		return FReply::Unhandled();
	}

	bool bWereAnyAssetsModified = false;
	for (const FAssetData& Asset : AssetDragDrop->GetAssets())
	{
		const TArray<FName, TInlineAllocator<1>> TargetSlotNames = GetTargetSlotNames();

		for (const FName& SlotName : TargetSlotNames)
		{
			FMetaHumanPaletteItemKey NewItemKey;
			if (Asset.IsInstanceOf<UMetaHumanWardrobeItem>())
			{
				UMetaHumanWardrobeItem* LoadedWardrobeItem = Cast<UMetaHumanWardrobeItem>(Asset.GetAsset());
				if (!LoadedWardrobeItem
					|| !Collection->TryAddItemFromWardrobeItem(SlotName, LoadedWardrobeItem, NewItemKey))
				{
					continue;
				}
			}
			else if (!Collection->TryAddItemFromPrincipalAsset(SlotName, Asset.ToSoftObjectPath(), NewItemKey))
			{
				continue;
			}

			check(!NewItemKey.IsNull());

			if (!Collection->GetPipeline()->GetSpecification()->Slots[SlotName].bAllowsMultipleSelection)
			{
				Collection->GetMutableDefaultInstance()->SetSingleSlotSelection(SlotName, NewItemKey);
			}

			FMetaHumanCharacterPaletteItem NewItem;
			verify(Collection->TryFindItem(NewItemKey, NewItem));
				
			ListItems->Add(MakeShared<FPartsViewTileData>(MakeShared<FMetaHumanCharacterPaletteItem>(NewItem)));
			bWereAnyAssetsModified = true;
		}
	}
		
	if (bWereAnyAssetsModified)
	{
		OnCollectionModifiedDelegate.ExecuteIfBound();
	}

	return FReply::Handled();
}

TArray<FName, TInlineAllocator<1>> SCharacterPartsView::GetTargetSlotNames() const
{
	const UMetaHumanCollection* Collection = MetaHumanInstance->GetMetaHumanCollection();
	check(Collection->GetPipeline());

	TArray<FName, TInlineAllocator<1>> SlotNames;

	if (VirtualSlotName != NAME_None)
	{
		SlotNames.Add(VirtualSlotName);
	}
	else
	{
		Collection->GetPipeline()->GetSpecification()->Slots.GetKeys(SlotNames);
	}

	return SlotNames;
}

#undef LOCTEXT_NAMESPACE
