// Copyright Epic Games, Inc. All Rights Reserved.
#include "WorldBookmark/Browser/SWorldBookmarkBrowser.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetToolsModule.h"
#include "ContentBrowserDataSource.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SSimpleButton.h"
#include "Toolkits/GlobalEditorCommonCommands.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "Widgets/Input/SSearchBox.h"
#include "WorldBookmark/WorldBookmark.h"
#include "WorldBookmark/WorldBookmarkFactory.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkBrowser"

namespace WorldBookmarkBrowserColumn
{
	namespace Favorite
	{
		FName Id = TEXT("Favorite");
		FText DisplayText = LOCTEXT("Favorite_Text", "");
		FText ToolTipText = LOCTEXT("Favorite_Tooltip", "Favorite");
	};

	namespace RecentlyUsed
	{
		FName Id = TEXT("RecentlyUsed");
		FText DisplayText = LOCTEXT("RecentlyUsed_Text", "");
		FText ToolTipText = LOCTEXT("RecentlyUsed_Tooltip", "Recently Used");
	};

	namespace Label
	{
		FName Id = TEXT("Label");
		FText DisplayText = LOCTEXT("Label_Text", "Name");
		FText ToolTipText = LOCTEXT("Label_Tooltip", "World Bookmark name");
	};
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

	ColumnsSortingParams[EColumnSortPriority::Primary] = { WorldBookmarkBrowserColumn::Favorite::Id, EColumnSortMode::Ascending };
	ColumnsSortingParams[EColumnSortPriority::Secondary] = { WorldBookmarkBrowserColumn::Label::Id, EColumnSortMode::Ascending };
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
}

static FSlateIcon GetFavoriteWorldBookmarkIcon(bool bIsFavorite)
{
	const FName FavoriteIconName = bIsFavorite ? "WorldPartition.WorldBookmark.IsFavorite" : "WorldPartition.WorldBookmark.IsNotFavorite";
	return FSlateIcon(FAppStyle::Get().GetStyleSetName(), FavoriteIconName);
}

static FSlateIcon GetRecentlyUsedWorldBookmarkIcon()
{
	const FName RecentlyUsedIconName = "WorldPartition.WorldBookmark.RecentlyUsed";
	return FSlateIcon(FAppStyle::Get().GetStyleSetName(), RecentlyUsedIconName);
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

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)

		// Favorite
		+ SHeaderRow::Column(WorldBookmarkBrowserColumn::Favorite::Id)
		.SortMode(this, &SWorldBookmarkBrowser::GetColumnSortMode, WorldBookmarkBrowserColumn::Favorite::Id)
		.SortPriority(this, &SWorldBookmarkBrowser::GetColumnSortPriority, WorldBookmarkBrowserColumn::Favorite::Id)
		.OnSort(this, &SWorldBookmarkBrowser::OnColumnSortChanged)
		.FixedWidth(32)
		.DefaultLabel(WorldBookmarkBrowserColumn::Favorite::DisplayText)
		.DefaultTooltip(WorldBookmarkBrowserColumn::Favorite::ToolTipText)

		// RecentlyUsed
		+ SHeaderRow::Column(WorldBookmarkBrowserColumn::RecentlyUsed::Id)
		.SortMode(this, &SWorldBookmarkBrowser::GetColumnSortMode, WorldBookmarkBrowserColumn::RecentlyUsed::Id)
		.SortPriority(this, &SWorldBookmarkBrowser::GetColumnSortPriority, WorldBookmarkBrowserColumn::RecentlyUsed::Id)
		.OnSort(this, &SWorldBookmarkBrowser::OnColumnSortChanged)
		.FixedWidth(32)
		.DefaultLabel(WorldBookmarkBrowserColumn::RecentlyUsed::DisplayText)
		.DefaultTooltip(WorldBookmarkBrowserColumn::RecentlyUsed::ToolTipText)

		// Label
		+ SHeaderRow::Column(WorldBookmarkBrowserColumn::Label::Id)
		.SortMode(this, &SWorldBookmarkBrowser::GetColumnSortMode, WorldBookmarkBrowserColumn::Label::Id)
		.SortPriority(this, &SWorldBookmarkBrowser::GetColumnSortPriority, WorldBookmarkBrowserColumn::Label::Id)
		.OnSort(this, &SWorldBookmarkBrowser::OnColumnSortChanged)
		.DefaultLabel(WorldBookmarkBrowserColumn::Label::DisplayText)
		.DefaultTooltip(WorldBookmarkBrowserColumn::Label::ToolTipText);

	BookmarksView = SNew(STreeView<FWorldBookmarkTreeItemPtr>)
		.TreeItemsSource(&WorldBookmarkTreeItems)
		.SelectionMode(ESelectionMode::Single)
		.OnGetChildren(this, &SWorldBookmarkBrowser::OnGetChildren)
		.OnGenerateRow(this, &SWorldBookmarkBrowser::OnGenerateRow)
		.OnSelectionChanged(this, &SWorldBookmarkBrowser::OnSelectedBookmarkChanged)
		.OnMouseButtonDoubleClick(this, &SWorldBookmarkBrowser::OnBookmarkDoubleClicked)
		.OnContextMenuOpening(this, &SWorldBookmarkBrowser::OnContextMenuOpening)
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
			.VAlign(VAlign_Top)
			.HAlign(HAlign_Fill)			
			.Padding(0.0f)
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
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("CreateNewWorldBookmak", "Create a new world bookmark"))
					.OnClicked(this, &SWorldBookmarkBrowser::OnCreateNewWorldBookmarkClicked)
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(FAppStyle::Get().GetBrush("WorldPartition.WorldBookmark.Create"))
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
	Commands->MapAction(FGlobalEditorCommonCommands::Get().FindInContentBrowser, FUIAction(
		FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::FindSelectedBookmarkInContentBrowser),
		FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected)
	));
}

