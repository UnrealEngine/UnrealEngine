// Copyright Epic Games, Inc. All Rights Reserved.
#include "WorldBookmark/Browser/SWorldBookmarkBrowser.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetToolsModule.h"
#include "AssetViewUtils.h"
#include "ContentBrowserDataSource.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "Kismet2/DebuggerCommands.h"
#include "LevelEditor.h"
#include "LevelEditorCameraEditorState.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PropertyEditorModule.h"
#include "SLevelViewport.h"
#include "SourceControlHelpers.h"
#include "SSimpleButton.h"
#include "Toolkits/GlobalEditorCommonCommands.h"
#include "UncontrolledChangelistsModule.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "WorldBookmark/WorldBookmark.h"
#include "WorldBookmark/WorldBookmarkCommands.h"
#include "WorldBookmark/WorldBookmarkFactory.h"
#include "WorldBookmark/WorldBookmarkStyle.h"
#include "WorldBookmark/Browser/WorldBookmarkBrowserSettings.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkBrowser"

namespace WorldBookmarkBrowserColumn
{
	const FColumnDefinition Favorite =
	{
		TEXT("Favorite"),
		LOCTEXT("Column_Favorite_Text", "Favorite"),
		LOCTEXT("Column_Favorite_Tooltip", "Favorite")
	};

	const FColumnDefinition RecentlyUsed =
	{
		TEXT("RecentlyUsed"),
		LOCTEXT("Column_RecentlyUsed_Text", "Recently Used"),
		LOCTEXT("Column_RecentlyUsed_Tooltip", "Recently Used")
	};

	const FColumnDefinition Label =
	{
		TEXT("Label"),
		LOCTEXT("Column_Label_Text", "Name"),
		LOCTEXT("Column_Label_Tooltip", "World Bookmark name")
	};

	const FColumnDefinition World =
	{
		TEXT("World"),
		LOCTEXT("Column_World_Text", "World"),
		LOCTEXT("Column_World_Tooltip", "World Name")
	};

	const TArray<FName> DefaultHiddenColumns = { World.Id };
}

static UWorld* GetCurrentWorld()
{
	if (GEditor)
	{
		if (UWorld* EditorWorld = GEditor->GetEditorWorldContext().World())
		{
			return EditorWorld;
		}
	}
	return nullptr;
}

SWorldBookmarkBrowser::SWorldBookmarkBrowser()
	: bIsInTick(false)
	, bPendingRefresh(false)
{
	// Listen for asset registry updates
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	OnAssetAddedHandle = AssetRegistry.OnAssetsAdded().AddRaw(this, &SWorldBookmarkBrowser::OnAssetsAdded);
	OnAssetRemovedHandle = AssetRegistry.OnAssetRemoved().AddRaw(this, &SWorldBookmarkBrowser::OnAssetRemoved);
	OnAssetRenamedHandle = AssetRegistry.OnAssetRenamed().AddRaw(this, &SWorldBookmarkBrowser::OnAssetRenamed);
	OnAssetUpdatedHandle = AssetRegistry.OnAssetUpdated().AddRaw(this, &SWorldBookmarkBrowser::OnAssetUpdated);
	OnAssetUpdatedOnDiskHandle = AssetRegistry.OnAssetUpdatedOnDisk().AddRaw(this, &SWorldBookmarkBrowser::OnAssetUpdatedOnDisk);
	
	// Listen for when assets are loaded or changed
	OnObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &SWorldBookmarkBrowser::OnObjectPropertyChanged);

	// Listen for map change events
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
	OnMapChangedHandle = LevelEditorModule.OnMapChanged().AddRaw(this, &SWorldBookmarkBrowser::OnMapChanged);

	ColumnsSortingParams[EColumnSortPriority::Primary] = { WorldBookmarkBrowserColumn::Favorite.Id, EColumnSortMode::Ascending };
	ColumnsSortingParams[EColumnSortPriority::Secondary] = { WorldBookmarkBrowserColumn::Label.Id, EColumnSortMode::Ascending };

	OnSettingsChangedHandle = UWorldBookmarkBrowserSettings::OnSettingsChanged().AddRaw(this, &SWorldBookmarkBrowser::OnSettingsChanged);
}

SWorldBookmarkBrowser::~SWorldBookmarkBrowser()
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	AssetRegistry.OnAssetAdded().Remove(OnAssetAddedHandle);
	AssetRegistry.OnAssetRemoved().Remove(OnAssetRemovedHandle);
	AssetRegistry.OnAssetRenamed().Remove(OnAssetRenamedHandle);
	AssetRegistry.OnAssetUpdated().Remove(OnAssetUpdatedHandle);
	AssetRegistry.OnAssetUpdatedOnDisk().Remove(OnAssetUpdatedOnDiskHandle);
	
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);

	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
	LevelEditorModule.OnMapChanged().Remove(OnMapChangedHandle);

	UWorldBookmarkBrowserSettings::OnSettingsChanged().Remove(OnSettingsChangedHandle);
}

static FSlateIcon GetFavoriteWorldBookmarkIcon(bool bIsFavorite)
{
	const FName FavoriteIconName = bIsFavorite ? "WorldBookmark.IsFavorite" : "WorldBookmark.IsNotFavorite";
	return FSlateIcon(FWorldBookmarkStyle::Get().GetStyleSetName(), FavoriteIconName);
}

static FSlateIcon GetRecentlyUsedWorldBookmarkIcon()
{
	const FName RecentlyUsedIconName = "WorldBookmark.RecentlyUsed";
	return FSlateIcon(FWorldBookmarkStyle::Get().GetStyleSetName(), RecentlyUsedIconName);
}

static TSharedRef<SWidget> CreateIconWidget(const FSlateIcon& SlateIcon)
{
	return SNew(SBox)
		.Padding(2.0f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
				.DesiredSizeOverride(FVector2D(20, 20))
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(SlateIcon.GetIcon())
		];
}

