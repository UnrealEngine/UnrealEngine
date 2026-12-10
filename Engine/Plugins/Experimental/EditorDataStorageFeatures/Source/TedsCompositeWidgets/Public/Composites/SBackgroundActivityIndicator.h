// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Columns/ActivityColumns.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

namespace UE::Editor::DataStorage::QueryStack
{
	class IRowNode;
}

namespace UE::Editor::DataStorage
{
	class FActivityQueryStack;
	class ICoreProvider;
	class IUiProvider;

	/**
	 * Shows a spinner while there's ongoing work in an activity table or any table derived from it, with the number of tasks when
	 * there's more than one and a tooltip listing each of them. Shows an idle icon while there's nothing to report.
	 *
	 * Example usage:
	 *	SNew(SBackgroundActivityIndicator)
	 *		.ActivityTable(DebugActivityTableName)
	 */
	class SBackgroundActivityIndicator final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SBackgroundActivityIndicator)
			: _ActivityTable(ActivityTableName)
		{
		}

		// The activity table to report on, including any table derived from it.
		SLATE_ARGUMENT(FName, ActivityTable)

		SLATE_END_ARGS()

		TEDSCOMPOSITEWIDGETS_API void Construct(const FArguments& InArgs);

	private:
		void OnActivitiesChanged(const TSharedPtr<QueryStack::IRowNode>& Node);
		static TSharedRef<SWidget> CreateNoActivityText();
		TSharedRef<SWidget> CreateActivityWidget(RowHandle Activity);

		int32 GetActivityCount() const;
		EVisibility GetIdleVisibility() const;
		EVisibility GetBusyVisibility() const;
		EVisibility GetCountVisibility() const;
		FText GetCountText() const;

		TSharedPtr<FActivityQueryStack> ActivityStack;
		TSharedPtr<SVerticalBox> ToolTipContent;
		ICoreProvider* Storage = nullptr;
		IUiProvider* StorageUi = nullptr;
	};
} // namespace UE::Editor::DataStorage
