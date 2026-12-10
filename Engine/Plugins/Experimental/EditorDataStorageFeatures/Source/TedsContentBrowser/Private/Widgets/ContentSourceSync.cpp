// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContentSourceSync.h"

#include "Containers/Ticker.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "SNavigableContentView.h"

namespace TedsContentBrowser::Private
{
	TOptional<TArray<UE::Editor::DataStorage::RowHandle>> TakeSyncRequest(UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle WidgetRow)
	{
		FContentSourceSyncRequestColumn* Request = Storage.IsRowAvailable(WidgetRow)
			? Storage.GetColumn<FContentSourceSyncRequestColumn>(WidgetRow)
			: nullptr;
		if (!Request)
		{
			return {};
		}
		TArray<UE::Editor::DataStorage::RowHandle> Rows = MoveTemp(Request->Rows);
		Storage.RemoveColumn<FContentSourceSyncRequestColumn>(WidgetRow);
		return Rows;
	}

	void ShowSyncedRows(SNavigableContentView& View, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		using namespace UE::Editor::DataStorage;

		if (Rows.IsEmpty())
		{
			return;
		}
		// BrowseToRow opens a folder, or selects an item in its folder. A view with no hierarchy has no folders
		if (Rows.Num() == 1 && View.GetHierarchy().IsSet())
		{
			View.BrowseToRow(Rows[0]);
			return;
		}
		if (View.GetHierarchy().IsSet())
		{
			View.BrowseToRow(View.GetStorage().GetRelationObject(View.GetHierarchy()->NavigationHierarchy, Rows[0]));
		}
		View.TurnOffFiltersHidingRows(Rows);
		View.ClearSelection();
		View.SelectRowsOnNextTick(TArray<RowHandle>(Rows));
	}

	void WatchSyncRequests(UE::Editor::DataStorage::RowHandle WidgetRow, const TSharedRef<SNavigableContentView>& View)
	{
		// The request comes from SContentSourcesView in the Content Browser module, which cannot reach the view itself
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WidgetRow, WeakView = View.ToWeakPtr()](float)
		{
			using namespace UE::Editor::DataStorage;
			const TSharedPtr<SNavigableContentView> PinnedView = WeakView.Pin();
			if (!PinnedView)
			{
				return false;
			}
			if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				if (const TOptional<TArray<RowHandle>> Rows = TakeSyncRequest(*Storage, WidgetRow))
				{
					ShowSyncedRows(*PinnedView, Rows.GetValue());
				}
			}
			return true;
		}));
	}
}
