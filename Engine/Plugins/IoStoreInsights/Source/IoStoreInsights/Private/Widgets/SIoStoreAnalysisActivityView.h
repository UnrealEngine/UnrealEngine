// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/Views/STreeView.h"
#include "Widgets/Views/SHeaderRow.h"

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::IoStoreInsights
{
	struct FIoStoreActivity;

	namespace Private
	{
		struct FActivityInfo
		{
			const FIoStoreActivity* IoStoreActivity = nullptr;
			double Duration = 0;
			bool bIsParent = false;
		};

		struct FActivityInfoChild : public FActivityInfo
		{
		};

		struct FActivityInfoParent : public FActivityInfo
		{
			FString DisplayName;
			uint64 TotalSize = 0;
			TArray<TSharedPtr<FActivityInfo>> Children;
		};
	}

	class SIoStoreAnalysisActivityView : public STreeView<TSharedPtr<Private::FActivityInfo>>
	{
		typedef STreeView<TSharedPtr<Private::FActivityInfo>> Super;

	public:
		SLATE_BEGIN_ARGS(SIoStoreAnalysisActivityView) {}
			SLATE_ARGUMENT(TArray<TSharedPtr<Private::FActivityInfo>>*, TreeItemsSource)
		SLATE_END_ARGS()
		~SIoStoreAnalysisActivityView() = default;

		void Construct(const FArguments& InArgs);
		void SetAnalysisSession(const TraceServices::IAnalysisSession* InAnalysisSession);
		void ApplySort();

	private:
		const TraceServices::IAnalysisSession* AnalysisSession = nullptr;
		TArray<TSharedPtr<Private::FActivityInfo>>* ItemsPtr;
		FName SortColumn;
		EColumnSortMode::Type SortMode = EColumnSortMode::Ascending;

		TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<Private::FActivityInfo> Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnGetChildren(TSharedPtr<Private::FActivityInfo> Item, TArray<TSharedPtr<Private::FActivityInfo>>& OutChildren);
		EColumnSortMode::Type GetColumnSortMode(const FName ColumnId) const;
		void OnColumnSortModeChanged(const EColumnSortPriority::Type SortPriority, const FName & ColumnId, const EColumnSortMode::Type InSortMode);

		void ApplySort( TArray<TSharedPtr<Private::FActivityInfo>>& Items, bool bIsParent );

	};

} //namespace UE::IoStoreInsights

