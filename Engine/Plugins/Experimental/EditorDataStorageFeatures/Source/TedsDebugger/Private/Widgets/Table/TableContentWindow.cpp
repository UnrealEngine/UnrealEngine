// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableContentWindow.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsTableViewerColumn.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "TableContentWindow"

namespace UE::Editor::DataStorage::Debug
{
	static const FName AnchorTabId("TedsTableContentsAnchor");

	FTableContentWindow::FTableContentWindow(ICoreProvider& InStorage)
		: Storage(&InStorage)
	{
	}

	FTableContentWindow::~FTableContentWindow()
	{
		// Slate keeps the windows alive on its own, and they ask for the tab manager on every paint, so they have to go first.
		if (TabManager.IsValid())
		{
			TabManager->CloseAllAreas();
		}
		if (Window.IsValid())
		{
			Window->RequestDestroyWindow();
		}
	}

	void FTableContentWindow::ShowTable(TableHandle Table)
	{
		EnsureWindow();

		if (const TWeakPtr<SDockTab>* ExistingTab = OpenTabs.Find(Table); ExistingTab != nullptr && ExistingTab->IsValid())
		{
			TabManager->DrawAttention(ExistingTab->Pin().ToSharedRef());
		}
		else
		{
			OpenTables.AddUnique(Table);
			TabManager->InsertNewDocumentTab(AnchorTabId, FTabManager::ESearchPreference::PreferLiveTab, CreateTableTab(Table));
		}

		Window->BringToFront();
	}

	void FTableContentWindow::EnsureWindow()
	{
		if (!Window.IsValid())
		{
			Window = SNew(SWindow)
				.Title(LOCTEXT("WindowTitle", "TEDS Table Contents"))
				.ClientSize(WindowSize);
			FSlateApplication::Get().AddWindow(Window.ToSharedRef());

			// Tab managers hang their stacks off a major tab, so one is held here and never shown.
			if (!TabManager.IsValid())
			{
				HostTab = SNew(SDockTab).TabRole(ETabRole::MajorTab);
				TabManager = FGlobalTabmanager::Get()->NewTabManager(HostTab.ToSharedRef());
				// New tabs are only ever put in this window, so a tab dragged out of it would become a place they land instead.
				TabManager->SetCanDoDragOperation(false);
				TabManager->RegisterTabSpawner(AnchorTabId, FOnSpawnTab::CreateSP(this, &FTableContentWindow::SpawnAnchorTab));
			}

			TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("TedsTableContentsLayout_v1")
				->AddArea(FTabManager::NewPrimaryArea()
					->Split(FTabManager::NewStack()->AddTab(AnchorTabId, ETabState::ClosedTab)));
			Window->SetContent(TabManager->RestoreFrom(Layout, Window).ToSharedRef());

			Window->SetOnWindowClosed(FOnWindowClosed::CreateSP(this, &FTableContentWindow::OnWindowClosed));

			// Restored rather than inserted, so reopening the window does not report every table as a newly opened tab.
			for (TableHandle Table : OpenTables)
			{
				const TWeakPtr<SDockTab>* ExistingTab = OpenTabs.Find(Table);
				if (ExistingTab == nullptr || !ExistingTab->IsValid())
				{
					TabManager->RestoreDocumentTab(AnchorTabId, FTabManager::ESearchPreference::PreferLiveTab, CreateTableTab(Table));
				}
			}
		}
	}

	void FTableContentWindow::OnWindowClosed(const TSharedRef<SWindow>& ClosedWindow)
	{
		// The tab manager is left alone. Releasing it here runs inside the docking framework's own teardown, which then asks the
		// area it is still unwinding for the manager that has just gone.
		Window.Reset();
	}

	TSharedRef<SDockTab> FTableContentWindow::SpawnAnchorTab(const FSpawnTabArgs& Arguments)
	{
		return SNew(SDockTab).TabRole(ETabRole::PanelTab);
	}

