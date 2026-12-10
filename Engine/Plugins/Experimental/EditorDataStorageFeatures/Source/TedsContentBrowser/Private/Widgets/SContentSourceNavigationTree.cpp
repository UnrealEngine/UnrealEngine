// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SContentSourceNavigationTree.h"

#include "QueryStack/ChangedRowsNode.h"

#include "Algo/Compare.h"
#include "Columns/SlateDelegateColumns.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "HierarchyViewerIntefaces.h"
#include "NavigationTreeRowWidget.h"
#include "SNavigableContentView.h"
#include "Styling/AppStyle.h"
#include "TedsQueryNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowMergeNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowSortNode.h"
#include "TedsTableViewerColumn.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/STedsHierarchyViewer.h"

namespace TedsContentBrowser::Private
{
	// Sorts the rows with FReadOnlyNavigableRowTag after the others, then by the name sorter of the view
	class FReadOnlyLastSorter final : public UE::Editor::DataStorage::FColumnSorterInterface
	{
	public:
		explicit FReadOnlyLastSorter(TSharedPtr<const FColumnSorterInterface> InNameSorter)
			: NameSorter(MoveTemp(InNameSorter))
		{
		}

		virtual ESortType GetSortType() const override { return ESortType::ComparativeSort; }
		virtual FText GetShortName() const override { return NameSorter ? NameSorter->GetShortName() : FText::GetEmpty(); }
		virtual FName GetIdentifier() const override { return TEXT("TedsContentBrowser.ReadOnlyLastThenName"); }

		virtual int32 Compare(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::RowHandle Left,
			UE::Editor::DataStorage::RowHandle Right) const override
		{
			const int32 Order = CompareReadOnly(InStorage, Left, Right);
			if (Order != 0 || !NameSorter)
			{
				return Order;
			}
			return UsesPrefixesOnly()
				? ComparePrefixes([&](UE::Editor::DataStorage::RowHandle Row, uint32 ByteIndex) { return NameSorter->CalculatePrefix(InStorage, Row, ByteIndex); }, Left, Right)
				: NameSorter->Compare(InStorage, Left, Right);
		}

		virtual int32 CachedCompare(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::RowHandle Left,
			UE::Editor::DataStorage::FScratchEntry LeftScratch, UE::Editor::DataStorage::RowHandle Right,
			UE::Editor::DataStorage::FScratchEntry RightScratch) const override
		{
			const int32 Order = CompareReadOnly(InStorage, Left, Right);
			if (Order != 0 || !NameSorter)
			{
				return Order;
			}
			return UsesPrefixesOnly()
				? ComparePrefixes([&](UE::Editor::DataStorage::RowHandle Row, uint32 ByteIndex)
					{
						return NameSorter->CachedCalculatePrefix(InStorage, Row, Row == Left ? LeftScratch : RightScratch, ByteIndex);
					}, Left, Right)
				: NameSorter->CachedCompare(InStorage, Left, LeftScratch, Right, RightScratch);
		}

		virtual UE::Editor::DataStorage::FPrefixInfo CalculatePrefix(const UE::Editor::DataStorage::ICoreProvider&,
			UE::Editor::DataStorage::RowHandle, uint32) const override
		{
			return {};
		}

		virtual UE::Editor::DataStorage::FPrefixInfo CachedCalculatePrefix(const UE::Editor::DataStorage::ICoreProvider&,
			UE::Editor::DataStorage::RowHandle, UE::Editor::DataStorage::FScratchEntry, uint32) const override
		{
			return {};
		}

		virtual const UScriptStruct* GetScratchType() const override { return NameSorter ? NameSorter->GetScratchType() : nullptr; }

		virtual void CacheRows(const UE::Editor::DataStorage::ICoreProvider& InStorage, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows,
			FStructArrayView Scratch) const override
		{
			if (NameSorter)
			{
				NameSorter->CacheRows(InStorage, Rows, Scratch);
			}
		}

	private:
		// A fixed size sorter only gives prefixes: its Compare returns 0
		bool UsesPrefixesOnly() const
		{
			const ESortType Type = NameSorter->GetSortType();
			return Type == ESortType::FixedSize64 || Type == ESortType::FixedSizeOnly;
		}

