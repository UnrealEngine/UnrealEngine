// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorWardrobeToolCustomization.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterAssetObserver.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorWardrobeSettings.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanWardrobeItem.h"
#include "Tools/MetaHumanCharacterEditorWardrobeTools.h"
#include "MetaHumanCharacterEditorModule.h"
#include "MetaHumanCharacterEditorSubsystem.h"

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
#include "Widgets/Input/SButton.h"
#include "AssetThumbnail.h"
#include "Algo/Transform.h"
#include "Logging/StructuredLog.h"
#include "Misc/PackageName.h"
#include "SWarningOrErrorBox.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor/EditorEngine.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

namespace UE::MetaHuman::Private
{
	static constexpr float TileThumbnailSize = 64.0f;
	static constexpr float MiniImageSize = 16.0f;
	static constexpr float TileTextSize = 20.0f;
	static constexpr int32 ThumbnailPoolSize = 128;

	TArray<FMetaHumanCharacterWardrobeAssetsSection> GetObserverSections(const UMetaHumanCharacter* InCharacter, TObjectPtr<const UMetaHumanCharacterPipelineSpecification> InSpec)
	{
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

	TSet<FTopLevelAssetPath> ClassFilterToTopLevelAssetPath(const TArray<TSubclassOf<UObject>>& InClassesToFilter)
	{
		TSet<FTopLevelAssetPath> ClassAssetPathsToFilter;
		Algo::Transform(InClassesToFilter, ClassAssetPathsToFilter,
			[](TSubclassOf<UObject> Class)
			{
				return FTopLevelAssetPath(Class);
			});

		return ClassAssetPathsToFilter;
	}

	bool GetPrincipalAssetFromWardrobeAsset(const FAssetData& InWardrobeAsset, const TSet<FTopLevelAssetPath>& InClassFilter, FAssetData& OutPrincipalAssetData)
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

		// Here we need to load the asset to access the principal item. Wardrobe item asset is lightweight
		// as it's only using soft pointers, but we should be careful if this changes.
		if (const UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(InWardrobeAsset.GetAsset()))
		{
			if (AssetRegistry.TryGetAssetByObjectPath(WardrobeItem->PrincipalAsset.ToSoftObjectPath(), OutPrincipalAssetData) == UE::AssetRegistry::EExists::Exists
				&& InClassFilter.Contains(OutPrincipalAssetData.AssetClassPath))
			{
				return true;
			}
		}

		return false;
	}
}

/**
 * Struct used to generate tile widget from.
 */
struct FScrollItemTileData
{
	FScrollItemTileData(
		const FAssetData& InWardrobeItemAssetData,
		const FName& InSlotName,
		const FMetaHumanPaletteItemKey& InPaletteItemKey,
		const TSharedPtr<FAssetThumbnailPool>& InAssetThumbnailPool)
		: WardrobeItemAssetData(InWardrobeItemAssetData)
		, SlotName(InSlotName)
		, PaletteItemKey(InPaletteItemKey)
	{
		if (InAssetThumbnailPool)
		{
			Thumbnail = MakeShared<FAssetThumbnail>(
				WardrobeItemAssetData,
				UE::MetaHuman::Private::TileThumbnailSize,
				UE::MetaHuman::Private::TileThumbnailSize,
				InAssetThumbnailPool);
		}
	}

	FString GetAssetName() const
	{
		return WardrobeItemAssetData.AssetName.ToString();
	}

	FAssetData WardrobeItemAssetData;
	FName SlotName;
	FMetaHumanPaletteItemKey PaletteItemKey;
	TSharedPtr<FAssetThumbnail> Thumbnail;
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterWardrobeTileViewBase

DECLARE_DELEGATE(FOnMetaHumanOnAssetRemoved);

/**
 * Displays assets in the observed folder as tile view.
 */
class SMetaHumanCharacterWardrobeTileViewBase : public SCompoundWidget
{
public:
	SMetaHumanCharacterWardrobeTileViewBase()
		: ListItems(MakeShared<UE::Slate::Containers::TObservableArray<TSharedPtr<FScrollItemTileData>>>())
		, AssetThumbnailPool(MakeShared<FAssetThumbnailPool>(UE::MetaHuman::Private::ThumbnailPoolSize))
	{
	}

	virtual void BuildTileView()
	{
		using namespace UE::MetaHuman::Private;

		ChildSlot
		[
			SAssignNew(TileView, STileView<TSharedPtr<FScrollItemTileData>>)
				.ListItemsSource(ListItems)
				.ItemWidth(TileThumbnailSize)
				.ItemHeight(TileThumbnailSize + TileTextSize)
				.OnGenerateTile(this, &SMetaHumanCharacterWardrobeTileViewBase::OnGenerateTile)
				.OnMouseButtonDoubleClick(this, &SMetaHumanCharacterWardrobeTileViewBase::OnTileViewDoubleClick)
				.OnSelectionChanged(this, &SMetaHumanCharacterWardrobeTileViewBase::OnSelectionChanged)
		];

		Populate();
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

		Populate();
	}

