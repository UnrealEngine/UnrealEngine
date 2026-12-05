// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"

namespace UE::Editor::DataStorage { class ICoreProvider; }

/** Content source that shows the Verse program in the Content Browser, with Verse modules as folders */
class FVerseContentSource : public UE::Editor::ContentBrowser::IContentSource
{
public:
	/** The name of the content source, and of its factory in IContentBrowserSingleton */
	static const FName ContentSourceName;

	FVerseContentSource();
	virtual ~FVerseContentSource() override;

	// IContentSource
	virtual FName GetName() override;
	virtual FText GetDisplayName() override;
	virtual FSlateIcon GetIcon() override;
	virtual void GetAssetViewInitParams(UE::Editor::ContentBrowser::FTableViewerInitParams& OutInitParams) override;
	virtual void OnContentSourceEnabled() override;
	virtual void OnContentSourceDisabled() override;
	virtual bool OnItemDoubleClicked(UE::Editor::DataStorage::RowHandle Row) override;
	virtual bool FillItemContextMenu(FMenuBuilder& MenuBuilder, TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows) override;
	// ~IContentSource

private:
	/**
	 * Binds OnRegistryUpdated of the Verse path registry, and registers the observer of a renamed asset, which update the views. Does
	 * nothing if they are registered
	 */
	void StartObservingItems();

	void StopObservingItems();

	/** Broadcasts OnItemsChanged for every Verse row on the next tick, once for all the changes of a frame */
	void RequestItemsChangedBroadcastForAllItems();

	/** Broadcasts OnItemsChanged on the next tick for each Verse row which links to AssetRow then, as the views show no other asset */
	void RequestItemsChangedBroadcastForAsset(UE::Editor::DataStorage::RowHandle AssetRow);

	/** Adds VerseRow to ChangedItems */
	void AddChangedItem(UE::Editor::DataStorage::RowHandle VerseRow);

	/**
	 * Adds the Verse row which shows the asset of LinkRow to ChangedItems. LinkRow is a row with a link to an asset: the value row of
	 * a field or the type info row of a class
	 */
	void AddChangedAssetLink(UE::Editor::DataStorage::RowHandle LinkRow);

	/** Starts ItemsChangedTicker, which broadcasts OnItemsChanged for the requests of the frame */
	void StartItemsChangedTicker();

	/** Null when the data storage is not available */
	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;

	/** The observer of the renamed assets, which requests an OnItemsChanged broadcast */
	TArray<UE::Editor::DataStorage::QueryHandle> AssetObservers;

	FDelegateHandle VersePathRegistryUpdatedHandle;

	FTSTicker::FDelegateHandle ItemsChangedTicker;

	/** The Verse rows which ItemsChangedTicker broadcasts with OnItemsChanged. Unused while bAreAllItemsChanged is true */
	TSet<UE::Editor::DataStorage::RowHandle> ChangedItems;

	/** True if ItemsChangedTicker broadcasts OnItemsChanged with no row, for a change which can change any row */
	bool bAreAllItemsChanged = false;

	/** The asset rows of RequestItemsChangedBroadcastForAsset, which ItemsChangedTicker checks for a link to a Verse row */
	TSet<UE::Editor::DataStorage::RowHandle> ChangedAssetRows;
};
