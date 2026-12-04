// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigableContentView.h"

#include "QueryStack/ChangedRowsNode.h"
#include "HierarchyViewerIntefaces.h"
#include "ITedsTableViewer.h"
#include "NavigationTreeRowWidget.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "TedsContentBrowserModule.h"
#include "TedsQueryNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowSortNode.h"
#include "TedsTableViewerColumn.h"
#include "Algo/AllOf.h"
#include "Algo/Reverse.h"
#include "Columns/SlateDelegateColumns.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementSearcher.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Templates/UnrealTemplate.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/STedsTileViewer.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NavigableContentView"

namespace TedsContentBrowser::Private
{
	using namespace UE::Editor::DataStorage;

	// The split used by SContentBrowser between its path tree and its asset view
	constexpr float NavigationTreeSlotSize = 0.2f;
	constexpr float TableViewerSlotSize = 0.8f;

	// The most rows BuildPathFromRoot walks up, far deeper than a real folder tree. A corrupt hierarchy can hold a cycle, and TEDS
	// limits its own walks of a hierarchy for the same reason
	constexpr int32 MaxPathDepth = 1024;
}

void SNavigableContentView::Construct(const FArguments& Arguments)
{
	using namespace UE::Editor::DataStorage;
	Storage = Arguments._Storage;
	ContentSource = Arguments._ContentSource;
	checkf(Storage, TEXT("SNavigableContentView reads every row through the data storage, so Storage must be set."));
	checkf(ContentSource, TEXT("SNavigableContentView opens the items through the content source, so ContentSource must be set."));
	QueryDescription = Arguments._QueryDescription;
	if (QueryDescription.Conditions.IsSet() && !QueryDescription.Conditions->IsCompiled())
	{
		QueryDescription.Conditions->Compile(Queries::FEditorStorageQueryConditionCompileContext(Storage));
	}
	ExcludedItems = Arguments._ExcludedItems;
	Hierarchy = Arguments._Hierarchy;
	TableViewMode = Arguments._TableViewMode;
	Columns = Arguments._Columns;
	CellWidgetPurpose = Arguments._CellWidgetPurpose;
	TileWidgetPurpose = Arguments._TileWidgetPurpose;
	NameColumn = Arguments._NameColumn.IsValid() || Columns.IsEmpty() ? Arguments._NameColumn : Columns[0].Type;
	FindNameSearchersAndSorter();
	// Without a name, the breadcrumbs are empty
	ensureMsgf(!Hierarchy.IsSet() || !NameSearchers.IsEmpty(), TEXT("SNavigableContentView reads the name of each row through the searchers of NameColumn, so a view with a hierarchy needs a name column, the first of Columns or NameColumn, with a cell constructor which gives a searcher."));

	if (!Hierarchy.IsSet())
	{
		TableViewer = MakeTableViewer();
		ChildSlot
		[
			TableViewer ? TableViewer->AsWidget() : SNullWidget::NullWidget
		];
		return;
	}

	checkf(Storage->IsValidRelationType(Hierarchy->NavigationHierarchy), TEXT("SNavigableContentView walks the navigation tree through NavigationHierarchy, so it must be a valid relation type."));
	checkf(!Hierarchy->NavigableConditions.IsEmpty(), TEXT("SNavigableContentView shows the rows that match NavigableConditions in the navigation tree, so the conditions must not be empty."));
	Hierarchy->NavigableConditions.Compile(Queries::FEditorStorageQueryConditionCompileContext(Storage));

	RootLocation = Storage->LookupMappedRow(Hierarchy->RootLocationDomain, Hierarchy->RootLocationKey);
	CurrentPath = BuildPathFromRoot(RootLocation);

	TableViewer = MakeTableViewer();
	ChildSlot
	[
		MakeHierarchyView(TableViewer ? TableViewer->AsWidget() : SNullWidget::NullWidget)
	];

	RebuildBreadcrumbs();
}