void SWorldBookmarkBrowser::Construct(const FArguments& InArgs)
{
	RefreshItems();

	// Create a property view
	FPropertyEditorModule& EditModule = FModuleManager::Get().GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	PropertyView = EditModule.CreateDetailView(DetailsViewArgs);
	PropertyView->SetObject(nullptr, true);

	auto HeaderRowColumn = [this](const WorldBookmarkBrowserColumn::FColumnDefinition& InColumn) -> SHeaderRow::FColumn::FArguments
	{
		return SHeaderRow::Column(InColumn.Id)
			.SortMode(this, &SWorldBookmarkBrowser::GetColumnSortMode, InColumn.Id)
			.SortPriority(this, &SWorldBookmarkBrowser::GetColumnSortPriority, InColumn.Id)
			.OnSort(this, &SWorldBookmarkBrowser::OnColumnSortChanged)
			.DefaultLabel(InColumn.DisplayText)
			.DefaultTooltip(InColumn.ToolTipText);
	};

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		.CanSelectGeneratedColumn(true)
		.HiddenColumnsList(UWorldBookmarkBrowserSettings::GetHiddenColumns())
		.OnHiddenColumnsListChanged_Lambda([this]()
		{
			UWorldBookmarkBrowserSettings::SetHiddenColumns(BookmarksView->GetHeaderRow()->GetHiddenColumnIds());
		})

		// Favorite
		+ HeaderRowColumn(WorldBookmarkBrowserColumn::Favorite)
		.FixedWidth(32)
		.HeaderContent()
		[
			CreateIconWidget(GetFavoriteWorldBookmarkIcon(true))
		]

		// RecentlyUsed
		+ HeaderRowColumn(WorldBookmarkBrowserColumn::RecentlyUsed)
		.FixedWidth(32)
		.HeaderContent()
		[
			CreateIconWidget(GetRecentlyUsedWorldBookmarkIcon())
		]

		// Label
		+ HeaderRowColumn(WorldBookmarkBrowserColumn::Label)
		.ShouldGenerateWidget(true) // Ensure the column cannot be hidden (grayed out in the show/hide drop down menu)

		// World
		+ HeaderRowColumn(WorldBookmarkBrowserColumn::World);

	BookmarksView = SNew(STreeView<FWorldBookmarkTreeItemPtr>)
		.TreeItemsSource(&WorldBookmarkTreeItems)
		.SelectionMode(ESelectionMode::Single)
		.OnGetChildren(this, &SWorldBookmarkBrowser::OnGetChildren)
		.OnGenerateRow(this, &SWorldBookmarkBrowser::OnGenerateRow)
		.OnSelectionChanged(this, &SWorldBookmarkBrowser::OnSelectedBookmarkChanged)
		.OnMouseButtonDoubleClick(this, &SWorldBookmarkBrowser::OnBookmarkDoubleClicked)
		.OnContextMenuOpening(this, &SWorldBookmarkBrowser::OnContextMenuOpening)
		.OnItemScrolledIntoView(this, &SWorldBookmarkBrowser::ItemScrolledIntoView)
		.HeaderRow
		(
			HeaderRow
		);

	TSharedRef<SSearchBox> SearchBoxRef = SNew(SSearchBox)
		.OnTextChanged(this, &SWorldBookmarkBrowser::OnSearchBoxTextChanged);		

	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Vertical)
		.Style(FAppStyle::Get(), "DetailsView.Splitter")

		// Bookmark List
		+ SSplitter::Slot()
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.0f, 8.0f, 8.0f, 4.0f)
			.VAlign(VAlign_Top)
			.HAlign(HAlign_Fill)			
			[
				SNew(SHorizontalBox)
				
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Fill)
				.FillWidth(1.0f)
				[
					SearchBoxRef
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("CreateNewWorldBookmak", "Create a new world bookmark"))
					.OnClicked(this, &SWorldBookmarkBrowser::OnCreateNewWorldBookmarkClicked)
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(FWorldBookmarkStyle::Get().GetBrush("WorldBookmark.CreateBookmark"))
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButtonWithIcon")
					.OnGetMenuContent(this, &SWorldBookmarkBrowser::GetSettingsMenuContent)
					.HasDownArrow(false)
					.ButtonContent()
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					]
				]
			]

			+ SVerticalBox::Slot()
			[
				BookmarksView.ToSharedRef()
			]
		]

		// Details Propery View
		+ SSplitter::Slot()
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.Padding(2, 4, 0, 0)
			[
				PropertyView.ToSharedRef()
			]
		]
	];

	Commands = MakeShareable(new FUICommandList());

	Commands->MapAction(FGlobalEditorCommonCommands::Get().FindInContentBrowser,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::FindSelectedBookmarkInContentBrowser),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected));

	Commands->MapAction(FGenericCommands::Get().Rename,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::RequestRenameSelectedBookmark),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected));

	Commands->MapAction(FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::DeleteSelectedBookmark),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected));

	Commands->MapAction(FWorldBookmarkCommands::Get().LoadBookmark,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::LoadSelectedBookmark),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::CanExecuteBookmarkAction));

	Commands->MapAction(FWorldBookmarkCommands::Get().UpdateBookmark,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::UpdateSelectedBookmark),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::CanExecuteBookmarkAction));
	
	Commands->MapAction(FWorldBookmarkCommands::Get().AddToFavorite,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::AddSelectedBookmarkToFavorites),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected),
		FIsActionChecked(),
		FIsActionButtonVisible::CreateSP(this, &SWorldBookmarkBrowser::IsSelectedBookmarkNotFavorite));

	Commands->MapAction(FWorldBookmarkCommands::Get().RemoveFromFavorite,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::RemoveSelectedBookmarkFromFavorites),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected),
		FIsActionChecked(),
		FIsActionButtonVisible::CreateSP(this, &SWorldBookmarkBrowser::IsSelectedBookmarkFavorite));

	Commands->MapAction(FWorldBookmarkCommands::Get().PlayFromLocation,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::PlayFromSelectedBookmarkLocation),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::CanGoToSelectedBookmarkLocation));

	Commands->MapAction(FWorldBookmarkCommands::Get().MoveCameraToLocation,
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::GoToSelectedBookmarkLocation),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::CanGoToSelectedBookmarkLocation));
}

