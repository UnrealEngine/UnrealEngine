// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "UObject/Linker.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLinkerTablesOuterHierarchyTest,
	"System.Core.Loading.LinkerTables.OuterHierarchy",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLinkerTablesOuterHierarchyTest::RunTest(const FString& Parameters)
{
	FLinkerTables Tables;

	auto AddExport = [&Tables](FName ObjectName, FPackageIndex OuterIndex) -> FPackageIndex
	{
		const int32 ExportIndex = Tables.ExportMap.Emplace();
		Tables.ExportMap[ExportIndex].ObjectName = ObjectName;
		Tables.ExportMap[ExportIndex].OuterIndex = OuterIndex;
		return FPackageIndex::FromExport(ExportIndex);
	};

	auto AddImport = [&Tables](FName ObjectName, FPackageIndex OuterIndex) -> FPackageIndex
	{
		const int32 ImportIndex = Tables.ImportMap.Emplace();
		Tables.ImportMap[ImportIndex].ObjectName = ObjectName;
		Tables.ImportMap[ImportIndex].OuterIndex = OuterIndex;
		return FPackageIndex::FromImport(ImportIndex);
	};

	// Exports:
	//   TopExport (Outer = Null)
	//     NestedExport (Outer = TopExport)
	const FPackageIndex TopExport = AddExport(TEXT("TopExport"), FPackageIndex());
	const FPackageIndex NestedExport = AddExport(TEXT("NestedExport"), TopExport);

	// Imports under exports:
	//   ImportDirectlyInTopExport (Outer = TopExport)
	//     ImportChildOfDirectImport (Outer = ImportDirectlyInTopExport)
	//   ImportInNestedExport (Outer = NestedExport)
	const FPackageIndex ImportDirectlyInTopExport = AddImport(TEXT("ImportDirectlyInTopExport"), TopExport);
	const FPackageIndex ImportChildOfDirectImport = AddImport(TEXT("ImportChildOfDirectImport"), ImportDirectlyInTopExport);
	const FPackageIndex ImportInNestedExport = AddImport(TEXT("ImportInNestedExport"), NestedExport);

	// Pure import hierarchy (no exports in outer chain):
	//   PackageImport (Outer = Null)
	//     TopLevelImport (Outer = PackageImport)
	//       NestedImport (Outer = TopLevelImport)
	const FPackageIndex PackageImport = AddImport(TEXT("/Game/OtherPackage"), FPackageIndex());
	const FPackageIndex TopLevelImport = AddImport(TEXT("TopLevelImport"), PackageImport);
	const FPackageIndex NestedImport = AddImport(TEXT("NestedImport"), TopLevelImport);

	// Exports under imports:
	//   OuterPackageImport (Outer = Null)
	//     DirectExportInImport (Outer = OuterPackageImport)
	//       GrandchildExportInImport (Outer = DirectExportInImport)
	const FPackageIndex OuterPackageImport = AddImport(TEXT("/Game/OuterPackage"), FPackageIndex());
	const FPackageIndex DirectExportInImport = AddExport(TEXT("DirectExportInImport"), OuterPackageImport);
	const FPackageIndex GrandchildExportInImport = AddExport(TEXT("GrandchildExportInImport"), DirectExportInImport);

	// ResourceGetOutermost
	TestEqual(TEXT("Outermost of TopExport is itself"), Tables.ResourceGetOutermost(TopExport), TopExport);
	TestEqual(TEXT("Outermost of NestedExport is TopExport"), Tables.ResourceGetOutermost(NestedExport), TopExport);
	TestEqual(TEXT("Outermost of ImportDirectlyInTopExport is TopExport"), Tables.ResourceGetOutermost(ImportDirectlyInTopExport), TopExport);
	TestEqual(TEXT("Outermost of NestedImport is PackageImport"), Tables.ResourceGetOutermost(NestedImport), PackageImport);

	// ResourceIsIn (direct parent, ancestor, self, and unrelated)
	TestTrue(TEXT("NestedExport is directly in TopExport"), Tables.ResourceIsIn(NestedExport, TopExport));
	TestTrue(TEXT("ImportDirectlyInTopExport is directly in TopExport"), Tables.ResourceIsIn(ImportDirectlyInTopExport, TopExport));
	TestTrue(TEXT("ImportChildOfDirectImport is transitively in TopExport"), Tables.ResourceIsIn(ImportChildOfDirectImport, TopExport));
	TestTrue(TEXT("ImportChildOfDirectImport is directly in ImportDirectlyInTopExport"), Tables.ResourceIsIn(ImportChildOfDirectImport, ImportDirectlyInTopExport));
	TestTrue(TEXT("DirectExportInImport is directly in OuterPackageImport"), Tables.ResourceIsIn(DirectExportInImport, OuterPackageImport));
	TestTrue(TEXT("GrandchildExportInImport is transitively in OuterPackageImport"), Tables.ResourceIsIn(GrandchildExportInImport, OuterPackageImport));
	TestTrue(TEXT("TopLevelImport is directly in PackageImport"), Tables.ResourceIsIn(TopLevelImport, PackageImport));
	TestTrue(TEXT("NestedImport is transitively in PackageImport"), Tables.ResourceIsIn(NestedImport, PackageImport));

	TestFalse(TEXT("TopExport is not in itself"), Tables.ResourceIsIn(TopExport, TopExport));
	TestFalse(TEXT("PackageImport is not in itself"), Tables.ResourceIsIn(PackageImport, PackageImport));
	TestFalse(TEXT("TopExport is not in NestedExport"), Tables.ResourceIsIn(TopExport, NestedExport));
	TestFalse(TEXT("TopLevelImport is not in TopExport"), Tables.ResourceIsIn(TopLevelImport, TopExport));
	TestFalse(TEXT("DirectExportInImport is not in PackageImport"), Tables.ResourceIsIn(DirectExportInImport, PackageImport));

	// ImportIsInAnyExport
	TestTrue(TEXT("Import directly outered to a top-level export is in an export"), Tables.ImportIsInAnyExport(ImportDirectlyInTopExport.ToImport()));
	TestTrue(TEXT("Import outered to an import under a top-level export is in an export"), Tables.ImportIsInAnyExport(ImportChildOfDirectImport.ToImport()));
	TestTrue(TEXT("Import outered to a nested export is in an export"), Tables.ImportIsInAnyExport(ImportInNestedExport.ToImport()));
	TestFalse(TEXT("Package import with null outer is not in any export"), Tables.ImportIsInAnyExport(PackageImport.ToImport()));
	TestFalse(TEXT("Top-level import under a package import is not in any export"), Tables.ImportIsInAnyExport(TopLevelImport.ToImport()));
	TestFalse(TEXT("Nested import under imports only is not in any export"), Tables.ImportIsInAnyExport(NestedImport.ToImport()));

	// AnyExportIsInImport
	TestTrue(TEXT("OuterPackageImport has a direct export child"), Tables.AnyExportIsInImport(OuterPackageImport.ToImport()));
	TestFalse(TEXT("PackageImport has no exports under it"), Tables.AnyExportIsInImport(PackageImport.ToImport()));
	TestFalse(TEXT("TopLevelImport has no exports under it"), Tables.AnyExportIsInImport(TopLevelImport.ToImport()));

	// Check direct-only case (no grandchild export masking it)
	FLinkerTables DirectExportOnlyTables;
	const int32 OnlyImportIdx = DirectExportOnlyTables.ImportMap.Emplace();
	const int32 OnlyExportIdx = DirectExportOnlyTables.ExportMap.Emplace();
	DirectExportOnlyTables.ExportMap[OnlyExportIdx].OuterIndex = FPackageIndex::FromImport(OnlyImportIdx);
	TestTrue(TEXT("AnyExportIsInImport detects an export directly outered to the import"), DirectExportOnlyTables.AnyExportIsInImport(OnlyImportIdx));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