void SNavigableContentView::FindNameSearchersAndSorter()
{
	using namespace UE::Editor::DataStorage;

	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	if (!StorageUi || !NameColumn.IsValid())
	{
		return;
	}
	TArray<TWeakObjectPtr<const UScriptStruct>> ColumnTypes = { NameColumn };
	// The first constructor only, as the table viewer picks one cell constructor for each column
	StorageUi->CreateWidgetConstructors(
		StorageUi->FindPurpose(CellWidgetPurpose),
		IUiProvider::EMatchApproach::LongestMatch,
		ColumnTypes,
		FMetaDataView(),
		[this, StorageUi](IUiProvider::FWidgetConstructorPtr Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
		{
			NameSearchers = Constructor->ConstructColumnSearchers(Storage, StorageUi, FMetaDataView());
			const TArray<TSharedPtr<const FColumnSorterInterface>> Sorters = Constructor->ConstructColumnSorters(Storage, StorageUi, FMetaDataView());
			NameSorter = Sorters.IsEmpty() ? nullptr : Sorters[0];
			return false;
		});
}

FString SNavigableContentView::ReadCellText(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	TConstArrayView<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> Searchers,
	UE::Editor::DataStorage::RowHandle Row)
{
	FString Text;
	for (const TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>& Searcher : Searchers)
	{
		Searcher->GetSearchableString(Text, Storage, Row);
		if (!Text.IsEmpty())
		{
			break;
		}
	}
	return Text;
}

FString SNavigableContentView::GetItemName(UE::Editor::DataStorage::RowHandle Row) const
{
	return ReadCellText(*Storage, NameSearchers, Row);
}

TSharedPtr<UE::Editor::DataStorage::ITableViewer> SNavigableContentView::MakeTableViewer()
{
	using namespace UE::Editor::DataStorage;

	UpdateShownRows();
	TSharedPtr<ITableViewer> NewTableViewer;
	switch (TableViewMode)
	{
		case ETableViewMode::Type::List:
		{
			TArray<TWeakObjectPtr<const UScriptStruct>> ColumnTypes;
			for (const UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams& Column : Columns)
			{
				ColumnTypes.Add(Column.Type);
			}
			NewTableViewer = SNew(STedsTableViewer)
				.QueryStack(ShownRows)
				.CellWidgetPurpose(CellWidgetPurpose)
				.Columns(MoveTemp(ColumnTypes))
				.ListSelectionMode(ESelectionMode::Multi);
			break;
		}
		case ETableViewMode::Type::Tile:
		{
			using UE::Editor::ContentBrowser::FTedsContentBrowserViewExtender;
			const float ThumbnailSizeValue = TedsAssetDataHelper::ThumbnailSizeToBoxSize(EThumbnailSize::Medium, ETableViewMode::Tile);

			TSharedRef<STedsTileViewer> TileViewer = SNew(STedsTileViewer)
				.QueryStack(ShownRows)
				.WidgetPurpose(TileWidgetPurpose)
				.SelectionMode(ESelectionMode::Multi)
				.ItemAlignment(EListItemAlignment::LeftAligned)
				.TileStyle(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("ContentBrowser.AssetListView.TileTableRow"))
				.GenerateRowToolTip(true)
				.ItemWidth(ThumbnailSizeValue + FTedsContentBrowserViewExtender::TedsTileViewWidthPadding)
				.ItemHeight(ThumbnailSizeValue + FTedsContentBrowserViewExtender::TedsTileViewTypeNameHeight + FTedsContentBrowserViewExtender::TedsTileViewHeightPadding);
			NewTableViewer = TileViewer;

			Storage->AddColumn(TileViewer->GetWidgetRowHandle(), FThumbnailSizeColumn_Experimental{ .ThumbnailSize = EThumbnailSize::Medium });
			Storage->AddColumn(TileViewer->GetWidgetRowHandle(), FSizeValueColumn_Experimental{ .SizeValue = ThumbnailSizeValue });
			break;
		}
		case ETableViewMode::Type::Tree:
		default:
			ensureMsgf(false, TEXT("SNavigableContentView supports only the list and the tile view modes."));
			break;
	}

	if (NewTableViewer)
	{
		Storage->AddColumn(NewTableViewer->GetWidgetRowHandle(), MakeViewParamsColumn());
		BindTableViewerDoubleClick(NewTableViewer->GetWidgetRowHandle());
		BindContextMenu(NewTableViewer.ToSharedRef());
	}
	return NewTableViewer;
}

void SNavigableContentView::UpdateShownRows()
{
	ShownRows = MakeTableViewerQueryStack();
}

bool SNavigableContentView::IsSorting() const
{
	return NameSortNode && NameSortNode->IsSorting();
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeTableViewerQueryStack()
{
	using namespace UE::Editor::DataStorage;

	// A relation condition with InvalidRowHandle matches every row, so the view shows no row with no current row, such as while the
	// root is not mapped
	NameSortNode.Reset();
	if (Hierarchy.IsSet() && CurrentPath.IsEmpty())
	{
		return MakeShared<QueryStack::FRowArrayNode>();
	}

	FQueryDescription Query = QueryDescription;
	if (Hierarchy.IsSet())
	{
		Query.RelationConditions.Add({ .RelationType = Hierarchy->NavigationHierarchy, .Role = FQueryDescription::ERelationRole::Subject, .TargetRow = CurrentPath.Last() });
	}

	// The query runs again on each update, because a row can pass ExcludedItems with no change in its table
	TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(Query)),
		QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
	if (ExcludedItems)
	{
		Rows = MakeShared<QueryStack::FRowFilterNode>(Storage,
			Rows,
			[ExcludedItems = ExcludedItems](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
			{
				return !ExcludedItems(Context.GetCurrentRow());
			});
	}
	// The query gives its rows a new revision on each update, and a new revision starts the sort again, so a sort which takes more
	// than one update would never end. The sort runs again only when the rows change
	Rows = MakeShared<TedsContentBrowser::Private::FChangedRowsNode>(Rows, FSimpleDelegate());
	// The flat views sort by name too, as SAssetView
	if (NameSorter)
	{
		NameSortNode = MakeShared<QueryStack::FRowSortNode>(*Storage, Rows, NameSorter);
		Rows = NameSortNode.ToSharedRef();
	}
	return Rows;
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeNavigationTreeQueryStack() const
{
	using namespace UE::Editor::DataStorage;
	// IsDescendantOf an invalid row matches every row, so the tree is empty while the root is not mapped
	if (!Storage->IsRowAvailable(RootLocation))
	{
		return MakeShared<QueryStack::FRowArrayNode>();
	}
	// RefreshOnUpdate, because ForceRefreshOnUpdate rebuilds the tree and runs OnNavigableRowsChanged every frame
	TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage,
			Queries::Select()
				.Where(Hierarchy->NavigableConditions && Queries::IsDescendantOf(Hierarchy->NavigationHierarchy, RootLocation))
				.Compile()),
		QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
	// The tree is sorted again only when its rows change, because RefreshOnUpdate runs the query again only when a table
	// of the query gains or loses a row. A folder row which changes its name in place keeps its old position until then
	if (!NameSorter)
	{
		return Rows;
	}
	return MakeShared<QueryStack::FRowSortNode>(*Storage, Rows, NameSorter);
}

void SNavigableContentView::BindTableViewerDoubleClick(UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;
	if (FWidgetDoubleClickedColumn* DoubleClickedColumn = Storage->GetColumn<FWidgetDoubleClickedColumn>(WidgetRow))
	{
		DoubleClickedColumn->OnMouseButtonDoubleClick = MakeShared<FWidgetDoubleClickedColumn::FOnMouseButtonDoubleClick>();
		DoubleClickedColumn->OnMouseButtonDoubleClick->BindSPLambda(this, [this](FTedsRowHandle Row)
		{
			if (IsNavigableRow(Row))
			{
				NavigateTo(Row);
			}
			else
			{
				ContentSource->OnItemDoubleClicked(Row);
			}
		});
	}
}

void SNavigableContentView::BindContextMenu(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer)
{
	using namespace UE::Editor::DataStorage;
	if (FWidgetContextMenuColumn* ContextMenuColumn = Storage->GetColumn<FWidgetContextMenuColumn>(Viewer->GetWidgetRowHandle()))
	{
		ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
		ContextMenuColumn->OnContextMenuOpening->BindSPLambda(this, [this, WeakViewer = TWeakPtr<ITableViewer>(Viewer)]() -> TSharedPtr<SWidget>
		{
			const TSharedPtr<ITableViewer> PinnedViewer = WeakViewer.Pin();
			if (!PinnedViewer)
			{
				return nullptr;
			}
			TArray<RowHandle, TInlineAllocator<8>> SelectedRows;
			PinnedViewer->ForEachSelectedRow([&SelectedRows](RowHandle Row)
			{
				SelectedRows.Add(Row);
			});
			return MakeItemContextMenu(SelectedRows);
		});
	}
}

TSharedPtr<SWidget> SNavigableContentView::MakeItemContextMenu(TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows) const
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, /*InCommandList=*/ nullptr);
	return ContentSource->FillItemContextMenu(MenuBuilder, SelectedRows) ? MenuBuilder.MakeWidget() : TSharedPtr<SWidget>();
}

