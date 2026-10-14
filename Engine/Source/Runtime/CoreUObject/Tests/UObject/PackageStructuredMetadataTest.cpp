// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackageStructuredMetadataTest.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PackageStructuredMetadataTest)

#if WITH_TESTS

#include "HAL/IConsoleManager.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/EngineVersion.h"
#include "Misc/ScopeExit.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StructUtils/InstancedStruct.h"
#include "Tests/EnsureScope.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/AutomationObjectVersion.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"
#include "UObject/PackageStructuredMetadataFormat.h"

bool FPackageStructuredMetadataTestVersionedStruct::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FAutomationObjectVersion::GUID);
	Ar << Value;
	return true;
}

#if WITH_EDITORONLY_DATA
void UPackageStructuredMetadataTestObject::GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context)
{
	Super::GetPackageStructuredMetadata(Context);
	const UPackageStructuredMetadataTestObject* Object = CastChecked<UPackageStructuredMetadataTestObject>(Context.GetObject());
	if (!Object->bAddNothing)
	{
		Context.Add(Object->A);
		Context.Add(Object->B);
		Context.Add(Object->C);
	}
}
#endif

namespace UE::PackageStructuredMetadata::Tests
{

static FPackageFileSummary MakeCurrentSummary()
{
	FPackageFileSummary Summary;
	Summary.Tag = PACKAGE_FILE_TAG;
	Summary.SetFileVersions(GPackageFileUEVersion.FileVersionUE4, GPackageFileUEVersion.FileVersionUE5, GPackageFileLicenseeUEVersion);
	Summary.SavedByEngineVersion = FEngineVersion::Current();
	Summary.CompatibleWithEngineVersion = FEngineVersion::Current();
	return Summary;
}

/**
 * Import and export tables built from live objects, for writing and reading a section outside SavePackage (tests, tools).
 * Objects inside the export package become exports, everything else imports; outers are added on demand.
 */
class FStandaloneTables : public FLinkerTables
{
public:
	explicit FStandaloneTables(const UPackage* InExportPackage);

	/** Index of Object, adding it and its outers to the tables on first use. Null for null and for the export package itself. */
	FPackageIndex MapObject(const UObject* Object);

	/** Index of Path in SoftObjectPaths, adding it on first use. */
	int32 MapSoftObjectPath(const FSoftObjectPath& Path);

	/** The soft object path table MapSoftObjectPath builds, standing in for the package's. */
	TArray<FSoftObjectPath> SoftObjectPaths;

	/** Index of Name in Names, adding it on first use. The instance number is not part of the name map. */
	int32 MapName(FName Name);

	/** The name map MapName builds, standing in for the package's. */
	TArray<FName> Names;