	virtual void Populate() = 0;
	virtual FName GetSlotName() const = 0;

protected:
	/** Editing character reference */
	TObjectPtr<UMetaHumanCharacter> Character;

	/** Palette used to store selected items for preview */
	TObjectPtr<UMetaHumanCollection> Collection;

	/** Currently selected items */
	TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection> Selection;

protected:
	TSharedRef<UE::Slate::Containers::TObservableArray<TSharedPtr<FScrollItemTileData>>> ListItems;
	TSharedRef<FAssetThumbnailPool> AssetThumbnailPool;
	TSharedPtr<STileView<TSharedPtr<FScrollItemTileData>>> TileView;
	
	FOnMetaHumanOnAssetRemoved OnAssetRemovedDelegate;

	/** Tile text filter currently applied */
	FString SearchText;

	bool IsSearchFiltered(const FString& InAssetName) const
	{
		if (!SearchText.IsEmpty())
		{
			return InAssetName.Contains(SearchText);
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
						CreateMiniImage("Wardrobe.AssetView.TileIcon.Tick", TAttribute<EVisibility>::Create([this, InItem]()
						{
							return InItem->PaletteItemKey.IsNull()
								? EVisibility::Hidden
								: EVisibility::SelfHitTestInvisible;
						}))
					]

					// Selected tile Image
					// TODO: Remove this and display selection using tile's white border image. This is temp solution
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Bottom)
					[
						CreateMiniImage("MetaHumanCharacterEditorTools.LoadHeadTools", TAttribute<EVisibility>::Create([this, InItem]()
						{
							if (InItem->PaletteItemKey.IsNull())
							{
								return EVisibility::Hidden;
							}

							// Subitem selection is not yet supported
							const FMetaHumanPaletteItemPath ItemPath;
							const FMetaHumanPipelineSlotSelection SlotSelection(ItemPath, InItem->SlotName, InItem->PaletteItemKey);

							return Collection->GetDefaultInstance()->ContainsSlotSelection(SlotSelection)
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
					.Text(FText::FromString(InItem->GetAssetName()))
				]
			];
	}

	void PrepareAsset(TSharedRef<FScrollItemTileData> SelectedTile)
	{
		const FName SlotName = GetSlotName();

		// First check if the asset is already prepared
		const FMetaHumanCharacterPaletteItem* FoundItem = Collection->GetItems().FindByPredicate(
			[&WardrobeItemAssetData = SelectedTile->WardrobeItemAssetData, SlotName](const FMetaHumanCharacterPaletteItem& Item)
			{
				return Item.SlotName == SlotName
					&& Item.WardrobeItem
					&& Item.WardrobeItem->IsExternal()
					&& FSoftObjectPath(Item.WardrobeItem) == WardrobeItemAssetData.ToSoftObjectPath();
			});

		if (FoundItem)
		{
			// Found an existing prepared asset
			SelectedTile->PaletteItemKey = FoundItem->GetItemKey();
			return;
		}

		UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(SelectedTile->WardrobeItemAssetData.GetAsset());
		if (!WardrobeItem)
		{
			return;
		}

		if (!Collection->TryAddItemFromWardrobeItem(SlotName, WardrobeItem, SelectedTile->PaletteItemKey))
		{
			UE_LOGFMT(LogMetaHumanCharacterEditor, Error, "Failed to prepare asset {WardrobeItem}", GetFullNameSafe(WardrobeItem));
		}
	}

	void UnprepareAsset(TSharedRef<FScrollItemTileData> SelectedTile)
	{
		if (SelectedTile->PaletteItemKey.IsNull())
		{
			// Asset is not prepared
			return;
		}

		ensure(Collection->TryRemoveItem(SelectedTile->PaletteItemKey));

		Collection->GetMutableDefaultInstance()->TryRemoveSlotSelection(
			FMetaHumanPipelineSlotSelection(
				GetSlotName(),
				SelectedTile->PaletteItemKey));

		SelectedTile->PaletteItemKey.Reset();
	}

	void OnTileViewDoubleClick(TSharedPtr<FScrollItemTileData> SelectedTile)
	{
		if (!SelectedTile.IsValid())
		{
			return;
		}

		const FName SlotName = GetSlotName();

		const UMetaHumanWardrobeItem* WardrobeItem = Cast<UMetaHumanWardrobeItem>(SelectedTile->WardrobeItemAssetData.GetAsset());

		// Check if we can use this slot
		if (!WardrobeItem
			|| !Collection->GetEditorPipeline()->IsWardrobeItemCompatibleWithSlot(SlotName, WardrobeItem))
		{
			return;
		}

		// Check if we have requested slot
		const FMetaHumanCharacterPipelineSlot* Slot = Collection->GetPipeline()->GetSpecification()->Slots.Find(SlotName);

		if (!Slot)
		{
			return;
		}

		if (SelectedTile->PaletteItemKey.IsNull())
		{
			// This item isn't in the palette yet, so add it now
			PrepareAsset(SelectedTile.ToSharedRef());
			check(!SelectedTile->PaletteItemKey.IsNull());
		}

		const FMetaHumanPipelineSlotSelection SlotSelectionItem(SlotName, SelectedTile->PaletteItemKey);

		if (!Collection->GetMutableDefaultInstance()->TryRemoveSlotSelection(SlotSelectionItem))
		{
			if (Slot->bAllowsMultipleSelection)
			{
				// If the item couldn't be removed, adding it should succeed
				if (!Collection->GetMutableDefaultInstance()->TryAddSlotSelection(SlotSelectionItem))
				{
					// TODO: Error log/popup
				}
			}
			else
			{
				Collection->GetMutableDefaultInstance()->SetSingleSlotSelection(SlotName, SelectedTile->PaletteItemKey);
			}
			// Check if Eyelashes slot selection is set and update settings.
			if (SlotName == "Eyelashes")
			{
				const UMetaHumanCharacterEditorWardrobeSettings* WardrobeSettings = GetDefault<UMetaHumanCharacterEditorWardrobeSettings>();
				for (const TPair<EMetaHumanCharacterEyelashesType, FSoftObjectPath>& Item : WardrobeSettings->EyelashesTypeToAssetPath)
				{
					if (SelectedTile->WardrobeItemAssetData.GetSoftObjectPath() == Item.Value)
					{
						if (UMetaHumanCharacter* MetaHumanCharacter = Collection->GetTypedOuter<UMetaHumanCharacter>())
						{
							UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
							MetaHumanCharacter->HeadModelSettings.Eyelashes.bEnableGrooms = true;
							MetaHumanCharacter->HeadModelSettings.Eyelashes.Type = Item.Key;
							Subsystem->ApplyHeadModelSettings(MetaHumanCharacter, MetaHumanCharacter->HeadModelSettings);
							break;
						}
					}
				}
			}
		}
		else
		{
			// Check if Eyelashes slot selection is removed and update settings.
			if (SlotName == "Eyelashes")
			{
				if (UMetaHumanCharacter* MetaHumanCharacter = Collection->GetTypedOuter<UMetaHumanCharacter>())
				{
					MetaHumanCharacter->HeadModelSettings.Eyelashes.bEnableGrooms = false;
				}
			}
		}

		FInstancedStruct BuildInput;
		if (const UMetaHumanCharacter* MetaHumanCharacter = Collection->GetTypedOuter<UMetaHumanCharacter>())
		{
			const TObjectPtr<UScriptStruct> BuildInputStruct = MetaHumanCharacter->GetInternalCollection()->GetEditorPipeline()->GetSpecification()->BuildInputStruct;
			if (BuildInputStruct
				&& BuildInputStruct->IsChildOf(FMetaHumanBuildInputBase::StaticStruct()))
			{
				// Initialize to the struct that the pipeline is expecting.
				//
				// Any properties defined in sub-structs of FMetaHumanBuildInputBase will be left as
				// their default values.
				BuildInput.InitializeAs(BuildInputStruct);

				FMetaHumanBuildInputBase& TypedBuildInput = BuildInput.GetMutable<FMetaHumanBuildInputBase>();
				TypedBuildInput.EditorPreviewCharacter = MetaHumanCharacter->GetInternalCollectionKey();
			}
		}

		Collection->Build(
			BuildInput,
			EMetaHumanCharacterPaletteBuildQuality::Preview,
			GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
			UMetaHumanCollection::FOnBuildComplete(),
			Collection->GetDefaultInstance()->ToPinnedSlotSelections());
			
		Collection->GetMutableDefaultInstance()->Assemble();
	}

	void OnSelectionChanged(TSharedPtr<FScrollItemTileData> SelectedTile, ESelectInfo::Type SelectInfo)
	{
		if (TSharedPtr<FMetaHumanCharacterEditorAssetsViewSelection> PinnedSelection = Selection.Pin())
		{
			TArray<FMetaHumanCharacterEditorAssetsViewSelection::FItem> Items;
			Algo::Transform(TileView->GetSelectedItems(), Items, [](const TSharedPtr<FScrollItemTileData>& Current)
				{
					return FMetaHumanCharacterEditorAssetsViewSelection::FItem(
						Current->WardrobeItemAssetData,
						Current->SlotName);
				});

			PinnedSelection->ItemsPerDir.FindOrAdd(GetSlotName()) = Items;
		}
	}
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterWardrobeDirectoryTileView

/**
 * Displays assets in the observed folder as tile view.
 */
class SMetaHumanCharacterWardrobeDirectoryTileView : public SMetaHumanCharacterWardrobeTileViewBase
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterWardrobeDirectoryTileView) {}
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacter>, Character)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCollection>, Collection)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
		SLATE_ARGUMENT(FMetaHumanCharacterWardrobeAssetsSection, Section)
	SLATE_END_ARGS()

	using SMetaHumanCharacterWardrobeTileViewBase::SMetaHumanCharacterWardrobeTileViewBase;

	~SMetaHumanCharacterWardrobeDirectoryTileView()
	{
		FMetaHumanCharacterAssetObserver::Get().UnsubscribeFromObserver(GetSlotName(), SubscriberHandle);
	}

	void Construct(const FArguments& InArgs)
	{
		// Base
		Character = InArgs._Character;
		Collection = InArgs._Collection;
		Selection = InArgs._Selection;

		// This widget
		Section = InArgs._Section;

		FMetaHumanCharacterAssetObserver::Get().StartObserving(FName(Section.ContentDirectoryToMonitor.Path));

		SubscriberHandle = FMetaHumanCharacterAssetObserver::Get().SubscribeToObserver(
			FName(Section.ContentDirectoryToMonitor.Path),
			FOnObservedDirectoryChanged::CreateSPLambda(this, [this](const FMetaHumanObserverChanges& InChanges)
			{
				PopulateListItems(InChanges);
			}));

		BuildTileView();
	}

	//~Begin SMetaHumanCharacterWardrobeTileViewBase interface
	void Populate() override
	{
		PopulateListItems({});
	}

	FName GetSlotName() const override
	{
		return Section.SlotName;
	}
	//~End SMetaHumanCharacterWardrobeTileViewBase interface

	void PopulateListItems(const FMetaHumanObserverChanges& InChanges)
	{
		const TArray<FMetaHumanCharacterPaletteItem>& PaletteItems = Collection->GetItems();
		const FName SlotName = GetSlotName();

		// Remove items from palette that were just deleted
		if (const TArray<TSoftObjectPtr<UObject>>* DeletedAssets = InChanges.Changes.Find(FMetaHumanObserverChanges::EChangeType::Removed))
		{
			for (int32 i = 0; i < DeletedAssets->Num(); i++)
			{
				const TSoftObjectPtr<UObject>& Asset = DeletedAssets->operator[](i);

				// Remove all items that reference this principal asset
				for (int32 ItemIndex = PaletteItems.Num() - 1; ItemIndex >= 0; ItemIndex--)
				{
					const FMetaHumanCharacterPaletteItem& Item = PaletteItems[ItemIndex];

					if (Item.SlotName == SlotName
						&& Item.WardrobeItem
						&& Item.WardrobeItem->PrincipalAsset == Asset)
					{
						ensure(Collection->TryRemoveItem(Item.GetItemKey()));
					}
				}
			}
		}

		const FMetaHumanCharacterPipelineSlot* Slot = Collection->GetPipeline()->GetSpecification()->Slots.Find(SlotName);

		// Slot not supported
		if (!Slot)
		{
			return;
		}

		TArray<FAssetData> FoundWardrobeAssets;
		FMetaHumanCharacterAssetObserver::Get().GetAssets(
			FName(Section.ContentDirectoryToMonitor.Path),
			TSet(Section.ClassesToFilter),
			FoundWardrobeAssets);

		// Sort assets by name
		FoundWardrobeAssets.Sort([](const FAssetData& AssetA, const FAssetData& AssetB)
		{
			return AssetA.AssetName.Compare(AssetB.AssetName) < 0;
		});

		ListItems->Reset(FoundWardrobeAssets.Num());

		for (const FAssetData& AssetData : FoundWardrobeAssets)
		{
			if (!IsSearchFiltered(AssetData.AssetName.ToString()))
			{
				continue;
			}

			FMetaHumanPaletteItemKey PaletteItemKey;

			const FMetaHumanCharacterPaletteItem* FoundItem = PaletteItems.FindByPredicate(
				[&AssetData, SlotName](const FMetaHumanCharacterPaletteItem& Item)
				{
					return Item.SlotName == SlotName
						&& Item.WardrobeItem
						&& Item.WardrobeItem->IsExternal()
						&& FSoftObjectPath(Item.WardrobeItem) == AssetData.ToSoftObjectPath();
				});

			if (FoundItem)
			{
				PaletteItemKey = FoundItem->GetItemKey();
			}

			ListItems->Add(MakeShared<FScrollItemTileData>(AssetData, SlotName, PaletteItemKey, AssetThumbnailPool));
		}
	}