	TSharedRef<SDockTab> FTableContentWindow::CreateTableTab(TableHandle Table)
	{
		const FTableInfoView TableInfo = Storage->GetTableInfo(Table);
		TSharedRef<SDockTab> Tab = SNew(SDockTab)
			.TabRole(ETabRole::DocumentTab)
			.Label(FText::FromName(TableInfo.Name))
			[
				CreateContentView(Table)
			];
		Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(this, &FTableContentWindow::OnTableTabClosed, Table));
		OpenTabs.Add(Table, Tab);
		return Tab;
	}

	void FTableContentWindow::OnTableTabClosed(TSharedRef<SDockTab> ClosedTab, TableHandle Table)
	{
		// The window is left standing, because destroying it from here unwinds through the tab that is still closing.
		OpenTables.Remove(Table);
		OpenTabs.Remove(Table);
	}

	TSharedRef<SWidget> FTableContentWindow::CreateContentView(TableHandle Table) const
	{
		IUiProvider* UiProvider = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		checkf(UiProvider, TEXT("Cannot show a table's contents without TEDS UI."));

		TArray<TWeakObjectPtr<const UScriptStruct>> Columns;
		TArray<const UScriptStruct*> ColumnTypes;
		Storage->ListTableColumns(Table, [&Columns, &ColumnTypes](const UScriptStruct* ColumnType)
			{
				Columns.Add(ColumnType);
				ColumnTypes.Add(ColumnType);
				return true;
			});

		// The query also matches every table holding more columns than this one, so the filter narrows it down to this table.
		// Rerunning the query on row additions and removals is what keeps the tab live.
		FQueryDescription TableRowsQuery = Queries::Select()
			.Where()
				.All(ColumnTypes)
			.Compile();
		TSharedRef<QueryStack::FQueryNode> QueryNode = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(TableRowsQuery));
		TSharedRef<QueryStack::FRowQueryResultsNode> ResultsNode = MakeShared<QueryStack::FRowQueryResultsNode>(
			*Storage, QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
		TSharedRef<QueryStack::FRowFilterNode> RowNode = MakeShared<QueryStack::FRowFilterNode>(Storage, ResultsNode,
			[Table](Queries::TConstQueryContext<Queries::CurrentTableInfo> Context)
			{
				return Context.GetCurrentTable() == Table;
			});

		// Most columns have no general purpose widget, so they fall back to the default purpose while the cells are built.
		const FHierarchyHandle PurposeHierarchy = UiProvider->GetWidgetPurposeHierarchyHandle();
		const RowHandle GeneralPurposeRow = UiProvider->FindPurpose(UiProvider->GetGeneralWidgetPurposeID());
		const RowHandle DefaultPurposeRow = UiProvider->FindPurpose(UiProvider->GetDefaultWidgetPurposeID());
		const RowHandle PreviousParentRow = Storage->GetParentRow(PurposeHierarchy, GeneralPurposeRow);
		Storage->SetParentRow(PurposeHierarchy, GeneralPurposeRow, DefaultPurposeRow);
		// Rows hidden from regular UI still count towards the table's rows, so they're shown here as well.
		TSharedRef<STedsTableViewer> Viewer = SNew(STedsTableViewer)
			.QueryStack(RowNode)
			.Columns(Columns)
			.ShowHiddenRows(true);
		Storage->SetParentRow(PurposeHierarchy, GeneralPurposeRow, PreviousParentRow);

		TSharedPtr<FTedsTableViewerColumn> ForeignKeyColumn;
		auto AssignForeignKeyColumn = [&ForeignKeyColumn](
			IUiProvider::FWidgetConstructorPtr WidgetConstructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
			{
				ForeignKeyColumn = MakeShared<FTedsTableViewerColumn>(FName("Row Foreign Key"), WidgetConstructor);
				return false;
			};
		UiProvider->CreateWidgetConstructors(
			UiProvider->FindPurpose(IUiProvider::FPurposeInfo("General", "Cell", "RowForeignKey").GeneratePurposeID()),
			FMetaDataView(), AssignForeignKeyColumn);
		if (ForeignKeyColumn.IsValid() && !Columns.IsEmpty())
		{
			Viewer->AddCustomRowWidget(ForeignKeyColumn.ToSharedRef());
		}

		return Viewer;
	}
} // namespace UE::Editor::DataStorage::Debug

#undef LOCTEXT_NAMESPACE
