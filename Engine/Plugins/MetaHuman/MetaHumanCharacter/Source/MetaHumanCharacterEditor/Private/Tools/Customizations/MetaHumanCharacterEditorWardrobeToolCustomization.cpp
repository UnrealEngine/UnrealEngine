// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorWardrobeToolCustomization.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterAssetObserver.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorWardrobeSettings.h"
#include "Tools/MetaHumanCharacterEditorWardrobeTools.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Styling/AppStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STileView.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Filters/SFilterSearchBox.h"
#include "AssetThumbnail.h"
#include "Algo/Transform.h"
#include "Logging/StructuredLog.h"
#include "Misc/PackageName.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

namespace UE::MetaHuman::Private
{
	static constexpr float TileThumbnailSize = 64.0f;
	static constexpr float MiniImageSize = 16.0f;
	static constexpr float TileTextSize = 20.0f;
	static constexpr int32 ThumbnailPoolSize = 128;

	TArray<FMetaHumanCharacterWardrobeAssetsSection> GetObserverSections(const UMetaHumanCharacter* InCharacter, TObjectPtr<const UMetaHumanCharacterPipelineSpecification> InSpec)
	{
		// TODO: Sort this by targeted filter, if possible.
		TArray<FMetaHumanCharacterWardrobeAssetsSection> Sections;

		const UMetaHumanCharacterEditorWardrobeSettings* WardrobeSettings = GetDefault<UMetaHumanCharacterEditorWardrobeSettings>();

		// Add editor predefined paths
		for (const FMetaHumanCharacterWardrobeAssetsSection& InSection : WardrobeSettings->Sections)
		{
			Sections.AddUnique(InSection);
		}

		// Add sections from the character
		for (const FMetaHumanCharacterWardrobeAssetsSection& InSection : InCharacter->WardrobePaths)
		{
			Sections.AddUnique(InSection);
		}

		// Append user sections from project settings
		const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();

		for (const FMetaHumanCharacterWardrobeAssetsSection& InSection : Settings->WardrobePaths)
		{
			Sections.AddUnique(InSection);
		}

		// Filter valid section settings
		return Sections.FilterByPredicate([InSpec](const FMetaHumanCharacterWardrobeAssetsSection& Section)
		{
			if (Section.SlotName.IsNone())
			{
				return false;
			}

			FString LongPackageName;

			// Check if we provided the long package name
			if (!FPackageName::TryConvertLongPackageNameToFilename(
				Section.ContentDirectoryToMonitor.Path,
				LongPackageName))
			{
				return false;
			}

			const FMetaHumanCharacterPipelineSlot* SlotSpec = InSpec->Slots.Find(Section.SlotName);

			if (!SlotSpec)
			{
				return false;
			}

			if (Section.ClassesToFilter.IsEmpty())
			{
				return false;
			}

			// Check if filter classes are supported
			for (const TSubclassOf<UObject>& FilterClass : Section.ClassesToFilter)
			{
				if (!FilterClass || !SlotSpec->SupportsAssetType(FilterClass))
				{
					return false;
				}
			}

			return true;
		});
	}
}

/**
 * Struct used to generate tile widget from.
 */
struct FScrollItemTileData
{
	FScrollItemTileData(const FAssetData& InAssetData, const FName& InSlotName, const TSharedPtr<FAssetThumbnailPool>& InAssetThumbnailPool)
		: AssetData(InAssetData)
		, SlotName(InSlotName)
		, PaletteItemKey(FMetaHumanPaletteItemKey(
			TSoftObjectPtr<UObject>(AssetData.GetSoftObjectPath()),
			FName(InAssetData.GetObjectPathString())))
	{
		if (InAssetThumbnailPool)
		{
			Thumbnail = MakeShared<FAssetThumbnail>(
				AssetData,
				UE::MetaHuman::Private::TileThumbnailSize,
				UE::MetaHuman::Private::TileThumbnailSize,
				InAssetThumbnailPool);
		}
	}

