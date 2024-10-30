// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AssetTextFilter.h"
#include "ContentBrowserItem.h"
#include "Misc/TextFilter.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectSaveContext.h"
#include "UnrealEdMisc.h"
#include "Widgets/Views/SHeaderRow.h"	
#include "Widgets/Views/STreeView.h"

class UWorldBookmark;
class IDetailsView;
class SAssetView;

namespace WorldBookmarkBrowserColumn
{
	struct FColumnDefinition
	{
		FName Id;
		FText DisplayText;
		FText ToolTipText;
	};

	extern const FColumnDefinition Favorite;
	extern const FColumnDefinition RecentlyUsed;
	extern const FColumnDefinition Label;
	extern const FColumnDefinition World;

	extern const TArray<FName> DefaultHiddenColumns;
}

struct FWorldBookmarkTreeItem : TSharedFromThis<FWorldBookmarkTreeItem>
{
public:
	FAssetData BookmarkAsset;

	const FSoftObjectPath& GetBookmarkWorld() const;

	bool bInEditingMode = false;

	/** Delegate for when the context menu requests a rename */
	DECLARE_DELEGATE(FOnRenameRequested);
	FOnRenameRequested OnRenameRequested;

private:
	mutable FSoftObjectPath CachedBookmarkWorld;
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
	FText GetWorldNameText() const;

	bool OnLabelTextVerifyChanged(const FText& InNewText, FText& OutErrorMessage);
	void OnLabelTextCommitted(const FText& NewText, ETextCommit::Type InTextCommit);
	void OnEnterEditingMode();
	void OnExitEditingMode();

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
	TSharedRef<SWidget> GetSettingsMenuContent();
	void ItemScrolledIntoView(FWorldBookmarkTreeItemPtr WorldBookmarkTreeItem, const TSharedPtr<ITableRow>& Widget);

	/** SWidget interface */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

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
	
	void OnSettingsChanged();

	void OnUncontrolledChangelistModuleChanged();

	FWorldBookmarkTreeItemPtr GetSelectedBookmarkTreeItem() const;
	UWorldBookmark* GetSelectedBookmark() const;
	void SetSelectedBookmark(UWorldBookmark* InBookmark);

	bool CanExecuteBookmarkAction() const;

	void LoadSelectedBookmark();
	void UpdateSelectedBookmark();
	void FindSelectedBookmarkInContentBrowser();
	bool IsValidBookmarkSelected() const;

	bool IsSelectedBookmarkFavorite() const;
	bool IsSelectedBookmarkNotFavorite() const;
	void AddSelectedBookmarkToFavorites();
	void RemoveSelectedBookmarkFromFavorites();	

	void RequestRenameSelectedBookmark();
	void DeleteSelectedBookmark();

	bool CanGoToSelectedBookmarkLocation() const;
	void PlayFromSelectedBookmarkLocation();
	void GoToSelectedBookmarkLocation();

private:
	FDelegateHandle OnAssetAddedHandle;
	FDelegateHandle OnAssetRemovedHandle;
	FDelegateHandle OnAssetRenamedHandle;
	FDelegateHandle OnAssetUpdatedHandle;
	FDelegateHandle OnAssetUpdatedOnDiskHandle;
	FDelegateHandle OnObjectPropertyChangedHandle;
	FDelegateHandle OnMapChangedHandle;
	FDelegateHandle OnSettingsChangedHandle;
	FDelegateHandle OnUncontrolledChangelistModuleChangedHandle;

	TArray<FWorldBookmarkTreeItemPtr>	WorldBookmarkTreeItems;

	TSharedPtr<STreeView<FWorldBookmarkTreeItemPtr>> BookmarksView;

	TSharedPtr<IDetailsView> PropertyView;

	TSharedPtr<FUICommandList> Commands;

	TPair<FName, EColumnSortMode::Type> ColumnsSortingParams[EColumnSortPriority::Max];
	
	FText CurrentSearchString;
	
	FWorldBookmarkTreeItemPtr BookmarkPendingRename;

	bool bIsInTick;
	bool bPendingRefresh;
};