TSharedRef<SWidget> SNavigableContentView::MakeHierarchyView(const TSharedRef<SWidget>& TableViewerWidget)
{
	using namespace UE::Editor::DataStorage;

	SAssignNew(NavigationTree, SHierarchyViewer, MakeShared<FRelationTypeHierarchyViewerData>(Hierarchy->NavigationHierarchy))
		.AllNodeProvider(MakeNavigationTreeQueryStack())
		.HeaderRowVisibility(EVisibility::Collapsed)
		.ExpanderPlacement(EHierarchyViewerExpanderPlacement::BeforeRowContent)
		.ExpandNewRows(false)
		.OnSelectionChanged(this, &SNavigableContentView::OnNavigationTreeSelectionChanged)
		.OnModelChanged(this, &SNavigableContentView::OnNavigableRowsChanged);
	Storage->AddColumn(NavigationTree->GetWidgetRowHandle(), MakeViewParamsColumn());

	// The tree shows one widget for each row, as STedsTileViewer shows its tiles, and not a widget for a column, because the
	// navigable rows of a content source can have any columns
	if (IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName))
	{
		StorageUi->CreateWidgetConstructors(
			StorageUi->FindPurpose(UNavigationTreeRowWidgetFactory::GetWidgetPurpose()),
			FMetaDataView(),
			[this](IUiProvider::FWidgetConstructorPtr RowWidgetConstructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> /*MatchedColumns*/)
			{
				NavigationTree->AddCustomRowWidget(MakeShared<FTedsTableViewerColumn>(TEXT("NavigationTreeRow"), RowWidgetConstructor));
				return false;
			});
	}

	TSharedRef<SVerticalBox> TreePanelContent = SNew(SVerticalBox);
	if (!Hierarchy->TreeTitle.IsEmpty())
	{
		TreePanelContent->AddSlot()
			.AutoHeight()
			.Padding(8.f, 6.f)
			[
				SNew(STextBlock)
				.Text(Hierarchy->TreeTitle)
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			];
	}
	TreePanelContent->AddSlot()
		.FillHeight(1.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
			.Padding(2.f)
			[
				NavigationTree.ToSharedRef()
			]
		];

	return SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		.Visibility(this, &SNavigableContentView::GetHierarchyViewVisibility)
		+ SSplitter::Slot()
		.Value(TedsContentBrowser::Private::NavigationTreeSlotSize)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(0.f)
			[
				TreePanelContent
			]
		]
		+ SSplitter::Slot()
		.Value(TedsContentBrowser::Private::TableViewerSlotSize)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.Text(LOCTEXT("UpButton", "Up"))
					.IsEnabled(this, &SNavigableContentView::CanNavigateUp)
					.OnClicked(this, &SNavigableContentView::OnNavigateUpClicked)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				.Padding(8.f, 0.f, 0.f, 0.f)
				[
					SAssignNew(BreadcrumbTrail, SBreadcrumbTrail<RowHandle>)
					// RebuildBreadcrumbs pushes the whole trail on each navigation, so a click must not
					// pop the crumbs after the one clicked.
					.PersistentBreadcrumbs(true)
					.OnCrumbClicked(this, &SNavigableContentView::OnBreadcrumbClicked)
					.HasCrumbMenuContent(this, &SNavigableContentView::CrumbHasNavigableChildRows)
					.GetCrumbMenuContent(this, &SNavigableContentView::MakeCrumbMenu)
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				TableViewerWidget
			]
		];
}

