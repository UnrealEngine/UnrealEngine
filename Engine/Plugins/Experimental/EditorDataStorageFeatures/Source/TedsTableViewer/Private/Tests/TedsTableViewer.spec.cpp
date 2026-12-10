// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_TESTS

#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Misc/AutomationTest.h"
#include "TedsRowArrayNode.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerModel.h"
#include "Tests/TedsTableViewerTestTypes.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/Views/SHeaderRow.h"

PRAGMA_DISABLE_INTERNAL_WARNINGS

BEGIN_DEFINE_SPEC(FTedsTableViewerSpec, "Editor.DataStorage.TableViewer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	UE::Editor::DataStorage::IUiProvider* StorageUi = nullptr;
	UE::Editor::DataStorage::TableHandle Table = UE::Editor::DataStorage::InvalidTableHandle;
	TArray<UE::Editor::DataStorage::RowHandle> Rows;
	int32 HiddenColumnsChangedCount = 0;

	static FName NameSavedName() { return FName(FTedsTableViewerTestNameColumnTag::StaticStruct()->GetPathName()); }
	static FName KindSavedName() { return FName(FTedsTableViewerTestKindColumnTag::StaticStruct()->GetPathName()); }

	UE::Editor::DataStorage::RowHandle AddRow(const TCHAR* Label)
	{
		using namespace UE::Editor::DataStorage;
		const RowHandle Row = Storage->AddRow(Table);
		Storage->ChangeColumns(Row).AddData(FTypedElementLabelColumn{ .Label = Label }).AddZeroed<FTedsTableViewerTestTag>().Commit();
		Rows.Add(Row);
		return Row;
	}

	TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> MakeRowNode() const
	{
		using namespace UE::Editor::DataStorage;
		return MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray(FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::IsUnique)));
	}

	TArray<TWeakObjectPtr<const UScriptStruct>> GetTestColumns() const
	{
		return { FTedsTableViewerTestNameColumnTag::StaticStruct(), FTedsTableViewerTestKindColumnTag::StaticStruct() };
	}

	// Returns a viewer of the test rows with the Name and the Kind columns
	TSharedRef<UE::Editor::DataStorage::STedsTableViewer> MakeViewer(
		TArray<FName> HiddenColumnNames = {},
		TArray<TSharedPtr<UE::Editor::DataStorage::FColumnMetaData>> ColumnMetaData = {},
		bool bBindChanges = true)
	{
		using namespace UE::Editor::DataStorage;
		return SNew(STedsTableViewer)
			.QueryStack(MakeRowNode())
			.CellWidgetPurpose(TableViewerTests::GetTestCellPurpose())
			.Columns(GetTestColumns())
			.ColumnMetaData(MoveTemp(ColumnMetaData))
			.HiddenColumnNames(MoveTemp(HiddenColumnNames))
			.OnHiddenColumnsChanged(bBindChanges ? FSimpleDelegate::CreateLambda([this]() { ++HiddenColumnsChangedCount; }) : FSimpleDelegate());
	}

	static TSharedPtr<SHeaderRow> FindHeaderRow(const TSharedRef<SWidget>& Root)
	{
		TArray<TSharedRef<SWidget>> Pending = { Root };
		while (!Pending.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = Pending.Pop();
			if (Widget->GetType() == FName("SHeaderRow"))
			{
				return StaticCastSharedRef<SHeaderRow>(Widget);
			}
			FChildren* Children = Widget->GetChildren();
			for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
			{
				Pending.Add(Children->GetChildAt(Index));
			}
		}
		return nullptr;
	}

	// Returns the header column ids in order: Name, then Kind
	static TArray<FName> GetColumnIds(const SHeaderRow& HeaderRow)
	{
		TArray<FName> Ids;
		for (const SHeaderRow::FColumn& Column : HeaderRow.GetColumns())
		{
			Ids.Add(Column.ColumnId);
		}
		return Ids;
	}

	// Returns the id of the Kind column, or none with an error when the header has fewer than two columns
	FName GetKindColumnId(const SHeaderRow& HeaderRow)
	{
		const TArray<FName> Ids = GetColumnIds(HeaderRow);
		if (Ids.Num() < 2)
		{
			AddError(FString::Printf(TEXT("Expected the Name and Kind columns, found %d columns"), Ids.Num()));
			return NAME_None;
		}
		return Ids[1];
	}

	static bool ShouldAlwaysGenerate(const SHeaderRow& HeaderRow, FName ColumnId)
	{
		for (const SHeaderRow::FColumn& Column : HeaderRow.GetColumns())
		{
			if (Column.ColumnId == ColumnId)
			{
				return Column.ShouldGenerateWidget.IsSet() && Column.ShouldGenerateWidget.Get();
			}
		}
		return false;
	}

	FString GetLabels(const UE::Editor::DataStorage::FTedsTableViewerModel& Model) const
	{
		TArray<FString> Labels;
		for (const UE::Editor::DataStorage::TableViewerItemPtr& Item : Model.GetItems())
		{
			const FTypedElementLabelColumn* Label = Storage->GetColumn<FTypedElementLabelColumn>(Item);
			Labels.Add(Label ? Label->Label : TEXT("?"));
		}
		return FString::Join(Labels, TEXT(","));
	}

	// Ticks the model until it shows Expected, within a few seconds
	bool TickUntilLabels(const UE::Editor::DataStorage::FTedsTableViewerModel& Model, const FString& Expected) const
	{
		const double StartSeconds = FPlatformTime::Seconds();
		while (GetLabels(Model) != Expected && FPlatformTime::Seconds() - StartSeconds < 5.0)
		{
			// No time passes, so other tickers' delays don't run early
			FTSTicker::GetCoreTicker().Tick(0.f);
		}
		return GetLabels(Model) == Expected;
	}

