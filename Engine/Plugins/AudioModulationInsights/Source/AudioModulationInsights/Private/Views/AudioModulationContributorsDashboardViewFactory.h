// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioModulationDataTypes.h"
#include "AudioModulationInsightsSettings.h"
#include "Settings/VisibleColumnsSettingsMenu.h"
#include "Templates/SharedPointer.h"
#include "Views/TableDashboardViewFactory.h"

namespace AudioModulationInsights
{
	class FAudioModulationContributorsDashboardViewFactory final : public UE::Audio::Insights::FTraceObjectTableDashboardViewFactory
	{
	public:

		FAudioModulationContributorsDashboardViewFactory();
		~FAudioModulationContributorsDashboardViewFactory();

		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

		void ResetEntries();
		void UpdateEntries(TArray<TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>> InEntries);
		FModulatorId GetSelectedModulatorId() const { return SelectedModulatorId; }
		void OnMainWindowModulatorSelectionChanged(const FModulatorId InSelectedModulatorId);
		void ResetSelectedModulatorId();
		void BuildVisibleColumnsMenuContent(FMenuBuilder& OutMenuBuilder);
		void SyncVisibleColumnsFromSettings();

	private:
		virtual FName GetName() const override;
		virtual FText GetDisplayName() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual UE::Audio::Insights::EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual TSharedPtr<SWidget> OnConstructContextMenu() override;
		virtual const TMap<FName, FColumnData>& GetColumns() const override;
		virtual void OnSelectionChanged(TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry> SelectedItem, ESelectInfo::Type SelectInfo) override;
		virtual FSlateColor GetRowColor(const TSharedPtr<UE::Audio::Insights::IDashboardDataViewEntry>& InRowDataPtr) override;
		virtual ETextJustify::Type GetColumnJustification(const FName& InColumnId) const override;
		virtual TOptional<ETextOverflowPolicy> GetColumnOverflowPolicy(const FName& InColumnId) const override;
		virtual void OnHiddenColumnsListChanged() override;

		// Note: Intentionally not supporting sorting of the contributors. This ensures our selected modulator and final value to always be displayed at the top.
		virtual void SortTable() override {};

		void BindCommands();
		TSharedPtr<FUICommandList> CommandList;
		TSharedPtr<UE::Audio::Insights::FVisibleColumnsSettingsMenu<FAudioModulationVisibleColumns>> VisibleColumnsSettingsMenu;

		FModulatorId SelectedModulatorId = InvalidModulatorId;
		FModulatorId MainWindowSelectedModulatorId = InvalidModulatorId;
	};

} // namespace AudioModulationInsights