	FName GetPackageName() const;

private:
	const UPackage* ExportPackage = nullptr;
	TMap<const UObject*, FPackageIndex> Indices;
};

FStandaloneTables::FStandaloneTables(const UPackage* InExportPackage)
	: ExportPackage(InExportPackage)
{
}

FPackageIndex FStandaloneTables::MapObject(const UObject* Object)
{
	if (!Object || Object == ExportPackage)
	{
		return FPackageIndex();
	}
	if (const FPackageIndex* Found = Indices.Find(Object))
	{
		return *Found;
	}

	// Outers first so their indices exist; an import chain ends at its package import, an export chain at the top-level export
	const FPackageIndex OuterIndex = MapObject(Object->GetOuter());

	FPackageIndex Result;
	if (Object->GetPackage() == ExportPackage && !Object->IsA<UPackage>())
	{
		FObjectExport& Export = ExportMap.AddDefaulted_GetRef();
		Export.ObjectName = Object->GetFName();
		Export.OuterIndex = OuterIndex;
		Result = FPackageIndex::FromExport(ExportMap.Num() - 1);
	}
	else
	{
		FObjectImport& Import = ImportMap.AddDefaulted_GetRef();
		Import.ObjectName = Object->GetFName();
		Import.OuterIndex = OuterIndex;
		Import.ClassName = Object->GetClass()->GetFName();
		Import.ClassPackage = Object->GetClass()->GetOutermost()->GetFName();
		Result = FPackageIndex::FromImport(ImportMap.Num() - 1);
	}
	Indices.Add(Object, Result);
	return Result;
}

int32 FStandaloneTables::MapSoftObjectPath(const FSoftObjectPath& Path)
{
	return SoftObjectPaths.AddUnique(Path);
}

int32 FStandaloneTables::MapName(FName Name)
{
	return Names.AddUnique(FName::CreateFromDisplayId(Name.GetDisplayIndex(), 0));
}

FName FStandaloneTables::GetPackageName() const
{
	return ExportPackage ? ExportPackage->GetFName() : NAME_None;
}

/** Reads the index at a known offset with the versions and tables of a package, as ReadIndex does once the offset table has located it. */
static bool ReadIndexForTest(FArchive& Ar, int64 SectionOffset, const FPackageFileSummary& Summary, const FStandaloneTables& Tables, FIndex& OutIndex)
{
	OutIndex = FIndex();
	OutIndex.Summary = &Summary;
	OutIndex.SetTables(Tables);
	OutIndex.SoftObjectPaths = Tables.SoftObjectPaths;
	OutIndex.Names = Tables.Names;
	OutIndex.PackageName = Tables.GetPackageName();
	return ReadIndexAt(Ar, SectionOffset, OutIndex);
}

/** Whether Text appears in Bytes as a narrow string, the way FString writes an ANSI string. */
static bool BytesContain(TConstArrayView<uint8> Bytes, const ANSICHAR* Text)
{
	const int32 Length = FCStringAnsi::Strlen(Text);
	for (int32 Start = 0; Start + Length <= Bytes.Num(); ++Start)
	{
		if (FMemory::Memcmp(Bytes.GetData() + Start, Text, Length) == 0)
		{
			return true;
		}
	}
	return false;
}

TEST_CASE_NAMED(FPackageStructuredMetadataRoundTripTest, "CoreUObject::PackageStructuredMetadata::RoundTrip", "[Core][UObject][EngineFilter]")
{
	FPackageStructuredMetadataTestStructA A;
	A.Int = 42;
	A.Str = TEXT("Hello");
	A.Name = TEXT("World");
	A.Path = FSoftObjectPath(TEXT("/Engine/Test/PackageStructuredMetadata.PackageStructuredMetadata"));
	A.Floats = { 1.0f, 2.5f, -3.0f };

	FPackageStructuredMetadataTestStructB B;
	B.Transform = FTransform(FRotator(10.0, 20.0, 30.0), FVector(1.0, 2.0, 3.0), FVector(2.0));

	FPackageStructuredMetadataTestStructC C;
	C.Versioned.Value = 7;

	// The package being "saved": its objects become exports, everything else imports, like SavePackage's tables
	UPackage* Package = CreatePackage(TEXT("/Temp/PackageStructuredMetadataTest/RoundTrip"));
	Package->SetFlags(RF_Transient);
	UObject* ObjA = NewObject<UPackageStructuredMetadataTestObject>(Package, TEXT("ObjA"));
	UObject* ObjB = NewObject<UPackageStructuredMetadataTestObject>(Package, TEXT("ObjB"));
	UObject* ObjBSub = NewObject<UPackageStructuredMetadataTestObject>(ObjB, TEXT("Sub"));
	UObject* ObjC = NewObject<UPackageStructuredMetadataTestObject>(Package, TEXT("ObjC"));
	FStandaloneTables Tables(Package);
	const auto MapObject = [&Tables](const UObject* Object) { return Tables.MapObject(Object); };
	const auto MapSoftObjectPath = [&Tables](const FSoftObjectPath& Path) { return Tables.MapSoftObjectPath(Path); };
	const auto MapName = [&Tables](FName Name) { return Tables.MapName(Name); };

	// A summary standing in for the one a reader parses from the package file
	FPackageFileSummary Summary = MakeCurrentSummary();

	// Write a dummy preamble so the section does not start at offset 0, then the section
	TArray<uint8> Bytes;
	int64 SectionOffset = 0;
	{
		FMemoryWriter Ar(Bytes, /*bIsPersistent*/ true);
		uint32 Preamble[4] = { 1, 2, 3, 4 };
		Ar.Serialize(Preamble, sizeof(Preamble));

		FBuilder Builder;
		CHECK(Builder.IsEmpty());
		Builder.Add(ObjA, FConstStructView::Make(A));
		Builder.Add(ObjBSub, FConstStructView::Make(A));
		Builder.Add(ObjBSub, FConstStructView::Make(B));
		Builder.Add(ObjC, FConstStructView::Make(C));
		CHECK(Builder.Num() == 4);
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 4);
		CHECK(Builder.GetPayloadBytes() > 0);
		CHECK(Builder.GetCustomVersions().GetVersion(FAutomationObjectVersion::GUID) != nullptr);

		// SavePackage records the payload custom versions in the summary through its harvester; mimic that here
		Summary.SetCustomVersionContainer(Builder.GetCustomVersions());

		SectionOffset = Builder.WriteTo(Ar);
		CHECK(SectionOffset == (int64)sizeof(Preamble));
		CHECK(Ar.Tell() == Bytes.Num());
	}

