// Copyright Epic Games, Inc. All Rights Reserved.

#include "BoolColumn.h"
#include "Chooser.h"
#include "ChooserTableEditing.h"
#include "ChooserTableEditorLibrary.h"
#include "Misc/AutomationTest.h"
#include "OutputFloatColumn.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChooserTableEditorLibraryTest, "Chooser.Editing.EditorLibrary", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChooserTableEditorLibraryTest::RunTest(const FString& Parameters)
{
	using FLib = UChooserTableEditorLibrary;

	UChooserTable* Chooser = NewObject<UChooserTable>(GetTransientPackage(), NAME_None, RF_Transactional);

	// Type discovery
	TestTrue(TEXT("Column types include BoolColumn"), FLib::GetAvailableColumnTypes().Contains(TEXT("/Script/Chooser.BoolColumn")));
	TestTrue(TEXT("Result types include AssetChooser"), FLib::GetAvailableResultTypes().Contains(TEXT("/Script/Chooser.AssetChooser")));
	TestTrue(TEXT("Parameter types include ContextObjectTypeClass"), FLib::GetAvailableParameterTypes().Contains(TEXT("/Script/Chooser.ContextObjectTypeClass")));

	// Signature
	TestTrue(TEXT("SetResultClass"), FLib::SetResultClass(Chooser, UObject::StaticClass()));
	TestEqual(TEXT("GetResultClass"), FLib::GetResultClass(Chooser), UObject::StaticClass());
	TestEqual(TEXT("GetResultType"), FLib::GetResultType(Chooser), FString(TEXT("ObjectResult")));
	TestEqual(TEXT("AddParameter"), FLib::AddParameter(Chooser, TEXT("ContextObjectTypeClass")), 0);
	TestTrue(TEXT("SetParameterProperty"), FLib::SetParameterProperty(Chooser, 0, TEXT("Class"), TEXT("/Script/Engine.Actor")));
	TestTrue(TEXT("GetParameterProperty"), FLib::GetParameterProperty(Chooser, 0, TEXT("Class")).Contains(TEXT("Actor")));
	TestEqual(TEXT("GetNumParameters"), FLib::GetNumParameters(Chooser), 1);

	// Columns, by path, short name and C++ name.  Filter columns go before output columns.
	TestEqual(TEXT("AddColumn Bool"), FLib::AddColumn(Chooser, TEXT("BoolColumn")), 0);
	TestEqual(TEXT("AddColumn OutputFloat"), FLib::AddColumn(Chooser, TEXT("/Script/Chooser.OutputFloatColumn")), 1);
	TestEqual(TEXT("AddColumn second Bool"), FLib::AddColumn(Chooser, TEXT("FBoolColumn")), 1);
	TestEqual(TEXT("Output column moved after filters"), FLib::GetColumnType(Chooser, 2), FString(TEXT("/Script/Chooser.OutputFloatColumn")));
	TestTrue(TEXT("DeleteColumn"), FLib::DeleteColumn(Chooser, 1));
	TestEqual(TEXT("GetNumColumns"), FLib::GetNumColumns(Chooser), 2);

	AddExpectedMessagePlain(TEXT("Could not find type"), ELogVerbosity::Warning);
	TestEqual(TEXT("AddColumn with invalid type fails"), FLib::AddColumn(Chooser, TEXT("NotARealColumnType")), static_cast<int32>(INDEX_NONE));

	// Rows
	for (int32 Index = 0; Index < 3; Index++)
	{
		TestEqual(TEXT("AddRow"), FLib::AddRow(Chooser, TEXT("AssetChooser")), Index);
	}
	TestEqual(TEXT("GetNumRows"), FLib::GetNumRows(Chooser), 3);
	TestEqual(TEXT("Bool column row count"), Chooser->ColumnsStructs[0].Get<FBoolColumn>().RowValuesWithAny.Num(), 3);
	TestEqual(TEXT("Output column row count"), Chooser->ColumnsStructs[1].Get<FOutputFloatColumn>().RowValues.Num(), 3);
	TestEqual(TEXT("DisabledRows count"), Chooser->DisabledRows.Num(), 3);

	TestTrue(TEXT("SetRowResultProperty"), FLib::SetRowResultProperty(Chooser, 0, TEXT("Asset"), TEXT("/Script/Engine.Actor")));
	TestTrue(TEXT("GetRowResultProperty"), FLib::GetRowResultProperty(Chooser, 0, TEXT("Asset")).Contains(TEXT("Actor")));

	// Cells
	TestTrue(TEXT("SetCellValue bool"), FLib::SetCellValue(Chooser, 0, 1, TEXT("MatchTrue")));
	TestEqual(TEXT("GetCellValue bool"), FLib::GetCellValue(Chooser, 0, 1), FString(TEXT("MatchTrue")));
	TestEqual(TEXT("GetCellValueType bool"), FLib::GetCellValueType(Chooser, 0, 1), FString(TEXT("EBoolColumnCellValue")));
	TestTrue(TEXT("SetCellValue float"), FLib::SetCellValue(Chooser, 1, 2, TEXT("2.5")));
	TestEqual(TEXT("GetCellValue float"), FCString::Atod(*FLib::GetCellValue(Chooser, 1, 2)), 2.5);

	AddExpectedMessagePlain(TEXT("Failed to parse"), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("invalid value of 'NotAnEnumValue'"), ELogVerbosity::Warning);
	AddExpectedMessagePlain(TEXT("string representation provided was not accepted"), ELogVerbosity::Warning);
	TestFalse(TEXT("SetCellValue with invalid value fails"), FLib::SetCellValue(Chooser, 0, 2, TEXT("NotAnEnumValue")));

	// Fallback
	TestTrue(TEXT("SetFallbackResultType"), FLib::SetFallbackResultType(Chooser, TEXT("AssetChooser")));
	TestTrue(TEXT("HasFallback"), FLib::HasFallback(Chooser));
	TestTrue(TEXT("SetFallbackCellValue"), FLib::SetFallbackCellValue(Chooser, 1, TEXT("7.0")));
	TestEqual(TEXT("GetFallbackCellValue"), FCString::Atod(*FLib::GetFallbackCellValue(Chooser, 1)), 7.0);

	AddExpectedMessagePlain(TEXT("has no fallback value"), ELogVerbosity::Warning);
	TestFalse(TEXT("Filter columns have no fallback cell"), FLib::SetFallbackCellValue(Chooser, 0, TEXT("MatchTrue")));

	// Input binding
	TestTrue(TEXT("SetColumnInputBinding"), FLib::SetColumnInputBinding(Chooser, 0, 0, { FName("bHidden") }));
	int32 BoundParameter = INDEX_NONE;
	TArray<FName> BoundChain;
	TestTrue(TEXT("GetColumnInputBinding"), FLib::GetColumnInputBinding(Chooser, 0, BoundParameter, BoundChain));
	TestEqual(TEXT("Bound parameter"), BoundParameter, 0);
	TestTrue(TEXT("Bound chain"), BoundChain.Num() == 1 && BoundChain[0] == FName("bHidden"));

	// Column properties
	TestTrue(TEXT("SetColumnProperty"), FLib::SetColumnProperty(Chooser, 0, TEXT("DefaultRowValue"), TEXT("MatchFalse")));
	TestEqual(TEXT("GetColumnProperty"), FLib::GetColumnProperty(Chooser, 0, TEXT("DefaultRowValue")), FString(TEXT("MatchFalse")));

	// Move / duplicate / disable / delete rows
	TestTrue(TEXT("MoveRow"), FLib::MoveRow(Chooser, 1, 0));
	TestEqual(TEXT("Moved cell"), FLib::GetCellValue(Chooser, 0, 0), FString(TEXT("MatchTrue")));
	TestEqual(TEXT("DuplicateRows"), FLib::DuplicateRows(Chooser, { 0 }), 1);
	TestEqual(TEXT("Duplicated cell"), FLib::GetCellValue(Chooser, 0, 1), FString(TEXT("MatchTrue")));
	TestEqual(TEXT("Rows after duplicate"), FLib::GetNumRows(Chooser), 4);
	TestTrue(TEXT("SetRowDisabled"), FLib::SetRowDisabled(Chooser, 0, true));
	TestTrue(TEXT("IsRowDisabled"), FLib::IsRowDisabled(Chooser, 0));
	TestTrue(TEXT("DeleteRows"), FLib::DeleteRows(Chooser, { 0, 1 }));
	TestEqual(TEXT("Rows after delete"), FLib::GetNumRows(Chooser), 2);
	TestEqual(TEXT("Bool column row count after delete"), Chooser->ColumnsStructs[0].Get<FBoolColumn>().RowValuesWithAny.Num(), 2);

	TestTrue(TEXT("RemoveFallback"), FLib::RemoveFallback(Chooser));
	TestFalse(TEXT("HasFallback after remove"), FLib::HasFallback(Chooser));

	// Nested choosers
	UChooserTable* Nested = FLib::CreateNestedChooser(Chooser, INDEX_NONE, FName("Nested"));
	TestNotNull(TEXT("CreateNestedChooser"), Nested);
	if (Nested)
	{
		TestEqual(TEXT("Nested root"), FLib::GetRootChooser(Nested), Chooser);
		TestEqual(TEXT("Nested row added"), FLib::GetNumRows(Chooser), 3);
		TestEqual(TEXT("AddRow in nested"), FLib::AddRow(Nested, TEXT("AssetChooser")), 0);
		TestEqual(TEXT("Duplicate nested row"), FLib::DuplicateRows(Chooser, { 2 }), 3);
		TestEqual(TEXT("Nested choosers after duplicate"), FLib::GetNestedChoosers(Chooser).Num(), 2);
		TestTrue(TEXT("DeleteNestedObject"), FLib::DeleteNestedObject(Chooser, Nested));
		TestEqual(TEXT("Nested choosers after delete"), FLib::GetNestedChoosers(Chooser).Num(), 1);
	}

	const int32 RowsBeforeInvalidName = FLib::GetNumRows(Chooser);
	const int32 NestedBeforeInvalidName = FLib::GetNestedChoosers(Chooser).Num();
	AddExpectedMessagePlain(TEXT("is not a valid name"), ELogVerbosity::Warning);
	TestNull(TEXT("CreateNestedChooser with an invalid name fails"), FLib::CreateNestedChooser(Chooser, INDEX_NONE, FName("Bad Name.1")));
	TestEqual(TEXT("No row added for an invalid name"), FLib::GetNumRows(Chooser), RowsBeforeInvalidName);
	TestEqual(TEXT("No nested chooser added for an invalid name"), FLib::GetNestedChoosers(Chooser).Num(), NestedBeforeInvalidName);

	return true;
}

