// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataStorage/CommonTypes.h"
#include "HierarchyViewerIntefaces.h"
#include "ITedsTableViewer.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackInterfaces.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class IUiProvider;
	class STedsSearchBox;
}

namespace UE::Editor::DataStorage::Debug
{
	/** Lists the statistics published into the data storage, each under the group it belongs to or the statistic it details. */
	class SStatsDebuggerTab final : public SCompoundWidget
	{
	public:

		SLATE_BEGIN_ARGS(SStatsDebuggerTab)
		{}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		TSharedRef<SWidget> CreateStatsViewer();

		TSharedPtr<ITableViewer> StatsViewer;
		TSharedPtr<FHierarchyViewerData> StatsHierarchy;
		TSharedPtr<QueryStack::FQueryNode> StatQuery;
		TSharedPtr<QueryStack::IRowNode> StatRows;
		TSharedPtr<STedsSearchBox> SearchBox;
		ICoreProvider* Storage = nullptr;
		IUiProvider* UiProvider = nullptr;
	};
}