protected:
	/** Information about the directory being watched */
	FMetaHumanCharacterWardrobeAssetsSection Section;

	/** Keeps track of the subscriber handle to the directory observer */
	FDelegateHandle SubscriberHandle;
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterWardrobeDirectory

DECLARE_DELEGATE(FOnMetaHumanWardrobeDirectoryRemoved);

/**
 * Widget consists of two parts:
 *  - header: name of the folder and icon
 *  - content: tiles (assets) found in the given directory.
 * 
 * Doesn't contain any logic, used to separate the UI into smaller chunks.
 */
class SMetaHumanCharacterWardrobeDirectory : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterWardrobeDirectory) {}
		SLATE_ARGUMENT(FMetaHumanCharacterWardrobeAssetsSection, Section)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacter>, Character)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCollection>, Collection)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
		SLATE_EVENT(FOnMetaHumanWardrobeDirectoryRemoved, OnClickRemoveDirectoryObserver)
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

				// Remove entry button
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					.Text(FText::FromString(TEXT("X"))) // TODO: Use properly styled button
					.ButtonStyle(FAppStyle::Get(), "Button")
					.OnClicked_Lambda([this, Callback = InArgs._OnClickRemoveDirectoryObserver]()
					{
						Callback.ExecuteIfBound();
						return FReply::Handled();
					})
					.Visibility_Lambda([this, Callback = InArgs._OnClickRemoveDirectoryObserver]()
					{
						return Callback.IsBound() ? EVisibility::Visible : EVisibility::Collapsed;
					})
				]
			]

			// Content
			+ SVerticalBox::Slot()
			[
				SAssignNew(TileView, SMetaHumanCharacterWardrobeDirectoryTileView)
				.Collection(InArgs._Collection)
				.Section(InArgs._Section)
				.Selection(InArgs._Selection)
			]
		];
	}

	void SetFilter(const FText& InNewSearchText)
	{
		TileView->SetFilter(InNewSearchText);
	}

	void Update()
	{
		TileView->Populate();
	}

