// Copyright Epic Games, Inc. All Rights Reserved.

#include "StringTableToolset.h"

#include "DiffTestHelpers.h"
#include "Internationalization/StringTable.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace StringTableToolsetTest
{
	class FStringTableAssetSandbox : public FTestAssetSandbox
	{
	public:
		FStringTableAssetSandbox() : FTestAssetSandbox(TEXT("StringTableToolsetSpecTemp")) {}

		UStringTable* CreateTable(const TCHAR* Prefix = TEXT("Table"))
		{
			UStringTable* Table = UStringTableToolset::Create(Folder(), UniqueName(Prefix));
			return Table;
		}
	};
}

BEGIN_DEFINE_SPEC(FStringTableToolsetSpec, "AIAssistant.Toolsets.EditorToolset.StringTableToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	// Captures the error raised by a tool call, or empty if none was raised.
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	TUniquePtr<StringTableToolsetTest::FStringTableAssetSandbox> Sandbox;

END_DEFINE_SPEC(FStringTableToolsetSpec)

void FStringTableToolsetSpec::Define()
{
	using namespace StringTableToolsetTest;
	using namespace UE::EditorToolset::Testing;

	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FStringTableAssetSandbox>();
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	Describe(TEXT("Create / GetTableId / GetNamespace"), [this]()
	{
		It(TEXT("creates an empty table"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			if (TestNotNull(TEXT("Table created"), Table))
			{
				TestEqual(TEXT("No keys"), UStringTableToolset::ListKeys(Table).Num(), 0);
			}
		});

		It(TEXT("GetTableId matches the asset's path name"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			TestEqual(TEXT("Table ID"), UStringTableToolset::GetTableId(Table), Table->GetPathName());
		});

		It(TEXT("GetNamespace returns the asset name"), [this]()
		{
			UStringTable* Table = UStringTableToolset::Create(Sandbox->Folder(), TEXT("MyTable"));
			TestEqual(TEXT("Namespace is the asset name"), UStringTableToolset::GetNamespace(Table), FString(TEXT("MyTable")));
		});
	});

	Describe(TEXT("SetEntry / GetEntry / RemoveEntry"), [this]()
	{
		It(TEXT("adds a key that then appears in ListKeys"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			Table->GetOutermost()->SetDirtyFlag(false);
			UStringTableToolset::SetEntry(Table, TEXT("TestKey"), TEXT("Hello World"));
			TestTrue(TEXT("Marked dirty"), Table->GetOutermost()->IsDirty());
			TestTrue(TEXT("Key present"), UStringTableToolset::ListKeys(Table).Contains(TEXT("TestKey")));
			TestEqual(TEXT("Value round-trips"),
				UStringTableToolset::GetEntry(Table, TEXT("TestKey")), FString(TEXT("Hello World")));
		});

		It(TEXT("ListKeys reflects multiple additions"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("Key1"), TEXT("Value 1"));
			UStringTableToolset::SetEntry(Table, TEXT("Key2"), TEXT("Value 2"));
			const TArray<FString> Keys = UStringTableToolset::ListKeys(Table);
			TestTrue(TEXT("Key1 present"), Keys.Contains(TEXT("Key1")));
			TestTrue(TEXT("Key2 present"), Keys.Contains(TEXT("Key2")));
			TestEqual(TEXT("Two keys"), Keys.Num(), 2);
		});

		It(TEXT("raises when getting a nonexistent key"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UStringTableToolset::GetEntry(Table, TEXT("DoesNotExist"));
			});
			TestTrue(TEXT("Nonexistent key raises"), Error.Contains(TEXT("does not exist")));
		});

		It(TEXT("raises for a key differing only by case, rather than returning an empty value"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("Title"), TEXT("Hello"));
			const FString Error = CaptureError([&]()
			{
				UStringTableToolset::GetEntry(Table, TEXT("title"));
			});
			TestTrue(TEXT("Wrong-case key raises"), Error.Contains(TEXT("does not exist")));
		});

		It(TEXT("updates an existing key's value"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("TestKey"), TEXT("Initial"));
			UStringTableToolset::SetEntry(Table, TEXT("TestKey"), TEXT("Updated"));
			TestEqual(TEXT("Updated value"),
				UStringTableToolset::GetEntry(Table, TEXT("TestKey")), FString(TEXT("Updated")));
		});

		It(TEXT("raises when setting an empty key instead of crashing"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			const FString Error = CaptureError([&]()
			{
				UStringTableToolset::SetEntry(Table, TEXT(""), TEXT("Value"));
			});
			TestTrue(TEXT("Empty key raises"), Error.Contains(TEXT("must not be empty")));
			TestEqual(TEXT("No entries added"), UStringTableToolset::ListKeys(Table).Num(), 0);
		});

		It(TEXT("SetEntry does not affect other entries"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("KeyA"), TEXT("Value A"));
			UStringTableToolset::SetEntry(Table, TEXT("KeyB"), TEXT("Value B"));
			TestEqual(TEXT("KeyA unaffected"),
				UStringTableToolset::GetEntry(Table, TEXT("KeyA")), FString(TEXT("Value A")));
			TestEqual(TEXT("KeyB round-trips"),
				UStringTableToolset::GetEntry(Table, TEXT("KeyB")), FString(TEXT("Value B")));
		});

		It(TEXT("removes a key when other entries remain"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("KeyA"), TEXT("Value A"));
			UStringTableToolset::SetEntry(Table, TEXT("KeyB"), TEXT("Value B"));
			Table->GetOutermost()->SetDirtyFlag(false);
			UStringTableToolset::RemoveEntry(Table, TEXT("KeyA"));
			TestTrue(TEXT("Marked dirty"), Table->GetOutermost()->IsDirty());
			TestFalse(TEXT("KeyA removed"), UStringTableToolset::ListKeys(Table).Contains(TEXT("KeyA")));
			TestTrue(TEXT("KeyB remains"), UStringTableToolset::ListKeys(Table).Contains(TEXT("KeyB")));
			TestEqual(TEXT("KeyB value unaffected"),
				UStringTableToolset::GetEntry(Table, TEXT("KeyB")), FString(TEXT("Value B")));
		});

		It(TEXT("raises when removing a nonexistent key"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("TestKey"), TEXT("Hello"));
			const FString Error = CaptureError([&]()
			{
				UStringTableToolset::RemoveEntry(Table, TEXT("DoesNotExist"));
			});
			TestTrue(TEXT("Nonexistent key raises"), Error.Contains(TEXT("does not exist")));
		});

		It(TEXT("raises when removing the last entry, leaving it in place"), [this]()
		{
			UStringTable* Table = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(Table, TEXT("TestKey"), TEXT("Hello World"));
			const FString Error = CaptureError([&]()
			{
				UStringTableToolset::RemoveEntry(Table, TEXT("TestKey"));
			});
			TestTrue(TEXT("Removing the last entry raises"), Error.Contains(TEXT("last entry")));
			TestTrue(TEXT("Entry remains"), UStringTableToolset::ListKeys(Table).Contains(TEXT("TestKey")));
		});
	});

	Describe(TEXT("ImportFile"), [this]()
	{
		It(TEXT("populates a StringTable from a CSV's Key/SourceString rows"), [this]()
		{
			const FString Path = FPaths::CreateTempFilename(
				*FPaths::ProjectIntermediateDir(), TEXT("StringTableToolsetSpec-"), TEXT(".csv"));
			FFileHelper::SaveStringToFile(TEXT("Key,SourceString\nGreeting,Hello\nFarewell,Goodbye\n"), *Path);
			TArray<UObject*> Result = UStringTableToolset::ImportFile(Sandbox->Folder(), TEXT("Imported"), Path);
			if (TestEqual(TEXT("One asset produced"), Result.Num(), 1))
			{
				UStringTable* Table = Cast<UStringTable>(Result[0]);
				if (TestNotNull(TEXT("Is a StringTable"), Table))
				{
					TestEqual(TEXT("Greeting imported"),
						UStringTableToolset::GetEntry(Table, TEXT("Greeting")), FString(TEXT("Hello")));
					TestEqual(TEXT("Farewell imported"),
						UStringTableToolset::GetEntry(Table, TEXT("Farewell")), FString(TEXT("Goodbye")));
				}
			}
		});

		It(TEXT("raises for extensions other than .csv"), [this]()
		{
			const FString Path = FPaths::CreateTempFilename(
				*FPaths::ProjectIntermediateDir(), TEXT("StringTableToolsetSpecBad-"), TEXT(".json"));
			FFileHelper::SaveStringToFile(TEXT("{}"), *Path);
			const FString Error = CaptureError([&]()
			{
				UStringTableToolset::ImportFile(Sandbox->Folder(), TEXT("NotStrings"), Path);
			});
			TestTrue(TEXT("Unsupported extension raises"), Error.Contains(TEXT(".csv")));
		});
	});

	Describe(TEXT("Diff"), [this]()
	{
		It(TEXT("returns an empty diff for identical tables"), [this]()
		{
			UStringTable* A = Sandbox->CreateTable();
			UStringTable* B = Sandbox->CreateTable();
			UStringTableToolset::SetEntry(A, TEXT("Greeting"), TEXT("Hello"));
			UStringTableToolset::SetEntry(B, TEXT("Greeting"), TEXT("Hello"));
			TestEqual(TEXT("Empty diff"), UStringTableToolset::Diff(A->GetPathName(), B->GetPathName()), FString());
		});

		It(TEXT("diff is exact text for a removed key, added key, and changed value"), [this]()
		{
			UStringTable* Old = Sandbox->CreateTable(TEXT("Old"));
			UStringTable* New = Sandbox->CreateTable(TEXT("New"));
			UStringTableToolset::SetEntry(Old, TEXT("KeyA"), TEXT("Value A"));
			UStringTableToolset::SetEntry(Old, TEXT("KeyB"), TEXT("Old Value"));
			UStringTableToolset::SetEntry(New, TEXT("KeyB"), TEXT("New Value"));
			UStringTableToolset::SetEntry(New, TEXT("KeyC"), TEXT("Value C"));

			const FString Diff = UStringTableToolset::Diff(Old->GetPathName(), New->GetPathName());

			// Exact-text regression test for DiffString's real output shape: the canonicalized JSON
			// sorts entries alphabetically ("KeyA"/"KeyB" old, "KeyB"/"KeyC" new), so the removed
			// KeyA and changed KeyB land on the same JSON line (a "~" token-diff hunk) and the
			// changed-to-new-value KeyB / added KeyC land on the next line (a second "~" hunk).
			// NormalizeDiffForComparison strips the platform line-terminator's '\r' and collapses
			// the "[ NNNN | NNNN ]" line-number headers. Each hunk's left/annotation/right rows must
			// all be the same length, since DiffString pads all three equally.
			const FString ExpectedHunk1Left = FString::ChrN(22, TEXT(' ')) + TEXT("\"KeyA\": \"    Value A\",");
			const FString ExpectedHunk1Annotations = FString::ChrN(23, TEXT(' ')) + TEXT("~~~~    vvvv     ^^  ");
			const FString ExpectedHunk1Right = FString::ChrN(22, TEXT(' ')) + TEXT("\"KeyB\": \"New Value  \",");
			const FString ExpectedHunk2Left = FString::ChrN(22, TEXT(' ')) + TEXT("\"KeyB\": \"Old   Value\"");
			const FString ExpectedHunk2Annotations = FString::ChrN(23, TEXT(' ')) + TEXT("~~~~    ~~~~~ ~~~~~ ");
			const FString ExpectedHunk2Right = FString::ChrN(22, TEXT(' ')) + TEXT("\"KeyC\": \"Value C    \"");
			const FString Expected = TEXT("~ [ LINE | LINE ]\n")
				+ ExpectedHunk1Left + TEXT("\n") + ExpectedHunk1Annotations + TEXT("\n") + ExpectedHunk1Right + TEXT("\n")
				+ TEXT("~ [ LINE | LINE ]\n")
				+ ExpectedHunk2Left + TEXT("\n") + ExpectedHunk2Annotations + TEXT("\n") + ExpectedHunk2Right + TEXT("\n");

			TestEqual(TEXT("Exact diff text (line numbers normalized, '\\r' stripped for cross-platform stability)"),
				NormalizeDiffForComparison(Diff), Expected);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