TSharedRef<SWidget> SWorldBookmarkBrowser::GetSettingsMenuContent()
{
	FMenuBuilder MenuBuilder(false, nullptr);

	// World Bookmark
	MenuBuilder.BeginSection(TEXT("SettingsMenuSection_Show"), LOCTEXT("SettingsMenuSection_Show", "Show"));
	{
		// Show Only For Current World
		MenuBuilder.AddMenuEntry(
			LOCTEXT("Settings_ShowOnlyForCurrentWorld", "Show Only For Current World"),
			LOCTEXT("Settings_ShowOnlyForCurrentWorld_Tooltip", "Displays only bookmarks that are bound to the current world"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateStatic(&UWorldBookmarkBrowserSettings::ToggleShowOnlyBookmarksForCurrentWorld),
				FCanExecuteAction(),
				FIsActionChecked::CreateStatic(&UWorldBookmarkBrowserSettings::GetShowOnlyBookmarksForCurrentWorld)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		// Show Only Uncontrolled Bookmarks
		MenuBuilder.AddMenuEntry(
			LOCTEXT("Settings_ShowOnlyUncontrolledBookmarks", "Show Only Uncontrolled Bookmarks"),
			LOCTEXT("Settings_ShowOnlyUncontrolledBookmarks_Tooltip", "Displays only local bookmarks that are kept in an uncontrolled changelist"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateStatic(&UWorldBookmarkBrowserSettings::ToggleShowOnlyUncontrolledBookmarks),
				FCanExecuteAction(),
				FIsActionChecked::CreateStatic(&UWorldBookmarkBrowserSettings::GetShowOnlyUncontrolledBookmarks)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		// Show Only Favorite Bookmarks
		MenuBuilder.AddMenuEntry(
			LOCTEXT("Settings_ShowOnlyFavoriteBookmarks", "Show Only Favorite Bookmarks"),
			LOCTEXT("Settings_ShowOnlyFavoriteBookmarks_Tooltip", "Displays only bookmarks that were flagged as favorite"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateStatic(&UWorldBookmarkBrowserSettings::ToggleShowOnlyFavoriteBookmarks),
				FCanExecuteAction(),
				FIsActionChecked::CreateStatic(&UWorldBookmarkBrowserSettings::GetShowOnlyFavoriteBookmarks)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		// Show Only Last Recently Used Bookmarks
		MenuBuilder.AddMenuEntry(
			LOCTEXT("Settings_ShowOnlyLastRecentlyUsedBookmarks", "Show Only Last Recently Used Bookmarks"),
			LOCTEXT("Settings_ShowOnlyLastRecentlyUsedBookmarks_Tooltip", "Displays only bookmarks that were recently used"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateStatic(&UWorldBookmarkBrowserSettings::ToggleShowOnlyLastRecentlyUsedBookmarks),
				FCanExecuteAction(),
				FIsActionChecked::CreateStatic(&UWorldBookmarkBrowserSettings::GetShowOnlyLastRecentlyUsedBookmarks)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		// Last recently used items
		TSharedRef<SSpinBox<int32>> Slider = SNew(SSpinBox<int32>)
			.MinValue(0)
			.MaxValue(10)
			.ToolTipText(LOCTEXT("Settings_MaxLastRecentlyUsedItems_Tooltip", "Maximum number of last recently used items to display"))
			.Value_Static(&UWorldBookmarkBrowserSettings::GetMaxLastRecentlyUsedItems)
			.OnValueChanged_Static(UWorldBookmarkBrowserSettings::SetMaxLastRecentlyUsedItems);
		
		const bool bNoIndent = true;
		MenuBuilder.AddWidget(Slider, LOCTEXT("Settings_MaxLastRecentlyUsedItems", "Last recently used items"), bNoIndent);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

FReply SWorldBookmarkBrowser::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	bool bIsRenamingAsset = false;
	if (FWorldBookmarkTreeItemPtr SelectedBookmarkTreeItem = GetSelectedBookmarkTreeItem())
	{
		bIsRenamingAsset = SelectedBookmarkTreeItem->bInEditingMode;
	}
		
	if (bIsRenamingAsset || Commands->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SWorldBookmarkBrowser::RefreshItems()
{
	// Never perform a refresh outside of the tick method
	if (!bIsInTick)
	{
		bPendingRefresh = true;
		return;
	}

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TArray<FAssetData> AssetsData;
	const bool bSearchSubClasses = true;
	AssetRegistry.GetAssetsByClass(UWorldBookmark::StaticClass()->GetClassPathName(), AssetsData, bSearchSubClasses);

	UWorldBookmark* PreviousSelection = GetSelectedBookmark();

	WorldBookmarkTreeItems.Reset();

	FSoftObjectPath CurrentWorldPath = FSoftObjectPath(GetCurrentWorld());
	
	TArray<FUncontrolledChangelistStateRef> UncontrolledChangelistsStates;
	if (UWorldBookmarkBrowserSettings::GetShowOnlyUncontrolledBookmarks())
	{
		UncontrolledChangelistsStates = FUncontrolledChangelistsModule::Get().GetChangelistStates();
	}

	// Filter based on "Show Only Bookmarks For Current World"
	auto FilterForCurrentWorld = [&CurrentWorldPath](const FAssetData& AssetData)
	{
		if (UWorldBookmarkBrowserSettings::GetShowOnlyBookmarksForCurrentWorld())
		{
			static const FName NAME_BookmarkWorld(TEXT("WorldName"));

			FString WorldAssetName;
			if (!AssetData.GetTagValue(NAME_BookmarkWorld, WorldAssetName))
			{
				return false;
			}

			FSoftObjectPath WorldAssetPath = FSoftObjectPath(WorldAssetName);
			UAssetRegistryHelpers::FixupRedirectedAssetPath(WorldAssetPath);
			if (CurrentWorldPath != WorldAssetPath)
			{
				return false;
			}
		}

		return true;
	};

	// Filter based on "Show Only Uncontrolled Bookmarks"
	auto FilterUncontrolledBookmarks = [&UncontrolledChangelistsStates](const FAssetData& AssetData)
	{
		if (UWorldBookmarkBrowserSettings::GetShowOnlyUncontrolledBookmarks())
		{
			const FString BookmarkFileName = USourceControlHelpers::PackageFilename(AssetData.PackageName.ToString());
			bool bIsUncontrolledFile = false;

			for (const FUncontrolledChangelistStateRef& UncontrolledChangelistState : UncontrolledChangelistsStates)
			{
				if (UncontrolledChangelistState->GetFilenames().Contains(BookmarkFileName))
				{
					bIsUncontrolledFile = true;
					break;
				}
			}

			if (!bIsUncontrolledFile)
			{
				return false;
			}
		}

		return true;
	};

	// Filter based on "Show Only Favorite Bookmarks"
	auto FilterFavoriteBookmarks = [](const FAssetData& AssetData)
	{
		if (UWorldBookmarkBrowserSettings::GetShowOnlyFavoriteBookmarks())
		{
			UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(AssetData.GetAsset());
			if (!WorldBookmark->GetIsUserFavorite())
			{
				return false;
			}
		}

		return true;
	};

	// Filter based on "Show Only Last Recently Used Bookmarks"
	auto FilterLRUBookmarks = [](const FAssetData& AssetData)
	{
		if (UWorldBookmarkBrowserSettings::GetShowOnlyLastRecentlyUsedBookmarks())
		{
			UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(AssetData.GetAsset());
			if (WorldBookmark->GetUserLastLoadedTimeStampUTC() == FDateTime::MinValue())
			{
				return false;
			}
		}

		return true;
	};

	// Filter based on the seach box value
	auto FilterSearch = [this](const FAssetData& AssetData)
	{
		if (!CurrentSearchString.IsEmpty() && !AssetData.AssetName.ToString().Contains(CurrentSearchString.ToString()))
		{
			return false;
		}

		return true;
	};
		
	using FAssetDataFilterPredicate = TFunction<bool(const FAssetData&)>;
	TArray<FAssetDataFilterPredicate> AssetFiltering =
	{
		FilterForCurrentWorld,
		FilterUncontrolledBookmarks,
		FilterFavoriteBookmarks,
		FilterLRUBookmarks,
		FilterSearch
	};

	// Remove all elements which doesn't pass the filters
	AssetsData.RemoveAllSwap([&AssetFiltering](const FAssetData& AssetData)
	{
		// Remove the element if any of the filter return false.
		return Algo::AnyOf(AssetFiltering, [&AssetData](const FAssetDataFilterPredicate& Pred)
		{
			return !Pred(AssetData);
		});
	});

	// Handle special case for LRU items, only keep N items
	if (UWorldBookmarkBrowserSettings::GetShowOnlyLastRecentlyUsedBookmarks() &&
		AssetsData.Num() > UWorldBookmarkBrowserSettings::GetMaxLastRecentlyUsedItems())
	{
		AssetsData.Sort([](const FAssetData& AssetA, const FAssetData& AssetB) 
		{
			UWorldBookmark* WorldBookmarkA = Cast<UWorldBookmark>(AssetA.GetAsset());
			UWorldBookmark* WorldBookmarkB = Cast<UWorldBookmark>(AssetB.GetAsset());
			return WorldBookmarkA->GetUserLastLoadedTimeStampUTC() > WorldBookmarkB->GetUserLastLoadedTimeStampUTC();
		});
		AssetsData.SetNum(UWorldBookmarkBrowserSettings::GetMaxLastRecentlyUsedItems());
	}

	for (const FAssetData& AssetData : AssetsData)
	{
		FWorldBookmarkTreeItemPtr& Item = WorldBookmarkTreeItems.Emplace_GetRef(MakeShared<FWorldBookmarkTreeItem>());
		Item->BookmarkAsset = AssetData;
	}

	SortItems();	

	// Restore selected bookmark after refresh
	SetSelectedBookmark(PreviousSelection);

	bPendingRefresh = false;
}

void SWorldBookmarkBrowser::SortItems()
{
	WorldBookmarkTreeItems.Sort([this](const FWorldBookmarkTreeItemPtr& A, const FWorldBookmarkTreeItemPtr& B)
	{
		auto CompareItems = [&](const TPair<FName, EColumnSortMode::Type>& SortOrder) -> int32
		{
			auto ApplySortMode = [&](int32 SortResult) { return SortOrder.Value == EColumnSortMode::Ascending ? SortResult : -SortResult; };
			
			if (!A.IsValid() || !B.IsValid())
			{
				return A.IsValid() ? -1 : 0;
			}

			UWorldBookmark* WorldBookmarkA = Cast<UWorldBookmark>(A->BookmarkAsset.GetAsset());
			UWorldBookmark* WorldBookmarkB = Cast<UWorldBookmark>(B->BookmarkAsset.GetAsset());
			
			if (!WorldBookmarkA || !WorldBookmarkB)
			{
				return WorldBookmarkA ? -1 : 0;
			}

			if (SortOrder.Key == WorldBookmarkBrowserColumn::Favorite.Id)
			{
				return ApplySortMode(WorldBookmarkA->GetIsUserFavorite() == WorldBookmarkB->GetIsUserFavorite() ? 0 : WorldBookmarkA->GetIsUserFavorite() ? -1 : 1);
			}
			else if (SortOrder.Key == WorldBookmarkBrowserColumn::RecentlyUsed.Id)
			{
				return ApplySortMode(WorldBookmarkA->GetUserLastLoadedTimeStampUTC() == WorldBookmarkB->GetUserLastLoadedTimeStampUTC() ? 0 : WorldBookmarkA->GetUserLastLoadedTimeStampUTC() < WorldBookmarkB->GetUserLastLoadedTimeStampUTC() ? -1 : 1);
			}
			else if (SortOrder.Key == WorldBookmarkBrowserColumn::Label.Id)
			{
				return ApplySortMode(WorldBookmarkA->GetName() == WorldBookmarkB->GetName() ? 0 : WorldBookmarkA->GetName() < WorldBookmarkB->GetName() ? -1 : 1);
			}
			else if (SortOrder.Key == WorldBookmarkBrowserColumn::World.Id)
			{
				return ApplySortMode(A->GetBookmarkWorld().GetAssetName() == B->GetBookmarkWorld().GetAssetName() ? 0 : A->GetBookmarkWorld().GetAssetName() < B->GetBookmarkWorld().GetAssetName() ? -1 : 1);
			}
		
			checkf(false, TEXT("Unsupported sort order: %s"), *SortOrder.Key.ToString());
			return 0;
		};

		// Primary Sort
		int32 PrimarySortOrder = CompareItems(ColumnsSortingParams[EColumnSortPriority::Primary]);
		if (PrimarySortOrder != 0)
		{
			return PrimarySortOrder < 0;
		}

		// Secondary Sort
		int32 SecondarySortOrder = CompareItems(ColumnsSortingParams[EColumnSortPriority::Secondary]);
		return SecondarySortOrder < 0;
	});

	if (BookmarksView)
	{
		BookmarksView->RequestListRefresh();
	}
}

const FSoftObjectPath& FWorldBookmarkTreeItem::GetBookmarkWorld() const
{
	if (CachedBookmarkWorld.IsNull())
	{
		CachedBookmarkWorld = UWorldBookmark::GetWorldFromAssetData(BookmarkAsset);
	}	

	return CachedBookmarkWorld;
}

void FWorldBookmarkTableRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, FWorldBookmarkTreeItemRef InItem)
{
	WeakWorldBookmarkTreeItem = InItem;	
	SMultiColumnTableRow<FWorldBookmarkTreeItemPtr>::Construct(InArgs, OwnerTable);
}

TSharedRef<SWidget> FWorldBookmarkTableRow::GenerateWidgetForColumn(const FName& ColumnName)
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		if (ColumnName == WorldBookmarkBrowserColumn::Favorite.Id)
		{
			if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
			{
				if (WorldBookmark->GetIsUserFavorite())
				{
					return CreateIconWidget(GetFavoriteWorldBookmarkIcon(true));
				}
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::RecentlyUsed.Id)
		{
			if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
			{
				FTimespan LastLoaded = FDateTime::UtcNow() - WorldBookmark->GetUserLastLoadedTimeStampUTC();
				if (LastLoaded < FTimespan::FromDays(14))
				{
					return CreateIconWidget(GetRecentlyUsedWorldBookmarkIcon());
				}
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::Label.Id)
		{
			TSharedPtr<SInlineEditableTextBlock> InlineEditableTextBlock;

			TSharedRef<SWidget> LabelWidget =
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(10, 5, 0, 0)
				.AutoHeight()
				[
					SAssignNew(InlineEditableTextBlock, SInlineEditableTextBlock)
						.Text(FText::FromName(WorldBookmarkTreeItem->BookmarkAsset.AssetName))
						.OnVerifyTextChanged(this, &FWorldBookmarkTableRow::OnLabelTextVerifyChanged)
						.OnTextCommitted(this, &FWorldBookmarkTableRow::OnLabelTextCommitted)
						.OnEnterEditingMode(this, &FWorldBookmarkTableRow::OnEnterEditingMode)
						.OnExitEditingMode(this, &FWorldBookmarkTableRow::OnExitEditingMode)
						.IsSelected(this, &FWorldBookmarkTableRow::IsSelected)
				]
				+ SVerticalBox::Slot()
				.Padding(10, 0, 0, 5)
				.AutoHeight()
				[
					SNew(STextBlock)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(this, &FWorldBookmarkTableRow::GetLastAccessedText)
				];

			WorldBookmarkTreeItem->OnRenameRequested.BindSP(InlineEditableTextBlock.Get(), &SInlineEditableTextBlock::EnterEditingMode);

			return LabelWidget;
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::World.Id)
		{
			return SNew(SBox)
				.Padding(2.0f)
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
						.Text(this, &FWorldBookmarkTableRow::GetWorldNameText)
				];
		}
	}

	return SNullWidget::NullWidget;
}

static FSoftObjectPath GetBookmarkObjectPath(FWorldBookmarkTreeItemPtr InWorldBookmarkTreeItem)
{
	return InWorldBookmarkTreeItem->BookmarkAsset.GetSoftObjectPath();
}

static FSoftObjectPath GetRenamedBookmarkObjectPath(FWorldBookmarkTreeItemPtr InWorldBookmarkTreeItem, const FText& InNewAssetName)
{
	const FString PackagePath = InWorldBookmarkTreeItem->BookmarkAsset.PackagePath.ToString();
	const FString NewObjectPath = FString::Format(TEXT("{0}/{1}.{1}"), { *PackagePath, *InNewAssetName.ToString() });
	return FSoftObjectPath(NewObjectPath);
}

bool FWorldBookmarkTableRow::OnLabelTextVerifyChanged(const FText& InNewText, FText& OutErrorMessage)
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		const FSoftObjectPath NewObjectPath = GetRenamedBookmarkObjectPath(WorldBookmarkTreeItem, InNewText);
		return AssetViewUtils::IsValidObjectPathForCreate(NewObjectPath.ToString(), OutErrorMessage);
	}
	else
	{
		return false;
	}
}

void FWorldBookmarkTableRow::OnLabelTextCommitted(const FText& InNewText, ETextCommit::Type InTextCommit)
{
	FText ErrorMessage;
	if (OnLabelTextVerifyChanged(InNewText, ErrorMessage))
	{
		if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
		{
			FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");

			TArray<FAssetRenameData> AssetsAndNames;
			const FSoftObjectPath OldObjectPath = GetBookmarkObjectPath(WorldBookmarkTreeItem);
			const FSoftObjectPath NewObjectPath = GetRenamedBookmarkObjectPath(WorldBookmarkTreeItem, InNewText);
			new (AssetsAndNames) FAssetRenameData(OldObjectPath, NewObjectPath);

			AssetToolsModule.Get().RenameAssetsWithDialog(AssetsAndNames);
		}
	}
}

void FWorldBookmarkTableRow::OnEnterEditingMode()
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		WorldBookmarkTreeItem->bInEditingMode = true;
	}
}

void FWorldBookmarkTableRow::OnExitEditingMode()
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		WorldBookmarkTreeItem->bInEditingMode = false;
	}
}

FText FWorldBookmarkTableRow::GetLastAccessedText() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WorldBookmarkTreeItem->BookmarkAsset.GetAsset()))
		{
			FDateTime LastLoadedUTC = WorldBookmark->GetUserLastLoadedTimeStampUTC();

			if (LastLoadedUTC != FDateTime::MinValue())
			{
				FTimespan UTCOffset = FDateTime::UtcNow() - FDateTime::Now();
				uint64 AdjustedTicks = LastLoadedUTC.GetTicks() - UTCOffset.GetTicks();
				FDateTime LastLoadedLocal = FDateTime(AdjustedTicks);

				return FText::Format(LOCTEXT("LastAccessedDateTime", "Last accessed {0}"), FText::AsDateTime(LastLoadedUTC, TEXT("%Y-%m-%d %H:%M")));
			}
		}
	}

	return FText();
}