private:
	/** Tile view for this section */
	TSharedPtr<SMetaHumanCharacterWardrobeDirectoryTileView> TileView;
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterWardrobeIndividualAssetsTileView

/**
 * Displays the tiles for the drag and dropped items.
 */
class SMetaHumanCharacterWardrobeIndividualAssetsTileView : public SMetaHumanCharacterWardrobeTileViewBase
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterWardrobeIndividualAssetsTileView) {}
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacter>, Character)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCollection>, Collection)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
		SLATE_ARGUMENT(FName, SlotName)
		SLATE_ARGUMENT(TArray<TSubclassOf<UObject>>, ClassesToFilter)
	SLATE_END_ARGS()

	using SMetaHumanCharacterWardrobeTileViewBase::SMetaHumanCharacterWardrobeTileViewBase;

	void Construct(const FArguments& InArgs)
	{
		using namespace UE::MetaHuman::Private;

		// Base
		Character = InArgs._Character;
		Collection = InArgs._Collection;
		Selection = InArgs._Selection;

		// This widget
		SlotName = InArgs._SlotName;
		ClassesToFilter = InArgs._ClassesToFilter;

		BuildTileView();
	}

	//~Begin SMetaHumanCharacterWardrobeTileViewBase interface
	void Populate() override
	{
		PopulateListItems();
	}

	FName GetSlotName() const override
	{
		return SlotName;
	}
	//~End SMetaHumanCharacterWardrobeTileViewBase interface

	void PopulateListItems()
	{
		const FMetaHumanCharacterWardrobeIndividualAssets* FoundItems = Character->WardrobeIndividualAssets.Find(SlotName);

		if (!FoundItems)
		{
			return;
		}

		const FMetaHumanCharacterPipelineSlot* Slot = Collection->GetPipeline()->GetSpecification()->Slots.Find(SlotName);

		// Slot not supported
		if (!Slot)
		{
			return;
		}

		// Obtain valid wardrobe items
		TArray<FAssetData> WardrobeAssetsToUse;
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

		Algo::TransformIf(FoundItems->Items, WardrobeAssetsToUse,
			[&AssetRegistry](const TSoftObjectPtr<UMetaHumanWardrobeItem>& WardrobeItem)
			{
				FAssetData AssetData;
				return AssetRegistry.TryGetAssetByObjectPath(WardrobeItem.ToSoftObjectPath(), AssetData) == UE::AssetRegistry::EExists::Exists;
			},
			[&AssetRegistry](const TSoftObjectPtr<UMetaHumanWardrobeItem>& WardrobeItem)
			{
				return AssetRegistry.GetAssetByObjectPath(WardrobeItem.ToSoftObjectPath());
			});

		const TArray<FMetaHumanCharacterPaletteItem>& PaletteItems = Collection->GetItems();

		for (const FAssetData& AssetData : WardrobeAssetsToUse)
		{
			if (!IsSearchFiltered(AssetData.AssetName.ToString()))
			{
				continue;
			}

			FMetaHumanPaletteItemKey PaletteItemKey;

			const FMetaHumanCharacterPaletteItem* FoundItem = PaletteItems.FindByPredicate(
				[this, &AssetData](const FMetaHumanCharacterPaletteItem& Item)
				{
					return Item.SlotName == SlotName
						&& Item.WardrobeItem
						&& Item.WardrobeItem->PrincipalAsset.ToSoftObjectPath() == AssetData.GetSoftObjectPath();
				});

			if (FoundItem)
			{
				PaletteItemKey = FoundItem->GetItemKey();
			}

			ListItems->Add(MakeShared<FScrollItemTileData>(AssetData, SlotName, PaletteItemKey, AssetThumbnailPool));
		}
	}

