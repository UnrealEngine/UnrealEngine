// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorAssetViewsPanel.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "AssetThumbnail.h"
#include "AssetToolsModule.h"
#include "AssetToolsModule.h"
#include "DetailLayoutBuilder.h"
#include "Editor.h"
#include "Engine/TimerHandle.h"
#include "Framework/SlateDelegates.h"
#include "HAL/FileManager.h"
#include "ISettingsModule.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterAssetObserver.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Modules/ModuleManager.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Styling/StyleColors.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorAssetViewsPanel"

namespace UE::MetaHuman::Private
{
	static constexpr float TileSize = 128.f;
	static constexpr float ThumbnailSize = 112.f;
	static constexpr float TileThumbnailPadding = 1.8f;
	static constexpr float TileTextSize = 34.f;
	static constexpr int32 ThumbnailPoolSize = 128;
}

FMetaHumanCharacterAssetViewItem::FMetaHumanCharacterAssetViewItem(const FAssetData& InAssetData, const FName& InSlotName, const FMetaHumanPaletteItemKey& InPaletteItemKey, const TSharedPtr<FAssetThumbnailPool>& InAssetThumbnailPool)
	: AssetData(InAssetData)
	, SlotName(InSlotName)
	, PaletteItemKey(InPaletteItemKey)
{
	if (InAssetThumbnailPool)
	{
		Thumbnail = MakeShared<FAssetThumbnail>(
			AssetData,
			UE::MetaHuman::Private::ThumbnailSize,
			UE::MetaHuman::Private::ThumbnailSize,
			InAssetThumbnailPool);
	}
}

FMetaHumanCharacterAssetViewItem::~FMetaHumanCharacterAssetViewItem()
{
	if (ThumbnailImageOverride.IsValid())
	{
		ThumbnailImageOverride.Reset();
		ThumbnailImageOverride = nullptr;
	}
}

TSharedRef<FMetaHumanCharacterAssetViewItemDragDropOp> FMetaHumanCharacterAssetViewItemDragDropOp::New(FAssetData AssetData, UActorFactory* ActorFactory, TSharedPtr<FMetaHumanCharacterAssetViewItem> AssetItem)
{
	// Create the drag-drop op containing the key
	TSharedRef<FMetaHumanCharacterAssetViewItemDragDropOp> Operation = MakeShareable(new FMetaHumanCharacterAssetViewItemDragDropOp);
	Operation->Init({ AssetData }, TArray<FString>(), ActorFactory);
	Operation->AssetItem = AssetItem;
	Operation->Construct();

	return Operation;
}

void SMetaHumanCharacterAssetViewItem::Construct(const FArguments& InArgs)
{
	AssetThumbnail = InArgs._AssetThumbnail;
	AssetItem = InArgs._AssetItem;

	IsSelected = InArgs._IsSelected;
	IsChecked = InArgs._IsChecked;
	IsAvailable = InArgs._IsAvailable;
	IsActive = InArgs._IsActive;

	OnOverrideThumbnailDelegate = InArgs._OnOverrideThumbnail;

	Thumbnail = GenerateThumbnailWidget();

	using namespace UE::MetaHuman::Private;

	constexpr float AssetViewWidgetsBorderPadding = 4.f;
	constexpr float AssetViewWidgetsShadowPadding = 5.f;
	constexpr float AssetViewWidgetsNameWidgetPadding = 8.f;
	constexpr float MaxHeightNameArea = 128.f;
	constexpr FLinearColor StateOverlayBorderColor = FLinearColor(0.015f, 0.015f, 0.015f, 1.f);

	ChildSlot
	.Padding(FMargin(0.0f, 0.0f, AssetViewWidgetsShadowPadding, AssetViewWidgetsShadowPadding))
		[
			// Drop shadow border
			SNew(SBorder)
			.Padding(FMargin(0.0f, 0.0f, AssetViewWidgetsShadowPadding, AssetViewWidgetsShadowPadding))
			.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.DropShadow"))
			[
				SNew(SOverlay)

				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.Padding(0)
					.BorderImage(this, &SMetaHumanCharacterAssetViewItem::GetNameAreaBackgroundImage)
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							// The remainder of the space is reserved for the name.
							SNew(SBox)
							.WidthOverride(ThumbnailSize)
							.HeightOverride(ThumbnailSize)
							.Padding(TileThumbnailPadding)
							[
								SNew(SOverlay)

								// The actual thumbnail
								+SOverlay::Slot()
								.Padding(1.f)
								[
									Thumbnail.ToSharedRef()
								]
										
								// Extra state
								+ SOverlay::Slot()
								.VAlign(VAlign_Bottom)
								.HAlign(HAlign_Left)
								[
									SNew(SBox)
									.MaxDesiredHeight(22.f)
									.HAlign(HAlign_Center)
									.VAlign(VAlign_Center)
									.Padding(2.f, 0.f, 0.f, 4.f)
									[
										SNew(SBorder)
										.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.Rounded.WhiteBrush")))
										.BorderBackgroundColor(StateOverlayBorderColor)
										.HAlign(HAlign_Center)
										.VAlign(VAlign_Center)
										.Visibility(this, &SMetaHumanCharacterAssetViewItem::GetStatesOverlayBorderVisibility)
										[
											SNew(SHorizontalBox)

											// Dirty state icon
											+SHorizontalBox::Slot()
											.Padding(1.f, 0.f)
											.AutoWidth()
											[
												SNew(SBox)
												.WidthOverride(14.f)
												.HeightOverride(16.f)
												[
													SNew(SImage)
													.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.ContentDirty"))
													.Visibility(this, &SMetaHumanCharacterAssetViewItem::GetDirtyIconVisibility)
												]
											]

											// Supported state icon
											+ SHorizontalBox::Slot()
											.Padding(1.f, 0.f)
											.AutoWidth()
											[
												SNew(SBox)
												.WidthOverride(16.f)
												.HeightOverride(16.f)
												[
													SNew(SImage)
													.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.ContentSupported"))
													.Visibility(this, &SMetaHumanCharacterAssetViewItem::GetAvailableIconVisibility)
												]
											]

											// Checked state icon
											+ SHorizontalBox::Slot()
											.Padding(1.f, 0.f)
											.AutoWidth()
											[
												SNew(SBox)
												.WidthOverride(14.f)
												.HeightOverride(16.f)
												[
													SNew(SImage)
													.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.ContentChecked"))
													.Visibility(this, &SMetaHumanCharacterAssetViewItem::GetCheckedIconVisibility)
												]
											]

											// Active state icon
											+ SHorizontalBox::Slot()
											.Padding(1.f, 0.f)
											.AutoWidth()
											[
												SNew(SBox)
												.WidthOverride(16.f)
												.HeightOverride(16.f)
												[
													SNew(SImage)
													.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.ContentActive"))
													.Visibility(this, &SMetaHumanCharacterAssetViewItem::GetActiveIconVisibility)
												]
											]
										]
									]
								]
							]
						]

						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(SBox)
							.Padding(AssetViewWidgetsNameWidgetPadding, AssetViewWidgetsNameWidgetPadding, 0.0f, 0.0f)
							.VAlign(VAlign_Top)
							.HAlign(HAlign_Left)
							.HeightOverride(TileTextSize)
							[
								SNew(STextBlock)
								.Font(FAppStyle::GetFontStyle("ContentBrowser.AssetTileViewNameFont"))
								.Text(FText::FromName(AssetItem->AssetData.AssetName))
								.OverflowPolicy(ETextOverflowPolicy::MultilineEllipsis)
								.ColorAndOpacity(this, &SMetaHumanCharacterAssetViewItem::GetNameAreaTextColor)
							]
						]
					]
				]
			]
		];
}

