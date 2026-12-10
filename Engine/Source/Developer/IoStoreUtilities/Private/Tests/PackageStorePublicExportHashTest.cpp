// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PackageStoreOptimizer.h"

#if WITH_TESTS

#include "IO/IoBuffer.h"
#include "Misc/StringBuilder.h"
#include "Serialization/ArchiveProxy.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ZenPackageHeader.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/GarbageCollection.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/UObjectGlobals.h"

namespace UE::PackageStoreOptimizer::PublicExportHashTests
{

static const TCHAR* const MapPackage = TEXT("/Game/KeyTest/Map");
// MapPackage is a non-'/' prefix of MapBPackage, and a '/'-boundary prefix of SubMapPackage
static const TCHAR* const MapBPackage = TEXT("/Game/KeyTest/MapB");
static const TCHAR* const SubMapPackage = TEXT("/Game/KeyTest/Map/SubMap");
static const TCHAR* const CellPackage = TEXT("/Game/KeyTest/Map/_Generated_/Cell0");
static const TCHAR* const PlainPackage = TEXT("/Game/KeyTest/Plain");
static const TCHAR* const ImporterPackage = TEXT("/Game/KeyTest/Importer");

struct FTestImport
{
	const TCHAR* Name = nullptr;
	/** Null for a package */
	FPackageIndex Outer;
	/** Package that holds the object when it is not its outermost */
	const TCHAR* PackageName = nullptr;
};

struct FTestExport
{
	const TCHAR* Name = nullptr;
	/** Null for an object directly in the package */
	FPackageIndex Outer;
};

static FPackageIndex Import(int32 Index)
{
	return FPackageIndex::FromImport(Index);
}

static FPackageIndex Export(int32 Index)
{
	return FPackageIndex::FromExport(Index);
}

/** Writes names as an index in the name table and a number, as a linker does */
class FNameWriterProxyArchive : public FArchiveProxy
{
public:
	FNameWriterProxyArchive(FArchive& InAr, const TArray<FName>& InNames)
		: FArchiveProxy(InAr)
		, Names(InNames)
	{
	}

	virtual FArchive& operator<<(FName& Name) override
	{
		int32 NameIndex = Names.IndexOfByPredicate([&Name](const FName& Other) { return Other.GetDisplayIndex() == Name.GetDisplayIndex(); });
		check(NameIndex != INDEX_NONE);
		int32 Number = Name.GetNumber();
		InnerArchive << NameIndex << Number;
		return *this;
	}

private:
	const TArray<FName>& Names;
};

// A cooked package with a name table, an import table and an export table, each export having 4 bytes of data
static TArray<uint8> WriteTestCookedPackage(TConstArrayView<FTestImport> Imports, TConstArrayView<FTestExport> Exports, uint32& OutHeaderSize)
{
	constexpr int32 ExportDataSize = sizeof(uint32);

	TArray<FName> Names;
	const FName ClassPackage = Names.Add_GetRef(FName(TEXT("/Script/CoreUObject")));
	const FName ClassName = Names.Add_GetRef(FName(TEXT("Object")));
	// The package name of an import that has none
	Names.Add(FName());

	TArray<FObjectImport> ObjectImports;
	for (const FTestImport& TestImport : Imports)
	{
		FObjectImport& ObjectImport = ObjectImports.AddDefaulted_GetRef();
		ObjectImport.ClassPackage = ClassPackage;
		ObjectImport.ClassName = ClassName;
		ObjectImport.ObjectName = FName(TestImport.Name);
		ObjectImport.OuterIndex = TestImport.Outer;
		Names.AddUnique(ObjectImport.ObjectName);
		if (TestImport.PackageName != nullptr)
		{
			ObjectImport.PackageName = FName(TestImport.PackageName);
			Names.AddUnique(ObjectImport.PackageName);
		}
	}

	TArray<FObjectExport> ObjectExports;
	for (const FTestExport& TestExport : Exports)
	{
		FObjectExport& ObjectExport = ObjectExports.AddDefaulted_GetRef();
		ObjectExport.ObjectName = FName(TestExport.Name);
		ObjectExport.OuterIndex = TestExport.Outer;
		ObjectExport.ObjectFlags = RF_Public;
		ObjectExport.SerialSize = ExportDataSize;
		Names.AddUnique(ObjectExport.ObjectName);
	}

	FPackageFileSummary Summary;
	Summary.Tag = PACKAGE_FILE_TAG;
	Summary.SetToLatestFileVersions(true);
	Summary.NamesReferencedFromExportDataCount = 0;

	// Twice: the summary and the exports hold offsets known once the header is written
	TArray<uint8> Bytes;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		Bytes.Reset();
		FMemoryWriter Writer(Bytes);
		Writer << Summary;

		Summary.NameCount = Names.Num();
		Summary.NameOffset = int32(Writer.Tell());
		for (const FName& Name : Names)
		{
			FName::GetEntry(Name.GetDisplayIndex())->Write(Writer);
		}

		FNameWriterProxyArchive NameWriter(Writer, Names);
		Summary.ImportCount = ObjectImports.Num();
		Summary.ImportOffset = int32(Writer.Tell());
		for (FObjectImport& ObjectImport : ObjectImports)
		{
			NameWriter << ObjectImport;
		}

		Summary.ExportCount = ObjectExports.Num();
		Summary.ExportOffset = int32(Writer.Tell());
		for (FObjectExport& ObjectExport : ObjectExports)
		{
			NameWriter << ObjectExport;
		}

		Summary.TotalHeaderSize = int32(Writer.Tell());
		for (int32 ExportIndex = 0; ExportIndex < ObjectExports.Num(); ++ExportIndex)
		{
			ObjectExports[ExportIndex].SerialOffset = Summary.TotalHeaderSize + ExportIndex * ExportDataSize;
		}
		Summary.BulkDataStartOffset = Summary.TotalHeaderSize + ObjectExports.Num() * ExportDataSize;
	}