		template<typename FGetPrefix>
		static int32 ComparePrefixes(const FGetPrefix& GetPrefix, UE::Editor::DataStorage::RowHandle Left, UE::Editor::DataStorage::RowHandle Right)
		{
			for (uint32 ByteIndex = 0;; ByteIndex += sizeof(uint64))
			{
				const UE::Editor::DataStorage::FPrefixInfo LeftPrefix = GetPrefix(Left, ByteIndex);
				const UE::Editor::DataStorage::FPrefixInfo RightPrefix = GetPrefix(Right, ByteIndex);
				if (LeftPrefix.Prefix != RightPrefix.Prefix)
				{
					return LeftPrefix.Prefix < RightPrefix.Prefix ? -1 : 1;
				}
				if (!LeftPrefix.bHasRemainingBytes || !RightPrefix.bHasRemainingBytes)
				{
					return LeftPrefix.bHasRemainingBytes == RightPrefix.bHasRemainingBytes ? 0 : (LeftPrefix.bHasRemainingBytes ? 1 : -1);
				}
			}
		}

		static int32 CompareReadOnly(const UE::Editor::DataStorage::ICoreProvider& InStorage, UE::Editor::DataStorage::RowHandle Left,
			UE::Editor::DataStorage::RowHandle Right)
		{
			const bool bIsLeftReadOnly = InStorage.HasColumns<FReadOnlyNavigableRowTag>(Left);
			return bIsLeftReadOnly == InStorage.HasColumns<FReadOnlyNavigableRowTag>(Right) ? 0 : (bIsLeftReadOnly ? 1 : -1);
		}

		TSharedPtr<const FColumnSorterInterface> NameSorter;
	};

	// The paths of the expanded folders of the navigation tree of the last closed view of each settings name. The next view with the
	// same name expands them, so the tree stays the same after a switch to another content source and back. It holds paths, not rows,
	// because a compile can replace the rows while no view exists
	static TMap<FName, TArray<FString>> ExpandedTreePathsBySettingsName;

