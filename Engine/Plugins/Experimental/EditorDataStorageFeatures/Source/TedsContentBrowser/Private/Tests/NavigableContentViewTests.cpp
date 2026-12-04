// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "ContentBrowserItemWidgets.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformTime.h"
#include "ITedsTableViewer.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Styling/AppStyle.h"
#include "TedsQueryStackExecutor.h"
#include "TedsQueryStackInterfaces.h"
#include "TedsRowSortNode.h"
#include "Columns/SlateDelegateColumns.h"
#include "NavigableContentViewTestWidgets.h"
#include "QueryStack/RowSearchNode.h"
#include "Widgets/ContentBrowserItemWidgetFactory.h"
#include "Widgets/ContentSourceSearch.h"
#include "Widgets/SNavigableContentView.h"
#include "Widgets/Text/STextBlock.h"

namespace TedsContentBrowser::Tests
{
	using namespace UE::Editor::DataStorage;

	/** A content source for the rows of FContentViewFixture, which records the double-clicks and fills the context menu */
	class FFixtureContentSource final : public UE::Editor::ContentBrowser::IContentSource
	{
	public:
		virtual FName GetName() override
		{
			return TEXT("TedsContentBrowser.Tests");
		}

		virtual FText GetDisplayName() override
		{
			return FText::GetEmpty();
		}

		virtual FSlateIcon GetIcon() override
		{
			return FSlateIcon();
		}

		virtual void GetAssetViewInitParams(UE::Editor::ContentBrowser::FTableViewerInitParams& OutInitParams) override
		{
		}

		virtual bool OnItemDoubleClicked(RowHandle Row) override
		{
			DoubleClickedRows.Add(Row);
			return true;
		}

		virtual bool FillItemContextMenu(FMenuBuilder& MenuBuilder, TConstArrayView<RowHandle> SelectedRows) override
		{
			MenuRows = TArray<RowHandle>(SelectedRows);
			if (!bFillsContextMenu)
			{
				return false;
			}
			MenuBuilder.AddMenuEntry(FText::FromString(TEXT("Open")), FText::GetEmpty(), FSlateIcon(), FUIAction());
			return true;
		}

		// The rows of each double-click
		TArray<RowHandle> DoubleClickedRows;

		// The selected rows of the last context menu
		TArray<RowHandle> MenuRows;

		// True if FillItemContextMenu adds an entry
		bool bFillsContextMenu = false;
	};

	/**
	 * Rows for one test of SNavigableContentView: a root, mapped as the root location, with folders and items below it. The
	 * folders have FFolderTag, which makes them navigable. The destructor removes the rows and the mapping
	 */
	class FContentViewFixture
	{
	public:
		explicit FContentViewFixture(ICoreProvider& InStorage)
			: Storage(InStorage)
			, RootKey(FGuid::NewGuid().ToString())
		{
			// Tables and relation types cannot be unregistered, so repeated runs reuse the ones from the first run
			Table = Storage.FindTable(TableName);
			if (Table == InvalidTableHandle)
			{
				Table = Storage.RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
			}
			Relation = Storage.FindRelationType(TestRelationName);
			if (Relation == InvalidRelationTypeHandle)
			{
				Relation = Storage.RegisterRelationType(FRelationRegistrationParams{
					.Name = TestRelationName,
					.Traits = FTedsRelationTraits{
						// A row has one parent, and a parent has many children
						.Subject = { .bExclusive = false },
						.Object = { .bExclusive = true },
						.HierarchyMode = EHierarchyMode::WalkOnly },
					.bEnableSubjectChangedColumn = true });
			}
			Root = AddRow(TEXT(""), InvalidRowHandle, /*bIsFolder=*/ true);
			Storage.MapRow(RootDomain, FMapKey(RootKey), Root);
		}

		~FContentViewFixture()
		{
			Storage.RemoveRowMapping(RootDomain, FMapKey(RootKey));
			for (const RowHandle Row : Rows)
			{
				if (Storage.IsRowAvailable(Row))
				{
					Storage.RemoveRow(Row);
				}
			}
		}

		RowHandle AddFolder(const TCHAR* Label, RowHandle Parent)
		{
			return AddRow(Label, Parent, /*bIsFolder=*/ true);
		}