	FAssetData AssetData;
	FName SlotName;
	FMetaHumanPaletteItemKey PaletteItemKey;
	TSharedPtr<FAssetThumbnail> Thumbnail;
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterEditorAssetsViewTile

/**
 * Displays assets in the observed folder as tile view.
 */
class SMetaHumanCharacterEditorAssetsViewTileView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorAssetsViewTileView) {}
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacterPalette>, PreviewPalette)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacterPalette>, BuildPalette)
		SLATE_ARGUMENT(FMetaHumanCharacterWardrobeAssetsSection, Section)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
	SLATE_END_ARGS()

	SMetaHumanCharacterEditorAssetsViewTileView()
		: ListItems(MakeShared<UE::Slate::Containers::TObservableArray<TSharedPtr<FScrollItemTileData>>>())
		, AssetThumbnailPool(MakeShared<FAssetThumbnailPool>(UE::MetaHuman::Private::ThumbnailPoolSize))
	{
	}

	~SMetaHumanCharacterEditorAssetsViewTileView()
	{
		FMetaHumanCharacterAssetObserver::Get().UnsubscribeFromObserver(Section.SlotName, SubscriberHandle);
	}

	void Construct(const FArguments& InArgs)
	{
		using namespace UE::MetaHuman::Private;

		Section = InArgs._Section;
		PreviewPalette = InArgs._PreviewPalette;
		BuildPalette = InArgs._BuildPalette;
		Selection = InArgs._Selection;

		FMetaHumanCharacterAssetObserver::Get().StartObserving(FName(Section.ContentDirectoryToMonitor.Path));

		SubscriberHandle = FMetaHumanCharacterAssetObserver::Get().SubscribeToObserver(
			FName(Section.ContentDirectoryToMonitor.Path),
			FOnObservedDirectoryChanged::CreateSPLambda(this, [this](const FMetaHumanObserverChanges& InChanges)
			{
				PopulateListItems(InChanges);
			}));

		ChildSlot
		[
			SAssignNew(TileView, STileView<TSharedPtr<FScrollItemTileData>>)
			.ListItemsSource(ListItems)
			.ItemWidth(TileThumbnailSize)
			.ItemHeight(TileThumbnailSize + TileTextSize)
			.OnGenerateTile(this, &SMetaHumanCharacterEditorAssetsViewTileView::OnGenerateTile)
			.OnMouseButtonDoubleClick(this, &SMetaHumanCharacterEditorAssetsViewTileView::OnTileViewDoubleClick)
			.OnSelectionChanged(this, &SMetaHumanCharacterEditorAssetsViewTileView::OnSelectionChanged)
		];

		PopulateListItems({});
	}

	void PopulateListItems(const FMetaHumanObserverChanges& InChanges)
	{
		// Remove items from palette that were just deleted
		if (const TArray<TSoftObjectPtr<UObject>>* DeletedAssets = InChanges.Changes.Find(FMetaHumanObserverChanges::EChangeType::Removed))
		{
			for (int32 i = 0; i < DeletedAssets->Num(); i++)
			{
				const TSoftObjectPtr<UObject> Asset = DeletedAssets->operator[](i);
				FMetaHumanPaletteItemKey Key(Asset, FName(Asset.ToString()));
				(void)BuildPalette->TryRemoveItem(Key);
				(void)PreviewPalette->TryRemoveItem(Key);
			}
		}

		TArray<FAssetData> FoundAssets;
		FMetaHumanCharacterAssetObserver::Get().GetAssets(
			FName(Section.ContentDirectoryToMonitor.Path),
			TSet(Section.ClassesToFilter),
			FoundAssets);

		// Sort assets by name
		FoundAssets.Sort([](const FAssetData& AssetA, const FAssetData& AssetB)
		{
			return AssetA.AssetName.Compare(AssetB.AssetName) < 0;
		});

		ListItems->Reset(FoundAssets.Num());

		for (const FAssetData& Asset : FoundAssets)
		{
			if (IsAssetFiltered(Asset))
			{
				ListItems->Add(MakeShared<FScrollItemTileData>(Asset, Section.SlotName, AssetThumbnailPool));
			}
		}
	}

	void SetFilter(const FText& InNewSearchText)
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