	SECTION("Index and payloads read back")
	{
		FMemoryReader Ar(Bytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 4);
		CHECK(Index.Summary == &Summary);
		CHECK(SectionOffset + Index.TotalSize == Bytes.Num());
		CHECK(Index.BlobStart > SectionOffset);

		// Entries point into the tables: exports for the objects, imports for the native structs
		CHECK(Index.Entries[0].ObjectIndex == Tables.MapObject(ObjA));
		CHECK(Index.Entries[1].ObjectIndex == Tables.MapObject(ObjBSub));
		CHECK(Index.Entries[0].StructIndex.IsImport());
		CHECK(Index.GetObjectPathWithoutPackageName(Index.Entries[0]) == TEXT("ObjA"));
		CHECK(Index.GetObjectPathWithoutPackageName(Index.Entries[1]) == TEXT("ObjB:Sub"));
		CHECK(Index.GetObjectPathName(Index.Entries[1].ObjectIndex) == ObjBSub->GetPathName());
		CHECK(Index.GetStructPath(Index.Entries[0]) == FPackageStructuredMetadataTestStructA::StaticStruct()->GetStructPathName().ToString());

		const FEntry* EntryA = Index.Find(TEXT("ObjA"), FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(EntryA != nullptr);
		CHECK(EntryA == Index.Find(Tables.MapObject(ObjA), Tables.MapObject(FPackageStructuredMetadataTestStructA::StaticStruct())));
		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Ar, Index, *EntryA, ReadA));
		CHECK(ReadA == A);

		const FEntry* EntrySubA = Index.Find(TEXT("ObjB:Sub"), FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(EntrySubA != nullptr);
		CHECK(EntrySubA != EntryA);

		const FEntry* EntrySubB = Index.Find(TEXT("ObjB:Sub"), FPackageStructuredMetadataTestStructB::StaticStruct());
		REQUIRE(EntrySubB != nullptr);
		FInstancedStruct ReadB;
		REQUIRE(ReadPayload(Ar, Index, *EntrySubB, ReadB));
		REQUIRE(ReadB.GetScriptStruct() == FPackageStructuredMetadataTestStructB::StaticStruct());
		CHECK(ReadB.Get<FPackageStructuredMetadataTestStructB>().Transform.Equals(B.Transform));

		const FEntry* EntryC = Index.Find(TEXT("ObjC"), FPackageStructuredMetadataTestStructC::StaticStruct());
		REQUIRE(EntryC != nullptr);
		FPackageStructuredMetadataTestStructC ReadC;
		REQUIRE(ReadPayload(Ar, Index, *EntryC, ReadC));
		CHECK(ReadC.Versioned.Value == 7);

		CHECK(Index.Find(TEXT("ObjA"), FPackageStructuredMetadataTestStructB::StaticStruct()) == nullptr);
		CHECK(Index.Find(TEXT("Missing"), FPackageStructuredMetadataTestStructA::StaticStruct()) == nullptr);
	}