void SWorldBookmarkBrowser::RefreshItems()
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TArray<FAssetData> AssetsData;
	const bool bSearchSubClasses = true;
	AssetRegistry.GetAssetsByClass(UWorldBookmark::StaticClass()->GetClassPathName(), AssetsData, bSearchSubClasses);

	UWorldBookmark* PreviousSelection = GetSelectedBookmark();

	WorldBookmarkTreeItems.Reset();

	for (const FAssetData& AssetData : AssetsData)
	{
		static const FName NAME_BookmarkWorld(TEXT("WorldName"));

		FString WorldAssetName;
		if (!AssetData.GetTagValue(NAME_BookmarkWorld, WorldAssetName))
		{
			continue;
		}

		FSoftObjectPath WorldAssetPath = FSoftObjectPath(WorldAssetName);
		UAssetRegistryHelpers::FixupRedirectedAssetPath(WorldAssetPath);

		FSoftObjectPath CurrentWorldPath = FSoftObjectPath(GetCurrentWorld());
		if (CurrentWorldPath != WorldAssetPath)
		{
			continue;
		}

		if (!CurrentSearchString.IsEmpty() && !AssetData.AssetName.ToString().Contains(CurrentSearchString.ToString()))
		{
			continue;
		}

		FWorldBookmarkTreeItemPtr& Item = WorldBookmarkTreeItems.Emplace_GetRef(MakeShared<FWorldBookmarkTreeItem>());
		Item->BookmarkAsset = AssetData;
	}

	SortItems();	

	// Restore selected bookmark after refresh
	SetSelectedBookmark(PreviousSelection);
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

			if (SortOrder.Key == WorldBookmarkBrowserColumn::Favorite::Id)
			{
				return ApplySortMode(WorldBookmarkA->GetIsUserFavorite() == WorldBookmarkB->GetIsUserFavorite() ? 0 : WorldBookmarkA->GetIsUserFavorite() ? -1 : 1);
			}
			else if (SortOrder.Key == WorldBookmarkBrowserColumn::RecentlyUsed::Id)
			{
				return ApplySortMode(WorldBookmarkA->GetUserLastLoadedTimeStampUTC() == WorldBookmarkB->GetUserLastLoadedTimeStampUTC() ? 0 : WorldBookmarkA->GetUserLastLoadedTimeStampUTC() < WorldBookmarkB->GetUserLastLoadedTimeStampUTC() ? -1 : 1);
			}
			else if (SortOrder.Key == WorldBookmarkBrowserColumn::Label::Id)
			{
				return ApplySortMode(WorldBookmarkA->GetName() == WorldBookmarkB->GetName() ? 0 : WorldBookmarkA->GetName() < WorldBookmarkB->GetName() ? -1 : 1);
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

void FWorldBookmarkTableRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, FWorldBookmarkTreeItemRef InItem)
{
	WeakWorldBookmarkTreeItem = InItem;	
	SMultiColumnTableRow<FWorldBookmarkTreeItemPtr>::Construct(InArgs, OwnerTable);
}