FText FWorldBookmarkTableRow::GetWorldNameText() const
{
	if (FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem = WeakWorldBookmarkTreeItem.Pin())
	{
		return FText::FromString(WorldBookmarkTreeItem->GetBookmarkWorld().GetAssetName());
	}

	return FText();
}

void SWorldBookmarkBrowser::OnGetChildren(FWorldBookmarkTreeItemPtr InItem, TArray<FWorldBookmarkTreeItemPtr>& OutChildren)
{
}

TSharedRef<ITableRow> SWorldBookmarkBrowser::OnGenerateRow(FWorldBookmarkTreeItemPtr InTreeItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(FWorldBookmarkTableRow, OwnerTable, InTreeItem.ToSharedRef());
}

void SWorldBookmarkBrowser::OnSelectedBookmarkChanged(FWorldBookmarkTreeItemPtr InTreeItem, ESelectInfo::Type SelectionType) const
{
	UWorldBookmark* SelectedWorldBookmark = nullptr;

	if (InTreeItem.IsValid() && InTreeItem->BookmarkAsset.IsValid())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(InTreeItem->BookmarkAsset.GetAsset()))
		{
			SelectedWorldBookmark = WorldBookmark;
		}
	}

	PropertyView->SetObject(SelectedWorldBookmark);
}