	Bytes.AddZeroed(ObjectExports.Num() * ExportDataSize);
	OutHeaderSize = uint32(Summary.TotalHeaderSize);
	return Bytes;
}

static FIoBuffer StageTestPackage(const TCHAR* PackageName, TConstArrayView<FTestImport> Imports, TConstArrayView<FTestExport> Exports)
{
	uint32 HeaderSize = 0;
	const TArray<uint8> CookedBytes = WriteTestCookedPackage(Imports, Exports, HeaderSize);

	FPackageStoreOptimizer Optimizer;
	FIoBuffer CookedHeader(FIoBuffer::Wrap, CookedBytes.GetData(), HeaderSize);
	FIoBuffer CookedExports(FIoBuffer::Wrap, CookedBytes.GetData() + HeaderSize, CookedBytes.Num() - HeaderSize);
	TUniquePtr<FPackageStorePackage> Package(Optimizer.CreatePackageFromCookedHeader(FName(PackageName), CookedHeader));
	return Optimizer.CreatePackageBuffer(Package.Get(), CookedExports);
}

/** The hash of a key, 0 when it is not a valid one */
static uint64 HashKey(const TCHAR* Key)
{
	uint64 Hash = 0;
	FPackageStoreOptimizer::TryGetPublicExportHash(Key, Hash);
	return Hash;
}

/** The public export hash an import resolves with, 0 when it is not an import from a package */
static uint64 GetImportHash(const FZenPackageHeader& Header, int32 ImportIndex)
{
	if (!Header.ImportMap.IsValidIndex(ImportIndex) || !Header.ImportMap[ImportIndex].IsPackageImport())
	{
		return 0;
	}
	const uint32 HashIndex = Header.ImportMap[ImportIndex].ToPackageImportRef().GetImportedPublicExportHashIndex();
	return Header.ImportedPublicExportHashes.IsValidIndex(int32(HashIndex)) ? Header.ImportedPublicExportHashes[int32(HashIndex)] : 0;
}

/** The public export hash of an export, 0 when there is no such export */
static uint64 GetExportHash(const FZenPackageHeader& Header, int32 ExportIndex)
{
	return Header.ExportMap.IsValidIndex(ExportIndex) ? Header.ExportMap[ExportIndex].PublicExportHash : 0;
}

} // namespace UE::PackageStoreOptimizer::PublicExportHashTests

// The keys below are part of the cooked data: changing one needs a CookIncrementalVersion bump

