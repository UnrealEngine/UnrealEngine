// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataTableToolsetTestFixtures.h"

#include "DataTableToolset.h"

#include "DiffTestHelpers.h"
#include "Dom/JsonObject.h"
#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StructUtils/UserDefinedStruct.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"
#include "ToolsetRegistry/AssetHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UserDefinedStructToolset.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace DataTableToolsetTest
{
	class FDataTableAssetSandbox : public FTestAssetSandbox
	{
	public:
		FDataTableAssetSandbox() : FTestAssetSandbox(TEXT("DataTableToolsetSpecTemp")) {}

		UDataTable* CreateTable(const TCHAR* Prefix = TEXT("Table"))
		{
			UDataTable* Table = UDataTableToolset::Create(
				Folder(), UniqueName(Prefix), FDataTableToolsetTestRow::StaticStruct());
			return Table;
		}

		UAsyncImportResult* ImportFile(const FString& SourceFile)
		{
			return UDataTableToolset::ImportFile(
				Folder(), UniqueName(TEXT("Imported")), SourceFile,
				FDataTableToolsetTestRow::StaticStruct());
		}
	};

	FString WriteCsvFile(const FString& Content)
	{
		const FString Path = FPaths::CreateTempFilename(
			*FPaths::ProjectIntermediateDir(), TEXT("DataTableToolsetSpec-"), TEXT(".csv"));
		FFileHelper::SaveStringToFile(Content, *Path);
		return Path;
	}
}

