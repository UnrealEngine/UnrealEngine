// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Templates/SharedPointer.h"
#include "Views/TableDashboardViewFactory.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	struct FSubmixDashboardEntry;
	class FSubmixTraceProvider;

	class FSubmixDashboardViewFactory : public FTraceObjectTableDashboardViewFactory
	{
	public:
		UE_API FSubmixDashboardViewFactory();
		UE_API virtual ~FSubmixDashboardViewFactory();

		UE_API virtual FName GetName() const override;
		UE_API virtual FText GetDisplayName() const override;
		UE_API virtual FSlateIcon GetIcon() const override;
		UE_API virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		UE_API virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

		UE_API static void SendSubmixEnvelopeFollowerCVar(const bool bEnableEnvelopeFollower, const FSubmixDashboardEntry& SubmixDashboardEntry);

	protected:
		UE_API virtual TSharedRef<SWidget> GenerateWidgetForColumn(TSharedRef<IDashboardDataViewEntry> InRowData, const FName& InColumnName) override;
		UE_API virtual void ProcessEntries(FTraceTableDashboardViewFactory::EProcessReason Reason) override;
		UE_API virtual const TMap<FName, FTraceTableDashboardViewFactory::FColumnData>& GetColumns() const override;

		UE_API void UpdateAudioMeters();

		UE_API virtual void SortTable() override;

		void HandleOnSubmixAdded(const uint32 InSubmixId);
		void HandleOnSubmixRemoved(const uint32 InSubmixId);
		UE_API void RequestListRefresh();

		TSharedPtr<FSubmixTraceProvider> SubmixProvider;

		TSet<uint32> CheckedSubmixes;
	};
} // namespace UE::Audio::Insights

#undef UE_API
