// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Templates/SharedPointer.h"
#include "Views/TableDashboardViewFactory.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	class FAudioBusTraceProvider;
	struct FAudioBusDashboardEntry;
	struct FAudioMeterInfo;
	struct FMeterToggleState;

	class FAudioBusDashboardViewFactory : public FTraceObjectTableDashboardViewFactory
	{
	public:
		UE_API FAudioBusDashboardViewFactory();
		UE_API virtual ~FAudioBusDashboardViewFactory();

		UE_API virtual FName GetName() const override;
		UE_API virtual FText GetDisplayName() const override;
		UE_API virtual FSlateIcon GetIcon() const override;
		UE_API virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		UE_API virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

	protected:
		enum class UE_API EAudioBusTypeComboboxSelection : uint8
		{
			AssetBased,
			CodeGenerated,
			All
		};

		UE_API TSharedRef<SWidget> MakeAudioBusTypeFilterWidget();

		UE_API virtual TSharedRef<SWidget> GenerateWidgetForColumn(TSharedRef<IDashboardDataViewEntry> InRowData, const FName& InColumnName) override;
		UE_API virtual void ProcessEntries(FTraceTableDashboardViewFactory::EProcessReason Reason) override;
		UE_API virtual const TMap<FName, FTraceTableDashboardViewFactory::FColumnData>& GetColumns() const override;

		UE_API void ReconcileAudioMeters();

		UE_DEPRECATED(6.0, "Audio meter reconciliation is now handled by ReconcileAudioMeters().")
		void RebuildAudioMeters() const {}
		UE_DEPRECATED(6.0, "Audio meter reconciliation is now handled by ReconcileAudioMeters().")
		bool ShouldUpdateAudioMeter(const FAudioBusDashboardEntry& InAudioBusDashboardEntry) const { return false; }
		UE_DEPRECATED(6.0, "Audio meter reconciliation is now handled by ReconcileAudioMeters().")
		void UpdateAudioMeters() const {}
		UE_DEPRECATED(6.0, "Audio meter reconciliation is now handled by ReconcileAudioMeters().")
		void ReactivateAudioMeters() {}

		UE_API void SetAudioBusEnvelopeFollowerEnabled(const FAudioBusDashboardEntry& InAudioBusDashboardEntry, const bool bInEnabled);

		UE_API virtual void SortTable() override;
		UE_API virtual bool IsColumnSortable(const FName& InColumnId) const override;

		UE_API void FilterByAudioBusName();
		UE_API void FilterByAudioBusType();

		UE_API void HandleOnAudioBusAdded(const uint32 InAudioBusId);
		UE_API void HandleOnAudioBusRemoved(const uint32 InAudioBusId);

		UE_API void HandleOnTimeMarkerUpdated();
		UE_API void HandleOnTimeControlMethodReset();

		UE_API void RequestListRefresh();

	private:
		FMeterToggleState HandleGetMeterToggleState(const ::Audio::FDeviceId InDeviceId, const uint32 InEntryId) const;
		void HandleSetMeterEnabled(const ::Audio::FDeviceId InDeviceId, const uint32 InEntryId, const bool bInEnabled);

		TSharedPtr<FAudioBusTraceProvider> AudioBusProvider;

		TSet<uint32> CheckedAudioBuses;

		TMap<uint32, const FAudioMeterInfo*> TrackedAudioMeterInfos;

		using FComboboxSelectionItem = TPair<EAudioBusTypeComboboxSelection, FText>;
		TArray<TSharedPtr<FComboboxSelectionItem>> AudioBusTypes;
		TSharedPtr<FComboboxSelectionItem> SelectedAudioBusType;
	};
} // namespace UE::Audio::Insights

#undef UE_API
