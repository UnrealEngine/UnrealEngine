// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

class SNavigableContentView;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace TedsContentBrowser::Private
{
	/** Removes the FContentSourceSyncRequestColumn of WidgetRow and returns its rows. Unset when the row has no request */
	TOptional<TArray<UE::Editor::DataStorage::RowHandle>> TakeSyncRequest(UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle WidgetRow);

	/** Opens a single folder row, or goes to the folder of Rows and selects them */
	void ShowSyncedRows(SNavigableContentView& View, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows);

	/** Shows in View the rows of each sync request on WidgetRow, the widget row of View, while View lives */
	void WatchSyncRequests(UE::Editor::DataStorage::RowHandle WidgetRow, const TSharedRef<SNavigableContentView>& View);
}
