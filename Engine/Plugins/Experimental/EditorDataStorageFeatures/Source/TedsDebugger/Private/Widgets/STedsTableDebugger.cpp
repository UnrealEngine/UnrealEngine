// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "STedsTableDebugger.h"

#include "Composites/STedsStatsWidget.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "HierarchyViewerIntefaces.h"
#include "StatusBarService.h"
#include "StatusBarSubsystem.h"
#include "Styling/AppStyle.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/STedsSearchBox.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/Table/STableInfoCard.h"
#include "Widgets/Table/TableContentWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "TedsTableDebuggerTab"

namespace UE::Editor::DataStorage::Debug
{
	static const FName StatusBarName("TedsDebugger.Tables.StatusBar");
	static const FName StatsSectionName("Statistics");

	// The handle column is left out because it is bookkeeping for the mirror rather than anything worth looking at.
	static TArray<TWeakObjectPtr<const UScriptStruct>> GetTableViewerColumns()
	{
		return {
			FTypedElementLabelColumn::StaticStruct(),
			FTableTypeColumn::StaticStruct(),
			FTableChildCountColumn::StaticStruct(),
			FTableColumnCountColumn::StaticStruct(),
			FTableRowCountColumn::StaticStruct(),
			FTableChunkCountColumn::StaticStruct(),
			FTableDrainCountColumn::StaticStruct(),
			FTableChunkConfigColumn::StaticStruct(),
			FTableMemoryColumn::StaticStruct() };
	}

