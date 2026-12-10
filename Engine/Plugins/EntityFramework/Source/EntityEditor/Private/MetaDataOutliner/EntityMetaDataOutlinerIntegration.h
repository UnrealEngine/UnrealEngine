// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"

class ISceneOutliner;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	struct FQueryDescription;
}

namespace UE::Editor::Outliner
{
	struct FTedsOutlinerParams;
}

/** What the Scene Graph outliner needs to show the entity metadata rows (FEntityMetaDataTag). Game thread only. */
namespace UE::EntityEditor::MetaDataOutliner
{
	/** Admits the metadata rows into an outliner query, next to the rows with an object. */
	void AddToOutlinerQuery(UE::Editor::DataStorage::FQueryDescription& InOutQueryDescription);

	/** Lets the outliner's hide and show observers (FHideRowFromUITag added or removed) see the metadata rows. */
	void AddToObserverQueries(UE::Editor::Outliner::FTedsOutlinerParams& InOutOutlinerParams);

	/** Whether the row is a metadata row: the row of a node of the entity metadata tree, hidden while the node's entity is loaded. */
	bool IsMetaDataRow(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::RowHandle InRow);

	/** Whether the rows of the table are metadata rows. */
	bool IsMetaDataTable(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::TableHandle InTable);

	/** Registers an outliner that shows the metadata rows, so that RequestFullRefresh reaches it. */
	void RegisterOutliner(const TSharedPtr<ISceneOutliner>& InOutliner);

	/** Fully refreshes every registered outliner that is still open. */
	void RequestFullRefresh();
}