		RowHandle AddItem(const TCHAR* Label, RowHandle Parent)
		{
			return AddRow(Label, Parent, /*bIsFolder=*/ false);
		}

		// Removes the mapping of the root, as while the root of a content source is not registered yet
		void UnmapRoot()
		{
			Storage.RemoveRowMapping(RootDomain, FMapKey(RootKey));
		}

		// Moves Row below Parent. Returns false if the relation cannot be made
		bool MoveRow(RowHandle Row, RowHandle Parent)
		{
			Storage.DestroyRelation(Relation, Row, Storage.GetRelationObject(Relation, Row));
			return Storage.CreateRelation(Relation, Row, Parent) != InvalidRowHandle;
		}

		FText GetLabel(RowHandle Row) const
		{
			const FTypedElementLabelColumn* LabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(Row);
			return LabelColumn ? FText::FromString(LabelColumn->Label) : FText::GetEmpty();
		}

		// Returns a view of the rows of the fixture with a navigation tree, as a content source with a hierarchy builds it
		TSharedRef<SNavigableContentView> MakeView(
			ETableViewMode::Type TableViewMode = ETableViewMode::Tile,
			TSharedPtr<FFixtureContentSource> ContentSource = nullptr) const
		{
			Queries::FConditions NavigableConditions = Queries::TColumn<FFolderTag>();
			NavigableConditions.Compile(Queries::FEditorStorageQueryConditionCompileContext(&Storage));
			UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams Hierarchy;
			Hierarchy.NavigationHierarchy = Relation;
			Hierarchy.NavigableConditions = MoveTemp(NavigableConditions);
			Hierarchy.RootLocationDomain = RootDomain;
			Hierarchy.RootLocationKey = FMapKey(RootKey);

			TFunction<bool(RowHandle)> ExcludedItems;
			if (!HiddenLabels.IsEmpty())
			{
				ExcludedItems = [this](RowHandle Row)
				{
					return HiddenLabels.Contains(GetLabel(Row).ToString());
				};
			}
			// Without a navigation tree, the query alone limits the rows to those of the fixture
			return SNew(SNavigableContentView)
				.Storage(&Storage)
				.TableViewMode(TableViewMode)
				.Columns(Columns)
				.NameColumn(NameColumn)
				.CellWidgetPurpose(GetTestCellPurpose())
				.QueryDescription(bHasNavigationTree
					? Queries::Select().Where(Queries::TColumn<FTypedElementLabelColumn>()).Compile()
					: Queries::Select().Where(Queries::TColumn<FNavigableContentViewTestTag>()).Compile())
				.ExcludedItems(MoveTemp(ExcludedItems))
				.Hierarchy(bHasNavigationTree ? TOptional<UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams>(Hierarchy) : NullOpt)
				.ContentSource(ContentSource.IsValid() ? ContentSource.ToSharedRef() : MakeShared<FFixtureContentSource>());
		}

		// The columns of the views of MakeView, unless a test sets them
		TArray<UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams> Columns = {
			{ FNavigableContentViewTestNameColumnDummyTag::StaticStruct() },
			{ FNavigableContentViewTestTypeColumnDummyTag::StaticStruct() } };

		// The NameColumn of the views of MakeView. Unset uses the first column of Columns
		TWeakObjectPtr<const UScriptStruct> NameColumn;

		// The labels of the rows which the views of MakeView never show
		TSet<FString> HiddenLabels;

		// True if the views of MakeView have a navigation tree, as the Verse content source, and false for a flat view, as Fab
		bool bHasNavigationTree = true;

		ICoreProvider& Storage;
		RowHandle Root = InvalidRowHandle;

	private:
		RowHandle AddRow(const TCHAR* Label, RowHandle Parent, bool bIsFolder)
		{
			const RowHandle Row = Storage.AddRow(Table);
			Storage.ChangeColumns(Row).AddData(FTypedElementLabelColumn{ .Label = Label }).AddZeroed<FNavigableContentViewTestTag>().Commit();
			if (bIsFolder)
			{
				Storage.ChangeColumns(Row).AddZeroed<FFolderTag>().Commit();
			}
			if (Parent != InvalidRowHandle)
			{
				Storage.CreateRelation(Relation, Row, Parent);
			}
			Rows.Add(Row);
			return Row;
		}