protected:
	/** Slot name of this section */
	FName SlotName;

	/** Classes accepted by this section */
	TArray<TSubclassOf<UObject>> ClassesToFilter;
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterWardrobeIndividualAssets

/**
 * Section used to represent view of individual assets that were
 * dragged on dropped onto this section.
 */
class SMetaHumanCharacterWardrobeIndividualAssets : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterWardrobeIndividualAssets) {}
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacter>, Character)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCollection>, Collection)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
		SLATE_ARGUMENT(FName, SlotName)
		SLATE_ARGUMENT(TArray<TSubclassOf<UObject>>, ClassesToFilter)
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
				
				// Label
				+ SHorizontalBox::Slot()
				.Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
				.AutoWidth()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Wardrobe_IndividualAssets", "Individual Assets"))
				]
			]

			// Content
			+ SVerticalBox::Slot()
			[
				SAssignNew(TileView, SMetaHumanCharacterWardrobeIndividualAssetsTileView)
				.Character(InArgs._Character)
				.Collection(InArgs._Collection)
				.Selection(InArgs._Selection)
				.SlotName(InArgs._SlotName)
				.ClassesToFilter(InArgs._ClassesToFilter)
			]
		];
	}

	void SetFilter(const FText& InNewSearchText)
	{
		TileView->SetFilter(InNewSearchText);
	}

	void Update()
	{
		TileView->Populate();
	}