FContentSourceViewParamsColumn SNavigableContentView::MakeViewParamsColumn() const
{
	FContentSourceViewParamsColumn ViewParamsColumn;
	if (Hierarchy.IsSet())
	{
		ViewParamsColumn.NavigableConditions = Hierarchy->NavigableConditions;
		ViewParamsColumn.FolderColor = Hierarchy->FolderColor;
	}
	return ViewParamsColumn;
}

void SNavigableContentView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	using namespace UE::Editor::DataStorage;
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (!Hierarchy.IsSet())
	{
		return;
	}

	const RowHandle MappedRoot = Storage->LookupMappedRow(Hierarchy->RootLocationDomain, Hierarchy->RootLocationKey);
	if (MappedRoot != RootLocation)
	{
		RootLocation = MappedRoot;
		NavigationTree->SetQueryStack(MakeNavigationTreeQueryStack());
		NavigateTo(RootLocation);
	}
}

void SNavigableContentView::OnNavigableRowsChanged()
{
	using namespace UE::Editor::DataStorage;

	// The navigable rows have changed: a row can be gone, no longer navigable, or under a new parent. We stay on the
	// deepest row of CurrentPath that is still navigable, at its new place if it moved. RootLocation stays, even when it
	// does not match NavigableConditions.
	for (int32 Index = CurrentPath.Num() - 1; Index > 0; --Index)
	{
		const RowHandle Row = CurrentPath[Index];
		if (!Storage->IsRowAssigned(Row))
		{
			continue;
		}

		const TArray<RowHandle> Path = BuildPathFromRoot(Row);
		const bool bIsNavigablePath = !Path.IsEmpty() && Algo::AllOf(MakeArrayView(Path).RightChop(1), [this](RowHandle PathRow)
		{
			return Storage->IsRowAssigned(PathRow) && IsNavigableRow(PathRow);
		});
		if (bIsNavigablePath)
		{
			if (Path != CurrentPath)
			{
				NavigateTo(Row);
			}
			return;
		}
	}

	if (CurrentPath.Num() > 1)
	{
		NavigateTo(RootLocation);
	}
}