protected:
	/** Information about the directory being watched */
	FMetaHumanCharacterWardrobeAssetsSection Section;

	/** Palette used to store items to export (prepared) */
	TObjectPtr<UMetaHumanCharacterPalette> PreviewPalette;

	/** Palette used to store selected items for preview */
	TObjectPtr<UMetaHumanCharacterPalette> BuildPalette;

	/** Keeps track of the subscriber handle to the directory observer */
	FDelegateHandle SubscriberHandle;

	/** Tile text filter currently applied */
	FString SearchText;

	/** Currently selected items */
	TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection> Selection;

	TSharedRef<UE::Slate::Containers::TObservableArray<TSharedPtr<FScrollItemTileData>>> ListItems;
	TSharedRef<FAssetThumbnailPool> AssetThumbnailPool;
	TSharedPtr<STileView<TSharedPtr<FScrollItemTileData>>> TileView;

	bool IsAssetFiltered(const FAssetData& InAssetData) const
	{
		if (!SearchText.IsEmpty())
		{
			return InAssetData.AssetName.ToString().Contains(SearchText);
		}

		return true;
	}

	TSharedRef<ITableRow> OnGenerateTile(TSharedPtr<FScrollItemTileData> InItem, const TSharedRef<STableViewBase>& OwnerTable) const
	{
		using namespace UE::MetaHuman::Private;

		auto CreateMiniImage = [](const FName Brush, TAttribute<EVisibility> Visibility)
		{
			return SNew(SBox)
				.WidthOverride(MiniImageSize)
				.HeightOverride(MiniImageSize)
				[
					SNew(SImage)
					.Visibility(Visibility)
					.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush(Brush))
				];
		};

		return SNew(STableRow<TSharedPtr<FString>>, OwnerTable)
			.Content()
			[
				SNew(SVerticalBox)

				// Image section
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.FillHeight(1.0f)
				[
					SNew(SOverlay)

					// Thumbnail
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					[
						SNew(SBox)
						.HAlign(HAlign_Fill)
						.VAlign(VAlign_Fill)
						.Padding(2.0f)
						.WidthOverride(TileThumbnailSize)
						.HeightOverride(TileThumbnailSize)
						[
							InItem->Thumbnail.IsValid()
								? InItem->Thumbnail->MakeThumbnailWidget()
								: SNullWidget::NullWidget
						]
					]

					// Tick Image
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Top)
					[
						CreateMiniImage("Wardrobe.AssetView.TileIcon.Tick", TAttribute<EVisibility>::Create([this, PaletteKey = InItem->PaletteItemKey]()
						{
							return BuildPalette->ContainsItem(PaletteKey)
								? EVisibility::SelfHitTestInvisible
								: EVisibility::Hidden;
						}))
					]

					// Selected tile Image
					// TODO: Remove this and display selection using tile's white border image. This is temp solution
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Bottom)
					[
						CreateMiniImage("MetaHumanCharacterEditorTools.LoadHeadTools", TAttribute<EVisibility>::Create([this, PaletteKey = InItem->PaletteItemKey]()
						{
							return PreviewPalette->ContainsItem(PaletteKey)
								? EVisibility::SelfHitTestInvisible
								: EVisibility::Hidden;
						}))
					]
				]

				// Text
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Bottom)
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromName(InItem->AssetData.AssetName))
				]
			];
	}

	void OnTileViewDoubleClick(TSharedPtr<FScrollItemTileData> SelectedTile)
	{
		const FName SlotName = Section.SlotName;
	
		// Check if we can use this slot
		if (!PreviewPalette->GetEditorPipeline()->CanMakePartFromAsset(SlotName, SelectedTile->AssetData))
		{
			return;
		}

		// Check if we have requested slot
		const FMetaHumanCharacterPipelineSlot* Slot = PreviewPalette->GetPipeline()->GetSpecification()->Slots.Find(SlotName);

		if (!Slot)
		{
			return;
		}

		// Item to add to the palette
		FMetaHumanCharacterPaletteItem Item;
		Item.PrincipalAsset = SelectedTile->AssetData.GetSoftObjectPath();
		Item.SlotName = SlotName;
		Item.Variation = FName(SelectedTile->AssetData.GetObjectPathString());

		FMetaHumanPipelineSlotSelection SlotSelectionItem(SlotName, Item.GetItemKey());

		if (Slot->bAllowsMultipleSelection)
		{
			if (PreviewPalette->ContainsItem(SelectedTile->PaletteItemKey))
			{
				ensure(PreviewPalette->TryRemoveItem(SelectedTile->PaletteItemKey));
			}
			else
			{
				// The add operation should succeed because the key should be unique
				ensure(PreviewPalette->TryAddItem(Item));
			}

			if (PreviewPalette->GetMutableDefaultInstance()->SlotSelections.Contains(SlotSelectionItem))
			{
				PreviewPalette->GetMutableDefaultInstance()->SlotSelections.Remove(SlotSelectionItem);
			}
			else
			{
				PreviewPalette->GetMutableDefaultInstance()->SlotSelections.Add(SlotSelectionItem);
			}
		}
		else
		{
			// If we're clicking on the same item (de-selecting it)
			const bool bAlreadyHadItem = PreviewPalette->ContainsItem(SelectedTile->PaletteItemKey);

			PreviewPalette->RemoveAllItemsForSlot(SlotName);
			PreviewPalette->GetMutableDefaultInstance()->SlotSelections.RemoveAllSwap([SlotName](const FMetaHumanPipelineSlotSelection& Element)
			{
				return Element.SlotName == SlotName;
			});

			if (!bAlreadyHadItem)
			{
				ensure(PreviewPalette->TryAddItem(Item));
				PreviewPalette->GetMutableDefaultInstance()->SetSingleSlotSelection(SlotName, Item.GetItemKey());
			}
		}

		PreviewPalette->GetEditorPipeline()->BuildCharacterPaletteForPlatform(
			PreviewPalette,
			EMetaHumanCharacterPaletteBuildQuality::Preview,
			GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
			UMetaHumanCharacterEditorPipeline::FOnBuildComplete());
			
		PreviewPalette->GetMutableDefaultInstance()->Assemble();
	}

	void OnSelectionChanged(TSharedPtr<FScrollItemTileData> SelectedTile, ESelectInfo::Type SelectInfo)
	{
		if (Selection.IsValid())
		{
			TArray<FMetaHumanCharacterEditorAssetsViewSelection::FItem> Items;
			Algo::Transform(TileView->GetSelectedItems(), Items, [](const TSharedPtr<FScrollItemTileData>& Current)
			{
				return FMetaHumanCharacterEditorAssetsViewSelection::FItem(
					TSoftObjectPtr<UObject>(Current->AssetData.GetSoftObjectPath()),
					Current->SlotName);
			});

			Selection.Pin()->ItemsPerDir.FindOrAdd(Section.SlotName) = Items;
		}
	}
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterEditorAssetsViewSection

/**
 * Widget consists of two parts:
 *  - header: name of the folder and icon
 *  - content: tiles (assets) found in the given directory.
 * 
 * Doesn't contain any logic, used to separate the UI into smaller chunks.
 */
class SMetaHumanCharacterEditorAssetsViewSection : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorAssetsViewSection) {}
		SLATE_ARGUMENT(FMetaHumanCharacterWardrobeAssetsSection, Section)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacterPalette>, PreviewPalette)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacterPalette>, BuildPalette)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ChildSlot
		[
			SNew(SVerticalBox)

			// Caption
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				// TODO: Use SExpanderArrow arrow, if possible
				
				// Folder icon
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush("Wardrobe.AssetView.FolderIcon"))
				]
				
				// Label
				+ SHorizontalBox::Slot()
				.Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
				.AutoWidth()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(InArgs._Section.ContentDirectoryToMonitor.Path))
				]
				
				// Vertical line
				+ SHorizontalBox::Slot()
				.FillWidth(1.0)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.HeightOverride(3.0f)
					.Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
					[
						SNew(SImage)
						.ColorAndOpacity(FLinearColor::White)
					]
				]
			]

			// Content
			+ SVerticalBox::Slot()
			[
				SAssignNew(TileView, SMetaHumanCharacterEditorAssetsViewTileView)
				.PreviewPalette(InArgs._PreviewPalette)
				.BuildPalette(InArgs._BuildPalette)
				.Section(InArgs._Section)
				.Selection(InArgs._Selection)
			]
		];
	}

	void SetFilter(const FText& InNewSearchText)
	{
		TileView->SetFilter(InNewSearchText);
	}