	SECTION("Unknown struct is skipped and other entries still read")
	{
		FMemoryReader Ar(Bytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 4);

		// Point the first entry's struct at an import the tables do not have
		Index.Entries[0].StructIndex = FPackageIndex::FromImport(9999);
		FInstancedStruct Unknown;
		CHECK_FALSE(ReadPayload(Ar, Index, Index.Entries[0], Unknown));

		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Ar, Index, Index.Entries[1], ReadA));
		CHECK(ReadA == A);
	}

	SECTION("Without tables the index still parses but nothing resolves")
	{
		FMemoryReader Ar(Bytes, /*bIsPersistent*/ true);
		FIndex Index;
		Index.Summary = &Summary;
		REQUIRE(ReadIndexAt(Ar, SectionOffset, Index));
		REQUIRE(Index.Entries.Num() == 4);
		CHECK(Index.GetObjectPathWithoutPackageName(Index.Entries[0]).IsEmpty());
		CHECK(Index.Find(TEXT("ObjA"), FPackageStructuredMetadataTestStructA::StaticStruct()) == nullptr);
		FPackageStructuredMetadataTestStructA ReadA;
		CHECK_FALSE(ReadPayload(Ar, Index, Index.Entries[0], ReadA));
	}

	SECTION("No section reads as success with no entries")
	{
		// An offset table without the section row is how a package saved without structured metadata looks to ReadIndex
		FPackageOffsetTable NoSectionTable;
		FMemoryReader Ar(Bytes, /*bIsPersistent*/ true);
		FIndex Index;
		CHECK(ReadIndex(Ar, Summary, NoSectionTable, Index));
		CHECK(Index.Entries.IsEmpty());
		CHECK(Index.Summary == &Summary);
	}

	SECTION("Corrupt sections are rejected")
	{
		FIndex Index;

		// Index header layout: TotalSize (int64), Version (int32), Count (int32), then the entries
		const int64 VersionPos = SectionOffset + sizeof(int64);
		const int64 CountPos = VersionPos + sizeof(int32);
		const int64 FirstEntryPos = CountPos + sizeof(int32);

		// Offset past the end of the archive
		{
			FMemoryReader Ar(Bytes, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, Bytes.Num() + 16, Summary, Tables, Index));
		}

		// TotalSize claims more bytes than the archive holds
		{
			TArray<uint8> Truncated = Bytes;
			Truncated.SetNum(Truncated.Num() - 1);
			FMemoryReader Ar(Truncated, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}

		// TotalSize smaller than the index header itself, with no entries
		{
			TArray<uint8> TinyTotal = Bytes;
			const int64 TinyTotalSize = 5;
			const int32 NoEntries = 0;
			FMemory::Memcpy(TinyTotal.GetData() + SectionOffset, &TinyTotalSize, sizeof(int64));
			FMemory::Memcpy(TinyTotal.GetData() + CountPos, &NoEntries, sizeof(int32));
			FMemoryReader Ar(TinyTotal, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}

		// A layout version this reader does not know
		{
			TArray<uint8> NewerVersion = Bytes;
			const int32 UnknownVersion = IndexVersion + 1;
			FMemory::Memcpy(NewerVersion.GetData() + VersionPos, &UnknownVersion, sizeof(int32));
			FMemoryReader Ar(NewerVersion, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}

		// Absurd entry count
		{
			TArray<uint8> BadCount = Bytes;
			int32 HugeCount = MAX_int32;
			FMemory::Memcpy(BadCount.GetData() + CountPos, &HugeCount, sizeof(int32));
			FMemoryReader Ar(BadCount, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}

		// An entry whose object is not an export
		{
			TArray<uint8> BadObject = Bytes;
			int32 ImportIndex = FPackageIndex::FromImport(0).ForDebugging();
			FMemory::Memcpy(BadObject.GetData() + FirstEntryPos, &ImportIndex, sizeof(int32));
			FMemoryReader Ar(BadObject, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}

		// TotalSize so large that SectionOffset + TotalSize would overflow
		{
			TArray<uint8> HugeTotal = Bytes;
			const int64 HugeTotalSize = MAX_int64 - 1;
			FMemory::Memcpy(HugeTotal.GetData() + SectionOffset, &HugeTotalSize, sizeof(int64));
			FMemoryReader Ar(HugeTotal, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}

		// A payload offset so large that PayloadOffset + PayloadSize would overflow and pass a naive bounds check
		{
			TArray<uint8> HugeOffset = Bytes;
			const int64 HugePayloadOffset = MAX_int64 - 1;
			const int64 FirstPayloadOffsetPos = FirstEntryPos + sizeof(int32) + sizeof(int32);
			FMemory::Memcpy(HugeOffset.GetData() + FirstPayloadOffsetPos, &HugePayloadOffset, sizeof(int64));
			FMemoryReader Ar(HugeOffset, /*bIsPersistent*/ true);
			CHECK_FALSE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		}
	}

	SECTION("Object references go through the tables and are reported when unresolved")
	{
		// Reference an object outside the package (an import) and one inside it (an export)
		UObject* Referenced = NewObject<UPackageStructuredMetadataTestObject>(GetTransientPackage(), TEXT("PackageStructuredMetadataReferencedObject"));
		const FString ReferencedPath = Referenced->GetPathName();

		FPackageStructuredMetadataTestStructA WithImportRef = A;
		WithImportRef.ObjectRef = Referenced;
		FPackageStructuredMetadataTestStructA WithExportRef = A;
		WithExportRef.ObjectRef = ObjBSub;

		TArray<uint8> RefBytes;
		FMemoryWriter Ar(RefBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		Builder.Add(ObjA, FConstStructView::Make(WithImportRef));
		Builder.Add(ObjC, FConstStructView::Make(WithExportRef));
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 2);
		const int64 Offset = Builder.WriteTo(Ar);

		// The referenced objects are now in the tables
		CHECK(Tables.MapObject(Referenced).IsImport());
		CHECK(Tables.MapObject(ObjBSub).IsExport());

		FPackageFileSummary RefSummary = MakeCurrentSummary();
		FMemoryReader Reader(RefBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, RefSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 2);

		// In memory: both resolve, nothing reported
		{
			TArray<FString> Unresolved;
			FReadPayloadOptions Options;
			Options.OutUnresolvedObjectPaths = &Unresolved;
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, Options));
			CHECK(Read.ObjectRef == Referenced);
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[1], Read, Options));
			CHECK(Read.ObjectRef == ObjBSub);
			CHECK(Unresolved.IsEmpty());
		}

		// Gone from that path: null, and the path the tables describe is reported
		Referenced->Rename(TEXT("PackageStructuredMetadataReferencedObjectRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		{
			TArray<FString> Unresolved;
			FReadPayloadOptions Options;
			Options.OutUnresolvedObjectPaths = &Unresolved;
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, Options));
			CHECK(Read.ObjectRef == nullptr);
			REQUIRE(Unresolved.Num() == 1);
			CHECK(Unresolved[0] == ReferencedPath);
		}

		// Without the option nothing is reported and the reference is still null
		{
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read));
			CHECK(Read.ObjectRef == nullptr);
		}
	}

	SECTION("Weak references go through the soft object path table and add no import")
	{
		// Outside the transient package, whose objects are saved as null weak references
		UPackage* WeakTargetPackage = CreatePackage(TEXT("/Temp/PackageStructuredMetadataTest/WeakTarget"));
		WeakTargetPackage->SetFlags(RF_Transient);
		UObject* WeaklyReferenced = NewObject<UPackageStructuredMetadataTestObject>(WeakTargetPackage, TEXT("PackageStructuredMetadataWeaklyReferencedObject"));
		const FString WeaklyReferencedPath = WeaklyReferenced->GetPathName();
		FPackageStructuredMetadataTestStructA WithWeakRef = A;
		WithWeakRef.WeakRef = WeaklyReferenced;

		TArray<uint8> WeakBytes;
		FMemoryWriter Ar(WeakBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		Builder.Add(ObjA, FConstStructView::Make(WithWeakRef));
		const int32 ImportsBefore = Tables.ImportMap.Num();
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		CHECK(Tables.ImportMap.Num() == ImportsBefore);
		CHECK(Tables.SoftObjectPaths.Contains(FSoftObjectPath(WeaklyReferenced)));
		const int64 Offset = Builder.WriteTo(Ar);

		FPackageFileSummary WeakSummary = MakeCurrentSummary();
		FMemoryReader Reader(WeakBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, WeakSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 1);

		// In memory: resolves
		{
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read));
			CHECK(Read.WeakRef.Get() == WeaklyReferenced);
		}

		// Gone from that path: null, and the stored path is reported
		WeaklyReferenced->Rename(TEXT("PackageStructuredMetadataWeaklyReferencedObjectRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		{
			TArray<FString> Unresolved;
			FReadPayloadOptions Options;
			Options.OutUnresolvedObjectPaths = &Unresolved;
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, Options));
			CHECK(!Read.WeakRef.IsValid());
			REQUIRE(Unresolved.Num() == 1);
			CHECK(Unresolved[0] == WeaklyReferencedPath);
		}
	}

	SECTION("A weak reference to an object in the transient package is saved as null")
	{
		UObject* TransientObject = NewObject<UPackageStructuredMetadataTestObject>(GetTransientPackage(), TEXT("PackageStructuredMetadataTransientWeakTarget"));
		FPackageStructuredMetadataTestStructA WithWeakRef = A;
		WithWeakRef.WeakRef = TransientObject;

		TArray<uint8> WeakBytes;
		FMemoryWriter Ar(WeakBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		Builder.Add(ObjA, FConstStructView::Make(WithWeakRef));
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		CHECK(!Tables.SoftObjectPaths.Contains(FSoftObjectPath(TransientObject)));
		const int64 Offset = Builder.WriteTo(Ar);

		FPackageFileSummary WeakSummary = MakeCurrentSummary();
		FMemoryReader Reader(WeakBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, WeakSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 1);
		TArray<FString> Unresolved;
		FReadPayloadOptions Options;
		Options.OutUnresolvedObjectPaths = &Unresolved;
		FPackageStructuredMetadataTestStructA Read;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, Options));
		CHECK(!Read.WeakRef.IsValid());
		CHECK(Unresolved.IsEmpty());
	}

	SECTION("Soft, weak and container references round-trip, with soft paths only in the soft object path table")
	{
		const FSoftObjectPath SoftPath(TEXT("/Game/PackageStructuredMetadataTest/SoftTarget.SoftTarget"));
		const FSoftObjectPath SoftPtrPath(TEXT("/Game/PackageStructuredMetadataTest/SoftPtrTarget.SoftPtrTarget"));
		const FSoftObjectPath ArrayPath(TEXT("/Game/PackageStructuredMetadataTest/ArrayTarget.ArrayTarget"));
		FPackageStructuredMetadataTestReferences Refs;
		Refs.SoftPath = SoftPath;
		Refs.SoftPtr = TSoftObjectPtr<UObject>(SoftPtrPath);
		Refs.SoftClass = UPackageStructuredMetadataTestObject::StaticClass();
		Refs.SoftPaths = { ArrayPath, SoftPath };
		Refs.WeakRef = ObjBSub;
		Refs.HardRefs = { ObjA, ObjBSub };
		Refs.Names = { FName(TEXT("PackageStructuredMetadataNameValue")), FName(TEXT("PackageStructuredMetadataNumbered"), 7) };
		Refs.AssetPath = FTopLevelAssetPath(TEXT("/Game/PackageStructuredMetadataTest/AssetPathTarget"), TEXT("AssetPathTarget"));

		TArray<uint8> RefBytes;
		FMemoryWriter Ar(RefBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		REQUIRE(Builder.Add(ObjA, FConstStructView::Make(Refs)));
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		const int64 Offset = Builder.WriteTo(Ar);

		// Every soft and weak reference is in the soft object path table, the hard ones in the import/export tables
		CHECK(Tables.SoftObjectPaths.Contains(SoftPath));
		CHECK(Tables.SoftObjectPaths.Contains(SoftPtrPath));
		CHECK(Tables.SoftObjectPaths.Contains(FSoftObjectPath(UPackageStructuredMetadataTestObject::StaticClass())));
		CHECK(Tables.SoftObjectPaths.Contains(ArrayPath));
		CHECK(Tables.SoftObjectPaths.Contains(FSoftObjectPath(ObjBSub)));
		CHECK(Tables.MapObject(ObjA).IsExport());
		CHECK(Tables.MapObject(ObjBSub).IsExport());

		// Names, including property tag names, are in the name map; the instance number is not part of it
		CHECK(Tables.Names.Contains(FName(TEXT("PackageStructuredMetadataNameValue"))));
		CHECK(Tables.Names.Contains(FName(TEXT("PackageStructuredMetadataNumbered"))));
		CHECK(Tables.Names.Contains(FName(TEXT("AssetPathTarget"))));
		CHECK(Tables.Names.Contains(FName(TEXT("HardRefs"))));

		// The payload holds table indices, not paths or names, so a tool patching the package's tables patches these too
		CHECK_FALSE(BytesContain(RefBytes, "SoftTarget"));
		CHECK_FALSE(BytesContain(RefBytes, "SoftPtrTarget"));
		CHECK_FALSE(BytesContain(RefBytes, "ArrayTarget"));
		CHECK_FALSE(BytesContain(RefBytes, "PackageStructuredMetadataNameValue"));
		CHECK_FALSE(BytesContain(RefBytes, "AssetPathTarget"));
		CHECK_FALSE(BytesContain(RefBytes, "HardRefs"));

		FPackageFileSummary RefSummary = MakeCurrentSummary();
		FMemoryReader Reader(RefBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, RefSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 1);
		{
			FPackageStructuredMetadataTestReferences Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read));
			CHECK(Read.SoftPath == SoftPath);
			CHECK(Read.SoftPtr.ToSoftObjectPath() == SoftPtrPath);
			CHECK(Read.SoftClass.ToSoftObjectPath() == FSoftObjectPath(UPackageStructuredMetadataTestObject::StaticClass()));
			CHECK(Read.SoftPaths == Refs.SoftPaths);
			CHECK(Read.WeakRef.Get() == ObjBSub);
			CHECK(Read.HardRefs == Refs.HardRefs);
			CHECK(Read.Names == Refs.Names);
			CHECK(Read.Names[1].GetNumber() == Refs.Names[1].GetNumber());
			CHECK(Read.AssetPath == Refs.AssetPath);
		}

		// A name outside the name map makes the payload corrupt; the reader's warning about it is expected here
		{
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);
			FIndex WithoutNames = Index;
			WithoutNames.Names = TConstArrayView<FName>();
			FPackageStructuredMetadataTestReferences Read;
			CHECK_FALSE(ReadPayload(Reader, WithoutNames, WithoutNames.Entries[0], Read));
		}

		// Without the soft object path table, soft references read as null and are reported
		Index.SoftObjectPaths = TConstArrayView<FSoftObjectPath>();
		{
			TArray<FString> Unresolved;
			FReadPayloadOptions Options;
			Options.OutUnresolvedObjectPaths = &Unresolved;
			FPackageStructuredMetadataTestReferences Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, Options));
			CHECK(Read.SoftPath.IsNull());
			CHECK(Read.SoftPaths.Num() == 2);
			CHECK(Read.SoftPaths[0].IsNull());
			CHECK(!Read.WeakRef.IsValid());
			CHECK(!Unresolved.IsEmpty());
		}
	}

	SECTION("A payload with a reference, name or custom version the package does not have is dropped with an ensure")
	{
		// The warning that comes with each ensure is expected here
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);

		// The tables map the package itself to null, as SavePackage's do
		FPackageStructuredMetadataTestStructA WithPackageRef = A;
		WithPackageRef.ObjectRef = Package;
		{
			FEnsureScope EnsureScope;
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(WithPackageRef));
			Builder.Add(ObjC, FConstStructView::Make(A));
			CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		}

		const auto MapNameExceptWorld = [&Tables](FName Name) { return Name == FName(TEXT("World")) ? INDEX_NONE : Tables.MapName(Name); };
		{
			FEnsureScope EnsureScope;
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(A));
			Builder.Add(ObjC, FConstStructView::Make(C));
			CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapNameExceptWorld) == 1);
		}

		const auto MapSoftObjectPathExceptA = [&Tables, &A](const FSoftObjectPath& Path) { return Path == A.Path ? INDEX_NONE : Tables.MapSoftObjectPath(Path); };
		{
			FEnsureScope EnsureScope;
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(A));
			Builder.Add(ObjC, FConstStructView::Make(C));
			CHECK(Builder.Build(MapObject, MapSoftObjectPathExceptA, MapName) == 1);
		}

		// C's member registers FAutomationObjectVersion, which A does not use
		FCustomVersionContainer VersionsOfA;
		{
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(A));
			REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
			VersionsOfA = Builder.GetCustomVersions();
		}
		REQUIRE(VersionsOfA.GetVersion(FAutomationObjectVersion::GUID) == nullptr);
		{
			FEnsureScope EnsureScope;
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(A));
			Builder.Add(ObjC, FConstStructView::Make(C));
			CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapName, &VersionsOfA) == 1);
			CHECK(Builder.GetCustomVersions().GetVersion(FAutomationObjectVersion::GUID) == nullptr);
		}
	}

	SECTION("Empty builder writes nothing")
	{
		TArray<uint8> Empty;
		FMemoryWriter Ar(Empty, /*bIsPersistent*/ true);
		int32 Preamble = 1;
		Ar << Preamble;

		FBuilder Builder;
		CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 0);
		CHECK(Builder.WriteTo(Ar) == 0);
		CHECK(Empty.Num() == (int32)sizeof(int32));
	}

	SECTION("Entries whose object is not an export are dropped")
	{
		// Objects outside the package map to imports, a null object to nothing: neither can own an entry
		FBuilder Builder;
		Builder.Add(ObjA, FConstStructView::Make(A));
		Builder.Add(GetTransientPackage(), FConstStructView::Make(B));
		Builder.Add(nullptr, FConstStructView::Make(B));
		Builder.Add(ObjA, FConstStructView::Make(B));
		CHECK(Builder.Num() == 4);
		CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 2);
		CHECK(Builder.NumBuilt() == 2);

		TArray<uint8> Filtered;
		FMemoryWriter Ar(Filtered, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		const int64 Offset = Builder.WriteTo(Ar);
		REQUIRE(Offset == (int64)sizeof(int32));

		FPackageFileSummary FilteredSummary = MakeCurrentSummary();
		FMemoryReader Reader(Filtered, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, FilteredSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 2);
		CHECK(Index.GetObjectPathWithoutPackageName(Index.Entries[0]) == TEXT("ObjA"));
		CHECK(Index.GetObjectPathWithoutPackageName(Index.Entries[1]) == TEXT("ObjA"));

		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], ReadA));
		CHECK(ReadA == A);
		FInstancedStruct ReadB;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[1], ReadB));
		CHECK(ReadB.GetScriptStruct() == FPackageStructuredMetadataTestStructB::StaticStruct());
	}

	SECTION("Add rejects a struct type added twice for the same object, and unsupported structs")
	{
		// One entry per object and struct type keeps lookups unambiguous; payload structs must be native without a native Serialize
		FPackageStructuredMetadataTestStructA SecondA = A;
		SecondA.Int = A.Int + 1;
		FPackageStructuredMetadataTestVersionedStruct NativeSerializer;
		FEnsureScope EnsureScope;
		FBuilder Builder;
		CHECK(Builder.Add(ObjA, FConstStructView::Make(A)));
		CHECK_FALSE(Builder.Add(ObjA, FConstStructView::Make(SecondA)));
		CHECK(Builder.Add(ObjBSub, FConstStructView::Make(SecondA)));
		CHECK_FALSE(Builder.Add(ObjC, FConstStructView::Make(NativeSerializer)));
		CHECK(Builder.Num() == 2);
		CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 2);

		TArray<uint8> Deduplicated;
		FMemoryWriter Ar(Deduplicated, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		const int64 Offset = Builder.WriteTo(Ar);
		REQUIRE(Offset == (int64)sizeof(int32));

		FPackageFileSummary DeduplicatedSummary = MakeCurrentSummary();
		FMemoryReader Reader(Deduplicated, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, DeduplicatedSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 2);

		const FEntry* EntryA = Index.Find(TEXT("ObjA"), FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(EntryA != nullptr);
		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Reader, Index, *EntryA, ReadA));
		CHECK(ReadA == A);
		CHECK(Index.Find(TEXT("ObjB:Sub"), FPackageStructuredMetadataTestStructA::StaticStruct()) != nullptr);
	}