FReply SMetaHumanCharacterAssetViewItem::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		bDraggedOver = true;
	}

	return FReply::Unhandled();
}

void SMetaHumanCharacterAssetViewItem::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	bDraggedOver = false;
}

void SMetaHumanCharacterAssetViewItem::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	bDraggedOver = false;
}

FReply SMetaHumanCharacterAssetViewItem::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	bDraggedOver = true;
	return FReply::Handled();
}

FReply SMetaHumanCharacterAssetViewItem::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (bDraggedOver)
	{
		bDraggedOver = false;
	}

	return FReply::Unhandled();
}

TSharedRef<SWidget> SMetaHumanCharacterAssetViewItem::GenerateThumbnailWidget()
{
	constexpr FLinearColor ThumbnailBackgrounColor = FLinearColor(0.01f, 0.01f, 0.01f, 1.f);
	TSharedPtr<SWidget> ThumbnailWidget = 
		SNew(SBorder)
		.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.Rounded.WhiteBrush")))
		.BorderBackgroundColor(ThumbnailBackgrounColor)
		.Padding(-1.f, -1.f, -1.f, 0.f)
		[
			SNew(SImage)
			.Image(FAppStyle::GetDefaultBrush())
		];

	if (!AssetItem.IsValid() || !AssetThumbnail.IsValid())
	{
		return ThumbnailWidget.ToSharedRef();
	}

	OnOverrideThumbnailDelegate.ExecuteIfBound(AssetItem);

	const UObject* AssetItemObject = AssetItem->AssetData.GetAsset();
	if (AssetItem->ThumbnailImageOverride.IsValid() && IsValid(AssetItemObject))
	{
		const FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
		const TSharedPtr<IAssetTypeActions> AssetTypeActions = AssetToolsModule.Get().GetAssetTypeActionsForClass(AssetItemObject->GetClass()).Pin();
		FLinearColor AssetColor = FLinearColor::White;
		if (AssetTypeActions.IsValid())
		{
			AssetColor = AssetTypeActions->GetTypeColor();
		}

		ThumbnailWidget =
			SNew(SOverlay)

			// Thumbnail image section
			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.Rounded.WhiteBrush")))
				.BorderBackgroundColor(ThumbnailBackgrounColor)
				.Padding(-1.f, -1.f, -1.f, 0.f)
				[
					SNew(SImage)
					.Image(AssetItem->ThumbnailImageOverride->GetSlateBrush())
				]
			]

			// Color strip section
			+ SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Bottom)
			[
				SNew(SBox)
				.HeightOverride(2.f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor(AssetColor)
				]
			];
	}
	else
	{
		FAssetThumbnailConfig ThumbnailConfig;
		ThumbnailConfig.bAllowFadeIn = true;
		ThumbnailConfig.bAllowRealTimeOnHovered = false; // we use our own OnMouseEnter/Leave for logical asset item
		ThumbnailConfig.bAllowAssetSpecificThumbnailOverlay = true;
		ThumbnailConfig.bUseRoundAssetChip = true;
		ThumbnailConfig.bShowAssetChip = true;
		ThumbnailConfig.bAllowAssetStatusThumbnailOverlay = true;
		ThumbnailConfig.AssetChipBorderImageOverride = TAttribute<const FSlateBrush*>::CreateSP(this, &SMetaHumanCharacterAssetViewItem::GetAssetAreaOverlayBackgroundImage);

		ThumbnailWidget = 
			SNew(SBorder)
			.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.Rounded.WhiteBrush")))
			.BorderBackgroundColor(ThumbnailBackgrounColor)
			.Padding(-1.f, -1.f, -1.f, 0.f)
			[
				AssetThumbnail->MakeThumbnailWidget(ThumbnailConfig)
			];

		// Use the same tooltip as the Thumbnail
		if (const TSharedPtr<IToolTip>& ThumbnailTooltip = ThumbnailWidget->GetToolTip())
		{
			SetToolTip(ThumbnailTooltip);
		}
	}

	return ThumbnailWidget.ToSharedRef();
}