void SWorldBookmarkBrowser::OnBookmarkDoubleClicked(FWorldBookmarkTreeItemPtr InTreeItem)
{
	if (InTreeItem.IsValid() && InTreeItem->BookmarkAsset.IsValid())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(InTreeItem->BookmarkAsset.GetAsset()))
		{
			WorldBookmark->Load();

			// Loading an item will update it's last load time - refresh the UI
			RefreshItems();
		}
	}
}

FReply SWorldBookmarkBrowser::OnCreateNewWorldBookmarkClicked()
{
	FAssetToolsModule& AssetToolsModule = FAssetToolsModule::GetModule();
	UWorldBookmarkFactory* Factory = NewObject<UWorldBookmarkFactory>();

	// Create a new bookmark asset
	UObject* NewAsset = AssetToolsModule.Get().CreateAssetWithDialog(UWorldBookmark::StaticClass(), Factory);
	if (UWorldBookmark* NewWorldBookmark = Cast<UWorldBookmark>(NewAsset))
	{
		// Show it in the content browser
		GEditor->SyncBrowserToObject(NewWorldBookmark);

		// Refresh the bookmark browser to ensure the new bookmark is shown
		RefreshItems();

		// Make sure the new bookmark is selected
		SetSelectedBookmark(NewWorldBookmark);
	}

	return FReply::Handled();
}

