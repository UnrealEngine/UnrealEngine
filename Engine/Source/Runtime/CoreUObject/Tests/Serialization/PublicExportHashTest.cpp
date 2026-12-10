// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Serialization/PublicExportHash.h"

#include "Hash/CityHash.h"
#include "Misc/PackagePath.h"
#include "Misc/StringBuilder.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/GarbageCollection.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::PublicExportHash::Tests
{

static FPackageIndex ImportIdx(int32 Index)
{
	return FPackageIndex::FromImport(Index);
}

static FPackageIndex ExportIdx(int32 Index)
{
	return FPackageIndex::FromExport(Index);
}

static FObjectImport MakeImport(const TCHAR* Name, FPackageIndex Outer = FPackageIndex(), const TCHAR* PackageName = nullptr)
{
	FObjectImport Import;
	Import.ObjectName = FName(Name);
	Import.OuterIndex = Outer;
	if (PackageName)
	{
		Import.SetPackageName(FName(PackageName));
	}
	return Import;
}

static FObjectExport MakeExport(const TCHAR* Name, FPackageIndex Outer = FPackageIndex())
{
	FObjectExport Export;
	Export.ObjectName = FName(Name);
	Export.OuterIndex = Outer;
	return Export;
}

static FString KeyOf(
	TConstArrayView<FObjectImport> Imports,
	TConstArrayView<FObjectExport> Exports,
	const TCHAR* PackageName,
	FPackageIndex Index)
{
	TStringBuilder<256> Key;
	AppendKey(Imports, Exports, FName(PackageName), Index, Key);
	return FString(Key);
}

static FString KeyOf(const UObject* Object)
{
	TStringBuilder<256> Key;
	AppendKey(Object, Key);
	return FString(Key);
}

/** Creates rooted test objects and collects them on scope exit. */
class FTestObjects
{
public:
	~FTestObjects()
	{
		for (UObject* Object : Objects)
		{
			Object->RemoveFromRoot();
			Object->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	UPackage* NewPackage(const TCHAR* Name)
	{
		UPackage* Package = NewObject<UPackage>(nullptr, FName(Name), RF_Transient);
		Package->AddToRoot();
		Objects.Add(Package);
		return Package;
	}

	UObject* NewObj(UObject* Outer, const TCHAR* Name)
	{
		UObject* Object = NewObject<UObjectRedirector>(Outer, FName(Name));
		Object->AddToRoot();
		Objects.Add(Object);
		return Object;
	}

private:
	TArray<UObject*> Objects;
};

TEST_CASE_NAMED(FPublicExportHashLocalAndPackageTest, "CoreUObject::PublicExportHash::LocalAndPackage", "[CoreUObject][Serialization][PublicExportHash]")
{
	const TCHAR* const PkgName = TEXT("/Temp/PEHTest_Local");
	const TCHAR* const OtherPkgName = TEXT("/Temp/PEHTest_LocalImporter");

	const FObjectExport Exports[] = {
		MakeExport(TEXT("Asset")),
		MakeExport(TEXT("SubObj"), ExportIdx(0)),
		MakeExport(TEXT("Leaf"), ExportIdx(1)),
	};
	const FObjectImport Imports[] = {
		MakeImport(PkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
		MakeImport(TEXT("SubObj"), ImportIdx(1)),
		MakeImport(TEXT("Leaf"), ImportIdx(2)),
	};

	// Packages and null inputs have no key
	CHECK(KeyOf(Imports, Exports, PkgName, FPackageIndex()).IsEmpty());
	CHECK(KeyOf(Imports, Exports, OtherPkgName, ImportIdx(0)).IsEmpty());
	CHECK(KeyOf(nullptr).IsEmpty());

	// Local exports and imports produce lower-cased package-relative keys
	CHECK(KeyOf({}, Exports, PkgName, ExportIdx(0)) == TEXT("/asset"));
	CHECK(KeyOf({}, Exports, PkgName, ExportIdx(2)) == TEXT("/asset/subobj/leaf"));
	CHECK(KeyOf(Imports, {}, OtherPkgName, ImportIdx(1)) == TEXT("/asset"));
	CHECK(KeyOf(Imports, {}, OtherPkgName, ImportIdx(3)) == TEXT("/asset/subobj/leaf"));

	// Live UObject parity
	FTestObjects TestObjects;
	UPackage* Pkg = TestObjects.NewPackage(PkgName);
	UObject* Asset = TestObjects.NewObj(Pkg, TEXT("Asset"));
	UObject* SubObj = TestObjects.NewObj(Asset, TEXT("SubObj"));
	UObject* Leaf = TestObjects.NewObj(SubObj, TEXT("Leaf"));

	CHECK(KeyOf(Pkg).IsEmpty());
	CHECK(KeyOf(Asset) == TEXT("/asset"));
	CHECK(KeyOf(Leaf) == TEXT("/asset/subobj/leaf"));

	// Preserves existing builder prefix without lower-casing it
	TStringBuilder<64> Prefixed;
	Prefixed << TEXT("PREFIX");
	AppendKey(Asset, Prefixed);
	CHECK(FStringView(Prefixed) == TEXTVIEW("PREFIX/asset"));
}

TEST_CASE_NAMED(FPublicExportHashExternalObjectsTest, "CoreUObject::PublicExportHash::ExternalObjects", "[CoreUObject][Serialization][PublicExportHash]")
{
	const TCHAR* const MapPkgName = TEXT("/Temp/PEHTest_Map");
	const TCHAR* const Cell1PkgName = TEXT("/Temp/PEHTest_Cell1");
	const TCHAR* const Cell2PkgName = TEXT("/Temp/PEHTest_Cell2");
	const TCHAR* const ImporterPkgName = TEXT("/Temp/PEHTest_Importer");

	// External object Child in Cell1 outered to Map:Map.ParentA, plus subobject Nested in Cell1
	const FObjectImport Cell1Imports[] = {
		MakeImport(MapPkgName),
		MakeImport(TEXT("Map"), ImportIdx(0)),
		MakeImport(TEXT("ParentA"), ImportIdx(1)),
		MakeImport(TEXT("ParentB"), ImportIdx(1)),
	};
	const FObjectExport Cell1Exports[] = {
		MakeExport(TEXT("Child"), ImportIdx(2)),
		MakeExport(TEXT("Nested"), ExportIdx(0)),
		MakeExport(TEXT("Child"), ImportIdx(3)),
		MakeExport(TEXT("DirectOnPkg"), ImportIdx(0)),
	};

	const FString ExpectedChildA = TEXT("/temp/pehtest_map:map/parenta/child");
	const FString ExpectedNestedA = TEXT("/temp/pehtest_map:map/parenta/child/nested");
	const FString ExpectedChildB = TEXT("/temp/pehtest_map:map/parentb/child");
	const FString ExpectedDirect = TEXT("/temp/pehtest_map:directonpkg");

	CHECK(KeyOf(Cell1Imports, Cell1Exports, Cell1PkgName, ExportIdx(0)) == ExpectedChildA);
	CHECK(KeyOf(Cell1Imports, Cell1Exports, Cell1PkgName, ExportIdx(1)) == ExpectedNestedA);
	CHECK(KeyOf(Cell1Imports, Cell1Exports, Cell1PkgName, ExportIdx(2)) == ExpectedChildB);
	CHECK(KeyOf(Cell1Imports, Cell1Exports, Cell1PkgName, ExportIdx(3)) == ExpectedDirect);
	CHECK(GetHash(ExpectedChildA) != GetHash(ExpectedChildB));

	// Third-party importer
	const FObjectImport ThirdPartyImports[] = {
		MakeImport(MapPkgName),
		MakeImport(TEXT("Map"), ImportIdx(0)),
		MakeImport(TEXT("ParentA"), ImportIdx(1)),
		MakeImport(TEXT("Child"), ImportIdx(2), Cell1PkgName),
		MakeImport(TEXT("Nested"), ImportIdx(3)),
		MakeImport(TEXT("DirectOnPkg"), ImportIdx(0), Cell1PkgName),
	};
	CHECK(KeyOf(ThirdPartyImports, {}, ImporterPkgName, ImportIdx(3)) == ExpectedChildA);
	CHECK(KeyOf(ThirdPartyImports, {}, ImporterPkgName, ImportIdx(4)) == ExpectedNestedA);
	CHECK(KeyOf(ThirdPartyImports, {}, ImporterPkgName, ImportIdx(5)) == ExpectedDirect);

	// Outer package (Map) importing Child whose OuterIndex is an Export
	const FObjectExport MapExports[] = {
		MakeExport(TEXT("Map")),
		MakeExport(TEXT("ParentA"), ExportIdx(0)),
	};
	const FObjectImport MapImports[] = {
		MakeImport(TEXT("Child"), ExportIdx(1), Cell1PkgName),
		MakeImport(TEXT("Nested"), ImportIdx(0)),
	};
	CHECK(KeyOf(MapImports, MapExports, MapPkgName, ImportIdx(0)) == ExpectedChildA);
	CHECK(KeyOf(MapImports, MapExports, MapPkgName, ImportIdx(1)) == ExpectedNestedA);

	// Nested external object B in Cell2, outer Child in Cell1, outer ParentA in Map
	const FObjectImport Cell2Imports[] = {
		MakeImport(MapPkgName),
		MakeImport(TEXT("Map"), ImportIdx(0)),
		MakeImport(TEXT("ParentA"), ImportIdx(1)),
		MakeImport(TEXT("Child"), ImportIdx(2), Cell1PkgName),
	};
	const FObjectExport Cell2Exports[] = {
		MakeExport(TEXT("DeepExt"), ImportIdx(3)),
	};
	const FString ExpectedDeepExt = TEXT("/temp/pehtest_map:map/parenta/child/deepext");
	CHECK(KeyOf(Cell2Imports, Cell2Exports, Cell2PkgName, ExportIdx(0)) == ExpectedDeepExt);

	// Cell1 importing DeepExt whose OuterIndex is Cell1's own export Child (which itself has OuterIndex = Import(ParentA))
	const FObjectImport Cell1ImportsDeep[] = {
		MakeImport(MapPkgName),
		MakeImport(TEXT("Map"), ImportIdx(0)),
		MakeImport(TEXT("ParentA"), ImportIdx(1)),
		MakeImport(TEXT("DeepExt"), ExportIdx(0), Cell2PkgName),
	};
	CHECK(KeyOf(Cell1ImportsDeep, Cell1Exports, Cell1PkgName, ImportIdx(3)) == ExpectedDeepExt);

	// Live UObject parity (including boomerang external object back in MapPkg)
	FTestObjects TestObjects;
	UPackage* MapPkg = TestObjects.NewPackage(MapPkgName);
	UPackage* Cell1Pkg = TestObjects.NewPackage(Cell1PkgName);
	UPackage* Cell2Pkg = TestObjects.NewPackage(Cell2PkgName);

	UObject* MapObj = TestObjects.NewObj(MapPkg, TEXT("Map"));
	UObject* ParentA = TestObjects.NewObj(MapObj, TEXT("ParentA"));
	UObject* Child = TestObjects.NewObj(ParentA, TEXT("Child"));
	Child->SetExternalPackage(Cell1Pkg);
	UObject* Nested = TestObjects.NewObj(Child, TEXT("Nested"));
	UObject* DirectOnPkg = TestObjects.NewObj(MapPkg, TEXT("DirectOnPkg"));
	DirectOnPkg->SetExternalPackage(Cell1Pkg);
	UObject* DeepExt = TestObjects.NewObj(Child, TEXT("DeepExt"));
	DeepExt->SetExternalPackage(Cell2Pkg);
	UObject* Boomerang = TestObjects.NewObj(Child, TEXT("Boomerang"));
	Boomerang->SetExternalPackage(MapPkg);

	CHECK(KeyOf(Child) == ExpectedChildA);
	CHECK(KeyOf(Nested) == ExpectedNestedA);
	CHECK(KeyOf(DirectOnPkg) == ExpectedDirect);
	CHECK(KeyOf(DeepExt) == ExpectedDeepExt);
	CHECK(KeyOf(Boomerang) == TEXT("/temp/pehtest_map:map/parenta/child/boomerang"));

	// Boomerang table parity (exported from MapPkg with Outer = Import(Child in Cell1))
	const FObjectImport MapBoomerangImports[] = {
		MakeImport(TEXT("Child"), ExportIdx(1), Cell1PkgName),
	};
	const FObjectExport MapBoomerangExports[] = {
		MakeExport(TEXT("Map")),
		MakeExport(TEXT("ParentA"), ExportIdx(0)),
		MakeExport(TEXT("Boomerang"), ImportIdx(0)),
	};
	CHECK(KeyOf(MapBoomerangImports, MapBoomerangExports, MapPkgName, ExportIdx(2)) == KeyOf(Boomerang));
}

TEST_CASE_NAMED(FPublicExportHashNamespaceDisjointnessTest, "CoreUObject::PublicExportHash::NamespaceDisjointness", "[CoreUObject][Serialization][PublicExportHash]")
{
	const TCHAR* const HolderPkgName = TEXT("/Temp/PEHTest_Holder");

	// External export with outer /Game/A:B vs local export with outer chain Game -> A -> B
	// vs external export with outer /Game/A/B (package itself)
	const FObjectImport Imports[] = {
		MakeImport(TEXT("/Game/A")),
		MakeImport(TEXT("B"), ImportIdx(0)),
		MakeImport(TEXT("/Game/A/B")),
	};
	const FObjectExport Exports[] = {
		MakeExport(TEXT("X"), ImportIdx(1)),           // external under /Game/A:B
		MakeExport(TEXT("Game")),                      // local
		MakeExport(TEXT("A"), ExportIdx(1)),           // local
		MakeExport(TEXT("B"), ExportIdx(2)),           // local
		MakeExport(TEXT("X"), ExportIdx(3)),           // local under Game/A/B
		MakeExport(TEXT("X"), ImportIdx(2)),           // external under package /Game/A/B
	};

	const FString ExternalKey1 = KeyOf(Imports, Exports, HolderPkgName, ExportIdx(0));
	const FString LocalKey = KeyOf(Imports, Exports, HolderPkgName, ExportIdx(4));
	const FString ExternalKey2 = KeyOf(Imports, Exports, HolderPkgName, ExportIdx(5));

	CHECK(ExternalKey1 == TEXT("/game/a:b/x"));
	CHECK(LocalKey == TEXT("/game/a/b/x"));
	CHECK(ExternalKey2 == TEXT("/game/a/b:x"));

	CHECK(ExternalKey1 != LocalKey);
	CHECK(ExternalKey1 != ExternalKey2);
	CHECK(LocalKey != ExternalKey2);

	const uint64 ExternalHash1 = GetHash(ExternalKey1);
	const uint64 LocalHash = GetHash(LocalKey);
	const uint64 ExternalHash2 = GetHash(ExternalKey2);
	CHECK(ExternalHash1 != LocalHash);
	CHECK(ExternalHash1 != ExternalHash2);
	CHECK(LocalHash != ExternalHash2);
}

TEST_CASE_NAMED(FPublicExportHashOptionalSegmentAndSamePackageTest, "CoreUObject::PublicExportHash::OptionalSegmentAndSamePackage", "[CoreUObject][Serialization][PublicExportHash]")
{
	const TCHAR* const PkgName = TEXT("/Temp/PEHTest_OptPkg");
	const TCHAR* const PrefixPkgName = TEXT("/Temp/PEHTest_OptPkgB");
	const TCHAR* const CellPkgName = TEXT("/Temp/PEHTest_OptCell");
	const TCHAR* const ImporterPkgName = TEXT("/Temp/PEHTest_OptImporter");

	// Optional segment of PkgName: Asset is an import of PkgName itself, OptChild is an export with Outer = Import(Asset)
	const FObjectImport OptImports[] = {
		MakeImport(PkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
	};
	const FObjectExport OptExports[] = {
		MakeExport(TEXT("OptChild"), ImportIdx(1)),
		MakeExport(TEXT("OptLeaf"), ExportIdx(0)),
	};

	// Importer referencing OptChild (normal import, !HasPackageName())
	const FObjectImport ImporterImports[] = {
		MakeImport(PkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
		MakeImport(TEXT("OptChild"), ImportIdx(1)),
		MakeImport(TEXT("OptLeaf"), ImportIdx(2)),
	};

	// Importer where OptChild had redundant SetExternalPackage(PkgName), so Import.HasPackageName() == PkgName
	const FObjectImport RedundantExtImports[] = {
		MakeImport(PkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
		MakeImport(TEXT("OptChild"), ImportIdx(1), PkgName),
		MakeImport(TEXT("OptLeaf"), ImportIdx(2)),
	};

	CHECK(KeyOf(OptImports, OptExports, PkgName, ExportIdx(0)) == TEXT("/asset/optchild"));
	CHECK(KeyOf(OptImports, OptExports, PkgName, ExportIdx(1)) == TEXT("/asset/optchild/optleaf"));
	CHECK(KeyOf(ImporterImports, {}, ImporterPkgName, ImportIdx(2)) == TEXT("/asset/optchild"));
	CHECK(KeyOf(ImporterImports, {}, ImporterPkgName, ImportIdx(3)) == TEXT("/asset/optchild/optleaf"));
	CHECK(KeyOf(RedundantExtImports, {}, ImporterPkgName, ImportIdx(2)) == TEXT("/asset/optchild"));
	CHECK(KeyOf(RedundantExtImports, {}, ImporterPkgName, ImportIdx(3)) == TEXT("/asset/optchild/optleaf"));

	// Live UObject parity (both with and without redundant SetExternalPackage(Pkg))
	FTestObjects TestObjects;
	UPackage* Pkg = TestObjects.NewPackage(PkgName);
	UObject* Asset = TestObjects.NewObj(Pkg, TEXT("Asset"));
	UObject* OptChild = TestObjects.NewObj(Asset, TEXT("OptChild"));
	CHECK(KeyOf(OptChild) == TEXT("/asset/optchild"));
	OptChild->SetExternalPackage(Pkg);
	CHECK(KeyOf(OptChild) == TEXT("/asset/optchild"));

	// Prefix-colliding outer package (/Temp/PEHTest_OptPkgB starts with /Temp/PEHTest_OptPkg) must NOT be treated as same package
	const FObjectImport PrefixImports[] = {
		MakeImport(PrefixPkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
	};
	const FObjectExport PrefixExports[] = {
		MakeExport(TEXT("Child"), ImportIdx(1)),
	};
	CHECK(KeyOf(PrefixImports, PrefixExports, PkgName, ExportIdx(0)) == TEXT("/temp/pehtest_optpkgb:asset/child"));

	// Optional-segment subobject of an external object (stored in CellPkgName.o.uasset, outer ExtObj is Import with PackageName=CellPkgName)
	const FObjectImport ExtOptImports[] = {
		MakeImport(PkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
		MakeImport(TEXT("ExtObj"), ImportIdx(1), CellPkgName),
	};
	const FObjectExport ExtOptExports[] = {
		MakeExport(TEXT("OptSub"), ImportIdx(2)),
	};
	const FObjectImport ExtOptImporterImports[] = {
		MakeImport(PkgName),
		MakeImport(TEXT("Asset"), ImportIdx(0)),
		MakeImport(TEXT("ExtObj"), ImportIdx(1), CellPkgName),
		MakeImport(TEXT("OptSub"), ImportIdx(2)),
	};
	const FString ExpectedExtOpt = TEXT("/temp/pehtest_optpkg:asset/extobj/optsub");
	CHECK(KeyOf(ExtOptImports, ExtOptExports, CellPkgName, ExportIdx(0)) == ExpectedExtOpt);
	CHECK(KeyOf(ExtOptImporterImports, {}, ImporterPkgName, ImportIdx(3)) == ExpectedExtOpt);
}

TEST_CASE_NAMED(FPublicExportHashInstancedPackageAndHashTest, "CoreUObject::PublicExportHash::InstancedPackageAndGetHash", "[CoreUObject][Serialization][PublicExportHash]")
{
	// Instanced outer package: LoadedPath overrides in-memory UPackage name
	FTestObjects TestObjects;
	UPackage* InstancedMapPkg = TestObjects.NewPackage(TEXT("/Temp/PEHTest_Map_Instanced_1"));
	InstancedMapPkg->SetLoadedPath(FPackagePath::FromPackageNameChecked(TEXT("/Temp/PEHTest_Map")));
	UPackage* CellPkg = TestObjects.NewPackage(TEXT("/Temp/PEHTest_InstancedCell"));

	UObject* MapObj = TestObjects.NewObj(InstancedMapPkg, TEXT("Map"));
	UObject* Child = TestObjects.NewObj(MapObj, TEXT("Child"));
	Child->SetExternalPackage(CellPkg);

	CHECK(KeyOf(Child) == TEXT("/temp/pehtest_map:map/child"));

	// GetHash leaves out a leading '/' (matching historical CityHash64 behavior for local keys)
	const TCHAR* const LocalKey = TEXT("/map/actor");
	const TCHAR* const LocalKeyNoSlash = TEXT("map/actor");
	CHECK(GetHash(LocalKey) == CityHash64(reinterpret_cast<const char*>(LocalKeyNoSlash), FCString::Strlen(LocalKeyNoSlash) * sizeof(TCHAR)));

	// GetHash preserves the first character when a key does not start with '/' (short/in-memory package names)
	CHECK(GetHash(TEXT("foo:child")) != GetHash(TEXT("boo:child")));
	const TCHAR* const SingleCharKey = TEXT("a");
	CHECK(GetHash(SingleCharKey) == CityHash64(reinterpret_cast<const char*>(SingleCharKey), sizeof(TCHAR)));
}

} // namespace UE::PublicExportHash::Tests

#endif // WITH_TESTS