const FSlateBrush* SMetaHumanCharacterAssetViewItem::GetAssetAreaOverlayBackgroundImage() const
{
	const bool bIsSelected = IsSelected.IsBound() ? IsSelected.Execute() : false;
	const bool bIsHoveredOrDraggedOver = IsHovered() || bDraggedOver || (Thumbnail.IsValid() && Thumbnail->IsHovered());
	if (bIsSelected && bIsHoveredOrDraggedOver)
	{
		static const FLazyName SelectedHover("ContentBrowser.AssetTileItem.AssetBorderSelectedHoverBackground");
		return FAppStyle::Get().GetBrush(SelectedHover);
	}
	else if (bIsSelected)
	{
		static const FLazyName Selected("ContentBrowser.AssetTileItem.AssetBorderSelectedBackground");
		return FAppStyle::Get().GetBrush(Selected);
	}
	else if (bIsHoveredOrDraggedOver)
	{
		static const FLazyName Hovered("ContentBrowser.AssetTileItem.AssetBorderHoverBackground");
		return FAppStyle::Get().GetBrush(Hovered);
	}
	else
	{
		static const FLazyName Normal("AssetThumbnail.AssetBorder");
		return FAppStyle::Get().GetBrush(Normal);
	}
}

const FSlateBrush* SMetaHumanCharacterAssetViewItem::GetNameAreaBackgroundImage() const
{
	const FName SelectedHover = "ContentBrowser.AssetTileItem.AssetContentSelectedHoverBackground";
	const FName Selected = "ContentBrowser.AssetTileItem.AssetContentSelectedBackground";
	const FName Hovered = "ContentBrowser.AssetTileItem.AssetContentHoverBackground";
	const FName Normal = "ContentBrowser.AssetTileItem.AssetContent";

	const bool bIsSelected = IsSelected.IsBound() ? IsSelected.Execute() : false;
	const bool bIsHoveredOrDraggedOver = IsHovered() || bDraggedOver || (Thumbnail.IsValid() && Thumbnail->IsHovered());
	if (bIsSelected && bIsHoveredOrDraggedOver)
	{
		return FAppStyle::Get().GetBrush(SelectedHover);
	}
	else if (bIsSelected)
	{
		return FAppStyle::Get().GetBrush(Selected);
	}
	else if (bIsHoveredOrDraggedOver)
	{
		return FAppStyle::Get().GetBrush(Hovered);
	}
	else
	{
		return FAppStyle::Get().GetBrush(Normal);
	}
}

FSlateColor SMetaHumanCharacterAssetViewItem::GetNameAreaTextColor() const
{
	const bool bIsSelected = IsSelected.IsBound() ? IsSelected.Execute() : false;
	const bool bIsHoveredOrDraggedOver = IsHovered() || bDraggedOver || (Thumbnail.IsValid() && Thumbnail->IsHovered());
	if (bIsSelected || bIsHoveredOrDraggedOver)
	{
		return FStyleColors::White;
	}

	return FSlateColor::UseForeground();
}

bool SMetaHumanCharacterAssetViewItem::IsItemDirty() const
{
	bool bIsDirty = false;
	const UObject* AssetObject = AssetItem.IsValid() ? AssetItem->AssetData.GetAsset() : nullptr;
	if (AssetObject)
	{
		const UPackage* AssetPackage = AssetObject->GetPackage();
		bIsDirty = AssetPackage && AssetPackage->IsDirty();
	}

	return bIsDirty;
}

bool SMetaHumanCharacterAssetViewItem::IsItemChecked() const
{
	return IsChecked.IsBound() && IsChecked.Execute(AssetItem);
}

bool SMetaHumanCharacterAssetViewItem::IsItemAvailable() const
{
	bool bIsAvailable = true;
	if (IsAvailable.IsBound())
	{
		bIsAvailable = IsAvailable.Execute(AssetItem);
	}

	return bIsAvailable;
}

bool SMetaHumanCharacterAssetViewItem::IsItemActive() const
{
	return IsActive.IsBound() && IsActive.Execute(AssetItem);
}

