// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "STedsStatsDebugger.h"

#include "Cells/Stats/StatValueWidget.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Styling/AppStyle.h"
#include "TedsAlertColumns.h"
#include "TedsTableViewerColumn.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/STedsSearchBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TedsStatsDebuggerTab"

namespace UE::Editor::DataStorage::Debug
{
	void SStatsDebuggerTab::Construct(const FArguments& InArgs)
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		UiProvider = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		checkf(Storage && UiProvider, TEXT("Cannot create the Statistics Debugger tab without TEDS Core or TEDS UI"));

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Background"))
			[
				CreateStatsViewer()
			]
		];
	}

	TSharedRef<SWidget> SStatsDebuggerTab::CreateStatsViewer()
	{
		TSharedPtr<SWidget> Result;
		const FHierarchyHandle Hierarchy = Storage->GetStatHierarchy();
		if (Storage->IsValidHierarchyHandle(Hierarchy))
		{
			StatsHierarchy = MakeShared<FHierarchyViewerData>(*Storage, Hierarchy);

			// Selecting the name both narrows the query to the statistics, as nothing else carries it, and gives the search box a
			// property to match on.
			FQueryDescription StatQueryDescription = Queries::Select()
				.ReadOnly<FStatNameColumn>()
				.Compile();
			StatQuery = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(StatQueryDescription));

			SearchBox = SNew(STedsSearchBox)
				.InSearchableQueryNode(StatQuery)
				// Statistics are added, removed and attached but never moved to another parent, which RefreshOnUpdate can see.
				.InSearchableQueryFlags(QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate)
				.OutSearchNode(&StatRows);

			// Whoever reads this tab is looking at TEDS itself, so the column tooltips name the types backing each column.
			TSharedPtr<FMetaData> DebuggerMetaData = MakeShared<FMetaData>();
			DebuggerMetaData->AddOrSetMutableData("bUseDisplayNameTooltip", false);

			const TArray<TWeakObjectPtr<const UScriptStruct>> TreeColumns = { FStatNameColumn::StaticStruct() };

			TSharedRef<SHierarchyViewer> Tree = SNew(SHierarchyViewer, StatsHierarchy)
				.TableViewerIdentifier("StatsDebuggerTree")
				.AllNodeProvider(StatRows)
				.Columns(TreeColumns)
				.GenericMetaData(DebuggerMetaData)
				.PrimaryColumn(FStatNameColumn::StaticStruct())
				.ExpandNewRows(true)
				.EmptyRowsMessage(LOCTEXT("NoStatistics", "No statistics are being published."));
			StatsViewer = Tree;

			UiProvider->CreateWidgetConstructors(UiProvider->FindPurpose(FStatValueWidgetConstructor::GetPurposeID()),
				FMetaDataView(),
				[&Tree](IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
				{
					Tree->AddCustomRowWidget(
						MakeShared<FTedsTableViewerColumn>(TEXT("Value"), Constructor), /*bPlaceAtFront*/ false);
					return false;
				});

			// The alert header shows the alert icon and sizes the column to fit it.
			IUiProvider::FWidgetConstructorPtr AlertHeader;
			TArray<TWeakObjectPtr<const UScriptStruct>> AlertHeaderColumns = { Columns::FAlertColumn::StaticStruct() };
			UiProvider->CreateWidgetConstructors(
				UiProvider->FindPurpose(IUiProvider::FPurposeInfo("General", "Header", NAME_None).GeneratePurposeID()),
				IUiProvider::EMatchApproach::LongestMatch, AlertHeaderColumns, FMetaDataView(),
				[&AlertHeader](IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
				{
					AlertHeader = MoveTemp(Constructor);
					return false;
				});

			TArray<TWeakObjectPtr<const UScriptStruct>> AlertColumns = { Columns::FAlertColumn::StaticStruct() };
			UiProvider->CreateWidgetConstructors(UiProvider->FindPurpose(UiProvider->GetGeneralWidgetPurposeID()),
				IUiProvider::EMatchApproach::LongestMatch, AlertColumns, FMetaDataView(),
				[&Tree, &DebuggerMetaData, &AlertHeader](
					IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumns)
				{
					Tree->AddCustomRowWidget(MakeShared<FTedsTableViewerColumn>(TEXT("Alert"), Constructor,
						TArray<TWeakObjectPtr<const UScriptStruct>>(MatchedColumns), AlertHeader, *DebuggerMetaData),
						/*bPlaceAtFront*/ true);
					return false;
				});

			SearchBox->SetTableViewerOwner(StatsViewer);

			Result = SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2.0f)
				[
					SearchBox.ToSharedRef()
				]
				+SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					Tree
				];
		}
		else
		{
			Result = SNew(STextBlock)
				.Text(LOCTEXT("StatisticsUnavailable", "Statistics aren't available, as the statistics hierarchy isn't registered."))
				.AutoWrapText(true);
		}
		return Result.ToSharedRef();
	}
} // namespace UE::Editor::DataStorage::Debug

#undef LOCTEXT_NAMESPACE