	void SContentSourceNavigationTree::Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView)
	{
		View = InView;
		Storage = &InView->GetStorage();
		const bool bHasKeptExpansion = !InView->GetSettingsName().IsNone()
			&& ExpandedTreePathsBySettingsName.RemoveAndCopyValue(InView->GetSettingsName(), PendingExpandedTreePaths);
		// The first view of the editor session shows the folders below the All folder, so the tree does not start as one closed row
		if (!bHasKeptExpansion && InView->ShowsAllFolder())
		{
			PendingExpandedTreePaths.Add(InView->GetItemPath(InView->GetRootLocation()));
		}
		InView->OnSaveSessionState.AddSP(this, &SContentSourceNavigationTree::SaveExpandedTreePaths);
		InView->OnCurrentFoldersChanged.AddSP(this, &SContentSourceNavigationTree::SelectCurrentFoldersInTree);
		InView->OnShowSettingChanged.AddSP(this, &SContentSourceNavigationTree::OnShowSettingChanged);
		InView->OnRootChanged.AddSP(this, &SContentSourceNavigationTree::RebuildNavigationTree);

		SAssignNew(NavigationTreeBox, SBox)
		[
			MakeNavigationTree()
		];
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
			.Padding(2.f)
			[
				NavigationTreeBox.ToSharedRef()
			]
		];
	}

	void SContentSourceNavigationTree::SaveExpandedTreePaths(const SNavigableContentView& InView)
	{
		ExpandedTreePathsBySettingsName.Add(InView.GetSettingsName(), FindExpandedTreePaths(InView));
	}

	TSharedRef<SWidget> SContentSourceNavigationTree::MakeNavigationTree()
	{
		using namespace UE::Editor::DataStorage;

		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (!PinnedView || !PinnedView->GetHierarchy().IsSet())
		{
			return SNullWidget::NullWidget;
		}
		bShowsAllFolder = PinnedView->ShowsAllFolder();
		NavigationTreeRows = MakeNavigationTreeQueryStack(*PinnedView);
		SAssignNew(NavigationTree, SHierarchyViewer, MakeShared<FRelationTypeHierarchyViewerData>(PinnedView->GetHierarchy()->NavigationHierarchy))
			.AllNodeProvider(NavigationTreeRows)
			.HeaderRowVisibility(EVisibility::Collapsed)
			.ExpanderPlacement(EHierarchyViewerExpanderPlacement::BeforeRowContent)
			// The indent and the margin of the expander arrow of SPathView, the defaults of SExpanderArrow
			.ExpanderIndentAmount(10.f)
			.ExpanderPadding(FMargin(0.f))
			// The parents of the current folder in the parent selection color, as in SPathView. A click on a highlighted parent
			// selects it, which goes to it
			.HighlightParentNodesForSelection(true)
			// Several folders, as in SPathView. The table viewer shows the rows of each
			.ListSelectionMode(ESelectionMode::Multi)
			// A selected folder stays selected inside a collapsed folder, as in SPathView, so the view keeps its rows
			.AllowInvisibleItemSelection(true)
			.ExpandNewRows(false)
			// The same tooltips as the rows of the table viewer
			.GenerateRowToolTip(true)
			.OnSelectionChanged(this, &SContentSourceNavigationTree::OnNavigationTreeSelectionChanged)
			.OnModelChanged(this, &SContentSourceNavigationTree::OnNavigableRowsChanged);
		// Expand or collapse the folder on a double click, as in SPathView. The expansion toggle of STableRow runs only for an
		// unhandled double click, and STedsTreeView handles each one through this column
		if (FWidgetDoubleClickedColumn* DoubleClickedColumn = Storage->GetColumn<FWidgetDoubleClickedColumn>(NavigationTree->GetWidgetRowHandle()))
		{
			DoubleClickedColumn->OnMouseButtonDoubleClick = MakeShared<FWidgetDoubleClickedColumn::FOnMouseButtonDoubleClick>();
			DoubleClickedColumn->OnMouseButtonDoubleClick->BindSPLambda(this, [this](FTedsRowHandle Row)
			{
				NavigationTree->SetRowExpansion(Row, !NavigationTree->IsRowExpanded(Row));
			});
		}
		// The open state of each folder, as the folder icon reads it: a current folder, or a folder expanded in the tree. The
		// FExpandedInUITag of a UI row misses an expansion made before the row has its UI row
		Storage->ChangeColumns(NavigationTree->GetWidgetRowHandle()).AddData(PinnedView->MakeViewParamsColumn(), FNavigationTreeFolderOpenColumn{
			.IsFolderOpen = MakeShared<const TFunction<bool(RowHandle)>>(
				[WeakTree = TWeakPtr<SHierarchyViewer>(NavigationTree), WeakView = View](RowHandle Row)
				{
					const TSharedPtr<SNavigableContentView> CurrentView = WeakView.Pin();
					if (CurrentView && CurrentView->GetCurrentFolders().Contains(Row))
					{
						return true;
					}
					const TSharedPtr<SHierarchyViewer> Tree = WeakTree.Pin();
					return Tree && Tree->IsRowExpanded(Row);
				}) }).Commit();
		PinnedView->BindContextMenu(NavigationTree.ToSharedRef());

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
		return NavigationTree.ToSharedRef();
	}

	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SContentSourceNavigationTree::MakeNavigationTreeQueryStack(const SNavigableContentView& InView) const
	{
		using namespace UE::Editor::DataStorage;

		const UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams& Hierarchy = InView.GetHierarchy().GetValue();
		const RowHandle RootLocation = InView.GetRootLocation();
		// IsDescendantOf with InvalidRowHandle matches every row, so a tree with no root shows no row. OnRootChanged builds the tree
		// again when the root comes
		if (!Storage->IsRowAssigned(RootLocation))
		{
			return MakeShared<QueryStack::FRowArrayNode>();
		}
		// RefreshOnUpdate, because ForceRefreshOnUpdate rebuilds the tree and runs OnNavigableRowsChanged every frame
		TSharedRef<QueryStack::IRowNode> Rows = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
			MakeShared<QueryStack::FQueryNode>(*Storage,
				Queries::Select()
					.Where(Hierarchy.NavigableConditions && Queries::IsDescendantOf(Hierarchy.NavigationHierarchy, RootLocation))
					.Compile()),
			QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
		if (bShowsAllFolder && Storage->IsRowAssigned(RootLocation))
		{
			// The root, as the "All" folder of SPathView, above the rows below it
			FRowHandleArray RootRow;
			RootRow.Add(RootLocation);
			Rows = MakeShared<QueryStack::FRowMergeNode>(
				TArray<TSharedPtr<QueryStack::IRowNode>>({ Rows, MakeShared<QueryStack::FRowArrayNode>(MoveTemp(RootRow)) }),
				QueryStack::FRowMergeNode::EMergeApproach::Unique);
		}
		// The tree is sorted again only when its rows change, because RefreshOnUpdate runs the query again only when a table
		// of the query gains or loses a row. A folder row which changes its name in place keeps its old position until then. A new
		// FReadOnlyNavigableRowTag moves the row to another table, which moves it in the rows, so it sorts again. The query runs again
		// for each new row of its tables, and the sort of hundreds of thousands of folders takes seconds, so the same rows keep their order
		Rows = MakeShared<TedsContentBrowser::Private::FChangedRowsNode>(Rows, FSimpleDelegate());
		return MakeShared<QueryStack::FRowSortNode>(*Storage, Rows, MakeShared<FReadOnlyLastSorter>(InView.GetNameSorter()));
	}

	void SContentSourceNavigationTree::RebuildNavigationTree()
	{
		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (!PinnedView)
		{
			return;
		}
		// A new tree, because a tree collapses each row which it gets after its first rows, such as the root for the All folder.
		// OnNavigableRowsChanged expands the rows again once the new tree has them
		PendingExpandedTreePaths = FindExpandedTreePaths(*PinnedView);
		if (PinnedView->ShowsAllFolder())
		{
			PendingExpandedTreePaths.AddUnique(PinnedView->GetItemPath(PinnedView->GetRootLocation()));
		}
		NavigationTreeBox->SetContent(MakeNavigationTree());
	}

	void SContentSourceNavigationTree::OnShowSettingChanged()
	{
		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		// OnNavigableRowsChanged selects the current row once the tree has its new rows
		if (PinnedView && PinnedView->ShowsAllFolder() != bShowsAllFolder)
		{
			RebuildNavigationTree();
		}
	}

	TArray<FString> SContentSourceNavigationTree::FindExpandedTreePaths(const SNavigableContentView& InView) const
	{
		// The pending paths wait for their folders, such as while the root is not mapped yet, and stay for the next tree and the next view.
		// The path of a removed folder stays too, so the folder opens again when a compile adds it back
		TArray<FString> ExpandedPaths = PendingExpandedTreePaths;
		if (NavigationTree.IsValid() && NavigationTreeRows.IsValid())
		{
			for (const UE::Editor::DataStorage::RowHandle Row : NavigationTreeRows->GetRows())
			{
				FString Path = NavigationTree->IsRowExpanded(Row) ? InView.GetItemPath(Row) : FString();
				// The names of a content source can be case-sensitive, and FString == is not
				const bool bIsNewPath = !Path.IsEmpty() && !ExpandedPaths.ContainsByPredicate([&Path](const FString& ExpandedPath)
				{
					return ExpandedPath.Equals(Path, ESearchCase::CaseSensitive);
				});
				if (bIsNewPath)
				{
					ExpandedPaths.Add(MoveTemp(Path));
				}
			}
		}
		return ExpandedPaths;
	}

	void SContentSourceNavigationTree::OnNavigableRowsChanged()
	{
		using namespace UE::Editor::DataStorage;

		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (PinnedView && !PendingExpandedTreePaths.IsEmpty() && NavigationTreeRows.IsValid() && !NavigationTreeRows->GetRows().IsEmpty())
		{
			// Keeps each path which the content source did not add yet for a later update
			PendingExpandedTreePaths.RemoveAll([this, &PinnedView](const FString& Path)
			{
				// FindItemByPath also finds a folder with another case, which is another folder in a content source with case-sensitive names
				const RowHandle Row = PinnedView->FindItemByPath(Path, EChildRowKind::Folder);
				if (Row == InvalidRowHandle || !PinnedView->GetItemPath(Row).Equals(Path, ESearchCase::CaseSensitive))
				{
					return false;
				}
				NavigationTree->SetRowExpansion(Row, true);
				return true;
			});
		}
		if (PinnedView)
		{
			PinnedView->OnNavigableRowsChanged();
		}
		// The view can keep its current folders, which the new rows of the tree show as selected
		SelectCurrentFoldersInTree();
	}

	void SContentSourceNavigationTree::OnNavigationTreeSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo)
	{
		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (bSuppressTreeSelectionNavigation || !PinnedView)
		{
			return;
		}
		TArray<UE::Editor::DataStorage::RowHandle> SelectedRows;
		NavigationTree->ForEachSelectedRow([&SelectedRows](UE::Editor::DataStorage::RowHandle SelectedRow)
		{
			SelectedRows.Add(SelectedRow);
		});
		// The view keeps its folders while a Ctrl+click deselects the last selected one
		if (!SelectedRows.IsEmpty())
		{
			TGuardValue<bool> NavigationGuard(bIsNavigatingFromTree, true);
			PinnedView->NavigateToFolders(PinnedView->KeepCurrentFoldersFirst(SelectedRows));
		}
	}

	void SContentSourceNavigationTree::SelectCurrentFoldersInTree()
	{
		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (!PinnedView || !NavigationTree.IsValid() || PinnedView->GetCurrentFolders().IsEmpty())
		{
			return;
		}

		TGuardValue<bool> SelectionGuard(bSuppressTreeSelectionNavigation, true);

		const TArray<UE::Editor::DataStorage::RowHandle>& CurrentFolders = PinnedView->GetCurrentFolders();
		const UE::Editor::DataStorage::RowHandle RootLocation = PinnedView->GetRootLocation();
		const bool bShowAllFolder = PinnedView->ShowsAllFolder();
		// The parents of the current folders open once for each change of the folders or of their paths. A parent closed by the user
		// therefore stays closed when the rows of the tree change, a moved folder shows in its new parent, and a folder which a compile
		// replaces at the same path shows in the new row of its parent, which starts closed
		TArray<FString> CurrentFolderPaths;
		CurrentFolderPaths.Reserve(CurrentFolders.Num());
		for (const UE::Editor::DataStorage::RowHandle Folder : CurrentFolders)
		{
			CurrentFolderPaths.Add(PinnedView->GetItemPath(Folder));
		}
		// The names of a content source can be case-sensitive, and FString == is not
		const bool bExpandsParents = CurrentFolders != ParentsExpandedFolders
			|| !Algo::Compare(
				CurrentFolderPaths,
				ParentsExpandedFolderPaths,
				[](const FString& Path, const FString& OtherPath)
				{
					return Path.Equals(OtherPath, ESearchCase::CaseSensitive);
				});
		if (NavigationTreeRows.IsValid() && !NavigationTreeRows->GetRows().IsEmpty())
		{
			ParentsExpandedFolders = CurrentFolders;
			ParentsExpandedFolderPaths = MoveTemp(CurrentFolderPaths);
		}
		// SetSelection does not deselect the previous folder, which would then show as selected instead of as a parent
		NavigationTree->ClearSelection();
		for (const UE::Editor::DataStorage::RowHandle Folder : CurrentFolders)
		{
			// The root is in the tree only as the All folder
			if (Folder == RootLocation && !bShowAllFolder)
			{
				continue;
			}
			const TArray<UE::Editor::DataStorage::RowHandle> Path = PinnedView->BuildPathFromRoot(Folder);
			if (bExpandsParents && Path.Num() > (bShowAllFolder ? 1 : 2))
			{
				NavigationTree->ExpandWithParents(Path[Path.Num() - 2]);
			}
			NavigationTree->SetSelection(Folder, /*bSelected=*/ true, ESelectInfo::Direct);
		}
		// A click in the tree keeps the tree where it is, so a Ctrl+click on a far folder does not scroll back to the first folder. A
		// change of the rows of the tree keeps it where the user scrolled it, as it keeps the parents which the user closed
		if (bExpandsParents && !bIsNavigatingFromTree && (CurrentFolders[0] != RootLocation || bShowAllFolder))
		{
			NavigationTree->ScrollIntoView(CurrentFolders[0]);
		}
	}
}