void SNavigableContentView::NavigateTo(UE::Editor::DataStorage::RowHandle Row)
{
	CurrentPath = BuildPathFromRoot(Row);
	if (TableViewer)
	{
		UpdateShownRows();
		TableViewer->SetQueryStack(ShownRows);
	}
	SelectCurrentRowInTree();
	RebuildBreadcrumbs();
}

TArray<UE::Editor::DataStorage::RowHandle> SNavigableContentView::BuildPathFromRoot(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Path;
	for (RowHandle Current = Row;
		Current != InvalidRowHandle && Path.Num() < TedsContentBrowser::Private::MaxPathDepth;
		Current = Storage->GetRelationObject(Hierarchy->NavigationHierarchy, Current))
	{
		Path.Add(Current);
		if (Current == RootLocation)
		{
			Algo::Reverse(Path);
			return Path;
		}
	}
	return {};
}

bool SNavigableContentView::IsNavigableRow(UE::Editor::DataStorage::RowHandle Row) const
{
	return Hierarchy.IsSet() && Storage->MatchesColumns(Row, Hierarchy->NavigableConditions);
}

TArray<UE::Editor::DataStorage::RowHandle> SNavigableContentView::GetChildRows(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Children;
	if (Storage->IsRowAssigned(Row))
	{
		Storage->GetRelationSubjects(Hierarchy->NavigationHierarchy, Row, Children);
	}
	return Children;
}