#if WITH_OFFSET_TABLE
	SECTION("Section is located through the package offset table")
	{
		// SavePackage records the section as a span of the offset table. Mimic its layout: a table reserved after a preamble,
		// spans opened while writing, then the table rewritten in place once the spans are known.
		IConsoleVariable* TableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
		REQUIRE(TableCVar != nullptr);
		const bool bTableWasEnabled = TableCVar->GetBool();
		TableCVar->Set(true, ECVF_SetByCode);
		ON_SCOPE_EXIT { TableCVar->Set(bTableWasEnabled, ECVF_SetByCode); };

		TArray<uint8> TableBytes;
		FMemoryWriter Ar(TableBytes, /*bIsPersistent*/ true);
		uint32 Preamble = 0xdeadbeef;
		Ar << Preamble;

		FPackageOffsetTableBuilder Builder;
		const uint32 PrimarySize = Builder.WritePrimary(Ar);
		REQUIRE(PrimarySize > 0);
		const int64 TableOffset = Ar.Tell() - PrimarySize;

		int64 SpanOffset = 0;
		{
			FPackageOffsetTableBuilder::FSpanScope Span = Builder.Open(SpotName, Ar);
			FBuilder SpanBuilder;
			SpanBuilder.Add(ObjA, FConstStructView::Make(A));
			REQUIRE(SpanBuilder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
			SpanOffset = SpanBuilder.WriteTo(Ar);
		}
		const int64 EndOfFile = Ar.Tell();
		Ar.Seek(TableOffset);
		REQUIRE(Builder.WritePrimary(Ar) == PrimarySize);
		Ar.Seek(EndOfFile);

		FPackageFileSummary TableSummary = MakeCurrentSummary();
		TableSummary.OffsetTableOffset = (uint32)TableOffset;

		FMemoryReader Reader(TableBytes, /*bIsPersistent*/ true);
		FPackageOffsetTable Table;
		REQUIRE(TableSummary.ReadOffsetTable(Reader, Table));
		const FPackageOffsetTable::FSpan Span = Table.Find(SpotName);
		REQUIRE(bool(Span));
		CHECK(Span.Offset == SpanOffset);

		FIndex Index;
		REQUIRE(ReadIndex(Reader, TableSummary, Table, Index));
		Index.SetTables(Tables);
		Index.SoftObjectPaths = Tables.SoftObjectPaths;
		Index.Names = Tables.Names;
		Index.PackageName = Tables.GetPackageName();
		REQUIRE(Index.Entries.Num() == 1);
		CHECK(Index.TotalSize == Span.Size);
		CHECK(Index.Summary == &TableSummary);
		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], ReadA));
		CHECK(ReadA == A);

		// The consumer API reads the same section by path
		FPackageSource Source;
		Source.Archive = &Reader;
		Source.Summary = &TableSummary;
		Source.OffsetTable = &Table;
		Source.ImportMap = Tables.ImportMap;
		Source.ExportMap = Tables.ExportMap;
		Source.SoftObjectPaths = Tables.SoftObjectPaths;
		Source.Names = Tables.Names;
		Source.PackageName = Tables.GetPackageName();
		FReader Section;
		REQUIRE(Section.Open(Source));
		REQUIRE(Section.GetEntries().Num() == 1);
		CHECK(Section.GetEntries()[0].ObjectPath == TEXT("ObjA"));
		CHECK(Section.GetEntries()[0].StructPath == FPackageStructuredMetadataTestStructA::StaticStruct()->GetStructPathName().ToString());
		FPackageStructuredMetadataTestStructA ReaderA;
		REQUIRE(Section.Read(TEXT("ObjA"), ReaderA));
		CHECK(ReaderA == A);
		CHECK_FALSE(Section.Read(TEXT("ObjB:Sub"), ReaderA));
		CHECK(Section.GetEntries()[0].Struct == FPackageStructuredMetadataTestStructA::StaticStruct());
		FInstancedStruct NoStruct;
		CHECK_FALSE(Section.Read(TEXT("ObjA"), nullptr, NoStruct));

		// A row whose size disagrees with the index is rejected. The section's row is the table's only row, right after the
		// 16-byte header; its SizeLow is the last 4 bytes of the row.
		{
			TArray<uint8> BadRowBytes = TableBytes;
			const int64 SizeLowPos = TableOffset + 16 + 12;
			uint32 SizeLow = 0;
			FMemory::Memcpy(&SizeLow, BadRowBytes.GetData() + SizeLowPos, sizeof(SizeLow));
			++SizeLow;
			FMemory::Memcpy(BadRowBytes.GetData() + SizeLowPos, &SizeLow, sizeof(SizeLow));

			FMemoryReader BadRowReader(BadRowBytes, /*bIsPersistent*/ true);
			FPackageOffsetTable BadRowTable;
			REQUIRE(TableSummary.ReadOffsetTable(BadRowReader, BadRowTable));
			REQUIRE(BadRowTable.Find(SpotName).Size == Span.Size + 1);
			FIndex BadRowIndex;
			CHECK_FALSE(ReadIndex(BadRowReader, TableSummary, BadRowTable, BadRowIndex));

			FPackageSource BadRowSource = Source;
			BadRowSource.Archive = &BadRowReader;
			BadRowSource.OffsetTable = &BadRowTable;
			FReader BadRowSection;
			CHECK_FALSE(BadRowSection.Open(BadRowSource));
			CHECK(BadRowSection.GetEntries().IsEmpty());
		}
	}
#endif // WITH_OFFSET_TABLE
}

} // namespace UE::PackageStructuredMetadata::Tests

#endif // WITH_TESTS