EVisibility SMetaHumanCharacterAssetViewItem::GetDirtyIconVisibility() const
{
	return IsItemDirty() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SMetaHumanCharacterAssetViewItem::GetCheckedIconVisibility() const
{
	return IsItemChecked() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SMetaHumanCharacterAssetViewItem::GetAvailableIconVisibility() const
{
	return IsItemAvailable() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility SMetaHumanCharacterAssetViewItem::GetActiveIconVisibility() const
{
	return IsItemActive() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SMetaHumanCharacterAssetViewItem::GetStatesOverlayBorderVisibility() const
{
	const bool bIsVisible =
		IsItemDirty() ||
		IsItemChecked() ||
		!IsItemAvailable() ||
		IsItemActive();

	return bIsVisible ? EVisibility::Visible : EVisibility::Hidden;
}

SMetaHumanCharacterEditorAssetsView::SMetaHumanCharacterEditorAssetsView()
	: ListItems(MakeShared<UE::Slate::Containers::TObservableArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>>>())
{
}

SMetaHumanCharacterEditorAssetsView::~SMetaHumanCharacterEditorAssetsView()
{
	for (const FMetaHumanCharacterAssetsSection& Section : Sections)
	{
		FMetaHumanCharacterAssetObserver::Get().UnsubscribeFromObserver(Section.SlotName, SubscriberHandle);
	}
}

void SMetaHumanCharacterEditorAssetsView::Construct(const FArguments& InArgs)
{
	using namespace UE::MetaHuman::Private;

	Sections = InArgs._Sections;
	SelectionMode = InArgs._SelectionMode;
	bAllowDragging = InArgs._AllowDragging;
	bAllowDropping = InArgs._AllowDropping;
	bHasVirtualFolder = InArgs._HasVirtualFolder;
	SelectionMode = InArgs._SelectionMode;
	ExcludedObjects = InArgs._ExcludedObjects;

	OnOverrideThumbnailDelegate = InArgs._OnOverrideThumbnail;
	OnProcessDroppedItemDelegate = InArgs._OnProcessDroppedItem;
	OnPopulateItemsDelegate = InArgs._OnPopulateItems;
	OnSelectionChangedDelegate = InArgs._OnSelectionChanged;
	OnItemActivatedDelegate = InArgs._OnItemActivated;

	IsItemCompatible = InArgs._IsItemCompatible;
	IsItemChecked = InArgs._IsItemChecked;
	IsItemAvailable = InArgs._IsItemAvailable;
	IsItemActive = InArgs._IsItemActive;

	AssetThumbnailPool = MakeShared<FAssetThumbnailPool>(ThumbnailPoolSize);

	for (const FMetaHumanCharacterAssetsSection& Section : Sections)
	{
		FMetaHumanCharacterAssetObserver::Get().StartObserving(FName(Section.ContentDirectoryToMonitor.Path));
		SubscriberHandle = FMetaHumanCharacterAssetObserver::Get().SubscribeToObserver(
			FName(Section.ContentDirectoryToMonitor.Path),
			FOnObservedDirectoryChanged::CreateSPLambda(this,
				[this](const FMetaHumanObserverChanges& InChanges)
				{
					PopulateListItems(InChanges);
				}));
	}

	ChildSlot
		[
			SNew(SVerticalBox)

			+SVerticalBox::Slot()
			.MaxHeight(320.f)
			.AutoHeight()
			[
				SAssignNew(TileView, STileView<TSharedPtr<FMetaHumanCharacterAssetViewItem>>)
				.Visibility(InArgs._Visibility)
				.SelectionMode(SelectionMode)
				.ListItemsSource(ListItems)
				.ItemWidth(TileSize)
				.ItemHeight(TileSize + TileTextSize)
				.ItemAlignment(EListItemAlignment::LeftAligned)
				.OnGenerateTile(this, &SMetaHumanCharacterEditorAssetsView::OnGenerateTile)
				.OnMouseButtonDoubleClick(OnItemActivatedDelegate)
				.OnSelectionChanged(OnSelectionChangedDelegate)
			]

			+ SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(4.f)
			.AutoHeight()
			[
				SNew(SBox)
				.MinDesiredHeight(40.f)
				.Visibility(this, &SMetaHumanCharacterEditorAssetsView::GetDroppingAreaVisibility)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text(FText::FromString("Drag a Folder or compatible Asset here."))
					.Font(IDetailLayoutBuilder::GetDetailFontItalic())
					.ColorAndOpacity(FStyleColors::AccentGray)
					.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
				]
			]
		];

	PopulateListItems({});
}

void SMetaHumanCharacterEditorAssetsView::PopulateListItems(const FMetaHumanObserverChanges& InChanges)
{
	TArray<FMetaHumanCharacterAssetViewItem> Items;
	if (OnPopulateItemsDelegate.IsBound())
	{
		for (const FMetaHumanCharacterAssetsSection& Section : Sections)
		{
			Items.Append(OnPopulateItemsDelegate.Execute(Section, InChanges));
		}
	}

	if (!VirtualFolderItems.IsEmpty())
	{
		Items.Append(VirtualFolderItems);
	}

	ListItems->Reset(Items.Num());
	for (const FMetaHumanCharacterAssetViewItem& Item : Items)
	{
		if (IsAssetFiltered(Item.AssetData))
		{
			ListItems->Add(MakeShared<FMetaHumanCharacterAssetViewItem>(Item.AssetData, Item.SlotName, Item.PaletteItemKey, AssetThumbnailPool));
		}
	}
}

void SMetaHumanCharacterEditorAssetsView::SetFilter(const FText& InNewSearchText)
{
	if (InNewSearchText.IsEmptyOrWhitespace())
	{
		SearchText.Empty();
	}
	else
	{
		SearchText = InNewSearchText.ToString();
	}

	PopulateListItems({});
}

void SMetaHumanCharacterEditorAssetsView::ClearSelection()
{
	if (TileView.IsValid())
	{
		TileView->ClearSelection();
	}
}

TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SMetaHumanCharacterEditorAssetsView::GetSelectedItems() const
{
	return TileView->GetSelectedItems();
}

TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SMetaHumanCharacterEditorAssetsView::GetItems() const
{
	TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> Items;
	if (TileView.IsValid())
	{
		Items = TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>>(TileView->GetItems().GetData(), TileView->GetItems().Num());
	}

	return Items;
}

void SMetaHumanCharacterEditorAssetsView::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	bDraggedOver = true;
}

void SMetaHumanCharacterEditorAssetsView::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	bDraggedOver = false;
}
FReply SMetaHumanCharacterEditorAssetsView::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (!bDraggedOver)
	{
		bDraggedOver = true;
	}

	return FReply::Unhandled();
}

