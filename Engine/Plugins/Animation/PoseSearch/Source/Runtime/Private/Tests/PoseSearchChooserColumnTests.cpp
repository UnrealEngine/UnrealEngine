// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Chooser.h"
#include "Editor.h"
#include "ObjectChooser_Asset.h"
#include "PoseSearch/Chooser/PoseSearchChooserColumn.h"
#include "PoseSearch/Chooser/PoseSearchChooserColumnMapping.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#define LOCTEXT_NAMESPACE "PoseSearchChooserColumnTests"

namespace UE::PoseSearch::Private
{
	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

	static FPoseSearchColumn* GetPoseSearchColumn(UChooserTable& Chooser)
	{
		for (FInstancedStruct& ColumnData : Chooser.ColumnsStructs)
		{
			if (FPoseSearchColumn* PoseSearchColumn = ColumnData.GetMutablePtr<FPoseSearchColumn>())
			{
				return PoseSearchColumn;
			}
		}
		return nullptr;
	}

	// grows the results and the pose search column together, every new row referencing Database, the way the chooser editor populates a table
	static void AddRows(UChooserTable& Chooser, int32 NumRowsToAdd, UPoseSearchDatabase& Database)
	{
		for (int32 Index = 0; Index < NumRowsToAdd; ++Index)
		{
			Chooser.ResultsStructs.AddDefaulted_GetRef().InitializeAs<FAssetChooser>();
		}

		FPoseSearchColumn* PoseSearchColumn = GetPoseSearchColumn(Chooser);
		check(PoseSearchColumn);

		const int32 NumRows = Chooser.ResultsStructs.Num();
		static_cast<FChooserColumnBase*>(PoseSearchColumn)->SetNumRows(NumRows);
		for (int32 RowIndex = 0; RowIndex < NumRows; ++RowIndex)
		{
			PoseSearchColumn->EditRowValue(RowIndex).Database = &Database;
		}
	}

	static void AddPoseSearchColumn(UChooserTable& Chooser, int32 NumRows, UPoseSearchDatabase& Database)
	{
		FInstancedStruct& ColumnData = Chooser.ColumnsStructs.AddDefaulted_GetRef();
		ColumnData.InitializeAs<FPoseSearchColumn>();
		ColumnData.GetMutable<FChooserColumnBase>().Initialize(&Chooser);

		AddRows(Chooser, NumRows, Database);
	}

	// number of (column, row) cells referencing Database in the mapping held by the pose search column of Chooser
	static int32 GetNumMappedRows(UChooserTable& Chooser, const UPoseSearchDatabase& Database)
	{
		FPoseSearchColumn* PoseSearchColumn = GetPoseSearchColumn(Chooser);
		return PoseSearchColumn ? PoseSearchColumn->GetMapping().GetNumIndexesInDatabase(&Database) : INDEX_NONE;
	}

	static bool IsMappingUpToDate(UChooserTable& Chooser)
	{
		FPoseSearchColumn* PoseSearchColumn = GetPoseSearchColumn(Chooser);
		return PoseSearchColumn && PoseSearchColumn->GetMapping().Equals(FMapping(Chooser.GetRootChooser()));
	}

	// transient root chooser with a nested database and one pose search column of NumRows rows, all referencing the database
	struct FPoseSearchColumnTestChooser
	{
		TStrongObjectPtr<UChooserTable> RootChooser;
		TStrongObjectPtr<UPoseSearchDatabase> Database;

		explicit FPoseSearchColumnTestChooser(int32 NumRows)
		{
			RootChooser.Reset(NewObject<UChooserTable>(GetTransientPackage(), NAME_None, RF_Transactional));
			Database.Reset(NewObject<UPoseSearchDatabase>(RootChooser.Get(), NAME_None, RF_Transactional));
			RootChooser->AddNestedObject(Database.Get());

			AddPoseSearchColumn(*RootChooser, NumRows, *Database);
		}

		UChooserTable* AddNestedChooser(int32 NumRows) const
		{
			UChooserTable* NestedChooser = NewObject<UChooserTable>(RootChooser.Get(), NAME_None, RF_Transactional);
			NestedChooser->RootChooser = RootChooser.Get();
			RootChooser->AddNestedObject(NestedChooser);
			AddPoseSearchColumn(*NestedChooser, NumRows, *Database);

			// the nested chooser is the result of a new root row; that row is not mapped itself, the nested chooser rows are
			FInstancedStruct& NestedResult = RootChooser->ResultsStructs.AddDefaulted_GetRef();
			NestedResult.InitializeAs<FNestedChooser>();
			NestedResult.GetMutable<FNestedChooser>().Chooser = NestedChooser;
			static_cast<FChooserColumnBase*>(GetPoseSearchColumn(*RootChooser))->SetNumRows(RootChooser->ResultsStructs.Num());

			return NestedChooser;
		}

		int32 GetNumMappedRows() const
		{
			return Private::GetNumMappedRows(*RootChooser, *Database);
		}