BEGIN_DEFINE_SPEC(FDataTableToolsetSpec, "AIAssistant.Toolsets.EditorToolset.DataTableToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	// Captures the error raised by a tool call, or empty if none was raised.
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	// Imports SourceFile via Sandbox, waits for the import to complete (ImportFile is async, though
	// it completes synchronously here since Schema pins a Factory), then runs Body with the
	// completed result.
	void ImportFileThen(const FString& SourceFile, TFunction<void(UAsyncImportResult*)> Body)
	{
		TStrongObjectPtr<UAsyncImportResult> StrongResult(Sandbox->ImportFile(SourceFile));
		AddCommand(new FFunctionLatentCommand([this, StrongResult, Body]() mutable -> bool
		{
			if (!StrongResult->bIsComplete)
			{
				return false;
			}
			Body(StrongResult.Get());
			return true;
		}));
	}

	TUniquePtr<DataTableToolsetTest::FDataTableAssetSandbox> Sandbox;

END_DEFINE_SPEC(FDataTableToolsetSpec)

void FDataTableToolsetSpec::Define()
{
	using namespace DataTableToolsetTest;
	using namespace UE::EditorToolset::Testing;

	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FDataTableAssetSandbox>();
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	Describe(TEXT("Create"), [this]()
	{
		It(TEXT("creates an empty table with the given schema"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			if (TestNotNull(TEXT("Table created"), Table))
			{
				TestTrue(TEXT("Schema matches"),
					Table->GetRowStruct() == FDataTableToolsetTestRow::StaticStruct());
				TestEqual(TEXT("No rows"), UDataTableToolset::ListRows(Table).Num(), 0);
			}
		});

		It(TEXT("accepts a schema struct that does not derive from TableRowBase"), [this]()
		{
			UDataTable* Table = UDataTableToolset::Create(
				Sandbox->Folder(), FDataTableAssetSandbox::UniqueName(TEXT("NonTableRowBase")),
				TBaseStructure<FVector>::Get());
			if (TestNotNull(TEXT("Table created"), Table))
			{
				TestTrue(TEXT("Schema matches"), Table->GetRowStruct() == TBaseStructure<FVector>::Get());
			}
		});
	});

	Describe(TEXT("GetSchema"), [this]()
	{
		It(TEXT("returns the row struct's column names as JSON"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			const FString Schema = UDataTableToolset::GetSchema(Table);
			TSharedPtr<FJsonObject> Parsed;
			const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Schema);
			if (TestTrue(TEXT("Schema parses as JSON"),
				FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid()))
			{
				TestEqual(TEXT("Schema has exactly the fixture's non-deprecated columns"),
					Parsed->Values.Num(), 3);
				TestTrue(TEXT("Has BaseValue"), Parsed->HasField(TEXT("BaseValue")));
				TestTrue(TEXT("Has bFlag"), Parsed->HasField(TEXT("bFlag")));
				TestTrue(TEXT("Has Description"), Parsed->HasField(TEXT("Description")));
				TestFalse(TEXT("Deprecated column excluded"), Parsed->HasField(TEXT("bDeprecatedFlag")));
			}
		});
	});

	Describe(TEXT("SearchRowStructs"), [this]()
	{
		It(TEXT("finds a native struct derived from TableRowBase"), [this]()
		{
			const TArray<FSoftObjectPath> Matches =
				UDataTableToolset::SearchRowStructs(TEXT("DataTableToolsetTestRow"));
			TestTrue(TEXT("Fixture struct found"), Matches.ContainsByPredicate(
				[](const FSoftObjectPath& Path)
				{
					return Path == FSoftObjectPath(FDataTableToolsetTestRow::StaticStruct());
				}));
		});

		It(TEXT("returns nothing for a name that matches no struct"), [this]()
		{
			TestEqual(TEXT("No matches"),
				UDataTableToolset::SearchRowStructs(TEXT("ZZZNoSuchStruct")).Num(), 0);
		});

		It(TEXT("returns results when called with the default wildcard"), [this]()
		{
			const TArray<FSoftObjectPath> Matches = UDataTableToolset::SearchRowStructs();
			TestTrue(TEXT("Fixture struct found via default wildcard"), Matches.ContainsByPredicate(
				[](const FSoftObjectPath& Path)
				{
					return Path == FSoftObjectPath(FDataTableToolsetTestRow::StaticStruct());
				}));
		});

		It(TEXT("finds a real UserDefinedStruct asset by path, without loading it"), [this]()
		{
			// Creating a UserDefinedStruct compiles it, which walks every loaded UClass to force-create
			// CDOs. Flushing async loading first ensures none of them are still mid-registration when
			// that happens, so this test doesn't depend on what else is loading around it in a larger
			// automation run.
			FlushAsyncLoading();

			UUserDefinedStruct* UserStruct = UUserDefinedStructToolset::Create(
				Sandbox->Folder(), FDataTableAssetSandbox::UniqueName(TEXT("UserStruct")));
			if (TestNotNull(TEXT("User-defined struct created"), UserStruct))
			{
				const TArray<FSoftObjectPath> Matches =
					UDataTableToolset::SearchRowStructs(UserStruct->GetName());
				TestTrue(TEXT("User-defined struct found"), Matches.ContainsByPredicate(
					[UserStruct](const FSoftObjectPath& Path)
					{
						return Path == FSoftObjectPath(UserStruct);
					}));
			}
		});
	});

	Describe(TEXT("AddRows / RemoveRows / RenameRows"), [this]()
	{
		It(TEXT("adds rows that then appear in ListRows and marks the package dirty"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			Table->GetOutermost()->SetDirtyFlag(false);
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			TestTrue(TEXT("Marked dirty"), Table->GetOutermost()->IsDirty());
			TestEqual(TEXT("Two rows"), UDataTableToolset::ListRows(Table), TArray<FString>{TEXT("RowA"), TEXT("RowB")});
		});

		It(TEXT("raises when adding a row that already exists"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA")});
			const FString Error = CaptureError([&]() { UDataTableToolset::AddRows(Table, {TEXT("RowA")}); });
			TestTrue(TEXT("Duplicate row raises"), Error.Contains(TEXT("already exist")));
		});

		It(TEXT("raises when the input list has duplicate names"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowA")});
			});
			TestTrue(TEXT("Duplicate name raises"), Error.Contains(TEXT("same name")));
		});

		It(TEXT("removes rows and marks the package dirty"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			Table->GetOutermost()->SetDirtyFlag(false);
			UDataTableToolset::RemoveRows(Table, {TEXT("RowA")});
			TestTrue(TEXT("Marked dirty"), Table->GetOutermost()->IsDirty());
			TestEqual(TEXT("One row remains"), UDataTableToolset::ListRows(Table), TArray<FString>{TEXT("RowB")});
		});

		It(TEXT("raises when removing a nonexistent row"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::RemoveRows(Table, {TEXT("DoesNotExist")});
			});
			TestTrue(TEXT("Nonexistent row raises"), Error.Contains(TEXT("do not exist")));
		});

		It(TEXT("raises when remove_rows' own input list has duplicate names"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::RemoveRows(Table, {TEXT("RowA"), TEXT("RowB"), TEXT("RowA")});
			});
			TestTrue(TEXT("Duplicate name raises"), Error.Contains(TEXT("same name")));
		});

		It(TEXT("renames rows, preserves their data, and marks the package dirty"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA")});
			UDataTableToolset::SetRows(Table, TEXT("{\"RowA\":{\"BaseValue\":7.0}}"));
			Table->GetOutermost()->SetDirtyFlag(false);
			UDataTableToolset::RenameRows(Table, {{TEXT("RowA"), TEXT("RowX")}});
			TestTrue(TEXT("Marked dirty"), Table->GetOutermost()->IsDirty());
			TestEqual(TEXT("Renamed"), UDataTableToolset::ListRows(Table), TArray<FString>{TEXT("RowX")});
			const FString Rows = UDataTableToolset::GetRows(Table, {TEXT("RowX")});
			TestTrue(TEXT("Value preserved"), Rows.Contains(TEXT("7")));
		});

		It(TEXT("swaps two rows' names"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			UDataTableToolset::SetRows(Table, TEXT("{\"RowA\":{\"BaseValue\":1.0},\"RowB\":{\"BaseValue\":2.0}}"));
			UDataTableToolset::RenameRows(Table, {{TEXT("RowA"), TEXT("RowB")}, {TEXT("RowB"), TEXT("RowA")}});
			const FString Rows = UDataTableToolset::GetRows(Table, {TEXT("RowA"), TEXT("RowB")});
			TSharedPtr<FJsonObject> Parsed;
			const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Rows);
			if (TestTrue(TEXT("Result parses as JSON"),
				FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid()))
			{
				const TSharedPtr<FJsonObject>* RowAObj = nullptr;
				const TSharedPtr<FJsonObject>* RowBObj = nullptr;
				if (TestTrue(TEXT("Has RowA"), Parsed->TryGetObjectField(TEXT("RowA"), RowAObj))
					&& TestTrue(TEXT("Has RowB"), Parsed->TryGetObjectField(TEXT("RowB"), RowBObj)))
				{
					double RowAValue = 0.0;
					double RowBValue = 0.0;
					(*RowAObj)->TryGetNumberField(TEXT("BaseValue"), RowAValue);
					(*RowBObj)->TryGetNumberField(TEXT("BaseValue"), RowBValue);
					TestEqual(TEXT("RowA now has RowB's old value"), RowAValue, 2.0);
					TestEqual(TEXT("RowB now has RowA's old value"), RowBValue, 1.0);
				}
			}
		});

		It(TEXT("raises when renaming a source row that does not exist"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::RenameRows(Table, {{TEXT("DoesNotExist"), TEXT("NewName")}});
			});
			TestTrue(TEXT("Nonexistent source raises"), Error.Contains(TEXT("do not exist")));
		});

		It(TEXT("raises when renaming to a name already in use"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::RenameRows(Table, {{TEXT("RowA"), TEXT("RowB")}});
			});
			TestTrue(TEXT("Conflict raises"), Error.Contains(TEXT("already exist")));
		});

		It(TEXT("raises when renaming two rows to the same new name"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::RenameRows(Table, {{TEXT("RowA"), TEXT("RowX")}, {TEXT("RowB"), TEXT("RowX")}});
			});
			TestTrue(TEXT("Duplicate new names raise"), Error.Contains(TEXT("same name")));
		});

		It(TEXT("does not rename to an empty string"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA")});
			UDataTableToolset::RenameRows(Table, {{TEXT("RowA"), TEXT("")}});
			TestEqual(TEXT("Row keeps its old name"), UDataTableToolset::ListRows(Table), TArray<FString>{TEXT("RowA")});
		});
	});

	Describe(TEXT("GetRows / SetRows"), [this]()
	{
		It(TEXT("sets and gets column values for multiple rows and marks the package dirty"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			Table->GetOutermost()->SetDirtyFlag(false);
			UDataTableToolset::SetRows(Table, TEXT(
				"{\"RowA\":{\"BaseValue\":5.0,\"bFlag\":true},\"RowB\":{\"BaseValue\":3.0}}"));
			TestTrue(TEXT("Marked dirty"), Table->GetOutermost()->IsDirty());
			const FString Rows = UDataTableToolset::GetRows(Table, {TEXT("RowA"), TEXT("RowB")});
			TSharedPtr<FJsonObject> Parsed;
			const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Rows);
			if (TestTrue(TEXT("Result parses as JSON"), FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid()))
			{
				const TSharedPtr<FJsonObject>* RowA = nullptr;
				if (TestTrue(TEXT("Has RowA"), Parsed->TryGetObjectField(TEXT("RowA"), RowA)))
				{
					double BaseValue = 0.0;
					(*RowA)->TryGetNumberField(TEXT("BaseValue"), BaseValue);
					TestEqual(TEXT("BaseValue set"), BaseValue, 5.0);
				}
				const TSharedPtr<FJsonObject>* RowB = nullptr;
				if (TestTrue(TEXT("Has RowB"), Parsed->TryGetObjectField(TEXT("RowB"), RowB)))
				{
					double BaseValue = 0.0;
					(*RowB)->TryGetNumberField(TEXT("BaseValue"), BaseValue);
					TestEqual(TEXT("RowB's BaseValue set"), BaseValue, 3.0);
				}
			}
		});

		It(TEXT("returns only the requested rows, excluding others"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB"), TEXT("RowC")});
			const FString Rows = UDataTableToolset::GetRows(Table, {TEXT("RowA"), TEXT("RowB")});
			TestTrue(TEXT("Contains RowA"), Rows.Contains(TEXT("RowA")));
			TestTrue(TEXT("Contains RowB"), Rows.Contains(TEXT("RowB")));
			TestFalse(TEXT("Excludes RowC"), Rows.Contains(TEXT("RowC")));
		});

		It(TEXT("raises for set_rows with an unknown property"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA")});
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::SetRows(Table, TEXT("{\"RowA\":{\"NoSuchColumn\":1}}"));
			});
			TestTrue(TEXT("Unknown property raises"), Error.Contains(TEXT("not found in schema")));
		});

		It(TEXT("raises for set_rows on a nonexistent row"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::SetRows(Table, TEXT("{\"DoesNotExist\":{}}"));
			});
			TestTrue(TEXT("Nonexistent row raises"), Error.Contains(TEXT("do not exist")));
		});

		It(TEXT("raises for various malformed JSON payloads"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("TestRow")});
			const TArray<FString> BadValues = {
				TEXT("not json"), TEXT("[]"), TEXT("42"), TEXT("\"hello\""), TEXT("null")
			};
			for (const FString& BadValue : BadValues)
			{
				const FString Error = CaptureError([&]()
				{
					UDataTableToolset::SetRows(Table, BadValue);
				});
				TestFalse(FString::Printf(TEXT("'%s' raises"), *BadValue), Error.IsEmpty());
			}
		});

		It(TEXT("raises when a row's value is not itself a JSON object"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("TestRow")});
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::SetRows(Table, TEXT("{\"TestRow\":\"not an object\"}"));
			});
			TestTrue(TEXT("Non-object row value raises"), Error.Contains(TEXT("must be a JSON object")));
		});

		It(TEXT("raises for get_rows on a nonexistent row"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::GetRows(Table, {TEXT("DoesNotExist")});
			});
			TestTrue(TEXT("Nonexistent row raises"), Error.Contains(TEXT("do not exist")));
		});
	});

	Describe(TEXT("Deprecated column"), [this]()
	{
		It(TEXT("is excluded from GetRows, rejected by SetRows, but doesn't block AddRows/RenameRows"), [this]()
		{
			UDataTable* Table = Sandbox->CreateTable();
			UDataTableToolset::AddRows(Table, {TEXT("RowA"), TEXT("RowB")});
			UDataTableToolset::SetRows(Table, TEXT(
				"{\"RowA\":{\"BaseValue\":1.0},\"RowB\":{\"BaseValue\":2.0}}"));

			// GetRows must not expose the deprecated column, even though it's a real property on
			// the row struct and is present in the table's underlying JSON export.
			const FString RowsBefore = UDataTableToolset::GetRows(Table, {TEXT("RowA")});
			TestFalse(TEXT("Deprecated column omitted"), RowsBefore.Contains(TEXT("bDeprecatedFlag")));
			TestTrue(TEXT("BaseValue still present"), RowsBefore.Contains(TEXT("1")));

			// SetRows must reject attempts to write to the deprecated column, since it's excluded
			// from GetSchema.
			const FString Error = CaptureError([&]()
			{
				UDataTableToolset::SetRows(Table, TEXT("{\"RowA\":{\"bDeprecatedFlag\":true}}"));
			});
			TestTrue(TEXT("Deprecated column write raises"), Error.Contains(TEXT("not found in schema")));

			// AddRows and RenameRows must still succeed even though the deprecated column remains
			// present in the underlying JSON export for every existing row.
			UDataTableToolset::AddRows(Table, {TEXT("RowC")});
			UDataTableToolset::RenameRows(Table, {{TEXT("RowC"), TEXT("RowD")}});
			TestTrue(TEXT("RowD present after add+rename"),
				UDataTableToolset::ListRows(Table).Contains(TEXT("RowD")));

			// Confirm the earlier rows' visible data survived those round trips too.
			const FString RowsAfter = UDataTableToolset::GetRows(Table, {TEXT("RowA"), TEXT("RowB")});
			TestTrue(TEXT("RowA value preserved"), RowsAfter.Contains(TEXT("1")));
			TestTrue(TEXT("RowB value preserved"), RowsAfter.Contains(TEXT("2")));
		});
	});

	Describe(TEXT("ImportFile"), [this]()
	{
		It(TEXT("populates a DataTable from CSV row values"), [this]()
		{
			const FString Path = WriteCsvFile(TEXT("---,BaseValue\nRowA,1.5\nRowB,2.5\n"));
			ImportFileThen(Path, [this](UAsyncImportResult* Result)
			{
				TestTrue(TEXT("No error"), Result->Error.IsEmpty());
				if (TestEqual(TEXT("One asset produced"), Result->Value.Num(), 1))
				{
					UDataTable* Table = Cast<UDataTable>(Result->Value[0].Get());
					if (TestNotNull(TEXT("Is a DataTable"), Table))
					{
						TestEqual(TEXT("Two rows"), UDataTableToolset::ListRows(Table).Num(), 2);
					}
				}
			});
		});

		It(TEXT("carries an error for unsupported extensions instead of raising"), [this]()
		{
			const FString Path = FPaths::CreateTempFilename(
				*FPaths::ProjectIntermediateDir(), TEXT("DataTableToolsetSpecBad-"), TEXT(".txt"));
			FFileHelper::SaveStringToFile(TEXT("hello"), *Path);
			ImportFileThen(Path, [this](UAsyncImportResult* Result)
			{
				TestFalse(TEXT("Error is set"), Result->Error.IsEmpty());
			});
		});
	});

	Describe(TEXT("Diff"), [this]()
	{
		It(TEXT("returns an empty diff for identical tables"), [this]()
		{
			UDataTable* A = Sandbox->CreateTable();
			UDataTable* B = Sandbox->CreateTable();
			UDataTableToolset::AddRows(A, {TEXT("Row")});
			UDataTableToolset::AddRows(B, {TEXT("Row")});
			TestEqual(TEXT("Empty diff"),
				UDataTableToolset::Diff(A->GetPathName(), B->GetPathName()), FString());
		});

		It(TEXT("diff is exact text for an added row, removed row, and changed value"), [this]()
		{
			UDataTable* Old = Sandbox->CreateTable(TEXT("Old"));
			UDataTable* New = Sandbox->CreateTable(TEXT("New"));
			UDataTableToolset::AddRows(Old, {TEXT("RowA"), TEXT("RowB")});
			UDataTableToolset::AddRows(New, {TEXT("RowB"), TEXT("RowC")});
			UDataTableToolset::SetRows(New, TEXT("{\"RowB\":{\"BaseValue\":99.0}}"));

			const FString Diff = UDataTableToolset::Diff(Old->GetPathName(), New->GetPathName());

			// Exact-text regression test for DiffCanonicalJson's real output shape: three
			// "~ [ old | new ]" triplets (removed-row key line, the changed BaseValue, then the
			// added-row key line), since Canonicalize's alphabetically-sorted, otherwise-identical
			// default row bodies let the LCS-based DiffString align RowA's/RowC's untouched fields
			// with each other, leaving only the three lines below as real differences.
			// NormalizeDiffForComparison strips the platform line-terminator's '\r' from both sides
			// before comparing. Each hunk's Left/Annotations/Right rows must all be the same length,
			// since DiffString pads all three rows of a triplet equally.
			const FString Hunk1Left = FString::ChrN(22, TEXT(' ')) + TEXT("\"RowA\":");
			const FString Hunk1Annotations = FString::ChrN(23, TEXT(' ')) + FString::ChrN(4, TEXT('~')) + FString::ChrN(2, TEXT(' '));
			const FString Hunk1Right = FString::ChrN(22, TEXT(' ')) + TEXT("\"RowB\":");

			const FString Hunk2Left = FString::ChrN(24, TEXT(' ')) + TEXT("\"BaseValue\": 0 ,");
			const FString Hunk2Annotations = FString::ChrN(37, TEXT(' ')) + FString::ChrN(2, TEXT('~')) + FString::ChrN(1, TEXT(' '));
			const FString Hunk2Right = FString::ChrN(24, TEXT(' ')) + TEXT("\"BaseValue\": 99,");

			const FString Hunk3Left = FString::ChrN(22, TEXT(' ')) + TEXT("\"RowB\":");
			const FString Hunk3Annotations = FString::ChrN(23, TEXT(' ')) + FString::ChrN(4, TEXT('~')) + FString::ChrN(2, TEXT(' '));
			const FString Hunk3Right = FString::ChrN(22, TEXT(' ')) + TEXT("\"RowC\":");

			const FString Expected = TEXT("~ [ LINE | LINE ]\n")
				+ Hunk1Left + TEXT("\n") + Hunk1Annotations + TEXT("\n") + Hunk1Right + TEXT("\n")
				+ TEXT("~ [ LINE | LINE ]\n")
				+ Hunk2Left + TEXT("\n") + Hunk2Annotations + TEXT("\n") + Hunk2Right + TEXT("\n")
				+ TEXT("~ [ LINE | LINE ]\n")
				+ Hunk3Left + TEXT("\n") + Hunk3Annotations + TEXT("\n") + Hunk3Right + TEXT("\n");

			TestEqual(TEXT("Exact diff text (line numbers normalized, '\\r' stripped for cross-platform stability)"),
				NormalizeDiffForComparison(Diff), Expected);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