void SWorldBookmarkBrowser::OnSearchBoxTextChanged(const FText& InSearchText)
{
	if (!CurrentSearchString.EqualTo(InSearchText))
	{
		CurrentSearchString = InSearchText;
		RefreshItems();
	}
}

EColumnSortMode::Type SWorldBookmarkBrowser::GetColumnSortMode(const FName InColumnId) const
{
	if (ColumnsSortingParams[EColumnSortPriority::Primary].Key == InColumnId)
	{
		return ColumnsSortingParams[EColumnSortPriority::Primary].Value;
	}

	if (ColumnsSortingParams[EColumnSortPriority::Secondary].Key == InColumnId)
	{
		return ColumnsSortingParams[EColumnSortPriority::Secondary].Value;
	}

	return EColumnSortMode::None;
}

EColumnSortPriority::Type SWorldBookmarkBrowser::GetColumnSortPriority(const FName InColumnId) const
{
	if (ColumnsSortingParams[EColumnSortPriority::Primary].Key == InColumnId)
	{
		return EColumnSortPriority::Primary;
	}

	if (ColumnsSortingParams[EColumnSortPriority::Secondary].Key == InColumnId)
	{
		return EColumnSortPriority::Secondary;
	}

	return EColumnSortPriority::None;
}

void SWorldBookmarkBrowser::OnColumnSortChanged(const EColumnSortPriority::Type InSortPriority, const FName& InColumnId, const EColumnSortMode::Type InSortMode)
{
	ColumnsSortingParams[InSortPriority].Key = InColumnId;
	ColumnsSortingParams[InSortPriority].Value = InSortMode;

	SortItems();
}

