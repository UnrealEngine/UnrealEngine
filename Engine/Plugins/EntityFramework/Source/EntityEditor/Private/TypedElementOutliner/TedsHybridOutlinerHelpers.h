// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "SceneOutlinerStandaloneTypes.h"
#include "DataStorage/Handles.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

class ISceneOutliner;
struct ISceneOutlinerTreeItem;

namespace TEDSOutliner::Helpers
{
	using namespace UE::Editor::DataStorage;
	
	ENTITYEDITOR_API FSceneOutlinerTreeItemID TEDSOutlinerDealiaser(RowHandle RowHandle);

	ENTITYEDITOR_API RowHandle GetRowHandleFromOutlinerItem(const ISceneOutlinerTreeItem& InItem);
	
	ENTITYEDITOR_API RowHandle GetSCCRowHandleFromOutlinerItem(const ISceneOutlinerTreeItem& InItem, const ICoreProvider* Storage);

	ENTITYEDITOR_API void RegisterOutlinerSCCFilters(TSharedRef<ISceneOutliner> InOutliner);
	
	// Don't hardcode more filters here unless absolutely necessary in the short term. The hybrid mode will eventually be deprecated and
	// you should register filters with the full TEDS Outliner instead.
	ENTITYEDITOR_API void RegisterOutlinerFilters(TSharedRef<ISceneOutliner> InOutliner);
	
	ENTITYEDITOR_API bool ShowRowHandlesColumn();
}