END_DEFINE_SPEC(FTedsTableViewerSpec)

void FTedsTableViewerSpec::Define()
{
	using namespace UE::Editor::DataStorage;

	BeforeEach([this]()
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		if (!TestNotNull(TEXT("TEDS"), Storage) || !TestNotNull(TEXT("TEDS UI"), StorageUi))
		{
			return;
		}
		TableViewerTests::RegisterTestWidgetConstructors(*StorageUi);
		// Tables can't be unregistered, so later runs reuse it
		const FName TableName("TedsTableViewerTests");
		Table = Storage->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			Table = Storage->RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
		}
		HiddenColumnsChangedCount = 0;
		AddRow(TEXT("b"));
		AddRow(TEXT("a"));
		AddRow(TEXT("c"));
	});

	AfterEach([this]()
	{
		if (Storage)
		{
			for (const RowHandle Row : Rows)
			{
				Storage->RemoveRow(Row);
			}
		}
		Rows.Reset();
	});

	Describe("Hidden columns", [this]()
	{
		It("names a column by the path of its TEDS column type", [this]()
		{
			TArray<FName> SavedNames;
			FTedsTableViewerModel Model({ .RowQueryStack = MakeRowNode(), .RequestedColumns = GetTestColumns(),
				.CellWidgetPurpose = TableViewerTests::GetTestCellPurpose() });
			Model.ForEachColumn([&SavedNames](const TSharedRef<FTedsTableViewerColumn>& Column) { SavedNames.Add(Column->GetSavedName()); });
			TestEqual(TEXT("Saved names"), SavedNames, TArray<FName>({ NameSavedName(), KindSavedName() }));
		});

		It("hides a column in HiddenColumnNames", [this]()
		{
			const TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(MakeViewer({ KindSavedName() }));
			if (!TestNotNull(TEXT("Header row"), HeaderRow.Get()))
			{
				return;
			}
			const TArray<FName> Ids = GetColumnIds(*HeaderRow);
			if (TestEqual(TEXT("Columns"), Ids.Num(), 2))
			{
				TestTrue(TEXT("Name is shown"), HeaderRow->IsColumnVisible(Ids[0]));
				TestFalse(TEXT("Kind is hidden"), HeaderRow->IsColumnVisible(Ids[1]));
			}
			TestEqual(TEXT("No change is reported at construction"), HiddenColumnsChangedCount, 0);
		});

		It("keeps a column with bCanBeHidden false shown", [this]()
		{
			const TSharedRef<FColumnMetaData> CannotBeHidden = MakeShared<FColumnMetaData>(FTedsTableViewerTestKindColumnTag::StaticStruct(), FColumnMetaData::EFlags::None);
			CannotBeHidden->AddImmutableData(ColumnCanBeHiddenName, false);
			const TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(MakeViewer({ KindSavedName() }, { CannotBeHidden }));
			if (!TestNotNull(TEXT("Header row"), HeaderRow.Get()))
			{
				return;
			}
			const TArray<FName> Ids = GetColumnIds(*HeaderRow);
			if (TestEqual(TEXT("Columns"), Ids.Num(), 2))
			{
				TestTrue(TEXT("Kind is shown"), HeaderRow->IsColumnVisible(Ids[1]));
				TestTrue(TEXT("Kind's header is always generated"), ShouldAlwaysGenerate(*HeaderRow, Ids[1]));
				HeaderRow->SetShowGeneratedColumn(Ids[1], false);
				TestTrue(TEXT("The header menu can't hide Kind"), HeaderRow->IsColumnVisible(Ids[1]));
			}
		});

		It("shows the first column when every column is saved as hidden", [this]()
		{
			const TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(MakeViewer({ NameSavedName(), KindSavedName() }));
			if (!TestNotNull(TEXT("Header row"), HeaderRow.Get()))
			{
				return;
			}
			const TArray<FName> Ids = GetColumnIds(*HeaderRow);
			if (TestEqual(TEXT("Columns"), Ids.Num(), 2))
			{
				TestTrue(TEXT("Name is shown"), HeaderRow->IsColumnVisible(Ids[0]));
				TestFalse(TEXT("Kind stays hidden"), HeaderRow->IsColumnVisible(Ids[1]));
			}
		});

		It("reports a column the user hides or shows", [this]()
		{
			const TSharedRef<STedsTableViewer> Viewer = MakeViewer();
			const TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(Viewer);
			if (!TestNotNull(TEXT("Header row"), HeaderRow.Get()))
			{
				return;
			}
			const TArray<FName> Ids = GetColumnIds(*HeaderRow);
			if (!TestEqual(TEXT("Columns"), Ids.Num(), 2))
			{
				return;
			}
			HeaderRow->SetShowGeneratedColumn(Ids[1], false);
			TestEqual(TEXT("Calls after hiding Kind"), HiddenColumnsChangedCount, 1);
			TestEqual(TEXT("Hidden after hiding Kind"), Viewer->GetHiddenColumnNames(), TArray<FName>({ KindSavedName() }));
			HeaderRow->SetShowGeneratedColumn(Ids[1], true);
			TestEqual(TEXT("Calls after showing Kind"), HiddenColumnsChangedCount, 2);
			TestTrue(TEXT("Nothing hidden after showing Kind"), Viewer->GetHiddenColumnNames().IsEmpty());
		});

		It("keeps the given names without OnHiddenColumnsChanged", [this]()
		{
			const TSharedRef<STedsTableViewer> Viewer = MakeViewer({ KindSavedName() }, {}, /*bBindChanges=*/ false);
			const TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(Viewer);
			if (!TestNotNull(TEXT("Header row"), HeaderRow.Get()))
			{
				return;
			}
			const FName KindId = GetKindColumnId(*HeaderRow);
			if (KindId.IsNone())
			{
				return;
			}
			HeaderRow->SetShowGeneratedColumn(KindId, true);
			TestEqual(TEXT("Hidden names"), Viewer->GetHiddenColumnNames(), TArray<FName>({ KindSavedName() }));
		});
	});

	Describe("Sorts", [this]()
	{
		It("sorts the rows again on a click back to ascending", [this]()
		{
			FTedsTableViewerModel Model({ .RowQueryStack = MakeRowNode(), .RequestedColumns = GetTestColumns(),
				.CellWidgetPurpose = TableViewerTests::GetTestCellPurpose() });
			const TSharedPtr<FTedsTableViewerColumn> Column = Model.GetColumn(Model.GetColumnName(0));
			if (!TestNotNull(TEXT("Name column"), Column.Get()))
			{
				return;
			}
			Column->OnSortCallback(EColumnSortPriority::Primary, Column->GetColumnName(), EColumnSortMode::Ascending);
			TestTrue(TEXT("Ascending: ") + GetLabels(Model), TickUntilLabels(Model, TEXT("a,b,c")));
			Column->OnSortCallback(EColumnSortPriority::Primary, Column->GetColumnName(), EColumnSortMode::Descending);
			TestTrue(TEXT("Descending: ") + GetLabels(Model), TickUntilLabels(Model, TEXT("c,b,a")));
			Column->OnSortCallback(EColumnSortPriority::Primary, Column->GetColumnName(), EColumnSortMode::Ascending);
			TestTrue(TEXT("Ascending again: ") + GetLabels(Model), TickUntilLabels(Model, TEXT("a,b,c")));
		});

		It("orders the ties of the primary sort by the secondary sort", [this]()
		{
			AddRow(TEXT("ee"));
			AddRow(TEXT("dd"));
			FTedsTableViewerModel Model({ .RowQueryStack = MakeRowNode(), .RequestedColumns = GetTestColumns(),
				.CellWidgetPurpose = TableViewerTests::GetTestCellPurpose() });
			const TSharedPtr<FTedsTableViewerColumn> Name = Model.GetColumn(Model.GetColumnName(0));
			const TSharedPtr<FTedsTableViewerColumn> Kind = Model.GetColumn(Model.GetColumnName(1));
			if (!TestNotNull(TEXT("Name column"), Name.Get()) || !TestNotNull(TEXT("Kind column"), Kind.Get()))
			{
				return;
			}
			// Kind sorts by label length, Name by label
			Kind->OnSortCallback(EColumnSortPriority::Primary, Kind->GetColumnName(), EColumnSortMode::Ascending);
			Name->OnSortCallback(EColumnSortPriority::Secondary, Name->GetColumnName(), EColumnSortMode::Ascending);
			TestTrue(TEXT("Secondary ascending: ") + GetLabels(Model), TickUntilLabels(Model, TEXT("a,b,c,dd,ee")));
			Name->OnSortCallback(EColumnSortPriority::Secondary, Name->GetColumnName(), EColumnSortMode::Descending);
			TestTrue(TEXT("Secondary descending: ") + GetLabels(Model), TickUntilLabels(Model, TEXT("c,b,a,ee,dd")));
			// A new query stack, as each search keystroke of a view sets
			Model.SetQueryStack(MakeRowNode());
			TestTrue(TEXT("After SetQueryStack: ") + GetLabels(Model), TickUntilLabels(Model, TEXT("c,b,a,ee,dd")));
		});
	});

	Describe("Header", [this]()
	{
		It("follows HeaderRowVisibility", [this]()
		{
			using namespace UE::Editor::DataStorage;
			const TSharedRef<STedsTableViewer> Viewer = SNew(STedsTableViewer)
				.QueryStack(MakeRowNode())
				.CellWidgetPurpose(TableViewerTests::GetTestCellPurpose())
				.Columns(GetTestColumns())
				.HeaderRowVisibility(EVisibility::Collapsed);
			const TSharedPtr<SHeaderRow> HeaderRow = FindHeaderRow(Viewer);
			if (TestNotNull(TEXT("Header row"), HeaderRow.Get()))
			{
				TestEqual(TEXT("Visibility"), HeaderRow->GetVisibility(), EVisibility::Collapsed);
			}
		});
	});
}

PRAGMA_ENABLE_INTERNAL_WARNINGS

#endif // WITH_TESTS
