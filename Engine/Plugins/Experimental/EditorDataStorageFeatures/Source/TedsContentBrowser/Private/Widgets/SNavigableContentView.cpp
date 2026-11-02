// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigableContentView.h"

#include "HierarchyViewerIntefaces.h"
#include "ITedsTableViewer.h"
#include "NavigationTreeRowWidget.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "TedsContentBrowserModule.h"
#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowSortNode.h"
#include "Algo/AllOf.h"
#include "Algo/Reverse.h"
#include "Columns/SlateDelegateColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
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

	// Sorts the navigable rows first, then every row by label, like the folders and the assets of SContentBrowser
	class FNavigableFirstSorter final : public TColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort, FTypedElementLabelColumn>
	{
	public:
		explicit FNavigableFirstSorter(const Queries::FConditions& InNavigableConditions)
			: NavigableConditions(InNavigableConditions)
		{
		}

		virtual FText GetShortName() const override
		{
			return LOCTEXT("NavigableFirstSorter", "Navigable First");
		}

		virtual FName GetIdentifier() const override
		{
			return "TedsContentBrowser.NavigableFirst";
		}

	protected:
		virtual int32 OnCompare(
			const ICoreProvider& Storage,
			RowHandle Left,
			const FTypedElementLabelColumn* LeftLabel,
			RowHandle Right,
			const FTypedElementLabelColumn* RightLabel) const override
		{
			const bool bIsLeftNavigable = Storage.MatchesColumns(Left, NavigableConditions);
			const bool bIsRightNavigable = Storage.MatchesColumns(Right, NavigableConditions);
			if (bIsLeftNavigable != bIsRightNavigable)
			{
				return bIsLeftNavigable ? -1 : 1;
			}

			// Rows without a label sort last
			const bool bHasLeftLabel = LeftLabel != nullptr;
			const bool bHasRightLabel = RightLabel != nullptr;
			if (bHasLeftLabel != bHasRightLabel)
			{
				return bHasLeftLabel ? -1 : 1;
			}
			if (!bHasLeftLabel)
			{
				return 0;
			}

			return LeftLabel->Label.Compare(RightLabel->Label, ESearchCase::IgnoreCase);
		}

	private:
		Queries::FConditions NavigableConditions;
	};
}