		inline static const FName TableName = TEXT("Editor_TedsContentBrowserTestTable");
		inline static const FName RootDomain = TEXT("TedsContentBrowser.Tests");

		TableHandle Table = InvalidTableHandle;
		RelationTypeHandle Relation = InvalidRelationTypeHandle;
		FString RootKey;
		TArray<RowHandle> Rows;
	};
} // namespace TedsContentBrowser::Tests

/**
 * Checks SNavigableContentView, the view of a content source in the Content Browser, on rows of a test table. Each test
 * builds its rows in a fixture, and the fixture removes them
 */
BEGIN_DEFINE_SPEC(FNavigableContentViewSpec, "Editor.TedsContentBrowser.NavigableContentView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	UE::Editor::DataStorage::IUiProvider* StorageUi = nullptr;
	TUniquePtr<TedsContentBrowser::Tests::FContentViewFixture> Fixture;

	// Returns the current row of the view, or an invalid row while it has none
	static UE::Editor::DataStorage::RowHandle GetCurrentRow(const SNavigableContentView& View)
	{
		return View.CurrentPath.IsEmpty() ? UE::Editor::DataStorage::InvalidRowHandle : View.CurrentPath.Last();
	}

	// Updates the query stack of the view until its search and its name sort end, as UpdateNode of TedsRowSortNodeTests.cpp updates a
	// sort until it ends. The search and the sort run on worker threads over several updates
	void UpdateShownRows(const SNavigableContentView& View)
	{
		if (!View.ShownRows)
		{
			return;
		}
		UE::Editor::DataStorage::QueryStack::FExplicitUpdateExecutor Executor("NavigableContentViewTestExecutor", View.ShownRows.ToSharedRef());
		const double StartSeconds = FPlatformTime::Seconds();
		do
		{
			Executor.Update();
		}
		while (View.IsSearchingOrSorting() && FPlatformTime::Seconds() - StartSeconds < 5.0);
		if (View.IsSearchingOrSorting())
		{
			AddError(TEXT("The search or the sort of the view did not end within 5 seconds, so the shown rows are partial"));
		}
	}

	// Returns the rows which the table viewer of the view shows, in their order, as of the last UpdateShownRows
	TArray<UE::Editor::DataStorage::RowHandle> GetShownRows(const SNavigableContentView& View) const
	{
		using namespace UE::Editor::DataStorage;
		TArray<RowHandle> ShownRows;
		if (View.ShownRows)
		{
			for (const RowHandle Row : View.ShownRows->GetRows())
			{
				ShownRows.Add(Row);
			}
		}
		return ShownRows;
	}

END_DEFINE_SPEC(FNavigableContentViewSpec)

void FNavigableContentViewSpec::Define()
{
	using namespace UE::Editor::DataStorage;

	BeforeEach([this]()
	{
		// The tests run in the editor, which always has the data storage
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		check(Storage && StorageUi);
		TedsContentBrowser::Tests::RegisterTestWidgetConstructors(*StorageUi);
		Fixture = MakeUnique<TedsContentBrowser::Tests::FContentViewFixture>(*Storage);
	});

	AfterEach([this]()
	{
		Fixture.Reset();
	});

	Describe("Names", [this]()
	{
		It("SortsTheFoldersFirstThenTheNamesWithTheirNumbers", [this]()
		{
			const RowHandle Item10 = Fixture->AddItem(TEXT("Item10"), Fixture->Root);
			const RowHandle Item2 = Fixture->AddItem(TEXT("item2"), Fixture->Root);
			const RowHandle Zoo = Fixture->AddFolder(TEXT("Zoo"), Fixture->Root);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			UpdateShownRows(*View);
			// The compare of FAssetViewSortManager, which ignores the case and puts "Item2" before "Item10"
			TestEqual(TEXT("The rows by name"), GetShownRows(*View), TArray<RowHandle>({ Zoo, Item2, Item10 }));
		});

		It("SortsAgainOnlyWhenTheRowsChange", [this]()
		{
			// The query gives its rows a new revision on each update, which would start the sort again on each update
			const RowHandle Beet = Fixture->AddItem(TEXT("Beet"), Fixture->Root);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			UpdateShownRows(*View);
			const QueryStack::IRowNode::RevisionId SortedRevision = View->ShownRows->GetRevision();
			QueryStack::FExplicitUpdateExecutor("NavigableContentViewTestExecutor", View->ShownRows.ToSharedRef()).Update();
			TestFalse(TEXT("No sort runs for the same rows"), View->IsSearchingOrSorting());
			TestEqual(TEXT("The same revision for the same rows"), View->ShownRows->GetRevision(), SortedRevision);
			const RowHandle Corn = Fixture->AddItem(TEXT("Corn"), Fixture->Root);
			UpdateShownRows(*View);
			TestEqual(TEXT("A new row sorts again"), GetShownRows(*View), TArray<RowHandle>({ Apple, Beet, Corn }));
		});

		It("SortsTheGridByNameWithoutANavigationTree", [this]()
		{
			const RowHandle Beet = Fixture->AddItem(TEXT("Beet"), Fixture->Root);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			Fixture->bHasNavigationTree = false;
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::Tile);
			// The root is a folder with an empty name, so it comes first
			UpdateShownRows(*View);
			TestEqual(TEXT("The rows by name"), GetShownRows(*View), TArray<RowHandle>({ Fixture->Root, Apple, Beet }));
		});

		It("NamesTheRowsWithTheFirstColumnUnlessANameColumnIsSet", [this]()
		{
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			Fixture->Columns = {
				{ FNavigableContentViewTestTypeColumnDummyTag::StaticStruct() },
				{ FNavigableContentViewTestNameColumnDummyTag::StaticStruct() } };
			TestEqualSensitive(TEXT("The name from the first column"), Fixture->MakeView()->GetItemName(Apple), FString(TEXT("item")));
			Fixture->NameColumn = FNavigableContentViewTestNameColumnDummyTag::StaticStruct();
			TestEqualSensitive(TEXT("The name from NameColumn"), Fixture->MakeView()->GetItemName(Apple), FString(TEXT("Apple")));
		});

		It("NamesTheBreadcrumbsAndTheRootAll", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			TestEqualSensitive(TEXT("The crumb of a folder"), View->GetCrumbLabel(Fruits).ToString(), FString(TEXT("Fruits")));
			TestEqualSensitive(TEXT("The crumb of the root"), View->GetCrumbLabel(Fixture->Root).ToString(), FString(TEXT("All")));
		});

		It("BuildsThePathFromTheNames", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fruits);
			const RowHandle Seed = Fixture->AddItem(TEXT("Seed"), Apple);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();

			TestEqualSensitive(TEXT("The path of the root"), View->GetItemPath(Fixture->Root), FString(TEXT("/")));
			TestEqualSensitive(TEXT("The path of a folder"), View->GetItemPath(Fruits), FString(TEXT("/Fruits")));
			TestEqualSensitive(TEXT("The path of an item"), View->GetItemPath(Apple), FString(TEXT("/Fruits/Apple")));
			TestTrue(TEXT("No path for a row inside an item, which the view does not show"), View->GetItemPath(Seed).IsEmpty());
			TestTrue(TEXT("No path for a row outside the tree"), View->GetItemPath(InvalidRowHandle).IsEmpty());
		});

		It("GivesTheLabelOfARowFromTheLabelPurpose", [this]()
		{
			// The tiles and the navigation tree show this label
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const TSharedPtr<SWidget> Label = TedsContentBrowser::Private::ConstructItemLabelWidget(
				*Storage,
				*StorageUi,
				Apple,
				InvalidRowHandle,
				TedsContentBrowser::Private::FItemLabelLook{ .Font = FAppStyle::GetFontStyle("NormalFont") });
			// TEDS can wrap the widget of a constructor, so the text block is the label or one of its descendants
			TSharedPtr<STextBlock> TextBlock;
			TFunction<void(const TSharedPtr<SWidget>&)> FindTextBlock = [&TextBlock, &FindTextBlock](const TSharedPtr<SWidget>& Widget)
			{
				if (!Widget || TextBlock)
				{
					return;
				}
				if (Widget->GetType() == FName("STextBlock"))
				{
					TextBlock = StaticCastSharedPtr<STextBlock>(Widget);
					return;
				}
				FChildren* Children = Widget->GetChildren();
				for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
				{
					FindTextBlock(Children->GetChildAt(Index));
				}
			};
			FindTextBlock(Label);
			if (!TestTrue(FString::Printf(TEXT("The label shows a text block (label widget: %s)"), Label ? *Label->GetTypeAsString() : TEXT("none")), TextBlock.IsValid()))
			{
				return;
			}
			TestEqualSensitive(TEXT("The label"), TextBlock->GetText().ToString(), FString(TEXT("Apple")));
		});
	});

	Describe("Search", [this]()
	{
		It("TestsARowAgainWhenTheContentSourceChangesIt", [this]()
		{
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const RowHandle Pear = Fixture->AddItem(TEXT("Pear"), Fixture->Root);
			const TSharedRef<TedsContentBrowser::Tests::FFixtureContentSource> ContentSource = MakeShared<TedsContentBrowser::Tests::FFixtureContentSource>();
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::Tile, ContentSource);
			View->Search->SetSearchText(FText::FromString(TEXT("Apple")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The row which matches the search"), GetShownRows(*View), TArray<RowHandle>({ Apple }));

			// A rename in place, for which TEDS sends no event, so the content source sends OnItemsChanged
			Storage->GetColumn<FTypedElementLabelColumn>(Pear)->Label = TEXT("Apple_Green");
			ContentSource->OnItemsChanged().Broadcast({ Pear });
			UpdateShownRows(*View);
			TestEqual(TEXT("The renamed row, which matches the search now"), GetShownRows(*View), TArray<RowHandle>({ Apple, Pear }));

			Storage->GetColumn<FTypedElementLabelColumn>(Apple)->Label = TEXT("Peach");
			ContentSource->OnItemsChanged().Broadcast({ Apple });
			UpdateShownRows(*View);
			TestEqual(TEXT("The renamed row which no longer matches leaves"), GetShownRows(*View), TArray<RowHandle>({ Pear }));
		});

		It("MatchesEveryWordInTheCurrentFolderOnly", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const RowHandle RedApple = Fixture->AddItem(TEXT("Apple_Red"), Fruits);
			Fixture->AddItem(TEXT("Apple_Green"), Fruits);
			Fixture->AddItem(TEXT("Red_Apple_Outside"), Fixture->Root);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			View->NavigateTo(Fruits);

			View->Search->SetSearchText(FText::FromString(TEXT("red apple")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The rows of the current folder with both words"), GetShownRows(*View), TArray<RowHandle>({ RedApple }));
		});

		It("ListsTheRowsOfTheFoldersBelowAndNoRowInsideAnItem", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const RowHandle Red = Fixture->AddFolder(TEXT("Red"), Fruits);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Red);
			Fixture->AddItem(TEXT("Apple_Seed"), Apple);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			View->NavigateTo(Fruits);

			View->Search->SetSearchText(FText::FromString(TEXT("apple")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The item of a folder below, not the row inside it"), GetShownRows(*View), TArray<RowHandle>({ Apple }));
		});

		It("MatchesTheKeysOfTheContentBrowserSearch", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fruits);
			const RowHandle Pear = Fixture->AddItem(TEXT("Pear"), Fruits);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();

			View->Search->SetSearchText(FText::FromString(TEXT("Type=folder")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The rows of a type"), GetShownRows(*View), TArray<RowHandle>({ Fruits }));
			View->Search->SetSearchText(FText::FromString(TEXT("Name=Apple")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The row of a name"), GetShownRows(*View), TArray<RowHandle>({ Apple }));
			View->Search->SetSearchText(FText::FromString(TEXT("Path=/Fruits/Pear")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The row of a path"), GetShownRows(*View), TArray<RowHandle>({ Pear }));
			View->Search->SetSearchText(FText::FromString(TEXT("Type=item AND -Pear")));
			UpdateShownRows(*View);
			TestEqual(TEXT("A key with a word left out"), GetShownRows(*View), TArray<RowHandle>({ Apple }));
			View->Search->SetSearchText(FText::FromString(TEXT("Size=1")));
			UpdateShownRows(*View);
			TestTrue(TEXT("No row for a key which names no column"), GetShownRows(*View).IsEmpty());
		});

		It("SearchesInsideAHiddenFolder", [this]()
		{
			// The user is in the hidden folder, which only the folders below it can hide rows from
			const RowHandle Hidden = Fixture->AddFolder(TEXT("Hidden"), Fixture->Root);
			Storage->AddColumn<FHideRowFromUITag>(Hidden);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Hidden);
			const RowHandle Inner = Fixture->AddFolder(TEXT("Inner"), Hidden);
			Storage->AddColumn<FHideRowFromUITag>(Inner);
			Fixture->AddItem(TEXT("Apple_Inside_Hidden"), Inner);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			View->NavigateTo(Hidden);

			View->Search->SetSearchText(FText::FromString(TEXT("apple")));
			UpdateShownRows(*View);
			TestEqual(TEXT("The rows of the hidden current folder, not those of a hidden folder below it"), GetShownRows(*View), TArray<RowHandle>({ Apple }));
		});

		It("MatchesAWholeFolderNameOfThePath", [this]()
		{
			// A word with "+" matches a whole name, as "+Props" finds the items of the folder Props in SAssetView
			const TedsContentBrowser::Private::FRowSearchText RowText{ .Name = TEXT("Chair"), .Path = TEXT("/Props/Chair") };
			TestTrue(TEXT("A folder name of the path"), TedsContentBrowser::Private::FRowTextSearch(TEXT("+Props"), /*bInSearchesPaths=*/ true).Matches(RowText));
			TestFalse(TEXT("A part of a folder name"), TedsContentBrowser::Private::FRowTextSearch(TEXT("+Prop"), /*bInSearchesPaths=*/ true).Matches(RowText));
			TestFalse(TEXT("No folder name without the search of the paths"), TedsContentBrowser::Private::FRowTextSearch(TEXT("+Props"), /*bInSearchesPaths=*/ false).Matches(RowText));
		});

		It("KeepsTheLastRowsUntilTheNewSearchEnds", [this]()
		{
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const RowHandle Pear = Fixture->AddItem(TEXT("Pear"), Fixture->Root);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			UpdateShownRows(*View);
			// A changed search shows the rows of the last one, not an empty list, until the new search and its sort end
			View->Search->SetSearchText(FText::FromString(TEXT("Pear")));
			TestEqual(TEXT("The last rows while the search starts"), GetShownRows(*View), TArray<RowHandle>({ Apple, Pear }));
			UpdateShownRows(*View);
			TestEqual(TEXT("The rows of the new search once it ends"), GetShownRows(*View), TArray<RowHandle>({ Pear }));
		});
	});

	Describe("Navigation", [this]()
	{
		It("ShowsNoRowWhileTheRootIsNotMapped", [this]()
		{
			Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			Fixture->UnmapRoot();
			Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			UpdateShownRows(*View);
			TestEqual(TEXT("The shown rows"), GetShownRows(*View).Num(), 0);
			const TSharedRef<QueryStack::IRowNode> TreeRows = View->MakeNavigationTreeQueryStack();
			QueryStack::FExplicitUpdateExecutor("NavigableContentViewTestExecutor", TreeRows).Update();
			TestEqual(TEXT("The rows of the navigation tree"), TreeRows->GetRows().Num(), 0);
		});

		It("FindsNoPathThroughACycleOfTheHierarchy", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const RowHandle Apples = Fixture->AddFolder(TEXT("Apples"), Fruits);
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView();
			TestEqual(TEXT("The path of a folder"), View->BuildPathFromRoot(Apples), TArray<RowHandle>({ Fixture->Root, Fruits, Apples }));
			if (!Fixture->MoveRow(Fruits, Apples))
			{
				AddInfo(TEXT("SKIPPED: the relation refuses a cycle, so the walk cannot meet one."));
				return;
			}
			// The walk stops at its depth limit, as the root is never reached
			TestEqual(TEXT("No path through the cycle"), View->BuildPathFromRoot(Apples).Num(), 0);
		});
	});

	Describe("ContentSource", [this]()
	{
		It("TellsItsPanelsWhenTheContentSourceChangesItsItems", [this]()
		{
			const TSharedRef<TedsContentBrowser::Tests::FFixtureContentSource> ContentSource = MakeShared<TedsContentBrowser::Tests::FFixtureContentSource>();
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::Tile, ContentSource);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			TArray<RowHandle> BroadcastRows;
			View->OnItemsChanged.AddLambda([&BroadcastRows](TConstArrayView<RowHandle> ChangedItems)
			{
				BroadcastRows.Append(ChangedItems);
			});
			ContentSource->OnItemsChanged().Broadcast({ Apple });
			TestEqual(TEXT("The changed rows of the view"), BroadcastRows, TArray<RowHandle>({ Apple }));
		});

		It("SortsARowAgainWhenTheContentSourceRenamesItInPlace", [this]()
		{
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const RowHandle Beet = Fixture->AddItem(TEXT("Beet"), Fixture->Root);
			const TSharedRef<TedsContentBrowser::Tests::FFixtureContentSource> ContentSource = MakeShared<TedsContentBrowser::Tests::FFixtureContentSource>();
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::Tile, ContentSource);
			UpdateShownRows(*View);
			TestEqual(TEXT("The rows by name"), GetShownRows(*View), TArray<RowHandle>({ Apple, Beet }));

			// A rename in place, for which TEDS sends no event, so the content source sends OnItemsChanged
			Storage->GetColumn<FTypedElementLabelColumn>(Apple)->Label = TEXT("Corn");
			ContentSource->OnItemsChanged().Broadcast({ Apple });
			UpdateShownRows(*View);
			TestEqual(TEXT("The renamed row at its new place"), GetShownRows(*View), TArray<RowHandle>({ Beet, Apple }));
		});

		It("HidesTheExcludedItemsOfTheContentSource", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			Fixture->AddItem(TEXT("Hidden"), Fruits);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			Fixture->AddItem(TEXT("Hidden"), Fixture->Root);
			Fixture->HiddenLabels.Add(TEXT("Hidden"));
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::Tile);
			UpdateShownRows(*View);
			TestEqual(TEXT("The shown rows"), GetShownRows(*View), TArray<RowHandle>({ Fruits, Apple }));
		});

		It("OpensAnItemAndGoesIntoAFolderOnADoubleClick", [this]()
		{
			const RowHandle Fruits = Fixture->AddFolder(TEXT("Fruits"), Fixture->Root);
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const TSharedRef<TedsContentBrowser::Tests::FFixtureContentSource> ContentSource = MakeShared<TedsContentBrowser::Tests::FFixtureContentSource>();
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::Tile, ContentSource);
			const FWidgetDoubleClickedColumn* DoubleClicked = Storage->GetColumn<FWidgetDoubleClickedColumn>(View->TableViewer->GetWidgetRowHandle());
			if (!DoubleClicked || !DoubleClicked->OnMouseButtonDoubleClick)
			{
				AddError(TEXT("The table viewer handles no double-click"));
				return;
			}
			DoubleClicked->OnMouseButtonDoubleClick->Execute(FTedsRowHandle{ Apple });
			TestEqual(TEXT("The content source opens the item"), ContentSource->DoubleClickedRows, TArray<RowHandle>({ Apple }));
			DoubleClicked->OnMouseButtonDoubleClick->Execute(FTedsRowHandle{ Fruits });
			TestEqual(TEXT("The view goes into the folder"), GetCurrentRow(*View), Fruits);
			TestEqual(TEXT("The content source opens no folder"), ContentSource->DoubleClickedRows.Num(), 1);
		});

		It("ShowsTheContextMenuWhichTheContentSourceFills", [this]()
		{
			const RowHandle Apple = Fixture->AddItem(TEXT("Apple"), Fixture->Root);
			const TSharedRef<TedsContentBrowser::Tests::FFixtureContentSource> ContentSource = MakeShared<TedsContentBrowser::Tests::FFixtureContentSource>();
			const TSharedRef<SNavigableContentView> View = Fixture->MakeView(ETableViewMode::List, ContentSource);
			TestFalse(TEXT("No menu while the content source adds no entry"), View->MakeItemContextMenu({ Apple }).IsValid());
			TestEqual(TEXT("The content source gets the selected rows"), ContentSource->MenuRows, TArray<RowHandle>({ Apple }));
			ContentSource->bFillsContextMenu = true;
			TestTrue(TEXT("A menu with the entries of the content source"), View->MakeItemContextMenu({ Apple }).IsValid());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
