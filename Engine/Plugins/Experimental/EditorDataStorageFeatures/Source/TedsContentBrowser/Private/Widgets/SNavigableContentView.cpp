// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigableContentView.h"

#include "HierarchyViewerIntefaces.h"
#include "ITedsTableViewer.h"
#include "NavigableFirstSortScratch.h"
#include "NavigationTreeRowWidget.h"
#include "TedsAssetDataColumns.h"
#include "TedsAssetDataHelper.h"
#include "TedsAssetDataWidgetColumns.h"
#include "TedsContentBrowserModule.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowSortNode.h"
#include "TedsTableViewerColumn.h"
#include "Algo/AllOf.h"
#include "Algo/Reverse.h"
#include "Columns/SlateDelegateColumns.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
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

	// Returns the label function of a content source without GetItemLabel. It reads the name in the FAssetNameColumn of the
	// row, as the tile of FContentBrowserTileViewWidgetConstructor does
	static UE::Editor::ContentBrowser::FTableViewerInitParams::FGetItemLabel MakeAssetNameLabelGetter(const ICoreProvider* Storage)
	{
		return [Storage](RowHandle Row)
		{
			const FAssetNameColumn* AssetName = Storage->GetColumn<FAssetNameColumn>(Row);
			return AssetName
				? FText::FromString(TedsAssetDataHelper::RemoveSlashFromStart(AssetName->Name.ToString()))
				: FText::GetEmpty();
		};
	}

	// Sorts the navigable rows first, then every row by label, like the folders and the assets of SContentBrowser. The
	// labels are cached once for each row before the sort, because the table viewer sorts its rows again every frame
	class FNavigableFirstSorter final
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::ComparativeSort, FNavigableFirstSortScratch>
	{
	public:
		FNavigableFirstSorter(
			const Queries::FConditions& InNavigableConditions,
			const UE::Editor::ContentBrowser::FTableViewerInitParams::FGetItemLabel& InGetItemLabel)
			: NavigableConditions(InNavigableConditions)
			, GetItemLabel(InGetItemLabel)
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
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, FNavigableFirstSortScratch& OutScratch) const override
		{
			OutScratch.bIsNavigable = Storage.MatchesColumns(Row, NavigableConditions);
			OutScratch.Label = GetItemLabel(Row).ToString();
		}

		virtual int32 OnCompare(
			const ICoreProvider& Storage,
			RowHandle Left,
			const FNavigableFirstSortScratch& LeftScratch,
			RowHandle Right,
			const FNavigableFirstSortScratch& RightScratch) const override
		{
			if (LeftScratch.bIsNavigable != RightScratch.bIsNavigable)
			{
				return LeftScratch.bIsNavigable ? -1 : 1;
			}

			// Rows without a label sort last
			if (LeftScratch.Label.IsEmpty() != RightScratch.Label.IsEmpty())
			{
				return LeftScratch.Label.IsEmpty() ? 1 : -1;
			}

			return LeftScratch.Label.Compare(RightScratch.Label, ESearchCase::IgnoreCase);
		}

	private:
		Queries::FConditions NavigableConditions;

		UE::Editor::ContentBrowser::FTableViewerInitParams::FGetItemLabel GetItemLabel;
	};
}

void SNavigableContentView::Construct(const FArguments& Arguments)
{
	using namespace UE::Editor::DataStorage;
	Storage = Arguments._Storage;
	QueryDescription = Arguments._QueryDescription;
	Hierarchy = Arguments._Hierarchy;

	checkf(Storage, TEXT("SNavigableContentView reads every row through the data storage, so Storage must be set."));

	GetItemLabel = Arguments._GetItemLabel ? Arguments._GetItemLabel : TedsContentBrowser::Private::MakeAssetNameLabelGetter(Storage);
	ShouldShowItem = Arguments._ShouldShowItem;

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
		AddViewParamsColumn(NewTableViewer->GetWidgetRowHandle());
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
	if (ShouldShowItem)
	{
		Rows = MakeShared<QueryStack::FRowFilterNode>(Storage,
			Rows,
			[ShouldShowItem = ShouldShowItem](Queries::TConstQueryContext<Queries::CurrentRowInfo> Context)
			{
				return ShouldShowItem(Context.GetCurrentRow());
			});
	}
	if (Hierarchy.IsSet())
	{
		Rows = MakeShared<QueryStack::FRowSortNode>(*Storage,
			Rows,
			MakeShared<TedsContentBrowser::Private::FNavigableFirstSorter>(Hierarchy->NavigableConditions, GetItemLabel));
	}
	return Rows;
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SNavigableContentView::MakeNavigationTreeQueryStack() const
{
	using namespace UE::Editor::DataStorage;
	// RefreshOnUpdate, because ForceRefreshOnUpdate rebuilds the tree and runs OnNavigableRowsChanged every frame
	TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		MakeShared<QueryStack::FQueryNode>(*Storage,
			Queries::Select()
				.Where(Hierarchy->NavigableConditions && Queries::IsDescendantOf(Hierarchy->NavigationHierarchy, RootLocation))
				.Compile()),
		QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
	// The tree is sorted again only when its rows change, because RefreshOnUpdate runs the query again only when a table
	// of the query gains or loses a row. A folder row which changes its label in place keeps its old position until then
	return MakeShared<QueryStack::FRowSortNode>(*Storage,
		Rows,
		MakeShared<TedsContentBrowser::Private::FNavigableFirstSorter>(Hierarchy->NavigableConditions, GetItemLabel));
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
		.HeaderRowVisibility(EVisibility::Collapsed)
		.ExpanderPlacement(EHierarchyViewerExpanderPlacement::BeforeRowContent)
		.ExpandNewRows(false)
		.OnSelectionChanged(this, &SNavigableContentView::OnNavigationTreeSelectionChanged)
		.OnModelChanged(this, &SNavigableContentView::OnNavigableRowsChanged);
	AddViewParamsColumn(NavigationTree->GetWidgetRowHandle());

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

void SNavigableContentView::AddViewParamsColumn(UE::Editor::DataStorage::RowHandle WidgetRow) const
{
	using UE::Editor::ContentBrowser::FTableViewerInitParams;
	FContentSourceViewParamsColumn ViewParamsColumn{ .GetItemLabel = MakeShared<const FTableViewerInitParams::FGetItemLabel>(GetItemLabel) };
	if (Hierarchy.IsSet())
	{
		ViewParamsColumn.NavigableConditions = Hierarchy->NavigableConditions;
		ViewParamsColumn.FolderColor = Hierarchy->FolderColor;
	}
	Storage->AddColumn(WidgetRow, MoveTemp(ViewParamsColumn));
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
			GetItemLabel(Child),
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
	FText Label = GetItemLabel(Row);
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
