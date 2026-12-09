// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioModulationDataTypes.h"
#include "AudioModulationInsightsSettings.h"
#include "Delegates/IDelegateInstance.h"
#include "Settings/VisibleColumnsSettingsMenu.h"
#include "Templates/SharedPointer.h"
#include "Views/TableDashboardViewFactory.h"

namespace AudioModulationInsights
{
	class FAudioModulationContributorsDashboardViewFactory;
	class FAudioModulationDestinationsDashboardViewFactory;
	class FAudioModulationTraceProvider;

	class FAudioModulationDashboardViewFactory final : public UE::Audio::Insights::FTraceObjectTableDashboardViewFactory
	{
	public:
		FAudioModulationDashboardViewFactory();
		~FAudioModulationDashboardViewFactory();

		virtual FName GetName() const override;
	
	private:
		virtual FText GetDisplayName() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual UE::Audio::Insights::EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual void ProcessEntries(UE::Audio::Insights::FTraceTableDashboardViewFactory::EProcessReason Reason) override;
		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;
		virtual const TMap<FName, UE::Audio::Insights::FTraceTableDashboardViewFactory::FColumnData>& GetColumns() const override;
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(TSharedRef<UE::Audio::Insights::IDashboardDataViewEntry> InRowData, const FName& InColumnName) override;
		virtual void SortTable() override;
		virtual bool IsColumnSortable(const FName& InColumnId) const override;
		virtual FSlateColor GetRowColor(const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& InRowDataPtr) override;
		virtual TSharedPtr<SWidget> OnConstructContextMenu() override;
		virtual FReply OnDataRowKeyInput(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) const override;
		virtual void OnSelectionChanged(TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo) override;
		virtual ETextJustify::Type GetColumnJustification(const FName& InColumnId) const override;
		virtual TOptional<ETextOverflowPolicy> GetColumnOverflowPolicy(const FName& InColumnId) const override;
		virtual TSharedRef<SWidget> OnGetSettingsMenuContent() override;
		virtual FText OnGetSettingsMenuToolTip() override;
		virtual TSharedRef<SWidget> CreateSettingsButtonWidget() override;
		virtual void OnHiddenColumnsListChanged() override;

		bool IsModulatorSelected() const;
		bool IsContributorWindowVisible() const;
		void ResetSelectedModulatorId();
		void UpdateContributorWatchWindow();
		void BindCommands();
		void FilterByModulatorName();
		void FilterByModulatorType();
		void RefreshAllTableViews();
		void BuildVisibleColumnsMenuContent(FMenuBuilder& OutMenuBuilder);
		void SyncVisibleColumnsFromSettings();
		TSharedRef<SWidget> MakeModulatorTypeFilterWidget();

#if WITH_EDITOR
		void HandleSettingsChanged();
#endif // WITH_EDITOR

		using FComboBoxSelectionItem = TPair<EModulatorTraceType, FText>;
		TArray<TSharedPtr<FComboBoxSelectionItem>> ComboBoxModulatorTypes;
		TArray<TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>> ContributingEntries;
		
		TSharedPtr<FAudioModulationContributorsDashboardViewFactory> ContributorsDashboard;
		TSharedPtr<FAudioModulationDestinationsDashboardViewFactory> DestinationsDashboard;
		TSharedPtr<FUICommandList> CommandList;
		TSharedPtr<FComboBoxSelectionItem> ComboBoxSelectedModulatorTypes;
		TSharedPtr<FAudioModulationTraceProvider> AudioModulationProvider;
		TSharedPtr<UE::Audio::Insights::FVisibleColumnsSettingsMenu<FAudioModulationVisibleColumns>> VisibleColumnsSettingsMenu;

		FModulatorId SelectedModulatorId = InvalidModulatorId;

#if WITH_EDITOR
		FDelegateHandle OnSettingsChangedHandle;
#endif // WITH_EDITOR
	};
} // namespace AudioModulationInsights