bool SNavigableContentView::HasNavigableChildRows(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	for (const RowHandle Child : GetChildRows(Row))
	{
		if (IsNavigableRow(Child))
		{
			return true;
		}
	}
	return false;
}

bool SNavigableContentView::CanNavigateUp() const
{
	return CurrentPath.Num() > 1;
}

FReply SNavigableContentView::OnNavigateUpClicked()
{
	if (CanNavigateUp())
	{
		NavigateTo(CurrentPath[CurrentPath.Num() - 2]);
	}
	return FReply::Handled();
}

void SNavigableContentView::OnBreadcrumbClicked(const UE::Editor::DataStorage::RowHandle& Row)
{
	NavigateTo(Row);
}

bool SNavigableContentView::CrumbHasNavigableChildRows(const UE::Editor::DataStorage::RowHandle& Row) const
{
	return HasNavigableChildRows(Row);
}

TSharedRef<SWidget> SNavigableContentView::MakeCrumbMenu(const UE::Editor::DataStorage::RowHandle& Row)
{
	using namespace UE::Editor::DataStorage;
	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	for (const RowHandle Child : GetChildRows(Row))
	{
		if (!IsNavigableRow(Child))
		{
			continue;
		}
		MenuBuilder.AddMenuEntry(
			FText::FromString(GetItemName(Child)),
			FText::GetEmpty(),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.FolderClosed")),
			FUIAction(FExecuteAction::CreateSP(this, &SNavigableContentView::NavigateTo, Child)));
	}
	return MenuBuilder.MakeWidget();
}

void SNavigableContentView::RebuildBreadcrumbs()
{
	using namespace UE::Editor::DataStorage;
	if (!BreadcrumbTrail.IsValid())
	{
		return;
	}

	BreadcrumbTrail->ClearCrumbs();
	for (const RowHandle Row : CurrentPath)
	{
		BreadcrumbTrail->PushCrumb(TAttribute<FText>::CreateSP(this, &SNavigableContentView::GetCrumbLabel, Row), Row);
	}
}

FText SNavigableContentView::GetCrumbLabel(UE::Editor::DataStorage::RowHandle Row) const
{
	// The root shows as the All folder of SPathView
	return Row == RootLocation ? LOCTEXT("RootBreadcrumb", "All") : FText::FromString(GetItemName(Row));
}

void SNavigableContentView::OnNavigationTreeSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo)
{
	if (bSuppressTreeSelectionNavigation || Row == UE::Editor::DataStorage::InvalidRowHandle)
	{
		return;
	}
	NavigateTo(Row);
}

void SNavigableContentView::SelectCurrentRowInTree()
{
	if (!NavigationTree.IsValid() || CurrentPath.Num() == 0)
	{
		return;
	}

	TGuardValue<bool> SelectionGuard(bSuppressTreeSelectionNavigation, true);

	// RootLocation is not in the tree, so it is never expanded or selected
	if (CurrentPath.Last() == RootLocation)
	{
		NavigationTree->ClearSelection();
		return;
	}

	if (CurrentPath.Num() > 2)
	{
		NavigationTree->ExpandWithParents(CurrentPath[CurrentPath.Num() - 2]);
	}
	NavigationTree->SetSelection(CurrentPath.Last(), true, ESelectInfo::Direct);
	NavigationTree->ScrollIntoView(CurrentPath.Last());
}

EVisibility SNavigableContentView::GetHierarchyViewVisibility() const
{
	return Storage->IsRowAssigned(RootLocation) ? EVisibility::Visible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