TEST_CASE_NAMED(FPublicExportHashExternalRootTest, "IoStoreUtilities::PackageStoreOptimizer::PublicExportHash::ExternalRoot", "[IoStoreUtilities][PublicExportHash]")
{
	using namespace UE::PackageStoreOptimizer::PublicExportHashTests;

	// Case 3: A cell package holding both an external Child (outer = ParentA in Map) AND a package-local Child at root
	const FTestImport CellImports[] = { { MapPackage }, { TEXT("Map"), Import(0) }, { TEXT("ParentA"), Import(1) } };
	const FTestExport CellExports[] = {
		{ TEXT("Child"), Import(2) },
		{ TEXT("Local") },
		{ TEXT("Child"), Export(1) },
		{ TEXT("Nested"), Export(0) },
		{ TEXT("Child") },
	};
	const FIoBuffer CellChunk = StageTestPackage(CellPackage, CellImports, CellExports);
	FString Error;
	const FZenPackageHeader Cell = FZenPackageHeader::MakeView(CellChunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());

	// An object saved in another package than its outer is keyed by "<outermost_package>:<outer_chain>/<name>"
	const uint64 ChildHash = HashKey(TEXT("/game/keytest/map:map/parenta/child"));
	const uint64 NestedHash = HashKey(TEXT("/game/keytest/map:map/parenta/child/nested"));
	const uint64 LocalHash = HashKey(TEXT("/local"));
	const uint64 LocalNestedChildHash = HashKey(TEXT("/local/child"));
	const uint64 LocalRootChildHash = HashKey(TEXT("/child"));
	REQUIRE(ChildHash != 0);
	CHECK(GetExportHash(Cell, 0) == ChildHash);
	CHECK(GetExportHash(Cell, 1) == LocalHash);
	CHECK(GetExportHash(Cell, 2) == LocalNestedChildHash);
	CHECK(GetExportHash(Cell, 3) == NestedHash);
	CHECK(GetExportHash(Cell, 4) == LocalRootChildHash);
	CHECK(ChildHash != LocalRootChildHash);

	// Importers compute the keys of the exporter
	const FTestImport Imports[] = {
		{ MapPackage }, { TEXT("Map"), Import(0) }, { TEXT("ParentA"), Import(1) },
		{ TEXT("Child"), Import(2), CellPackage }, { TEXT("Nested"), Import(3) },
		{ CellPackage }, { TEXT("Local"), Import(5) }, { TEXT("Child"), Import(6) }, { TEXT("Child"), Import(5) },
	};
	const FIoBuffer ImporterChunk = StageTestPackage(ImporterPackage, Imports, {});
	const FZenPackageHeader Importer = FZenPackageHeader::MakeView(ImporterChunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(GetImportHash(Importer, 3) == ChildHash);
	CHECK(GetImportHash(Importer, 4) == NestedHash);
	CHECK(GetImportHash(Importer, 6) == LocalHash);
	CHECK(GetImportHash(Importer, 7) == LocalNestedChildHash);
	CHECK(GetImportHash(Importer, 8) == LocalRootChildHash);

	// The map package imports Child under its own export
	const FTestImport MapImports[] = { { TEXT("Child"), Export(1), CellPackage }, { CellPackage } };
	const FTestExport MapExports[] = { { TEXT("Map") }, { TEXT("ParentA"), Export(0) } };
	const FIoBuffer MapChunk = StageTestPackage(MapPackage, MapImports, MapExports);
	const FZenPackageHeader Map = FZenPackageHeader::MakeView(MapChunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(GetImportHash(Map, 0) == ChildHash);
	CHECK(GetExportHash(Map, 1) == HashKey(TEXT("/map/parenta")));
}

TEST_CASE_NAMED(FPublicExportHashSameNameExternalRootsTest, "IoStoreUtilities::PackageStoreOptimizer::PublicExportHash::SameNameExternalRoots", "[IoStoreUtilities][PublicExportHash]")
{
	using namespace UE::PackageStoreOptimizer::PublicExportHashTests;

	// Cases 1 & 2: Two same-named external objects AND their same-named subobjects under different outers in one package
	for (const TCHAR* HolderPackage : { CellPackage, PlainPackage })
	{
		const FTestImport HolderImports[] = { { MapPackage }, { TEXT("Map"), Import(0) }, { TEXT("ParentA"), Import(1) }, { TEXT("ParentB"), Import(1) } };
		const FTestExport HolderExports[] = {
			{ TEXT("Child"), Import(2) },
			{ TEXT("Child"), Import(3) },
			{ TEXT("SubObj"), Export(0) },
			{ TEXT("SubObj"), Export(1) },
		};
		const FIoBuffer HolderChunk = StageTestPackage(HolderPackage, HolderImports, HolderExports);
		FString Error;
		const FZenPackageHeader Holder = FZenPackageHeader::MakeView(HolderChunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(GetExportHash(Holder, 0) == HashKey(TEXT("/game/keytest/map:map/parenta/child")));
		CHECK(GetExportHash(Holder, 1) == HashKey(TEXT("/game/keytest/map:map/parentb/child")));
		CHECK(GetExportHash(Holder, 2) == HashKey(TEXT("/game/keytest/map:map/parenta/child/subobj")));
		CHECK(GetExportHash(Holder, 3) == HashKey(TEXT("/game/keytest/map:map/parentb/child/subobj")));
		CHECK(GetExportHash(Holder, 0) != GetExportHash(Holder, 1));
		CHECK(GetExportHash(Holder, 2) != GetExportHash(Holder, 3));

		const FTestImport Imports[] = {
			{ MapPackage }, { TEXT("Map"), Import(0) }, { TEXT("ParentA"), Import(1) }, { TEXT("ParentB"), Import(1) },
			{ TEXT("Child"), Import(2), HolderPackage }, { TEXT("Child"), Import(3), HolderPackage },
			{ TEXT("SubObj"), Import(4) }, { TEXT("SubObj"), Import(5) },
			{ HolderPackage },
		};
		const FIoBuffer ImporterChunk = StageTestPackage(ImporterPackage, Imports, {});
		const FZenPackageHeader Importer = FZenPackageHeader::MakeView(ImporterChunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(GetImportHash(Importer, 4) == GetExportHash(Holder, 0));
		CHECK(GetImportHash(Importer, 5) == GetExportHash(Holder, 1));
		CHECK(GetImportHash(Importer, 6) == GetExportHash(Holder, 2));
		CHECK(GetImportHash(Importer, 7) == GetExportHash(Holder, 3));
	}
}

TEST_CASE_NAMED(FPackageStorePublicExportHashNamespaceDisjointnessTest, "IoStoreUtilities::PackageStoreOptimizer::PublicExportHash::NamespaceDisjointness", "[IoStoreUtilities][PublicExportHash]")
{
	using namespace UE::PackageStoreOptimizer::PublicExportHashTests;

	// External object under /Game/A:B must not collide with local object under Game -> A -> B
	const FTestImport HolderImports[] = { { TEXT("/Game/A") }, { TEXT("B"), Import(0) } };
	const FTestExport HolderExports[] = {
		{ TEXT("X"), Import(1) },
		{ TEXT("Game") },
		{ TEXT("A"), Export(1) },
		{ TEXT("B"), Export(2) },
		{ TEXT("X"), Export(3) },
	};
	const FIoBuffer HolderChunk = StageTestPackage(PlainPackage, HolderImports, HolderExports);
	FString Error;
	const FZenPackageHeader Holder = FZenPackageHeader::MakeView(HolderChunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(GetExportHash(Holder, 0) == HashKey(TEXT("/game/a:b/x")));
	CHECK(GetExportHash(Holder, 4) == HashKey(TEXT("/game/a/b/x")));
	CHECK(GetExportHash(Holder, 0) != GetExportHash(Holder, 4));
}

TEST_CASE_NAMED(FPublicExportHashOuterPackageTest, "IoStoreUtilities::PackageStoreOptimizer::PublicExportHash::OuterPackage", "[IoStoreUtilities][PublicExportHash]")
{
	using namespace UE::PackageStoreOptimizer::PublicExportHashTests;

	FString Error;

	// Case 4a (non-'/' prefix: MapB starts with Map) and Case 4b ('/'-boundary subfolder prefix: Map/SubMap starts with Map)
	const TCHAR* const OtherOuterPackages[] = { MapBPackage, SubMapPackage };
	const TCHAR* const OtherExpectedKeys[] = {
		TEXT("/game/keytest/mapb:map/child"),
		TEXT("/game/keytest/map/submap:map/child"),
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(OtherOuterPackages); ++Index)
	{
		const FTestImport ExporterImports[] = { { OtherOuterPackages[Index] }, { TEXT("Map"), Import(0) } };
		const FTestExport ExporterExports[] = { { TEXT("Child"), Import(1) } };
		const FIoBuffer Chunk = StageTestPackage(MapPackage, ExporterImports, ExporterExports);
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(GetExportHash(Header, 0) == HashKey(OtherExpectedKeys[Index]));

		// Importer must match exporter hash for both prefix cases
		const FTestImport ImporterImports[] = {
			{ OtherOuterPackages[Index] }, { TEXT("Map"), Import(0) },
			{ TEXT("Child"), Import(1), MapPackage },
			{ MapPackage },
		};
		const FIoBuffer ImporterChunk = StageTestPackage(ImporterPackage, ImporterImports, {});
		const FZenPackageHeader Importer = FZenPackageHeader::MakeView(ImporterChunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(GetImportHash(Importer, 2) == GetExportHash(Header, 0));
	}

	// Optional segment: export in MapPackage whose outer is an import of MapPackage itself stays package-relative
	{
		const FTestImport OptImports[] = { { MapPackage }, { TEXT("Map"), Import(0) } };
		const FTestExport OptExports[] = { { TEXT("Child"), Import(1) } };
		const FIoBuffer OptChunk = StageTestPackage(MapPackage, OptImports, OptExports);
		const FZenPackageHeader OptHeader = FZenPackageHeader::MakeView(OptChunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(GetExportHash(OptHeader, 0) == HashKey(TEXT("/map/child")));

		const FTestImport ImporterImports[] = { { MapPackage }, { TEXT("Map"), Import(0) }, { TEXT("Child"), Import(1) } };
		const FIoBuffer ImporterChunk = StageTestPackage(ImporterPackage, ImporterImports, {});
		const FZenPackageHeader Importer = FZenPackageHeader::MakeView(ImporterChunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(GetImportHash(Importer, 2) == GetExportHash(OptHeader, 0));
	}

	// Local export saved directly in the package of its outer
	const FTestExport LocalExports[] = { { TEXT("Map") }, { TEXT("Child"), Export(0) } };
	const FIoBuffer LocalChunk = StageTestPackage(MapPackage, {}, LocalExports);
	const FZenPackageHeader Local = FZenPackageHeader::MakeView(LocalChunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(GetExportHash(Local, 1) == HashKey(TEXT("/map/child")));
}

TEST_CASE_NAMED(FPublicExportHashLiveObjectParityTest, "IoStoreUtilities::PackageStoreOptimizer::PublicExportHash::LiveObjectParity", "[IoStoreUtilities][PublicExportHash]")
{
	using namespace UE::PackageStoreOptimizer::PublicExportHashTests;

	// Case 5: FPackageStoreOptimizer::AppendPathForPublicExportHash(UObject*) must match cooked export hash for external objects
	const TCHAR* const LiveMapPkgName = TEXT("/Temp/PEHOptLive_Map");
	const TCHAR* const LiveCellPkgName = TEXT("/Temp/PEHOptLive_Cell");

	UPackage* MapPkg = NewObject<UPackage>(nullptr, FName(LiveMapPkgName), RF_Transient);
	UPackage* CellPkg = NewObject<UPackage>(nullptr, FName(LiveCellPkgName), RF_Transient);
	UObject* MapObj = NewObject<UObjectRedirector>(MapPkg, FName(TEXT("Map")));
	UObject* ParentA = NewObject<UObjectRedirector>(MapObj, FName(TEXT("ParentA")));
	UObject* Child = NewObject<UObjectRedirector>(ParentA, FName(TEXT("Child")));
	Child->SetExternalPackage(CellPkg);
	UObject* Nested = NewObject<UObjectRedirector>(Child, FName(TEXT("Nested")));

	const FTestImport CellImports[] = { { LiveMapPkgName }, { TEXT("Map"), Import(0) }, { TEXT("ParentA"), Import(1) } };
	const FTestExport CellExports[] = { { TEXT("Child"), Import(2) }, { TEXT("Nested"), Export(0) } };
	const FIoBuffer CellChunk = StageTestPackage(LiveCellPkgName, CellImports, CellExports);
	FString Error;
	const FZenPackageHeader Cell = FZenPackageHeader::MakeView(CellChunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());

	auto LiveHashOf = [](UObject* Object) -> uint64
	{
		TStringBuilder<256> Key;
		FPackageStoreOptimizer::AppendPathForPublicExportHash(Object, Key);
		uint64 Hash = 0;
		CHECK(FPackageStoreOptimizer::TryGetPublicExportHash(Key, Hash));
		return Hash;
	};

	CHECK(LiveHashOf(Child) == GetExportHash(Cell, 0));
	CHECK(LiveHashOf(Nested) == GetExportHash(Cell, 1));

	for (UObject* Obj : { static_cast<UObject*>(Nested), Child, ParentA, MapObj, static_cast<UObject*>(CellPkg), static_cast<UObject*>(MapPkg) })
	{
		Obj->MarkAsGarbage();
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
}

#endif // WITH_TESTS