void SNavigableContentView::Construct(const FArguments& Arguments)
{
	using namespace UE::Editor::DataStorage;
	Storage = Arguments._Storage;
	QueryDescription = Arguments._QueryDescription;
	Hierarchy = Arguments._Hierarchy;

	checkf(Storage, TEXT("SNavigableContentView reads every row through the data storage, so Storage must be set."));

	if (!Hierarchy.IsSet())
	{
		TableViewer = MakeTableViewer(Arguments);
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

	TableViewer = MakeTableViewer(Arguments);
	ChildSlot
	[
		MakeHierarchyView(TableViewer ? TableViewer->AsWidget() : SNullWidget::NullWidget)
	];

	RebuildBreadcrumbs();
}

TSharedPtr<UE::Editor::DataStorage::ITableViewer> SNavigableContentView::MakeTableViewer(const FArguments& Arguments)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<ITableViewer> NewTableViewer;
	switch (Arguments._TableViewMode)
	{
		case ETableViewMode::Type::List:
			NewTableViewer = SNew(STedsTableViewer)
				.QueryStack(MakeTableViewerQueryStack())
				.CellWidgetPurpose(Arguments._CellWidgetPurpose)
				.Columns(Arguments._Columns)
				.ListSelectionMode(ESelectionMode::Multi);
			break;
		case ETableViewMode::Type::Tile:
		{
			using UE::Editor::ContentBrowser::FTedsContentBrowserViewExtender;
			const float ThumbnailSizeValue = TedsAssetDataHelper::ThumbnailSizeToBoxSize(EThumbnailSize::Medium, ETableViewMode::Tile);

			TSharedRef<STedsTileViewer> TileViewer = SNew(STedsTileViewer)
				.QueryStack(MakeTableViewerQueryStack())
				.WidgetPurpose(Arguments._CellWidgetPurpose)
				.Columns(Arguments._Columns)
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
		BindTableViewerDoubleClick(NewTableViewer->GetWidgetRowHandle(), Arguments._OnItemDoubleClicked);
		BindTableViewerContextMenu(NewTableViewer->GetWidgetRowHandle(), Arguments._OnContextMenuOpening);
	}
	return NewTableViewer;
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeTableViewerQueryStack() const
{
	using namespace UE::Editor::DataStorage;

	FQueryDescription Query = QueryDescription;
	if (Hierarchy.IsSet())
	{
		const RowHandle CurrentRow = CurrentPath.IsEmpty() ? InvalidRowHandle : CurrentPath.Last();
		Query.RelationConditions.Add({ .RelationType = Hierarchy->NavigationHierarchy, .Role = FQueryDescription::ERelationRole::Subject, .TargetRow = CurrentRow });
	}

	// For now we just refresh the query on update every frame since this is a prototype, in the future we can use a monitor node if perf is a concern
	TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(Query)),
		QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
	if (Hierarchy.IsSet())
	{
		Rows = MakeShared<QueryStack::FRowSortNode>(*Storage,
			Rows,
			MakeShared<TedsContentBrowser::Private::FNavigableFirstSorter>(Hierarchy->NavigableConditions));
	}
	return Rows;
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeNavigationTreeQueryStack() const
{
	using namespace UE::Editor::DataStorage;
	// RefreshOnUpdate, because ForceRefreshOnUpdate rebuilds the tree and runs OnNavigableRowsChanged every frame
	return MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage,
			Queries::Select()
				.Where(Hierarchy->NavigableConditions && Queries::IsDescendantOf(Hierarchy->NavigationHierarchy, RootLocation))
				.Compile()),
		QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
}

void SNavigableContentView::BindTableViewerDoubleClick(
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::ContentBrowser::FTableViewerInitParams::FOnItemDoubleClicked& OnItemDoubleClicked)
{
	using namespace UE::Editor::DataStorage;
	if (FWidgetDoubleClickedColumn* DoubleClickedColumn = Storage->GetColumn<FWidgetDoubleClickedColumn>(WidgetRow))
	{
		DoubleClickedColumn->OnMouseButtonDoubleClick = MakeShared<FWidgetDoubleClickedColumn::FOnMouseButtonDoubleClick>();
		DoubleClickedColumn->OnMouseButtonDoubleClick->BindSPLambda(this, [this, OnItemDoubleClicked](FTedsRowHandle Row)
		{
			if (IsNavigableRow(Row))
			{
				NavigateTo(Row);
			}
			else if (OnItemDoubleClicked)
			{
				OnItemDoubleClicked(Row);
			}
		});
	}
}

void SNavigableContentView::BindTableViewerContextMenu(
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::ContentBrowser::FTableViewerInitParams::FOnItemsContextMenuOpening& OnContextMenuOpening)
{
	using namespace UE::Editor::DataStorage;
	if (!OnContextMenuOpening)
	{
		return;
	}

	if (FWidgetContextMenuColumn* ContextMenuColumn = Storage->GetColumn<FWidgetContextMenuColumn>(WidgetRow))
	{
		ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
		ContextMenuColumn->OnContextMenuOpening->BindSPLambda(this, [this, OnContextMenuOpening]() -> TSharedPtr<SWidget>
		{
			TArray<RowHandle, TInlineAllocator<8>> SelectedRows;
			TableViewer->ForEachSelectedRow([&SelectedRows](RowHandle Row)
			{
				SelectedRows.Add(Row);
			});
			return OnContextMenuOpening(SelectedRows);
		});
	}
}

TSharedRef<SWidget> SNavigableContentView::MakeHierarchyView(const TSharedRef<SWidget>& TableViewerWidget)
{
	using namespace UE::Editor::DataStorage;

	SAssignNew(NavigationTree, SHierarchyViewer, MakeShared<FRelationTypeHierarchyViewerData>(Hierarchy->NavigationHierarchy))
		.AllNodeProvider(MakeNavigationTreeQueryStack())
		.Columns({ FTypedElementLabelColumn::StaticStruct() })
		.CellWidgetPurpose(UNavigationTreeRowWidgetFactory::GetWidgetPurpose())
		.HeaderRowVisibility(EVisibility::Collapsed)
		.ExpandNewRows(false)
		.OnSelectionChanged(this, &SNavigableContentView::OnNavigationTreeSelectionChanged)
		.OnModelChanged(this, &SNavigableContentView::OnNavigableRowsChanged);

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
		TableViewer->SetQueryStack(MakeTableViewerQueryStack());
	}
	SelectCurrentRowInTree();
	RebuildBreadcrumbs();
}

TArray<UE::Editor::DataStorage::RowHandle> SNavigableContentView::BuildPathFromRoot(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	TArray<RowHandle> Path;
	for (RowHandle Current = Row; Current != InvalidRowHandle; Current = Storage->GetRelationObject(Hierarchy->NavigationHierarchy, Current))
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

FText SNavigableContentView::GetRowLabel(UE::Editor::DataStorage::RowHandle Row) const
{
	using namespace UE::Editor::DataStorage;
	if (const FTypedElementLabelColumn* Label = Storage->GetColumn<FTypedElementLabelColumn>(Row))
	{
		return FText::FromString(Label->Label);
	}
	return FText::GetEmpty();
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
			GetRowLabel(Child),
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
	FText Label = GetRowLabel(Row);
	if (Row == RootLocation && Label.IsEmpty())
	{
		Label = LOCTEXT("RootBreadcrumb", "All");
	}
	return Label;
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