private:
	/** Tile view for this section */
	TSharedPtr<SMetaHumanCharacterWardrobeIndividualAssetsTileView> TileView;
};

//////////////////////////////////////////////////////////////////////////
// SMetaHumanCharacterWardrobeSlotHolder

/**
 * A widget that holds a number of directory sections and one individual assets section.
 */
class SMetaHumanCharacterWardrobeSlotHolder : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterWardrobeSlotHolder) {}
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCharacter>, Character)
		SLATE_ARGUMENT(TObjectPtr<UMetaHumanCollection>, Collection)
		SLATE_ARGUMENT(TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection>, Selection)
		SLATE_ARGUMENT(FName, SlotName)
		SLATE_ARGUMENT(TArray<FMetaHumanCharacterWardrobeAssetsSection>, Sections)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		Character = InArgs._Character;
		Collection = InArgs._Collection;
		Selection = InArgs._Selection;
		SlotName = InArgs._SlotName;
		Sections = InArgs._Sections;

		ChildSlot
		[
			SNew(SVerticalBox)

			// Directories
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.AutoHeight()
			[
				SAssignNew(DirSectionsHolder, SVerticalBox)
			]

			// Individual assets
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.AutoHeight()
			.Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
			[
				SAssignNew(IndividualAssetsSection, SMetaHumanCharacterWardrobeIndividualAssets)
				.Character(Character)
				.Collection(Collection)
				.SlotName(SlotName)
				.Selection(Selection)
				.ClassesToFilter(Sections[0].ClassesToFilter) // Pick filter from the default section
				.Visibility_Lambda([this]()
				{
					// Don't filter using the tile view item count as that would collapse this widget
					if (FMetaHumanCharacterWardrobeIndividualAssets* Files = Character->WardrobeIndividualAssets.Find(SlotName))
					{
						if (!Files->Items.IsEmpty())
						{
							return EVisibility::Visible;
						}
					}
					return EVisibility::Collapsed;
				})
			]
		];

		BuildDirectorySection();
	}

	void SetFilter(const FText& InNewSearchText)
	{
		for (TSharedPtr<SMetaHumanCharacterWardrobeDirectory> CurrentSection : DirectorySections)
		{
			CurrentSection->SetFilter(InNewSearchText);
		}

		IndividualAssetsSection->SetFilter(InNewSearchText);

		LastSetFilterText = InNewSearchText;
	}

	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
	{
		FDragDropItems DragDropItems;
		FilterValidDrops(DragDropEvent, DragDropItems);

		if (!DragDropItems.HasItems())
		{
			return FReply::Unhandled();
		}

		AppendDroppedItems(DragDropItems);

		return FReply::Handled();
	}

