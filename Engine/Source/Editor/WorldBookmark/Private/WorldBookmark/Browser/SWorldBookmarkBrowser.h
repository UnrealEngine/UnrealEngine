// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/TextFilter.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Views/SHeaderRow.h"	
#include "Widgets/Views/STreeView.h"
#include "ContentBrowserItem.h"
#include "AssetTextFilter.h"
#include "UObject/ObjectSaveContext.h"
#include "UnrealEdMisc.h"

class UWorldBookmark;
class IDetailsView;
class SAssetView;

struct FWorldBookmarkTreeItem : TSharedFromThis<FWorldBookmarkTreeItem>
{
public:
	FAssetData BookmarkAsset;
};

typedef TSharedPtr<FWorldBookmarkTreeItem> FWorldBookmarkTreeItemPtr;
typedef TSharedRef<FWorldBookmarkTreeItem> FWorldBookmarkTreeItemRef;

class FWorldBookmarkTableRow : public SMultiColumnTableRow<FWorldBookmarkTreeItemPtr>
{
public:
	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, FWorldBookmarkTreeItemRef InItem);

private:
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

	FText GetLastAccessedText() const;

private:
	TWeakPtr<FWorldBookmarkTreeItem> WeakWorldBookmarkTreeItem;
};

class SWorldBookmarkBrowser : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWorldBookmarkBrowser)
		{}
	SLATE_END_ARGS()

	SWorldBookmarkBrowser();
	virtual ~SWorldBookmarkBrowser();

	void Construct(const FArguments& InArgs);

private:
	void OnGetChildren(FWorldBookmarkTreeItemPtr InItem, TArray<FWorldBookmarkTreeItemPtr>& OutChildren);
	TSharedRef<ITableRow> OnGenerateRow(FWorldBookmarkTreeItemPtr InTreeItem, const TSharedRef<STableViewBase>& OwnerTable);
	void OnSelectedBookmarkChanged(FWorldBookmarkTreeItemPtr InTreeItem, ESelectInfo::Type SelectionType) const;
	void OnBookmarkDoubleClicked(FWorldBookmarkTreeItemPtr InTreeItem);
	FReply OnCreateNewWorldBookmarkClicked();
	void OnSearchBoxTextChanged(const FText& InSearchText);
	void OnColumnSortChanged(const EColumnSortPriority::Type SortPriority, const FName& ColumnId, const EColumnSortMode::Type InSortMode);
	TSharedPtr<SWidget> OnContextMenuOpening();

	void RefreshItems();
	void SortItems();

	EColumnSortMode::Type GetColumnSortMode(const FName ColumnId) const;
	EColumnSortPriority::Type GetColumnSortPriority(const FName InColumnId) const;
	TArray<FAssetViewCustomColumn> GetCustomColumns() const;

	void OnAssetsAdded(TConstArrayView<FAssetData> InAssets);
	void OnAssetRemoved(const FAssetData& InAssetData);
	void OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);
	void OnAssetUpdated(const FAssetData& InAssetData);
	void OnAssetUpdatedOnDisk(const FAssetData& InAssetData);
	void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent);
	void OnObjectPreSave(UObject* InObject, FObjectPreSaveContext InObjectPreSaveContext);

	void OnMapChanged(UWorld* World, EMapChangeType MapChangeType);

	UWorldBookmark* GetSelectedBookmark() const;
	void SetSelectedBookmark(UWorldBookmark* InBookmark);

	void LoadSelectedBookmark();
	void UpdateSelectedBookmark();
	void FindSelectedBookmarkInContentBrowser();
	bool IsValidBookmarkSelected() const;

	bool IsSelectedBookmarkFavorite() const;
	bool IsSelectedBookmarkNotFavorite() const;
	void AddSelectedBookmarkToFavorites();
	void RemoveSelectedBookmarkFromFavorites();	

private:
	FDelegateHandle OnAssetAddedHandle;
	FDelegateHandle OnAssetRemovedHandle;
	FDelegateHandle OnAssetRenamedHandle;
	FDelegateHandle OnAssetUpdatedHandle;
	FDelegateHandle OnAssetUpdatedOnDiskHandle;
	FDelegateHandle OnObjectPropertyChangedHandle;
	FDelegateHandle OnMapChangedHandle;

	TArray<FWorldBookmarkTreeItemPtr>	WorldBookmarkTreeItems;

	TSharedPtr<STreeView<FWorldBookmarkTreeItemPtr>> BookmarksView;

	TSharedPtr<IDetailsView> PropertyView;

	TSharedPtr<FUICommandList> Commands;

	TPair<FName, EColumnSortMode::Type> ColumnsSortingParams[EColumnSortPriority::Max];
	
	FText CurrentSearchString;
};