FReply SMetaHumanCharacterEditorAssetsView::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	bDraggedOver = false;

	TSharedPtr<FAssetDragDropOp> AssetDragDropOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (!AssetDragDropOperation.IsValid() || !bAllowDragging)
	{
		return FReply::Handled();
	}

	const TArray<FAssetData>& AssetDataArray = AssetDragDropOperation->GetAssets();
	for (const FAssetData& AssetData : AssetDataArray)
	{
		if (!AssetData.IsValid() || Sections.IsEmpty())
		{
			continue;
		}

		UObject* AssetObject = AssetData.GetAsset();
		FAssetData ProcessedAssetData = AssetData;
		if (OnProcessDroppedItemDelegate.IsBound())
		{
			AssetObject = OnProcessDroppedItemDelegate.Execute(AssetData);
			ProcessedAssetData = FAssetData(AssetObject);
		}

		if (!AssetObject || ExcludedObjects.Contains(AssetObject))
		{
			continue;
		}

		const bool bIsOfFilteredClass = Algo::AnyOf(Sections, [AssetObject](const FMetaHumanCharacterAssetsSection& Section)
			{
				return Section.ClassesToFilter.Contains(AssetObject->GetClass());
			});

		const TSharedRef<FMetaHumanCharacterAssetViewItem> NewAssetItem = MakeShared<FMetaHumanCharacterAssetViewItem>(ProcessedAssetData, Sections[0].SlotName, FMetaHumanPaletteItemKey(), AssetThumbnailPool);
		const bool bIsCompatible = IsItemCompatible.IsBound() && IsItemCompatible.Execute(NewAssetItem, Sections[0]);
		if (!bIsOfFilteredClass && !bIsCompatible)
		{
			continue;
		}

		bool bIsAlreadyContained = false;
		bIsAlreadyContained |= VirtualFolderItems.ContainsByPredicate([AssetObject](const FMetaHumanCharacterAssetViewItem& Item)
			{
				return Item.AssetData.GetAsset() == AssetObject;
			});

		bIsAlreadyContained |= ListItems->ContainsByPredicate([AssetObject](const TSharedPtr<FMetaHumanCharacterAssetViewItem>& Item)
			{
				return Item.IsValid() && Item->AssetData.GetAsset() == AssetObject;
			}) > 0;

		if(bIsAlreadyContained)
		{ 
			continue;
		}

		if (bHasVirtualFolder)
		{
			VirtualFolderItems.Add(NewAssetItem.Get());
		}
		else
		{
			MoveAssetToSectionFolder(ProcessedAssetData, Sections[0]);
		}
	}

	PopulateListItems({});
	return FReply::Handled();
}

bool SMetaHumanCharacterEditorAssetsView::IsAssetFiltered(const FAssetData& InAssetData) const
{
	bool bIsFiltered = true;
	if (!SearchText.IsEmpty())
	{
		bIsFiltered &= InAssetData.AssetName.ToString().Contains(SearchText);
	}

	if (!ExcludedObjects.IsEmpty())
	{
		bIsFiltered &= !ExcludedObjects.ContainsByPredicate(
			[InAssetData](const TWeakObjectPtr<UObject>& Object)
			{
				return Object.IsValid() && Object == InAssetData.GetAsset();
			});
	}

	return bIsFiltered;
}

TSharedRef<ITableRow> SMetaHumanCharacterEditorAssetsView::OnGenerateTile(TSharedPtr<FMetaHumanCharacterAssetViewItem> InItem, const TSharedRef<STableViewBase>& OwnerTable) const
{
	using namespace UE::MetaHuman::Private;

	if (!ensure(InItem.IsValid()))
	{
		return SNew(STableRow<TSharedPtr<FMetaHumanCharacterAssetViewItem>>, OwnerTable);
	}
	
	const TSharedRef<FAssetThumbnail> AssetThumbnail = InItem->Thumbnail.ToSharedRef();
	AssetThumbnail->GetViewportRenderTargetTexture();

	TSharedPtr<STableRow<TSharedPtr<FMetaHumanCharacterAssetViewItem>>> TableRowWidget;
	SAssignNew(TableRowWidget, STableRow<TSharedPtr<FMetaHumanCharacterAssetViewItem>>, OwnerTable)
		.Style(FMetaHumanCharacterEditorStyle::Get(), "MetaHumanCharacterEditorTools.AssetView")
		.Padding(4.f)
		.Cursor(bAllowDragging ? EMouseCursor::GrabHand : EMouseCursor::Default)
		.OnDragDetected(this, &SMetaHumanCharacterEditorAssetsView::OnDraggingAssetItem);

	TSharedRef<SMetaHumanCharacterAssetViewItem> Item =
		SNew(SMetaHumanCharacterAssetViewItem)
		.AssetItem(InItem)
		.AssetThumbnail(AssetThumbnail)
		.IsSelected(FIsSelected::CreateSP(TableRowWidget.Get(), &STableRow<TSharedPtr<FMetaHumanCharacterAssetViewItem>>::IsSelected))
		.IsChecked(IsItemChecked)
		.IsAvailable(IsItemAvailable)
		.IsActive(IsItemActive)
		.OnOverrideThumbnail(OnOverrideThumbnailDelegate);

	TableRowWidget->SetContent(Item);
	return TableRowWidget.ToSharedRef();
}

FReply SMetaHumanCharacterEditorAssetsView::OnDraggingAssetItem(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) const 
{
	if (bAllowDragging && MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SelectedItems = GetSelectedItems();
		if (SelectedItems.Num() > 0)
		{
			const TSharedPtr<FMetaHumanCharacterAssetViewItem> FirstSelectedItem = SelectedItems[0];
			const FAssetData& AssetData = FirstSelectedItem->AssetData;

			const TSharedRef<FAssetDragDropOp> DragDropOp = FMetaHumanCharacterAssetViewItemDragDropOp::New(AssetData, nullptr, FirstSelectedItem);
			return FReply::Handled().BeginDragDrop(DragDropOp);
		}
	}

	return FReply::Unhandled();
}

EVisibility SMetaHumanCharacterEditorAssetsView::GetDroppingAreaVisibility() const
{
	return bAllowDropping && bDraggedOver ? EVisibility::Visible : EVisibility::Collapsed;
}