private:
	TSharedPtr<SVerticalBox> DirSectionsHolder;
	TArray<TSharedRef<SMetaHumanCharacterWardrobeDirectory>> DirectorySections;
	TSharedPtr<SMetaHumanCharacterWardrobeIndividualAssets> IndividualAssetsSection;
	FText LastSetFilterText;
	
	TObjectPtr<UMetaHumanCharacter> Character;
	FName SlotName;
	TArray<FMetaHumanCharacterWardrobeAssetsSection> Sections;
	TObjectPtr<UMetaHumanCollection> Collection;
	TWeakPtr<FMetaHumanCharacterEditorAssetsViewSelection> Selection;

	struct FDragDropItems
	{
		TArray<FAssetData> Assets;
		TArray<FString> AssetPaths;

		bool HasItems() const
		{
			return !Assets.IsEmpty() || !AssetPaths.IsEmpty();
		}
	};

	void FilterValidDrops(const FDragDropEvent& InDragDropEvent, FDragDropItems& OutResult) const
	{
		TSharedPtr<FDragDropOperation> Operation = InDragDropEvent.GetOperation();

		if (!Operation.IsValid())
		{
			return;
		}

		if (Operation->IsOfType<FAssetDragDropOp>())
		{
			const TSharedPtr<FAssetDragDropOp> AssetDragDropOp = StaticCastSharedPtr<FAssetDragDropOp>(Operation);
			
			OutResult.AssetPaths = AssetDragDropOp->GetAssetPaths();

			const TSet<FTopLevelAssetPath> ClassFilter = UE::MetaHuman::Private::ClassFilterToTopLevelAssetPath(Sections[0].ClassesToFilter);

			// Only handle wardrobe assets with existing principal asset
			OutResult.Assets = AssetDragDropOp->GetAssets().FilterByPredicate(
				[ClassFilter](const FAssetData& AssetData)
				{
					FAssetData PrincipalAsset;
					return UE::MetaHuman::Private::GetPrincipalAssetFromWardrobeAsset(AssetData, ClassFilter, PrincipalAsset);
				});
		}
	}

	void AppendDroppedItems(const FDragDropItems& InResult)
	{
		// Handle assets
		if (!InResult.Assets.IsEmpty())
		{
			FMetaHumanCharacterWardrobeIndividualAssets& Files = Character->WardrobeIndividualAssets.FindOrAdd(SlotName);
			const int32 PrevCount = Files.Items.Num();

			for (const FAssetData& Asset : InResult.Assets)
			{
				Files.Items.AddUnique(TSoftObjectPtr<UMetaHumanWardrobeItem>(Asset.GetSoftObjectPath()));
			}

			if (PrevCount != Files.Items.Num())
			{
				Character->MarkPackageDirty();

				IndividualAssetsSection->Update();
			}
		}

		// Handle folders
		if (!InResult.AssetPaths.IsEmpty())
		{
			TArray<FMetaHumanCharacterWardrobeAssetsSection> NewSections;

			Algo::Transform(InResult.AssetPaths, NewSections,
				[this](const FString& AssetPath)
				{
					FDirectoryPath DirPath;
					DirPath.Path = AssetPath;

					return FMetaHumanCharacterWardrobeAssetsSection
					{
						.ContentDirectoryToMonitor = MoveTemp(DirPath),
						.SlotName = SlotName,
						.ClassesToFilter = Sections[0].ClassesToFilter, // Use the same filter as the default one
					};
				});

			if (!NewSections.IsEmpty())
			{
				Sections.Append(NewSections);

				Character->WardrobePaths.Append(NewSections);
				Character->MarkPackageDirty();
				
				BuildDirectorySection();
			}
		}
	}

	void BuildDirectorySection()
	{
		DirSectionsHolder->ClearChildren();
		DirectorySections.Empty();

		for (int32 i = 0; i < Sections.Num(); ++i)
		{
			TSharedPtr<SMetaHumanCharacterWardrobeDirectory> NewDirectorySectionWidget;

			// TODO: Hacky way of disabling wardrobe settings section from removal (they're always on the index zero)
			bool bHasRemoveButton = i > 0;

			DirSectionsHolder->AddSlot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.AutoHeight()
			.Padding(FMargin(0.0f, 6.0f, 0.0f, 0.0f))
			[
				SAssignNew(NewDirectorySectionWidget, SMetaHumanCharacterWardrobeDirectory)
				.Character(Character)
				.Collection(Collection)
				.Section(Sections[i])
				.Selection(Selection)
				.OnClickRemoveDirectoryObserver(bHasRemoveButton
					? FOnMetaHumanWardrobeDirectoryRemoved::CreateLambda([this, i]()
					{
						Character->WardrobePaths.Remove(Sections[i]);
						Character->MarkPackageDirty();
						Sections.RemoveAt(i);

						BuildDirectorySection();
					})
					: nullptr)
			];
			NewDirectorySectionWidget->SetFilter(LastSetFilterText);
			DirectorySections.Add(NewDirectorySectionWidget.ToSharedRef());
		}
	}
};

