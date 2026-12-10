// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Serialization/MemoryReader.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

namespace UE::LoadingTests::ImportTypeHierarchies
{
	/** Where the package summary of a saved package says its import type hierarchy table is */
	struct FTableLocation
	{
		int32 Count = 0;
		int32 Offset = 0;
	};

	FString GetPackageFilename()
	{
		return FPackageName::LongPackageNameToFilename(FLoadingTestsScope::PackagePath1, FPackageName::GetAssetPackageExtension());
	}

	/** Saves a package that has an import type hierarchy table, whatever the placeholder type settings are */
	void MutateObjects(FLoadingTestsScope& Scope)
	{
		// The class of an export with dynamic imports always gets an entry in the table
		Scope.Object1->SetFlags(RF_HasDynamicImports);
	}

	/**
	 * Rewrites the location of the import type hierarchy table in the package summary of the saved package, without touching the table.
	 * This is what a tool that resizes the package header leaves behind when it does not know about the table.
	 */
	bool PatchTableLocation(FAutomationTestBase& Test, FTableLocation& OutSavedLocation, TFunctionRef<FTableLocation(const FTableLocation&)> Patch)
	{
		const FString Filename = GetPackageFilename();
		TArray<uint8> Bytes;
		if (!Test.TestTrue(TEXT("The saved package should be readable"), FFileHelper::LoadFileToArray(Bytes, *Filename)))
		{
			return false;
		}

		FPackageFileSummary Summary;
		FMemoryReader Reader(Bytes);
		Reader << Summary;
		const int64 SummarySize = Reader.Tell();

		OutSavedLocation.Count = Summary.ImportTypeHierarchiesCount;
		OutSavedLocation.Offset = Summary.ImportTypeHierarchiesOffset;
		if (!Test.TestTrue(TEXT("The saved package should have an import type hierarchy table"), OutSavedLocation.Count > 0 && OutSavedLocation.Offset > 0))
		{
			return false;
		}

		// The count and the offset are next to each other in the summary
		const int32 SavedFields[2] = { OutSavedLocation.Count, OutSavedLocation.Offset };
		int64 FieldsOffset = INDEX_NONE;
		for (int64 Offset = 0; Offset + static_cast<int64>(sizeof(SavedFields)) <= SummarySize; ++Offset)
		{
			if (FMemory::Memcmp(&Bytes[Offset], SavedFields, sizeof(SavedFields)) == 0)
			{
				if (!Test.TestTrue(TEXT("The table location should only be found once in the package summary"), FieldsOffset == INDEX_NONE))
				{
					return false;
				}
				FieldsOffset = Offset;
			}
		}
		if (!Test.TestTrue(TEXT("The table location should be found in the package summary"), FieldsOffset != INDEX_NONE))
		{
			return false;
		}

		const FTableLocation PatchedLocation = Patch(OutSavedLocation);
		const int32 PatchedFields[2] = { PatchedLocation.Count, PatchedLocation.Offset };

		// The loader has to notice that there is no table where the patched summary says
		int32 CountAtPatchedOffset = 0;
		FMemory::Memcpy(&CountAtPatchedOffset, &Bytes[PatchedLocation.Offset], sizeof(CountAtPatchedOffset));
		if (!Test.TestTrue(TEXT("The patched summary should not describe a valid table"), CountAtPatchedOffset != PatchedLocation.Count))
		{
			return false;
		}

		FMemory::Memcpy(&Bytes[FieldsOffset], PatchedFields, sizeof(PatchedFields));
		return Test.TestTrue(TEXT("The patched package should be writable"), FFileHelper::SaveArrayToFile(Bytes, *Filename));
	}

	/**
	 * Moves the searchable names of the package summary to a place of the header that reads as an empty searchable names map
	 * with no table after it, without touching the location of the table.
	 */
	bool PatchSearchableNamesOffset(FAutomationTestBase& Test, FTableLocation& OutSavedLocation)
	{
		const FString Filename = GetPackageFilename();
		TArray<uint8> Bytes;
		if (!Test.TestTrue(TEXT("The saved package should be readable"), FFileHelper::LoadFileToArray(Bytes, *Filename)))
		{
			return false;
		}

		FPackageFileSummary Summary;
		FMemoryReader Reader(Bytes);
		Reader << Summary;
		const int64 SummarySize = Reader.Tell();

		OutSavedLocation.Count = Summary.ImportTypeHierarchiesCount;
		OutSavedLocation.Offset = Summary.ImportTypeHierarchiesOffset;
		if (!Test.TestTrue(TEXT("The saved package should have an import type hierarchy table"), OutSavedLocation.Count > 0 && OutSavedLocation.Offset > 0))
		{
			return false;
		}

		// The offset of the searchable names follows the offset of the soft package references in the summary
		const int32 SavedFields[2] = { Summary.SoftPackageReferencesOffset, Summary.SearchableNamesOffset };
		int64 FieldsOffset = INDEX_NONE;
		for (int64 Offset = 0; Offset + static_cast<int64>(sizeof(SavedFields)) <= SummarySize; ++Offset)
		{
			if (FMemory::Memcmp(&Bytes[Offset], SavedFields, sizeof(SavedFields)) == 0)
			{
				if (!Test.TestTrue(TEXT("The searchable names offset should only be found once in the package summary"), FieldsOffset == INDEX_NONE))
				{
					return false;
				}
				FieldsOffset = Offset;
			}
		}
		if (!Test.TestTrue(TEXT("The searchable names offset should be found in the package summary"), FieldsOffset != INDEX_NONE))
		{
			return false;
		}

		int32 PatchedFields[2] = { Summary.SoftPackageReferencesOffset, INDEX_NONE };
		for (int64 Offset = SummarySize; Offset + static_cast<int64>(2 * sizeof(int32)) <= Summary.TotalHeaderSize; ++Offset)
		{
			int32 Values[2] = {};
			FMemory::Memcpy(Values, &Bytes[Offset], sizeof(Values));
			if (Values[0] == 0 && Values[1] != OutSavedLocation.Count)
			{
				PatchedFields[1] = static_cast<int32>(Offset);
				break;
			}
		}
		if (!Test.TestTrue(TEXT("The package header should have a place that reads as an empty searchable names map"), PatchedFields[1] != INDEX_NONE))
		{
			return false;
		}

		FMemory::Memcpy(&Bytes[FieldsOffset], PatchedFields, sizeof(PatchedFields));
		return Test.TestTrue(TEXT("The patched package should be writable"), FFileHelper::SaveArrayToFile(Bytes, *Filename));
	}

