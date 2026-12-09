// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioModulationDataTypes.h"
#include "AudioModulationInsightsSettings.h"
#include "Settings/SearchFieldsMenu.h"
#include "Settings/VisibleColumnsSettingsMenu.h"
#include "Templates/SharedPointer.h"
#include "Views/TableDashboardViewFactory.h"

#if WITH_EDITOR
#include "Views/AssetEditorContextMenuHelper.h"
#endif // WITH_EDITOR

namespace AudioModulationInsights
{
	class FAudioModulationDashboardEntry;
	class FAudioModulationDestinationDashboardEntry;
	class FAudioModulationDestinationTraceProvider;

	class FAudioModulationDestinationsDashboardViewFactory final : public UE::Audio::Insights::FTraceObjectTableDashboardViewFactory
	{
	public:
		FAudioModulationDestinationsDashboardViewFactory();
		~FAudioModulationDestinationsDashboardViewFactory() = default;

		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(TSharedRef<UE::Audio::Insights::IDashboardDataViewEntry> InRowData, const FName& Column) override;

		void ResetEntries();
		void SetWatchedModulatorEntry(const TWeakPtr<const FAudioModulationDashboardEntry>& InWatchedModulatorEntry, TMap<FModulatorId, FReachableModulatorInfo>&& InReachableModulators);
		void SyncSearchFieldsFromSettings();
		void BuildVisibleColumnsMenuContent(FMenuBuilder& OutMenuBuilder);
		void SyncVisibleColumnsFromSettings();

	private:
		virtual FName GetName() const override;
		virtual FText GetDisplayName() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual UE::Audio::Insights::EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual void ProcessEntries(UE::Audio::Insights::FTraceTableDashboardViewFactory::EProcessReason InReason) override;
		virtual const TMap<FName, FColumnData>& GetColumns() const override;
		virtual void SortTable() override;
		virtual ETextJustify::Type GetColumnJustification(const FName& InColumnId) const override;
		virtual TOptional<ETextOverflowPolicy> GetColumnOverflowPolicy(const FName& InColumnId) const override;
		virtual TSharedPtr<SWidget> GetSearchFieldsMenuWidget() override;
		virtual void OnHiddenColumnsListChanged() override;

#if WITH_EDITOR
		virtual TSharedPtr<SWidget> OnConstructContextMenu() override;
		virtual void OnSelectionChanged(TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo) override;
		virtual FReply OnDataRowKeyInput(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) const override;
#endif // WITH_EDITOR

		// How the watched modulator references a destination row (one flag per distinct icon)
		struct FDestinationReferenceSummary
		{
			bool bDirect = false;
			bool bIndirectParameterPatch = false;
			bool bIndirectControlBus = false;
		};

		TSharedRef<SWidget> MakeTitleWidget();
		FDestinationReferenceSummary GetDestinationReferenceSummary(const FAudioModulationDestinationDashboardEntry& InDestinationEntry) const;
		FText GetReferenceColumnTooltipText(const FAudioModulationDestinationDashboardEntry& InDestinationEntry) const;

		TWeakPtr<const FAudioModulationDashboardEntry> WatchedModulatorEntry;
		TMap<FModulatorId, FReachableModulatorInfo> ReachableModulators;
		TSharedPtr<FAudioModulationDestinationTraceProvider> AudioModulationDestinationProvider;
		TSharedPtr<UE::Audio::Insights::FSearchFieldsMenu<FAudioModulationDestinationSearchFields>> SearchFieldsMenu;
		TSharedPtr<UE::Audio::Insights::FVisibleColumnsSettingsMenu<FAudioModulationDestinationVisibleColumns>> VisibleColumnsSettingsMenu;

#if WITH_EDITOR
		UE::Audio::Insights::FAssetEditorContextMenuHelper AssetContextMenuHelper;
#endif // WITH_EDITOR
	};

} // namespace AudioModulationInsights