		bool IsMappingUpToDate() const
		{
			return Private::IsMappingUpToDate(*RootChooser);
		}
	};

	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
} // namespace UE::PoseSearch::Private

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchChooserColumnMappingFollowsEditsTest, "Animation.PoseSearch.ChooserColumn.Mapping.FollowsChooserEdits", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchChooserColumnMappingFollowsEditsTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::Private;

	FPoseSearchColumnTestChooser TestChooser(2);
	TestEqual(TEXT("No mapping before the chooser notifies a change"), TestChooser.GetNumMappedRows(), 0);

	TestChooser.RootChooser->PostEditChange();
	TestEqual(TEXT("Mapping after the first change"), TestChooser.GetNumMappedRows(), 2);
	TestTrue(TEXT("Mapping matches the chooser after the first change"), TestChooser.IsMappingUpToDate());

	AddRows(*TestChooser.RootChooser, 1, *TestChooser.Database);
	TestEqual(TEXT("Mapping is untouched until the chooser notifies the change"), TestChooser.GetNumMappedRows(), 2);
	TestChooser.RootChooser->PostEditChange();
	TestEqual(TEXT("Mapping after adding a row"), TestChooser.GetNumMappedRows(), 3);
	TestTrue(TEXT("Mapping matches the chooser after adding a row"), TestChooser.IsMappingUpToDate());

	// a change notified by a nested chooser must refresh the root column too, since every column of the tree holds the whole tree mapping
	UChooserTable* NestedChooser = TestChooser.AddNestedChooser(2);
	NestedChooser->PostEditChange();
	TestEqual(TEXT("Root mapping after adding a nested chooser"), TestChooser.GetNumMappedRows(), 5);
	TestEqual(TEXT("Nested mapping after adding a nested chooser"), GetNumMappedRows(*NestedChooser, *TestChooser.Database), 5);

	AddRows(*NestedChooser, 1, *TestChooser.Database);
	NestedChooser->PostEditChange();
	TestEqual(TEXT("Root mapping after adding a nested row"), TestChooser.GetNumMappedRows(), 6);
	TestTrue(TEXT("Root mapping matches the chooser after adding a nested row"), TestChooser.IsMappingUpToDate());
	TestTrue(TEXT("Nested mapping matches the chooser after adding a nested row"), IsMappingUpToDate(*NestedChooser));

	return true;
}

// undo reloads ColumnsStructs from the transaction buffer, destroying and reconstructing every column: the mapping has to be regenerated
// from the PostEditChange that PostEditUndo broadcasts, since no column constructor is involved in the subscription anymore
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchChooserColumnMappingSurvivesUndoRedoTest, "Animation.PoseSearch.ChooserColumn.Mapping.SurvivesUndoRedo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchChooserColumnMappingSurvivesUndoRedoTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::Private;

	FPoseSearchColumnTestChooser TestChooser(2);
	TestChooser.RootChooser->PostEditChange();
	TestEqual(TEXT("Mapping before the transaction"), TestChooser.GetNumMappedRows(), 2);

	auto AddRowInTransaction = [&TestChooser]()
	{
		const FScopedTransaction Transaction(LOCTEXT("AddRow", "Add Row"));
		TestChooser.RootChooser->Modify();
		AddRows(*TestChooser.RootChooser, 1, *TestChooser.Database);
		TestChooser.RootChooser->PostEditChange();
	};

	AddRowInTransaction();
	TestEqual(TEXT("Mapping after the transaction"), TestChooser.GetNumMappedRows(), 3);

	TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("Rows after undo"), GetPoseSearchColumn(*TestChooser.RootChooser)->GetNumRows(), 2);
	TestEqual(TEXT("Mapping after undo"), TestChooser.GetNumMappedRows(), 2);
	TestTrue(TEXT("Mapping matches the chooser after undo"), TestChooser.IsMappingUpToDate());
	TestTrue(TEXT("Chooser is consistent after undo"), CheckConsistency(TestChooser.RootChooser.Get()));

	TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
	TestEqual(TEXT("Rows after redo"), GetPoseSearchColumn(*TestChooser.RootChooser)->GetNumRows(), 3);
	TestEqual(TEXT("Mapping after redo"), TestChooser.GetNumMappedRows(), 3);
	TestTrue(TEXT("Mapping matches the chooser after redo"), TestChooser.IsMappingUpToDate());

	// the columns rebuilt by undo / redo must keep following further edits
	AddRowInTransaction();
	TestEqual(TEXT("Mapping after editing again"), TestChooser.GetNumMappedRows(), 4);
	TestTrue(TEXT("Mapping matches the chooser after editing again"), TestChooser.IsMappingUpToDate());

	TestTrue(TEXT("Undo the second edit"), GEditor->UndoTransaction());
	TestEqual(TEXT("Mapping after undoing the second edit"), TestChooser.GetNumMappedRows(), 3);
	TestTrue(TEXT("Undo the first edit"), GEditor->UndoTransaction());
	TestEqual(TEXT("Mapping after undoing the first edit"), TestChooser.GetNumMappedRows(), 2);
	TestTrue(TEXT("Mapping matches the chooser after undoing everything"), TestChooser.IsMappingUpToDate());

	return true;
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