TSharedRef<SWidget> FWorldBookmarkTableRow::GenerateWidgetForColumn(const FName& ColumnName)
{
	if (WeakWorldBookmarkTreeItem.IsValid())
	{
		if (ColumnName == WorldBookmarkBrowserColumn::Favorite::Id)
		{
			if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WeakWorldBookmarkTreeItem.Pin()->BookmarkAsset.GetAsset()))
			{
				if (WorldBookmark->GetIsUserFavorite())
				{
					return SNew(SBox)
						.Padding(2.0f)
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						[
							SNew(SImage)
								.DesiredSizeOverride(FVector2D(24, 24))
								.ColorAndOpacity(FSlateColor::UseForeground())
								.Image(GetFavoriteWorldBookmarkIcon(true).GetIcon())
						];
				}
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::RecentlyUsed::Id)
		{
			if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WeakWorldBookmarkTreeItem.Pin()->BookmarkAsset.GetAsset()))
			{
				FTimespan LastLoaded = FDateTime::UtcNow() - WorldBookmark->GetUserLastLoadedTimeStampUTC();
				if (LastLoaded < FTimespan::FromDays(14))
				{
					return SNew(SBox)
						.Padding(2.0f)
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						[
							SNew(SImage)
								.DesiredSizeOverride(FVector2D(24, 24))
								.ColorAndOpacity(FSlateColor::UseForeground())
								.Image(GetRecentlyUsedWorldBookmarkIcon().GetIcon())
						];
				}
			}
		}
		else if (ColumnName == WorldBookmarkBrowserColumn::Label::Id)
		{
			return SNew(SVerticalBox)
			
			+ SVerticalBox::Slot()
			.Padding(10, 5, 0, 0)
			.AutoHeight()
			[
				SNew(STextBlock)
					.Text(FText::FromName(WeakWorldBookmarkTreeItem.Pin()->BookmarkAsset.AssetName))
			]

			+ SVerticalBox::Slot()
			.Padding(10, 0, 0, 5)
			.AutoHeight()
			[
				SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(this, &FWorldBookmarkTableRow::GetLastAccessedText)
			];
		}
	}

	return SNullWidget::NullWidget;
}

FText FWorldBookmarkTableRow::GetLastAccessedText() const
{
	if (WeakWorldBookmarkTreeItem.IsValid() && WeakWorldBookmarkTreeItem.Pin()->BookmarkAsset.IsValid())
	{
		if (UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(WeakWorldBookmarkTreeItem.Pin()->BookmarkAsset.GetAsset()))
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
		// Update it with the current state of the editor
		NewWorldBookmark->Update();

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
		// Load
		MenuBuilder.AddMenuEntry(
			LOCTEXT("LoadBookmark", "Load Bookmark"),
			LOCTEXT("LoadBookmarkToolTip", "Load this bookmark and apply it's state to the world."),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "WorldPartition.WorldBookmark.GoTo"),
			FUIAction(
				FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::LoadSelectedBookmark),
				FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected)
			)
		);

		// Update
		MenuBuilder.AddMenuEntry(
			LOCTEXT("UpdateBookmark", "Update Bookmark"),
			LOCTEXT("UpdateBookmarkToolTip", "Update this bookmark using the current state of the world."),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "WorldPartition.WorldBookmark.Update"),
			FUIAction(
				FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::UpdateSelectedBookmark),
				FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected)
			)
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AddToFavorite", "Add to Favorite"),
			LOCTEXT("AddToFavorite_ToolTip", "Add this bookmark to your favorites."),
			GetFavoriteWorldBookmarkIcon(false),
			FUIAction(
				FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::AddSelectedBookmarkToFavorites),
				FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateSP(this, &SWorldBookmarkBrowser::IsSelectedBookmarkNotFavorite)
			)
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("RemoveFromFavorite", "Remove from Favorite"),
			LOCTEXT("RemoveFromFavorite_ToolTip", "Remove this bookmark from your favorites."),
			GetFavoriteWorldBookmarkIcon(true),
			FUIAction(
				FExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::RemoveSelectedBookmarkFromFavorites),
				FCanExecuteAction::CreateSP(this, &SWorldBookmarkBrowser::IsValidBookmarkSelected),
				FIsActionChecked(),
				FIsActionButtonVisible::CreateSP(this, &SWorldBookmarkBrowser::IsSelectedBookmarkFavorite)
			)
		);
	}

	MenuBuilder.EndSection();

	// Asset Options
	MenuBuilder.BeginSection(TEXT("AssetOptionsSection"), LOCTEXT("AssetOptionsText", "Asset Options"));
	{
		// Find In Content Browser
		MenuBuilder.AddMenuEntry(FGlobalEditorCommonCommands::Get().FindInContentBrowser);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

bool IsWorldBookmarkAsset(const FAssetData& InAssetData)
{
	return InAssetData.AssetClassPath == UWorldBookmark::StaticClass()->GetClassPathName();
}

bool IsWorldBookmarkAsset(UObject* InObject)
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
		return SelectedBookmark->SetIsUserFavorite(true);
	}
}

void SWorldBookmarkBrowser::RemoveSelectedBookmarkFromFavorites()
{
	if (UWorldBookmark* SelectedBookmark = GetSelectedBookmark())
	{
		return SelectedBookmark->SetIsUserFavorite(false);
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

UWorldBookmark* SWorldBookmarkBrowser::GetSelectedBookmark() const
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
	if (!SelectedItem.IsValid() || !SelectedItem->BookmarkAsset.IsValid())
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

#undef LOCTEXT_NAMESPACE