// The editor moves rows (drag and drop, move up/down) by deleting them and pasting a clipboard copy, which relies on the paste reusing
// the original nested choosers by name.  The scripting library's copies always deep copy nested choosers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChooserTableEditingPasteTest, "Chooser.Editing.PasteNestedChoosers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChooserTableEditingPasteTest::RunTest(const FString& Parameters)
{
	using FLib = UChooserTableEditorLibrary;
	using namespace UE::ChooserEditor;

	UChooserTable* Chooser = NewObject<UChooserTable>(GetTransientPackage(), NAME_None, RF_Transactional);
	FLib::SetResultClass(Chooser, UObject::StaticClass());
	UChooserTable* Inner = FLib::CreateNestedChooser(Chooser, INDEX_NONE, FName("Inner"));
	FLib::AddRow(Chooser, TEXT("AssetChooser"));
	if (!TestNotNull(TEXT("CreateNestedChooser"), Inner))
	{
		return false;
	}

	auto GetNestedChooser = [Chooser](int32 RowIndex) -> UChooserTable*
	{
		const FNestedChooser* NestedChooser = Chooser->ResultsStructs[RowIndex].GetPtr<FNestedChooser>();
		return NestedChooser ? NestedChooser->Chooser.Get() : nullptr;
	};

	// move row 0 to the end, the way the editor does
	UChooserTable* Clipboard = TableEditing::CopyRowsToClipboard(Chooser, { 0 });
	TableEditing::DeleteRows(Chooser, { 0 });
	const TableEditing::FPasteResult MoveResult = TableEditing::Paste(Chooser, Clipboard, Chooser->ResultsStructs.Num(), 0, true);
	TestEqual(TEXT("Moved row"), MoveResult.FirstRow, 1);
	TestEqual(TEXT("Moved row refers to the original nested chooser"), GetNestedChooser(1), Inner);
	TestEqual(TEXT("No nested chooser copies after a move"), FLib::GetNestedChoosers(Chooser).Num(), 1);

	// a library style paste deep copies, keeping the name if it's free
	const TableEditing::FPasteResult CopyResult = TableEditing::Paste(Chooser, Clipboard, 0, 0, false);
	TestEqual(TEXT("Copied row"), CopyResult.FirstRow, 0);
	UChooserTable* Copy = GetNestedChooser(0);
	TestTrue(TEXT("Copied row refers to a new nested chooser"), Copy != nullptr && Copy != Inner);
	TestEqual(TEXT("Nested chooser copied"), FLib::GetNestedChoosers(Chooser).Num(), 2);
	TestTrue(TEXT("Copy is registered with the root"), Copy != nullptr && Copy->GetRootChooser() == Chooser);

	return true;
}

#endif