	/** Loads the patched package and returns its linker when the package is completely loaded */
	FLinkerLoad* LoadPatchedPackage(FAutomationTestBase& Test)
	{
		UPackage* Package = LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
		if (!Test.TestTrue(TEXT("The package should be loaded"), IsValid(Package)) ||
			!Test.TestTrue(TEXT("The package should be fully loaded"), Package->IsFullyLoaded()))
		{
			return nullptr;
		}

		const UAsyncLoadingTests_Shared* Object = FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1);
		if (!Test.TestNotNull(TEXT("The object of the package should be loaded"), Object) ||
			!Test.TestFalse(TEXT("The object of the package should be completely loaded"), Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad)))
		{
			return nullptr;
		}

		FLinkerLoad* Linker = FLinkerLoad::FindExistingLinkerForPackage(Package);
		Test.TestNotNull(TEXT("The package should have a linker"), Linker);
		return Linker;
	}
}

/**
 * A package whose summary has a stale offset for its import type hierarchy table used to load with an empty table,
 * then stopped loading at all without any message. The table is right after the searchable names, so it is still found.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_ImportTypeHierarchies_StaleOffset,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.ImportTypeHierarchies.StaleOffset"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_ImportTypeHierarchies_StaleOffset::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::ImportTypeHierarchies;

	AddExpectedError(TEXT("The import type hierarchies were found at offset"), EAutomationExpectedErrorFlags::Contains, 1);

	FLoadingTestsScope LoadingTestScope(this, MutateObjects);

	FTableLocation SavedLocation;
	const bool bPatched = PatchTableLocation(*this, SavedLocation,
		[](const FTableLocation& Saved)
		{
			// Point at the end of the section saved before the table, like a header that grew after the offset was recorded
			return FTableLocation{ Saved.Count, Saved.Offset - static_cast<int32>(sizeof(int32)) };
		});
	if (!bPatched)
	{
		return false;
	}

	if (const FLinkerLoad* Linker = LoadPatchedPackage(*this))
	{
		TestEqual(TEXT("The table should have been found despite the stale offset"), Linker->ImportTypeHierarchies.Num(), SavedLocation.Count);
	}

	return true;
}

/**
 * When no table follows the searchable names, the table offset of the package summary is still used, so a package
 * whose table is elsewhere in the header loads with its table and without any warning.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_ImportTypeHierarchies_SummaryOffset,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.ImportTypeHierarchies.SummaryOffset"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_ImportTypeHierarchies_SummaryOffset::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::ImportTypeHierarchies;

	FLoadingTestsScope LoadingTestScope(this, MutateObjects);

	FTableLocation SavedLocation;
	if (!PatchSearchableNamesOffset(*this, SavedLocation))
	{
		return false;
	}

	if (const FLinkerLoad* Linker = LoadPatchedPackage(*this))
	{
		TestEqual(TEXT("The table should have been found at the offset of the summary"), Linker->ImportTypeHierarchies.Num(), SavedLocation.Count);
	}

	return true;
}

/**
 * When the import type hierarchy table can't be found at all, the package still loads, without the table,
 * like it did in engine versions that did not validate the table.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_ImportTypeHierarchies_MissingTable,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.ImportTypeHierarchies.MissingTable"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_ImportTypeHierarchies_MissingTable::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::ImportTypeHierarchies;

	AddExpectedError(TEXT("Ignoring the import type hierarchies"), EAutomationExpectedErrorFlags::Contains, 1);

	FLoadingTestsScope LoadingTestScope(this, MutateObjects);

	FTableLocation SavedLocation;
	const bool bPatched = PatchTableLocation(*this, SavedLocation,
		[](const FTableLocation& Saved)
		{
			// No table of the package has that many entries
			return FTableLocation{ Saved.Count + 1, Saved.Offset };
		});
	if (!bPatched)
	{
		return false;
	}

	if (const FLinkerLoad* Linker = LoadPatchedPackage(*this))
	{
		TestEqual(TEXT("The table should have been ignored"), Linker->ImportTypeHierarchies.Num(), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