void SMetaHumanCharacterEditorAssetsView::MoveAssetToSectionFolder(const FAssetData& AssetData, const FMetaHumanCharacterAssetsSection& Section)
{
	UObject* AssetObject = AssetData.GetAsset();
	const FString& FolderPath = Section.ContentDirectoryToMonitor.Path;
	FString LocalFolderPath;
	if (!AssetObject || !FPackageName::TryConvertGameRelativePackagePathToLocalPath(FolderPath, LocalFolderPath))
	{
		return;
	}

	if (!IFileManager::Get().DirectoryExists(*LocalFolderPath))
	{
		return;
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	const UPackage* TransientPackage = GetTransientPackage();
	const FString AssetName = AssetObject->GetName();

	if (AssetObject->GetPackage() == TransientPackage)
	{
		AssetObject->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		UObject* NewSaved = AssetTools.DuplicateAsset(AssetName, FolderPath, AssetObject);
	}
	else
	{
		const FAssetRenameData RenameData(AssetObject, FolderPath, AssetName);
		AssetTools.RenameAssets({ RenameData });
	}
}

SMetaHumanCharacterEditorAssetViewsPanel::~SMetaHumanCharacterEditorAssetViewsPanel()
{
	const FName MenuName = GetSettingsMenuName();

	UToolMenus* ToolMenus = UToolMenus::Get();
	if (ToolMenus->IsMenuRegistered(MenuName))
	{
		ToolMenus->RemoveMenu(MenuName);
	}
}

void SMetaHumanCharacterEditorAssetViewsPanel::Construct(const FArguments& InArgs)
{
	AssetViewSections = InArgs._AssetViewSections;
	ExcludedObjects = InArgs._ExcludedObjects;
	VirtualFolderClassesToFilter = InArgs._VirtualFolderClassesToFilter;

	bAllowDragging = InArgs._AllowDragging;
	bAllowSlots = InArgs._AllowSlots;
	bAllowMultiSelection = InArgs._AllowMultiSelection;
	bAllowSlotMultiSelection = InArgs._AllowSlotMultiSelection;

	OnOverrideSlotNameDelegate = InArgs._OnOverrideSlotName;
	OnOverrideThumbnailDelegate = InArgs._OnOverrideThumbnail;
	OnProcessDroppedItemDelegate = InArgs._OnProcessDroppedItem;
	OnPopulateAssetViewsItemsDelegate = InArgs._OnPopulateAssetViewsItems;
	OnSelectionChangedDelegate = InArgs._OnSelectionChanged;
	OnItemActivatedDelegate = InArgs._OnItemActivated;

	IsItemCompatible = InArgs._IsItemCompatible;
	IsItemChecked = InArgs._IsItemChecked;
	IsItemAvailable = InArgs._IsItemAvailable;
	IsItemActive = InArgs._IsItemActive;

	ChildSlot
		[
			SNew(SVerticalBox)

			// Toolbar section
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				// Search Box section
				+SHorizontalBox::Slot()
				.Padding(2.f, 0.f)
				[
					SAssignNew(SearchBox, SSearchBox)
					.OnTextChanged(this, &SMetaHumanCharacterEditorAssetViewsPanel::OnSearchBoxTextChanged)
				]

				// Settings button section
				+ SHorizontalBox::Slot()
				.Padding(2.f, 0.f)
				.AutoWidth()
				[
					SNew(SComboButton)
					.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
					.HasDownArrow(true)
					.OnGetMenuContent(this, &SMetaHumanCharacterEditorAssetViewsPanel::GenerateSettingsMenuWidget)
					.ButtonContent()
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					]
				]
			]

			// Asset Views section
			+ SVerticalBox::Slot()
			.Padding(2.f, 6.f)
			.AutoHeight()
			[
				SAssignNew(AssetViewSlotsBox, SVerticalBox)
			]
		];

	MakeAssetViewsPanel();
}

TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SMetaHumanCharacterEditorAssetViewsPanel::GetSelectedItems() const
{
	TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SelectedItems;
	for (const TSharedPtr<SMetaHumanCharacterEditorAssetsView>& AssetView : AssetViews)
	{
		if (!AssetView.IsValid())
		{
			continue;
		}

		TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> Items = AssetView->GetSelectedItems();
		if (Items.IsEmpty())
		{
			continue;
		}

		SelectedItems.Append(Items);
	}

	return SelectedItems;
}

TSharedPtr<SMetaHumanCharacterEditorAssetsView> SMetaHumanCharacterEditorAssetViewsPanel::GetOwnerAssetView(TSharedPtr<FMetaHumanCharacterAssetViewItem> InSelectedItem) const
{
	for (const TSharedPtr<SMetaHumanCharacterEditorAssetsView>& AssetView : AssetViews)
	{
		if (!AssetView.IsValid())
		{
			continue;
		}

		const TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> Items = AssetView->GetItems();
		if (Items.Contains(InSelectedItem))
		{
			return AssetView;
		}
	}

	return nullptr;
}

void SMetaHumanCharacterEditorAssetViewsPanel::RequestRefresh()
{
	if (!RefreshAssetViewsTimerHandle.IsValid())
	{
		RefreshAssetViewsTimerHandle = GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateSP(this, &SMetaHumanCharacterEditorAssetViewsPanel::Refresh));
	}
}

void SMetaHumanCharacterEditorAssetViewsPanel::MakeAssetViewsPanel()
{
	if (!AssetViewSlotsBox.IsValid())
	{
		return;
	}

	AssetViewSlotsBox->ClearChildren();
	AssetViews.Empty();

	PopulateSlotNames();

	for (const FName& SlotName : AssetViewsSlotNames)
	{
		AssetViewSlotsBox->AddSlot()
			.AutoHeight()
			[
				GenerateAssetViewsSlot(SlotName)
			];
	}
}