	void STableDebuggerTab::Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& ParentTab)
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		UiProvider = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		checkf(Storage && UiProvider, TEXT("Cannot create the Table Debugger tab without TEDS Core or TEDS UI."));

		ContentWindow = MakeShared<FTableContentWindow>(*Storage);

		// Built once and rearranged by RebuildLayout, so moving the cards keeps the viewer's selection and the cards' scroll.
		TableViewerPanel = CreateTableViewer();
		CardPanel = CreateCardPanel();

		ChildSlot
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Background"))
				[
					SAssignNew(LayoutContainer, SBox)
				]
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				CreateStatusBar(ParentTab)
			]
		];

		RebuildLayout();
	}

	TSharedRef<SWidget> STableDebuggerTab::CreateStatusBar(const TSharedRef<SDockTab>& ParentTab)
	{
		UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>();
		checkf(StatusBarSubsystem, TEXT("Cannot create the Table Debugger tab's status bar without the status bar subsystem."));

		// The built in sections are all about the level editor's workflow and have nothing to say about tables.
		using UE::Editor::Toolbars::ECreateStatusBarOptions;
		constexpr ECreateStatusBarOptions StatusBarOptions =
			ECreateStatusBarOptions::HideContentBrowser |
			ECreateStatusBarOptions::HideOutputLog |
			ECreateStatusBarOptions::HideSourceControl;

		// Built before the toolbar is extended, since extending a menu that isn't registered yet leaves an unstyled placeholder.
		TSharedRef<SWidget> StatusBar = StatusBarSubsystem->MakeStatusBarWidget(StatusBarName, ParentTab, StatusBarOptions);

		// The menu is keyed by the name without its instance number, so the extension is added once for every tab.
		static const FName ToolbarName(*(StatusBarName.ToString() + TEXT(".ToolBar")));
		UToolMenus* ToolMenus = UToolMenus::Get();
		if (UToolMenu* Toolbar = ToolMenus->ExtendMenu(ToolbarName); Toolbar && !Toolbar->FindSection(StatsSectionName))
		{
			FToolMenuOwnerScoped OwnerScope(UE_MODULE_NAME);
			FToolMenuSection& Section = Toolbar->AddSection(StatsSectionName);

			// Built per status bar rather than once, so each widget and the stats query it runs go away with their bar.
			FToolMenuEntry Entry(UToolMenus::Get()->CurrentOwner(), StatsSectionName, EMultiBlockType::Widget);
			Entry.MakeCustomWidget.BindLambda([](const FToolMenuContext&, const FToolMenuCustomWidgetContext&)
				{
					return SNew(STedsStatsWidget)
						.StatGroup(TableStatsGroupName)
						.Orientation(Orient_Horizontal);
				});
			Section.AddEntry(Entry);
		}

		return StatusBar;
	}

	void STableDebuggerTab::RebuildLayout()
	{
		LayoutContainer->SetContent(
			SNew(SSplitter)
			.Orientation(bShowCardsBeside ? Orient_Horizontal : Orient_Vertical)
			+SSplitter::Slot()
			.Value(bShowCardsBeside ? 3.0f : 2.0f)
			[
				TableViewerPanel.ToSharedRef()
			]
			+SSplitter::Slot()
			.Value(1.0f)
			[
				CardPanel.ToSharedRef()
			]);
	}

	void STableDebuggerTab::OnTableSelected(RowHandle MirrorRow, ESelectInfo::Type SelectInfo)
	{
		// Drop what is no longer selected and append what is new, so the first table clicked stays at the front.
		TArray<FSelectedTable> CurrentTables;
		TSet<TableHandle> CurrentHandles;
		TableViewer->ForEachSelectedRow([this, &CurrentTables, &CurrentHandles](RowHandle Row)
			{
				const TableHandle Table = ResolveTable(Row);
				if (Table != InvalidTableHandle)
				{
					CurrentTables.Add(FSelectedTable{ .Table = Table, .MirrorRow = Row });
					CurrentHandles.Add(Table);
				}
			});

		SelectedTables.RemoveAll([&CurrentHandles](const FSelectedTable& Existing)
			{
				return !CurrentHandles.Contains(Existing.Table);
			});
		TSet<TableHandle> KeptHandles;
		KeptHandles.Reserve(SelectedTables.Num());
		for (const FSelectedTable& Kept : SelectedTables)
		{
			KeptHandles.Add(Kept.Table);
		}
		for (const FSelectedTable& Current : CurrentTables)
		{
			if (!KeptHandles.Contains(Current.Table))
			{
				SelectedTables.Add(Current);
			}
		}

		RebuildCards();
	}

	TableHandle STableDebuggerTab::ResolveTable(RowHandle MirrorRow) const
	{
		TableHandle Table = InvalidTableHandle;
		if (Storage->IsRowAvailable(MirrorRow))
		{
			if (const FTableHandleColumn* HandleColumn = Storage->GetColumn<FTableHandleColumn>(MirrorRow))
			{
				Table = HandleColumn->Table;
			}
		}
		return Table;
	}

	ECheckBoxState STableDebuggerTab::IsShowingHierarchy() const
	{
		return bShowHierarchy ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void STableDebuggerTab::OnShowHierarchyChanged(ECheckBoxState NewState)
	{
		bShowHierarchy = NewState == ECheckBoxState::Checked;
		RebuildTableViewer();
		// A rebuilt viewer starts with nothing selected without reporting it, so the cards are cleared here.
		SelectedTables.Reset();
		RebuildCards();
	}

	ECheckBoxState STableDebuggerTab::IsShowingCardsBeside() const
	{
		return bShowCardsBeside ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	void STableDebuggerTab::OnShowCardsBesideChanged(ECheckBoxState NewState)
	{
		bShowCardsBeside = NewState == ECheckBoxState::Checked;
		RebuildLayout();
	}

	TSharedRef<SWidget> STableDebuggerTab::CreateTableViewer()
	{
		TableHierarchy = MakeShared<FHierarchyViewerData>(*Storage, Storage->FindHierarchyByName(TableInfoHierarchyName));

		// The label gives the search box something to search, and only mirror rows carry the handle column.
		FQueryDescription TableQueryDescription = Queries::Select()
			.ReadOnly<FTypedElementLabelColumn>()
			.Where()
				.All<FTableHandleColumn>()
			.Compile();
		TableQuery = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(TableQueryDescription));

		SearchBox = SNew(STedsSearchBox)
			.InSearchableQueryNode(TableQuery)
			.InSearchableQueryFlags(QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate)
			.OutSearchNode(&TableRows);

		SAssignNew(TableViewerContainer, SBox);
		RebuildTableViewer();

		return SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SearchBox.ToSharedRef()
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SCheckBox)
					.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.ToolTipText(LOCTEXT("ShowHierarchyTooltip",
						"Show each table under the table it was derived from. Turn off for a flat list that sorts across all tables."))
					.IsChecked(this, &STableDebuggerTab::IsShowingHierarchy)
					.OnCheckStateChanged(this, &STableDebuggerTab::OnShowHierarchyChanged)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.EditHierarchy"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SCheckBox)
					.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
					.ToolTipText(LOCTEXT("ShowCardsBesideTooltip",
						"Put the cards for the selected tables beside the list instead of below it."))
					.IsChecked(this, &STableDebuggerTab::IsShowingCardsBeside)
					.OnCheckStateChanged(this, &STableDebuggerTab::OnShowCardsBesideChanged)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Layout"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
			+SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				TableViewerContainer.ToSharedRef()
			];
	}

	void STableDebuggerTab::RebuildTableViewer()
	{
		const FText EmptyRowsMessage = LOCTEXT("NoTablesToShow", "No tables to show.");

		// Whoever reads this tab is looking at TEDS itself, so the column tooltips name the types backing each column.
		TSharedPtr<FMetaData> DebuggerMetaData = MakeShared<FMetaData>();
		DebuggerMetaData->AddOrSetMutableData("bUseDisplayNameTooltip", false);

		// A tree only ever sorts siblings against each other, so answering which table costs the most needs the flat viewer.
		if (bShowHierarchy)
		{
			TSharedRef<SHierarchyViewer> Tree = SNew(SHierarchyViewer, TableHierarchy)
				.TableViewerIdentifier("TableDebuggerTableTree")
				.AllNodeProvider(TableRows)
				.Columns(GetTableViewerColumns())
				.GenericMetaData(DebuggerMetaData)
				.PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
				.ExpandNewRows(true)
				.ListSelectionMode(ESelectionMode::Multi)
				.EmptyRowsMessage(EmptyRowsMessage)
				.OnSelectionChanged(SHierarchyViewer::FOnSelectionChanged::CreateSP(this, &STableDebuggerTab::OnTableSelected));
			TableViewer = Tree;
			TableViewerContainer->SetContent(Tree);
		}
		else
		{
			TSharedRef<STedsTableViewer> List = SNew(STedsTableViewer)
				.TableViewerIdentifier("TableDebuggerTableList")
				.QueryStack(TableRows)
				.Columns(GetTableViewerColumns())
				.GenericMetaData(DebuggerMetaData)
				.PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
				.ListSelectionMode(ESelectionMode::Multi)
				.EmptyRowsMessage(EmptyRowsMessage)
				.OnSelectionChanged(STedsTableViewer::FOnSelectionChanged::CreateSP(this, &STableDebuggerTab::OnTableSelected));
			TableViewer = List;
			TableViewerContainer->SetContent(List);
		}

		SearchBox->SetTableViewerOwner(TableViewer);
	}

	TSharedRef<SWidget> STableDebuggerTab::CreateCardPanel()
	{
		// The table the others are read against stays put while they scroll, so it is always there to compare them to.
		TSharedRef<SWidget> Panel = SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			.MaxHeight(TAttribute<float>::CreateSP(this, &STableDebuggerTab::GetComparedCardMaxHeight))
			[
				SNew(SScrollBox)
				+SScrollBox::Slot()
				[
					SAssignNew(ComparedCardBox, SBox)
				]
			]
			+SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(CardList, SListView<FCardItem>)
				.ListItemsSource(&CardItems)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &STableDebuggerTab::OnGenerateCardRow)
			];
		RebuildCards();
		return Panel;
	}

	float STableDebuggerTab::GetComparedCardMaxHeight() const
	{
		return CardPanel->GetTickSpaceGeometry().GetLocalSize().Y;
	}

	void STableDebuggerTab::RebuildCards()
	{
		CardItems.Reset();
		if (SelectedTables.IsEmpty())
		{
			CardCache.Reset();
			CardsComparedTable = InvalidTableHandle;
			ComparedCardBox->SetContent(
				SNew(STextBlock)
				.Text(LOCTEXT("NoTableSelected", "Select a table to see its foreign keys and columns."))
				.AutoWrapText(true));
		}
		else
		{
			// The first table clicked is the one the rest are read against, so its own card is left as a plain listing.
			TArray<FSelectedTable>::TConstIterator It = SelectedTables.CreateConstIterator();
			const FSelectedTable& Compared = *It;
			++It;

			// Every other card shows its difference from the first table, so none of them survive that table changing.
			if (Compared.Table != CardsComparedTable)
			{
				CardCache.Reset();
				CardsComparedTable = Compared.Table;
				ComparedCardBox->SetContent(
					SNew(SBox)
					.Padding(CardPadding)
					[
						SNew(STableInfoCard, *Storage, Compared.Table)
						.MirrorRow(Compared.MirrorRow)
						.ContentWindow(ContentWindow)
					]);
			}

			TSet<TableHandle> StillSelected;
			StillSelected.Reserve(SelectedTables.Num());
			for (; It; ++It)
			{
				CardItems.Add(MakeShared<FSelectedTable>(*It));
				StillSelected.Add(It->Table);
			}
			for (TMap<TableHandle, TSharedPtr<STableInfoCard>>::TIterator CacheIt = CardCache.CreateIterator(); CacheIt; ++CacheIt)
			{
				if (!StillSelected.Contains(CacheIt.Key()))
				{
					CacheIt.RemoveCurrent();
				}
			}
		}
		CardList->RequestListRefresh();
	}

	TSharedRef<ITableRow> STableDebuggerTab::OnGenerateCardRow(FCardItem Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		TSharedPtr<STableInfoCard>& Card = CardCache.FindOrAdd(Item->Table);
		if (!Card.IsValid())
		{
			Card = SNew(STableInfoCard, *Storage, Item->Table)
				.ComparedTable(CardsComparedTable)
				.MirrorRow(Item->MirrorRow)
				.ContentWindow(ContentWindow);
		}

		return SNew(STableRow<FCardItem>, OwnerTable)
			.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.NoHoverTableRow"))
			.Padding(CardPadding)
			[
				Card.ToSharedRef()
			];
	}

} // namespace UE::Editor::DataStorage::Debug

#undef LOCTEXT_NAMESPACE