TSharedRef<IDetailCustomization> FMetaHumanCharacterEditorWardrobeToolDetailCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanCharacterEditorWardrobeToolDetailCustomization>();
}

EVisibility FMetaHumanCharacterEditorWardrobeToolDetailCustomization::GetWardrobeWarningVisibility() const
{
	return FMetaHumanCharacterEditorModule::IsOptionalMetaHumanContentInstalled() ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
}

void FMetaHumanCharacterEditorWardrobeToolDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	if (InDetailBuilder.GetSelectedObjects().IsEmpty())
	{
		return;
	}

	UMetaHumanCharacterEditorWardrobeToolProperties* PropertiesObject = CastChecked<UMetaHumanCharacterEditorWardrobeToolProperties>(InDetailBuilder.GetSelectedObjects()[0].Get());

	if (!PropertiesObject->Collection
		|| !PropertiesObject->Collection->GetPipeline())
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
				for (TSharedPtr<SMetaHumanCharacterWardrobeSlotHolder>& AssetViewer : AssetViewers)
				{
					AssetViewer->SetFilter(NewSearchText);
				}
			})
		];
		CategoryBuilder.AddCustomRow(FText::GetEmpty())
		[
			// Show a warning if the optional wardrobe data are missing
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.Padding(4.f)
				[
					SNew(SWarningOrErrorBox)
					.AutoWrapText(true)
					.MessageStyle(EMessageStyle::Warning)
					.Visibility(this, &FMetaHumanCharacterEditorWardrobeToolDetailCustomization::GetWardrobeWarningVisibility)
					.Message(LOCTEXT("WardrobeMissingPluginAssetsWarningMessage", "The default wardrobe assets are not installed. To make them available in the Wardrobe tool, please enable the MetaHuman Content option in the Unreal Engine installer."))
				]
			]
		];
	}

	// Slot names provided by the specifications. We shouldn't allow any slot which isn't defined there.
	TArray<FName> SpecificationSlotNames;
	PropertiesObject->Collection->GetPipeline()->GetSpecification()->Slots.GetKeys(SpecificationSlotNames);

	const UMetaHumanCharacterEditorWardrobeSettings* WardrobeSettings = GetDefault<UMetaHumanCharacterEditorWardrobeSettings>();

	const TArray<FMetaHumanCharacterWardrobeAssetsSection> Sections =
		UE::MetaHuman::Private::GetObserverSections(
			PropertiesObject->Character,
			PropertiesObject->Collection->GetPipeline()->GetSpecification());

	// Sorted sections by the slot name
	TMap<FName, TArray<FMetaHumanCharacterWardrobeAssetsSection>> SectionsMapped;

	for (const FMetaHumanCharacterWardrobeAssetsSection& Section : Sections)
	{
		SectionsMapped.FindOrAdd(Section.SlotName).Add(Section);
	}

	// Asset viewer per category (e.g. groom, cloth...)
	for (const TPair<FName, TArray<FMetaHumanCharacterWardrobeAssetsSection>>& SectionIt : SectionsMapped)
	{
		if (SectionIt.Key != NAME_None && !SpecificationSlotNames.Contains(SectionIt.Key))
		{
			UE_LOGFMT(LogMetaHumanCharacterEditor, Warning, "Slot {SlotName} is not defined in the pipeline specification, directories will not be added to the watchlist: {DirectoryNames}",
				SectionIt.Key,
				FString::JoinBy(SectionIt.Value, TEXT(", "), [](const FMetaHumanCharacterWardrobeAssetsSection& Section)
					{
						return Section.ContentDirectoryToMonitor.Path;
					}));
			continue;
		}

		TSharedPtr<SMetaHumanCharacterWardrobeSlotHolder> AssetViewer;
		IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory(
			SectionIt.Key,
			WardrobeSettings->SlotNameToCategoryName(SectionIt.Key));
		CategoryBuilder.AddCustomRow(FText::GetEmpty())
		[
			SNew(SBox)
			.Padding(FMargin(10.0f, 0.0f, 0.0f, 10.0f))
			[
				SAssignNew(AssetViewer, SMetaHumanCharacterWardrobeSlotHolder)
				.Character(PropertiesObject->Character)
				.Collection(PropertiesObject->Collection)
				.Selection(PropertiesObject->Selection)
				.SlotName(SectionIt.Key)
				.Sections(SectionIt.Value)
			]
		];

		AssetViewers.Add(MoveTemp(AssetViewer));
	}
}

#undef LOCTEXT_NAMESPACE