TSharedRef<SWidget> SMetaHumanCharacterEditorAssetViewsPanel::GenerateAssetViewsSlot(const FName& SlotName)
{
	const FName GenericSlotName = FName(TEXT("Others"));
	const FName FullSlotName = OnOverrideSlotNameDelegate.IsBound() ? OnOverrideSlotNameDelegate.Execute(SlotName) : SlotName;
	TArray<FMetaHumanCharacterAssetsSection> Sections = GetSectionsBySlotName(SlotName);

	// Add individual assets section
	FMetaHumanCharacterAssetsSection IndividualAssetsSection;
	IndividualAssetsSection.SlotName = SlotName;
	IndividualAssetsSection.ContentDirectoryToMonitor.Path = TEXT("Individual Assets");
	IndividualAssetsSection.ClassesToFilter = VirtualFolderClassesToFilter;
	IndividualAssetsSection.bAllowAssetDropping = true;

	const TSharedRef<SVerticalBox> AssetViewsBox = SNew(SVerticalBox);
	TSharedPtr<SWidget> AssetViewsSlotWidget = AssetViewsBox;
	if (bAllowSlots)
	{
		SAssignNew(AssetViewsSlotWidget, SMetaHumanCharacterEditorToolPanel)
			.Label(FText::FromName(FullSlotName != NAME_None ? FullSlotName : GenericSlotName))
			.HierarchyLevel(EMetaHumanCharacterEditorPanelHierarchyLevel::Top)
			.IconBrush(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.LoadPipelineTools")))
			.RoundedBorders(false)
			.HeaderContent()
			[
				GenerateSectionToolbar()
			]
			.Content()
			[
				AssetViewsBox
			];
	}

	bool bHasVirtualFolder = true;
	if (bSingleFolder)
	{
		// Add a single asset view for all sections
		AssetViewsBox->AddSlot()
			.Padding(-6.f, -4.f)
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorToolPanel)
				.HierarchyLevel(EMetaHumanCharacterEditorPanelHierarchyLevel::Middle)
				.Label(FText::FromString(TEXT("All Assets")))
				.RoundedBorders(!bAllowSlots)
				.Padding(8.f)
				.HeaderContent()
				[
					GenerateSectionToolbar()
				]
				.Content()
				[
					GenerateAssetView(Sections, bHasVirtualFolder)
				]
			];

		// Add the individual asset folder as separated
		AssetViewsBox->AddSlot()
			.Padding(-6.f, -4.f)
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorToolPanel)
				.HierarchyLevel(EMetaHumanCharacterEditorPanelHierarchyLevel::Middle)
				.Label(FText::FromString(IndividualAssetsSection.ContentDirectoryToMonitor.Path))
				.RoundedBorders(!bAllowSlots)
				.Padding(8.f)
				.HeaderContent()
				[
					GenerateSectionToolbar()
				]
				.Content()
				[
					GenerateAssetView({ IndividualAssetsSection }, bHasVirtualFolder)
				]
			];
	}
	else
	{
		// Gather all sections before iterating
		Sections.Add(IndividualAssetsSection);
		for (const FMetaHumanCharacterAssetsSection& Section : Sections)
		{
			const FString FolderName = Section.ContentDirectoryToMonitor.Path;
			const FSlateBrush* FolderIcon = FolderName != TEXT("Individual Assets") ? FAppStyle::Get().GetBrush(TEXT("Icons.FolderClosed")) : nullptr;
			bHasVirtualFolder = FolderName == TEXT("Individual Assets");

			AssetViewsBox->AddSlot()
				.Padding(-6.f, -4.f)
				.AutoHeight()
				[
					SNew(SMetaHumanCharacterEditorToolPanel)
					.HierarchyLevel(EMetaHumanCharacterEditorPanelHierarchyLevel::Middle)
					.IconBrush(FolderIcon)
					.Label(FText::FromString(FolderName))
					.RoundedBorders(!bAllowSlots)
					.Padding(8.f)
					.HeaderContent()
					[
						GenerateSectionToolbar()
					]
					.Content()
					[
						GenerateAssetView({ Section }, bHasVirtualFolder)
					]
				];
		}
	}

	return AssetViewsSlotWidget.ToSharedRef();
}

TSharedRef<SWidget> SMetaHumanCharacterEditorAssetViewsPanel::GenerateAssetView(const TArray<FMetaHumanCharacterAssetsSection>& Sections, bool bHasVirtualFolder)
{
	const bool bAllowDropping = Algo::AllOf(Sections, [](const FMetaHumanCharacterAssetsSection& Section)
		{
			return Section.bAllowAssetDropping;
		});

	const TSharedRef<SMetaHumanCharacterEditorArrowButton> ArrowButton = SNew(SMetaHumanCharacterEditorArrowButton);
	const TSharedRef<SMetaHumanCharacterEditorAssetsView> NewAssetView =
		SNew(SMetaHumanCharacterEditorAssetsView)
		.Sections(Sections)
		.ExcludedObjects(ExcludedObjects)
		.SelectionMode(bAllowMultiSelection ? ESelectionMode::Multi : ESelectionMode::Single)
		.AllowDragging(bAllowDragging)
		.AllowDropping(bAllowDropping)
		.HasVirtualFolder(bHasVirtualFolder)
		.OnOverrideThumbnail(OnOverrideThumbnailDelegate)
		.OnProcessDroppedItem(OnProcessDroppedItemDelegate)
		.IsItemCompatible(IsItemCompatible)
		.IsItemChecked(IsItemChecked)
		.IsItemAvailable(IsItemAvailable)
		.IsItemActive(IsItemActive)
		.OnPopulateItems(OnPopulateAssetViewsItemsDelegate)
		.OnSelectionChanged(this, &SMetaHumanCharacterEditorAssetViewsPanel::OnItemSelectionChanged)
		.OnItemActivated(OnItemActivatedDelegate)
		.Visibility_Lambda([ArrowButton]()
			{
				return ArrowButton->IsExpanded() ? EVisibility::Visible : EVisibility::Collapsed;
			});


	AssetViews.Add(NewAssetView);
	return NewAssetView;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorAssetViewsPanel::GenerateSectionToolbar() const
{
	const TSharedRef<SWidget> ToolbarWidget =
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			[
				SNew(SImage)
				.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.LoadedLayer")))
			]
		];

	return ToolbarWidget;
}

