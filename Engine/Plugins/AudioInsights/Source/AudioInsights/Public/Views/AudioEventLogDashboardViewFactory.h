// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Templates/SharedPointer.h"
#include "Views/TableDashboardViewFactory.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	class FAudioEventLogDashboardViewFactory : public FTraceObjectTableDashboardViewFactory
	{
	public:
		UE_API FAudioEventLogDashboardViewFactory();
		virtual ~FAudioEventLogDashboardViewFactory() = default;

		UE_API virtual FName GetName() const override;
		UE_API virtual FText GetDisplayName() const override;
		UE_API virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		UE_API virtual FSlateIcon GetIcon() const override;
		
		UE_API virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;
		UE_API virtual void RefreshFilteredEntriesListView() override;

	protected:
		UE_API virtual void ProcessEntries(FTraceTableDashboardViewFactory::EProcessReason Reason) override;
		UE_API virtual const TMap<FName, FTraceTableDashboardViewFactory::FColumnData>& GetColumns() const override;

		UE_API virtual void SortTable() override;
		UE_API virtual bool IsColumnSortable(const FName& ColumnId) const override;

		UE_API virtual void OnSelectionChanged(TSharedPtr<IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo) override;
		UE_API virtual bool ClearSelectionOnClick() const override { return true; }
		UE_API virtual const FTableRowStyle* GetRowStyle() const override;

#if WITH_EDITOR
		UE_API virtual TSharedRef<SWidget> MakeAssetMenuBar() const override { return SNullWidget::NullWidget; }
#endif // WITH_EDITOR

	private:
		void SortByPredicate(TFunctionRef<bool(const class FAudioEventLogDashboardEntry&, const class FAudioEventLogDashboardEntry&)> Predicate);

#if !WITH_EDITOR
		void OnTimingViewTimeMarkerChanged(double InTimeMarker);
#endif // !WITH_EDITOR

		TSharedPtr<SWidget> DashboardWidget;
	};
} // namespace UE::Audio::Insights

#undef UE_API