TSharedPtr<SWidget> SWorldBookmarkBrowser::OnContextMenuOpening()
{
	FMenuBuilder MenuBuilder(true, Commands);

	// World Bookmark
	MenuBuilder.BeginSection(TEXT("WorldBookmarkMenuSection"), LOCTEXT("WorldBookmarkMenuSection_Label", "World Bookmark"));
	{
		MenuBuilder.AddMenuEntry(FWorldBookmarkCommands::Get().LoadBookmark);
		MenuBuilder.AddMenuEntry(FWorldBookmarkCommands::Get().UpdateBookmark);
		MenuBuilder.AddMenuEntry(FWorldBookmarkCommands::Get().AddToFavorite);
		MenuBuilder.AddMenuEntry(FWorldBookmarkCommands::Get().RemoveFromFavorite);
		MenuBuilder.AddMenuEntry(FWorldBookmarkCommands::Get().PlayFromLocation);
		MenuBuilder.AddMenuEntry(FWorldBookmarkCommands::Get().MoveCameraToLocation);
	}

	MenuBuilder.EndSection();

	// Asset Options
	MenuBuilder.BeginSection(TEXT("AssetOptionsSection"), LOCTEXT("AssetOptionsText", "Asset Options"));
	{
		// Find In Content Browser
		MenuBuilder.AddMenuEntry(FGlobalEditorCommonCommands::Get().FindInContentBrowser);

		// Rename
		MenuBuilder.AddMenuEntry(FGenericCommands::Get().Rename);

		// Delete
		MenuBuilder.AddMenuEntry(FGenericCommands::Get().Delete);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

static bool IsWorldBookmarkAsset(const FAssetData& InAssetData)
{
	return InAssetData.AssetClassPath == UWorldBookmark::StaticClass()->GetClassPathName();
}

static bool IsWorldBookmarkAsset(UObject* InObject)
{
	return InObject->IsA<UWorldBookmark>();
}

void SWorldBookmarkBrowser::OnAssetsAdded(TConstArrayView<FAssetData> InAssets)
{
	for (const FAssetData& InAssetData : InAssets)
	{
		if (IsWorldBookmarkAsset(InAssetData))
		{
			RefreshItems();
		}
	}
}

void SWorldBookmarkBrowser::OnAssetRemoved(const FAssetData& InAssetData)
{
	if (IsWorldBookmarkAsset(InAssetData))
	{
		RefreshItems();
	}
}

void SWorldBookmarkBrowser::OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath)
{
	if (IsWorldBookmarkAsset(InAssetData))
	{
		if (FWorldBookmarkTreeItemPtr SelectedBookmarkTreeItem = GetSelectedBookmarkTreeItem())
		{
			// If the selected tree item is the one that was renamed, assign the new AssetData to it
			// This will allow it to remain selected after the view refreshes.
			if (SelectedBookmarkTreeItem->BookmarkAsset.GetObjectPathString() == InOldObjectPath)
			{
				SelectedBookmarkTreeItem->BookmarkAsset = InAssetData;
			}
		}

		RefreshItems();
	}
}

void SWorldBookmarkBrowser::OnAssetUpdated(const FAssetData& InAssetData)
{
	if (IsWorldBookmarkAsset(InAssetData))
	{
		RefreshItems();
	}
}

void SWorldBookmarkBrowser::OnAssetUpdatedOnDisk(const FAssetData& InAssetData)
{
	if (IsWorldBookmarkAsset(InAssetData))
	{
		RefreshItems();
	}
}

void SWorldBookmarkBrowser::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent)
{
	if (IsWorldBookmarkAsset(InObject))
	{
		RefreshItems();
	}
}

void SWorldBookmarkBrowser::OnObjectPreSave(UObject* InObject, FObjectPreSaveContext InObjectPreSaveContext)
{
	if (IsWorldBookmarkAsset(InObject))
	{
		RefreshItems();
	}
}

void SWorldBookmarkBrowser::OnMapChanged(UWorld* World, EMapChangeType MapChangeType)
{
	RefreshItems();
}

void SWorldBookmarkBrowser::OnSettingsChanged()
{
	if (UWorldBookmarkBrowserSettings::GetShowOnlyUncontrolledBookmarks())
	{
		if (!OnUncontrolledChangelistModuleChangedHandle.IsValid())
		{
			OnUncontrolledChangelistModuleChangedHandle = FUncontrolledChangelistsModule::Get().OnUncontrolledChangelistModuleChanged.AddRaw(this, &SWorldBookmarkBrowser::OnUncontrolledChangelistModuleChanged);
		}
	}
	else if (OnUncontrolledChangelistModuleChangedHandle.IsValid())
	{
		FUncontrolledChangelistsModule::Get().OnUncontrolledChangelistModuleChanged.Remove(OnUncontrolledChangelistModuleChangedHandle);
		OnUncontrolledChangelistModuleChangedHandle.Reset();
	}

	RefreshItems();
}

void SWorldBookmarkBrowser::OnUncontrolledChangelistModuleChanged()
{
	RefreshItems();
}

bool SWorldBookmarkBrowser::CanExecuteBookmarkAction() const
{
	// Disable actions in PIE
	if (GEditor->PlayWorld != nullptr || GEditor->bIsSimulatingInEditor)
	{
		return false;
	}

	// Disable actions if no bookmark is selected
	return IsValidBookmarkSelected();
}

void SWorldBookmarkBrowser::LoadSelectedBookmark()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		SelectedBookmark->Load();
	}
}

void SWorldBookmarkBrowser::UpdateSelectedBookmark()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		SelectedBookmark->Update();
		PropertyView->ForceRefresh();
	}
}

void SWorldBookmarkBrowser::FindSelectedBookmarkInContentBrowser()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		ContentBrowserModule.Get().SyncBrowserToAssets(TArray<UObject*>({ SelectedBookmark }));
	}
}

void SWorldBookmarkBrowser::AddSelectedBookmarkToFavorites()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		SelectedBookmark->SetIsUserFavorite(true);
		RefreshItems();
	}
}

void SWorldBookmarkBrowser::RemoveSelectedBookmarkFromFavorites()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		SelectedBookmark->SetIsUserFavorite(false);
		RefreshItems();
	}
}

bool SWorldBookmarkBrowser::IsSelectedBookmarkFavorite() const
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		return SelectedBookmark->GetIsUserFavorite();
	}

	return false;
}

bool SWorldBookmarkBrowser::IsSelectedBookmarkNotFavorite() const
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		return !SelectedBookmark->GetIsUserFavorite();
	}

	return true;
}