private:
	TSharedPtr<SMetaHumanCharacterEditorAssetsViewTileView> TileView;
};

TSharedRef<IDetailCustomization> FMetaHumanCharacterEditorWardrobeToolDetailCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanCharacterEditorWardrobeToolDetailCustomization>();
}

void FMetaHumanCharacterEditorWardrobeToolDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	if (InDetailBuilder.GetSelectedObjects().IsEmpty())
	{
		return;
	}

	UMetaHumanCharacterEditorWardrobeToolProperties* PropertiesObject = CastChecked<UMetaHumanCharacterEditorWardrobeToolProperties>(InDetailBuilder.GetSelectedObjects()[0].Get());

	auto IsPalleteValid = [](UMetaHumanCharacterPalette* Palette)
	{
		return Palette
			&& Palette->GetPipeline()
			&& Palette->GetPipeline()->GetSpecification();
	};

	if (!IsPalleteValid(PropertiesObject->PreviewPalette)
		|| !IsPalleteValid(PropertiesObject->BuildPalette))
	{
		return;
	}

	// Search box
	{
		IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory("Search");
		CategoryBuilder.AddCustomRow(FText::GetEmpty())
		[
			SNew(SFilterSearchBox)
			.DelayChangeNotificationsWhileTyping(true)
			.OnTextChanged_Lambda([this](const FText& NewSearchText)
			{
				for (TSharedPtr<SMetaHumanCharacterEditorAssetsViewSection>& AssetViewer : AssetViewers)
				{
					AssetViewer->SetFilter(NewSearchText);
				}
			})
		];
	}

	// Slot names provided by the specifications. We shouldn't allow any slot which isn't defined there.
	TArray<FName> SpecificationSlotNames;
	PropertiesObject->PreviewPalette->GetPipeline()->GetSpecification()->Slots.GetKeys(SpecificationSlotNames);

	const UMetaHumanCharacterEditorWardrobeSettings* WardrobeSettings = GetDefault<UMetaHumanCharacterEditorWardrobeSettings>();

	// Asset viewer per category (e.g. groom, cloth...)
	for (const FMetaHumanCharacterWardrobeAssetsSection& Section : UE::MetaHuman::Private::GetObserverSections(
		PropertiesObject->Character,
		PropertiesObject->PreviewPalette->GetPipeline()->GetSpecification()))
	{
		if (Section.SlotName != NAME_None && !SpecificationSlotNames.Contains(Section.SlotName))
		{
			UE_LOGFMT(LogMetaHumanCharacterEditor, Warning, "Slot {SlotName} is not defined in the pipeline specification, directory {DirectoryName} will not be added to the watchlist",
				Section.SlotName,
				Section.ContentDirectoryToMonitor.Path);
			continue;
		}

		TSharedPtr<SMetaHumanCharacterEditorAssetsViewSection> AssetViewer;
		IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory(
			Section.SlotName,
			WardrobeSettings->SlotNameToCategoryName(Section.SlotName));
		CategoryBuilder.AddCustomRow(FText::GetEmpty())
		[
			SNew(SBox)
			.Padding(FMargin(10.0f, 0.0f, 0.0f, 10.0f))
			[
				SAssignNew(AssetViewer, SMetaHumanCharacterEditorAssetsViewSection)
				.PreviewPalette(PropertiesObject->PreviewPalette)
				.BuildPalette(PropertiesObject->BuildPalette)
				.Section(Section)
				.Selection(PropertiesObject->Selection)
			]
		];

		AssetViewers.Add(MoveTemp(AssetViewer));
	}
}


#undef LOCTEXT_NAMESPACE