TSharedRef<SWidget> SMetaHumanCharacterEditorAssetViewsPanel::GenerateSettingsMenuWidget()
{
	const FName MenuName = GetSettingsMenuName();

	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus->IsMenuRegistered(MenuName))
	{
		UToolMenu* Menu = ToolMenus->RegisterMenu(MenuName);
		FToolMenuSection& Section = Menu->AddSection("OptionsSection", LOCTEXT("OptionsSection", "Options"));

		Section.AddMenuEntry
		(
			TEXT("Single Folder"),
			LOCTEXT("AssetViewsPanel_SingleFolderOption_Label", "Single Folder"),
			LOCTEXT("AssetViewsPanel_SingleFolderOption_Tooltip", "Show/Hide assets under a single folder"),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorAssetViewsPanel::ToggleSingleFolder),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]() { return bSingleFolder; })
			),
			EUserInterfaceActionType::ToggleButton
		);

		Section.AddMenuEntry
		(
			TEXT("Refresh Thumbnails"),
			LOCTEXT("AssetViewsPanel_Refresh Thumbnails_Label", "Refresh Thumbnails"),
			LOCTEXT("AssetViewsPanel_Refresh Thumbnails_Tooltip", "Refresh Thumbnails"),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorAssetViewsPanel::RequestRefresh)
			),
			EUserInterfaceActionType::Button
		);

		Section.AddMenuEntry
		(
			TEXT("Open Project Settings"),
			LOCTEXT("AssetViewsPanel_OpenProjectSettingsOption_Label", "Open Project Settings"),
			LOCTEXT("AssetViewsPanel_OpenProjectSettingsOption_Tooltip", "Open Project Settings"),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorAssetViewsPanel::OpenProjectSettings)
			),
			EUserInterfaceActionType::Button
		);
	}

	FToolMenuContext Context;
	UToolMenu* Menu = ToolMenus->GenerateMenu(MenuName, Context);

	return ToolMenus->GenerateWidget(Menu);
}

void SMetaHumanCharacterEditorAssetViewsPanel::PopulateSlotNames()
{
	AssetViewsSlotNames.Reset();
	if (AssetViewSections.Get().IsEmpty() || !bAllowSlots)
	{
		AssetViewsSlotNames.AddUnique(NAME_None);
	}
	else
	{
		for (const FMetaHumanCharacterAssetsSection& Section : AssetViewSections.Get())
		{
			AssetViewsSlotNames.AddUnique(Section.SlotName);
		}
	}
}

TArray<FMetaHumanCharacterAssetsSection> SMetaHumanCharacterEditorAssetViewsPanel::GetSectionsBySlotName(const FName& SlotName) const
{
	TArray<FMetaHumanCharacterAssetsSection> Sections;
	for (const FMetaHumanCharacterAssetsSection& Section : AssetViewSections.Get())
	{
		if (Section.SlotName == SlotName)
		{
			Sections.AddUnique(Section);
		}
	}

	return Sections;
}

void SMetaHumanCharacterEditorAssetViewsPanel::OnSearchBoxTextChanged(const FText& InText)
{
	for (const TSharedPtr<SMetaHumanCharacterEditorAssetsView>& AssetView : AssetViews)
	{
		if (AssetView.IsValid())
		{
			AssetView->SetFilter(InText);
		}
	}
}

void SMetaHumanCharacterEditorAssetViewsPanel::OnItemSelectionChanged(TSharedPtr<FMetaHumanCharacterAssetViewItem> InSelectedItem, ESelectInfo::Type InSelectInfo)
{
	if (InSelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	if (!bAllowSlotMultiSelection)
	{
		for (const TSharedPtr<SMetaHumanCharacterEditorAssetsView>& AssetView : AssetViews)
		{
			if (!AssetView.IsValid())
			{
				continue;
			}

			const TArray<TSharedPtr<FMetaHumanCharacterAssetViewItem>> SelectedItems = AssetView->GetSelectedItems();
			const bool bIsSelectedItemInAssetView = SelectedItems.ContainsByPredicate(
				[InSelectedItem](const TSharedPtr<FMetaHumanCharacterAssetViewItem>& SelectedItem)
				{
					return SelectedItem->AssetData == InSelectedItem->AssetData;
				});

			if (bIsSelectedItemInAssetView || SelectedItems.IsEmpty())
			{
				continue;
			}

			AssetView->ClearSelection();
		}
	}

	OnSelectionChangedDelegate.ExecuteIfBound(InSelectedItem, InSelectInfo);
}

void SMetaHumanCharacterEditorAssetViewsPanel::OpenProjectSettings()
{
	const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (MetaHumanEditorSettings)
	{
		ISettingsModule& SettingsModule = FModuleManager::GetModuleChecked<ISettingsModule>("Settings");
		SettingsModule.ShowViewer(
			MetaHumanEditorSettings->GetContainerName(), 
			MetaHumanEditorSettings->GetCategoryName(), 
			MetaHumanEditorSettings->GetSectionName());
	}
}

void SMetaHumanCharacterEditorAssetViewsPanel::ToggleSingleFolder()
{
	bSingleFolder = !bSingleFolder;

	RequestRefresh();
}

void SMetaHumanCharacterEditorAssetViewsPanel::Refresh()
{
	RefreshAssetViewsTimerHandle.Invalidate();

	MakeAssetViewsPanel();
}

#undef LOCTEXT_NAMESPACE