bool SWorldBookmarkBrowser::IsValidBookmarkSelected() const
{
	return GetSelectedBookmark() != nullptr;
}

FWorldBookmarkTreeItemPtr SWorldBookmarkBrowser::GetSelectedBookmarkTreeItem() const
{
	if (!BookmarksView)
	{
		return nullptr;
	}

	const TArray<FWorldBookmarkTreeItemPtr> Selection = BookmarksView->GetSelectedItems();
	if (Selection.Num() != 1)
	{
		return nullptr;
	}

	FWorldBookmarkTreeItemPtr SelectedItem = Selection[0];
	if (!SelectedItem || !SelectedItem->BookmarkAsset.IsValid())
	{
		return nullptr;
	}

	return SelectedItem;
}

UWorldBookmark* SWorldBookmarkBrowser::GetSelectedBookmark() const
{
	FWorldBookmarkTreeItemPtr SelectedItem = GetSelectedBookmarkTreeItem();
	if (!SelectedItem)
	{
		return nullptr;
	}

	return Cast<UWorldBookmark>(SelectedItem->BookmarkAsset.GetAsset());
}

void SWorldBookmarkBrowser::SetSelectedBookmark(UWorldBookmark* InBookmark)
{
	if (!BookmarksView)
	{
		return;
	}

	if (InBookmark)
	{
		FWorldBookmarkTreeItemPtr* BookmarkTreeItem = WorldBookmarkTreeItems.FindByPredicate([InBookmark](FWorldBookmarkTreeItemPtr InItem)
		{
			return InItem->BookmarkAsset == InBookmark;
		});

		if (BookmarkTreeItem)
		{
			BookmarksView->SetSelection(*BookmarkTreeItem);
			BookmarksView->RequestScrollIntoView(*BookmarkTreeItem);
		}
	}
	else
	{
		BookmarksView->ClearSelection();
	}
}

void SWorldBookmarkBrowser::ItemScrolledIntoView(FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem, const TSharedPtr<ITableRow>& Widget)
{
	if (BookmarkPendingRename && WorldBookmarkTreeItem == BookmarkPendingRename)
	{
		// Abort the rename if our widget has lost focus.
		TSharedPtr<SWindow> OwnerWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
		if (OwnerWindow && OwnerWindow->HasAnyUserFocusOrFocusedDescendants())
		{
			// We know the tree item is now visible, bring up the editable text block.
			BookmarkPendingRename->OnRenameRequested.ExecuteIfBound();
		}

		BookmarkPendingRename.Reset();
	}
}

void SWorldBookmarkBrowser::RequestRenameSelectedBookmark()
{
	if (FWorldBookmarkTreeItemPtr SelectedBookmarkTreeItem = GetSelectedBookmarkTreeItem())
	{
		// Before showing the inline editable text block, we must ensure that the tree item is visible.
		BookmarkPendingRename = SelectedBookmarkTreeItem;
		BookmarksView->RequestScrollIntoView(SelectedBookmarkTreeItem);
	}
}

void SWorldBookmarkBrowser::DeleteSelectedBookmark()
{
	if (FWorldBookmarkTreeItemPtr SelectedBookmarkTreeItem = GetSelectedBookmarkTreeItem())
	{
		ObjectTools::DeleteAssets({ SelectedBookmarkTreeItem->BookmarkAsset });
	}
}

static bool AskForWorldChangeConfirmation(UWorldBookmark* WorldBookmark)
{
	TSoftObjectPtr<UWorld> BookmarkWorld = WorldBookmark->GetEditorState<UWorldEditorState>()->GetStateWorld();
	if (BookmarkWorld != GetCurrentWorld())
	{
		const FText MessageBoxTitle = LOCTEXT("WorldBookmark_DifferentWorldDlg_Title", "Open Bookmark World?");
		const FText MessageBoxText = LOCTEXT("WorldBookmark_DifferentWorldDlg_Text", "This bookmark is for a different world, are you sure you want to open it?");
		const EAppReturnType::Type Response = FMessageDialog::Open(EAppMsgType::YesNo, MessageBoxText, MessageBoxTitle);
		if (Response != EAppReturnType::Yes)
		{
			return false;
		}
	}

	return true;
}

bool SWorldBookmarkBrowser::CanGoToSelectedBookmarkLocation() const
{
	if (!CanExecuteBookmarkAction())
	{
		return false;
	}

	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		if (SelectedBookmark->HasEditorState<ULevelEditorCameraEditorState>())
		{
			return true;
		}
	}

	return false;
}

void SWorldBookmarkBrowser::PlayFromSelectedBookmarkLocation()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		// Test if state contains LevelEditorCameraState ?
		if (SelectedBookmark->HasEditorState<ULevelEditorCameraEditorState>())
		{
			if (!AskForWorldChangeConfirmation(SelectedBookmark))
			{
				return;
			}

			SelectedBookmark->LoadStates({ UWorldEditorState::StaticClass() });

			if (const ULevelEditorCameraEditorState* CameraEditorState = SelectedBookmark->GetEditorState<ULevelEditorCameraEditorState>())
			{
				FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
				TSharedPtr<IAssetViewport> ActiveViewport = LevelEditorModule.GetFirstActiveViewport();
				FPlayWorldCommandCallbacks::StartPlayFromHere(CameraEditorState->GetCameraLocation(), CameraEditorState->GetCameraRotation(), ActiveViewport);
			}
		}
	}
}

void SWorldBookmarkBrowser::GoToSelectedBookmarkLocation()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		// Test if state contains LevelEditorCameraState ?
		if (SelectedBookmark->HasEditorState<ULevelEditorCameraEditorState>())
		{
			if (!AskForWorldChangeConfirmation(SelectedBookmark))
			{
				return;
			}

			SelectedBookmark->LoadStates({ ULevelEditorCameraEditorState::StaticClass() });
		}
	}
}

void SWorldBookmarkBrowser::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	TGuardValue<bool> IsInTickGuard(bIsInTick, true);

	if (bPendingRefresh)
	{
		RefreshItems();
	}

	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
}

#undef LOCTEXT_NAMESPACE

