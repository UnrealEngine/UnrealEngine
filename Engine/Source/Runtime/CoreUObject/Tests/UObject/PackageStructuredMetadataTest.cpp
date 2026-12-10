// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectRedirector.h"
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

/** Tables built from live objects, like SavePackage's: objects in the export package become exports, others imports. */
class FStandaloneTables : public FLinkerTables
{
public:
	explicit FStandaloneTables(const UPackage* InExportPackage);

	/** Adds Object and its outers on first use; null for null and the export package. */
	FPackageIndex MapObject(const UObject* Object);

	/** Adds Path on first use. */
	int32 MapSoftObjectPath(const FSoftObjectPath& Path);

	TArray<FSoftObjectPath> SoftObjectPaths;

	/** Adds Name, without its number, on first use. */
	int32 MapName(FName Name);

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

	// Outers first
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

/** ReadIndexAt with a package's summary and tables, as ReadIndex sets them. */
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

/** The entry Object added for Struct, by path. */
static const FEntry* FindEntry(const FIndex& Index, const UObject* Object, const UScriptStruct* Struct)
{
	const FString ObjectPath = Object->GetPathName();
	const FString StructPath = Struct->GetStructPathName().ToString();
	return Index.Entries.FindByPredicate([&Index, &ObjectPath, &StructPath](const FEntry& Entry)
	{
		return Index.GetObjectPathName(Entry.ObjectIndex) == ObjectPath && Index.GetStructPath(Entry) == StructPath;
	});
}

/** Whether Bytes contains Text as an ANSI string. */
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

	// The package being "saved"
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

	FPackageFileSummary Summary = MakeCurrentSummary();

	// A preamble, so the section does not start at 0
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

		// As SavePackage's harvest does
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

		// Exports for the objects, imports for the structs
		CHECK(Index.Entries[0].ObjectIndex == Tables.MapObject(ObjA));
		CHECK(Index.Entries[1].ObjectIndex == Tables.MapObject(ObjBSub));
		CHECK(Index.Entries[0].StructIndex.IsImport());
		CHECK(Index.GetObjectPathName(Index.Entries[0].ObjectIndex) == ObjA->GetPathName());
		CHECK(Index.GetObjectPathName(Index.Entries[1].ObjectIndex) == ObjBSub->GetPathName());
		CHECK(Index.GetStructPath(Index.Entries[0]) == FPackageStructuredMetadataTestStructA::StaticStruct()->GetStructPathName().ToString());

		const FEntry* EntryA = FindEntry(Index, ObjA, FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(EntryA != nullptr);
		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Ar, Index, *EntryA, ReadA));
		CHECK(ReadA == A);

		const FEntry* EntrySubA = FindEntry(Index, ObjBSub, FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(EntrySubA != nullptr);
		CHECK(EntrySubA != EntryA);

		const FEntry* EntrySubB = FindEntry(Index, ObjBSub, FPackageStructuredMetadataTestStructB::StaticStruct());
		REQUIRE(EntrySubB != nullptr);
		FInstancedStruct ReadB;
		REQUIRE(ReadPayload(Ar, Index, *EntrySubB, ReadB));
		REQUIRE(ReadB.GetScriptStruct() == FPackageStructuredMetadataTestStructB::StaticStruct());
		CHECK(ReadB.Get<FPackageStructuredMetadataTestStructB>().Transform.Equals(B.Transform));

		const FEntry* EntryC = FindEntry(Index, ObjC, FPackageStructuredMetadataTestStructC::StaticStruct());
		REQUIRE(EntryC != nullptr);
		FPackageStructuredMetadataTestStructC ReadC;
		REQUIRE(ReadPayload(Ar, Index, *EntryC, ReadC));
		CHECK(ReadC.Versioned.Value == 7);

		CHECK(FindEntry(Index, ObjA, FPackageStructuredMetadataTestStructB::StaticStruct()) == nullptr);
		CHECK(FindEntry(Index, ObjC, FPackageStructuredMetadataTestStructA::StaticStruct()) == nullptr);
	}

	SECTION("Unknown struct is skipped and other entries still read")
	{
		FMemoryReader Ar(Bytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Ar, SectionOffset, Summary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 4);

		// A struct import the tables do not have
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
		CHECK(Index.GetObjectPathName(Index.Entries[0].ObjectIndex).IsEmpty());
		FPackageStructuredMetadataTestStructA ReadA;
		CHECK_FALSE(ReadPayload(Ar, Index, Index.Entries[0], ReadA));
	}

	SECTION("No section reads as success with no entries")
	{
		// A package saved without structured metadata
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

		// Header: TotalSize (int64), Version (int32), Count (int32)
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

		// PayloadOffset + PayloadSize would overflow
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
		// An import and an export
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

		CHECK(Tables.MapObject(Referenced).IsImport());
		CHECK(Tables.MapObject(ObjBSub).IsExport());

		FPackageFileSummary RefSummary = MakeCurrentSummary();
		FMemoryReader Reader(RefBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, RefSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 2);

		// In memory: both resolve, nothing reported
		{
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			CHECK(Read.ObjectRef == Referenced);
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[1], Read, &Unresolved));
			CHECK(Read.ObjectRef == ObjBSub);
			CHECK(Unresolved.IsEmpty());
		}

		// Gone from that path: null and reported
		Referenced->Rename(TEXT("PackageStructuredMetadataReferencedObjectRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		{
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			CHECK(Read.ObjectRef == nullptr);
			REQUIRE(Unresolved.Num() == 1);
			CHECK(Unresolved[0].ToString() == ReferencedPath);
		}

		// Still null without an output
		{
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read));
			CHECK(Read.ObjectRef == nullptr);
		}
	}

	SECTION("Weak references go through the soft object path table and add no import")
	{
		// Not in the transient package, whose objects save as null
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

		// Gone from that path: null and reported
		WeaklyReferenced->Rename(TEXT("PackageStructuredMetadataWeaklyReferencedObjectRenamed"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		{
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestStructA Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			CHECK(!Read.WeakRef.IsValid());
			REQUIRE(Unresolved.Num() == 1);
			CHECK(Unresolved[0].ToString() == WeaklyReferencedPath);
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
		TArray<FSoftObjectPath> Unresolved;
		FPackageStructuredMetadataTestStructA Read;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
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

		// Soft and weak references in the soft object path table, hard ones in the import and export tables
		CHECK(Tables.SoftObjectPaths.Contains(SoftPath));
		CHECK(Tables.SoftObjectPaths.Contains(SoftPtrPath));
		CHECK(Tables.SoftObjectPaths.Contains(FSoftObjectPath(UPackageStructuredMetadataTestObject::StaticClass())));
		CHECK(Tables.SoftObjectPaths.Contains(ArrayPath));
		CHECK(Tables.SoftObjectPaths.Contains(FSoftObjectPath(ObjBSub)));
		CHECK(Tables.MapObject(ObjA).IsExport());
		CHECK(Tables.MapObject(ObjBSub).IsExport());

		// Names, including property tags, in the name map without their number
		CHECK(Tables.Names.Contains(FName(TEXT("PackageStructuredMetadataNameValue"))));
		CHECK(Tables.Names.Contains(FName(TEXT("PackageStructuredMetadataNumbered"))));
		CHECK(Tables.Names.Contains(FName(TEXT("AssetPathTarget"))));
		CHECK(Tables.Names.Contains(FName(TEXT("HardRefs"))));

		// The payload holds indices, not strings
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

		// A name outside the name map: corrupt (the warning is expected)
		{
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);
			FIndex WithoutNames = Index;
			WithoutNames.Names = TConstArrayView<FName>();
			FPackageStructuredMetadataTestReferences Read;
			CHECK_FALSE(ReadPayload(Reader, WithoutNames, WithoutNames.Entries[0], Read));
		}

		// A soft path index outside the table: corrupt (the warning is expected)
		{
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);
			FIndex TruncatedSoftPaths = Index;
			TruncatedSoftPaths.SoftObjectPaths = TruncatedSoftPaths.SoftObjectPaths.Left(1);
			FPackageStructuredMetadataTestReferences Read;
			CHECK_FALSE(ReadPayload(Reader, TruncatedSoftPaths, TruncatedSoftPaths.Entries[0], Read));
		}

		// An empty soft path table with the other tables: corrupt too (the warning is expected)
		{
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);
			FIndex WithoutSoftPaths = Index;
			WithoutSoftPaths.SoftObjectPaths = TConstArrayView<FSoftObjectPath>();
			FPackageStructuredMetadataTestReferences Read;
			CHECK_FALSE(ReadPayload(Reader, WithoutSoftPaths, WithoutSoftPaths.Entries[0], Read));
		}
	}

	SECTION("Object references follow redirectors and report an object of a class the property does not accept")
	{
		UPackage* RedirectorPackage = CreatePackage(TEXT("/Temp/PackageStructuredMetadataTest/Redirector"));
		RedirectorPackage->SetFlags(RF_Transient);
		UObjectRedirector* Redirector = NewObject<UObjectRedirector>(RedirectorPackage, TEXT("Redirector"));
		Redirector->DestinationObject = ObjC;
		FPackageStructuredMetadataTestReferences Refs;
		Refs.HardRefs = { Redirector };
		Refs.TypedRef = CastChecked<UPackageStructuredMetadataTestObject>(ObjA);

		TArray<uint8> RefBytes;
		FMemoryWriter Ar(RefBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		REQUIRE(Builder.Add(ObjA, FConstStructView::Make(Refs)));
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		const int64 Offset = Builder.WriteTo(Ar);

		FPackageFileSummary RefSummary = MakeCurrentSummary();
		FMemoryReader Reader(RefBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, RefSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 1);
		{
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestReferences Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			REQUIRE(Read.HardRefs.Num() == 1);
			CHECK(Read.HardRefs[0] == ObjC);
			CHECK(Read.TypedRef == ObjA);
			CHECK(Unresolved.IsEmpty());
		}

		// A chain of redirectors resolves however long it is
		{
			UObject* ChainEnd = ObjC;
			for (int32 Link = 0; Link < 12; ++Link)
			{
				UObjectRedirector* ChainLink = NewObject<UObjectRedirector>(RedirectorPackage, MakeUniqueObjectName(RedirectorPackage, UObjectRedirector::StaticClass(), TEXT("ChainLink")));
				ChainLink->DestinationObject = ChainEnd;
				ChainEnd = ChainLink;
			}
			Redirector->DestinationObject = ChainEnd;
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestReferences Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			REQUIRE(Read.HardRefs.Num() == 1);
			CHECK(Read.HardRefs[0] == ObjC);
			CHECK(Unresolved.IsEmpty());
		}

		// A cycle: null and reported
		Redirector->DestinationObject = Redirector;
		{
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestReferences Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			REQUIRE(Read.HardRefs.Num() == 1);
			CHECK(Read.HardRefs[0] == nullptr);
			REQUIRE(Unresolved.Num() == 1);
			CHECK(Unresolved[0] == FSoftObjectPath(Redirector));
		}
		Redirector->DestinationObject = ObjC;

		// Another class at the typed reference's path: null and reported. ObjA is restored for the sections that follow
		const FSoftObjectPath ObjAPath(ObjA);
		ObjA->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		UObject* OtherClassObject = NewObject<UScriptStruct>(Package, TEXT("ObjA"));
		ON_SCOPE_EXIT
		{
			OtherClassObject->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
			ObjA->Rename(TEXT("ObjA"), Package, REN_DontCreateRedirectors | REN_NonTransactional);
		};
		{
			TArray<FSoftObjectPath> Unresolved;
			FPackageStructuredMetadataTestReferences Read;
			REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read, &Unresolved));
			CHECK(Read.TypedRef == nullptr);
			REQUIRE(Unresolved.Num() == 1);
			CHECK(Unresolved[0] == ObjAPath);
		}
	}

	SECTION("Soft references read back redirected, as export soft paths are")
	{
		FPackageStructuredMetadataTestStructA WithPath = A;
		TArray<uint8> PathBytes;
		FMemoryWriter Ar(PathBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		REQUIRE(Builder.Add(ObjA, FConstStructView::Make(WithPath)));
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		const int64 Offset = Builder.WriteTo(Ar);

		// The package moved after the save
		const FCoreRedirect Redirect(ECoreRedirectFlags::Type_Package, A.Path.GetLongPackageName(), TEXT("/Engine/Test/PackageStructuredMetadataMoved"));
		REQUIRE(FCoreRedirects::AddRedirectList(MakeArrayView(&Redirect, 1), TEXT("PackageStructuredMetadataTest")));
		ON_SCOPE_EXIT { FCoreRedirects::RemoveRedirectList(MakeArrayView(&Redirect, 1), TEXT("PackageStructuredMetadataTest")); };

		FPackageFileSummary PathSummary = MakeCurrentSummary();
		FMemoryReader Reader(PathBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, PathSummary, Tables, Index));
		FPackageStructuredMetadataTestStructA Read;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], Read));
		CHECK(Read.Path == FSoftObjectPath(TEXT("/Engine/Test/PackageStructuredMetadataMoved.PackageStructuredMetadata")));
	}

	SECTION("Paths follow outer chains that cross between the export and import tables")
	{
		// An external object: an export outered to another package's object, like an external actor to its level
		UPackage* MapPackage = CreatePackage(TEXT("/Temp/PackageStructuredMetadataTest/Map"));
		MapPackage->SetFlags(RF_Transient);
		UObject* World = NewObject<UPackageStructuredMetadataTestObject>(MapPackage, TEXT("Map"));
		UObject* PersistentLevel = NewObject<UPackageStructuredMetadataTestObject>(World, TEXT("PersistentLevel"));
		UObject* ExternalObject = NewObject<UPackageStructuredMetadataTestObject>(PersistentLevel, TEXT("ExternalObject"));
		ExternalObject->SetExternalPackage(Package);
		UObject* ExternalObjectSub = NewObject<UPackageStructuredMetadataTestObject>(ExternalObject, TEXT("Sub"));

		// An import outered to one of this package's exports
		UPackage* OtherExternalPackage = CreatePackage(TEXT("/Temp/PackageStructuredMetadataTest/OtherExternal"));
		OtherExternalPackage->SetFlags(RF_Transient);
		UObject* ImportUnderExport = NewObject<UPackageStructuredMetadataTestObject>(ObjB, TEXT("ExternalUnderObjB"));
		ImportUnderExport->SetExternalPackage(OtherExternalPackage);

		FPackageStructuredMetadataTestStructA WithRef = A;
		WithRef.ObjectRef = ImportUnderExport;

		TArray<uint8> CrossBytes;
		FMemoryWriter Ar(CrossBytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		FBuilder Builder;
		Builder.Add(ExternalObject, FConstStructView::Make(A));
		Builder.Add(ExternalObjectSub, FConstStructView::Make(WithRef));
		REQUIRE(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 2);
		const int64 Offset = Builder.WriteTo(Ar);
		REQUIRE(Tables.MapObject(ExternalObject).IsExport());
		REQUIRE(Tables.MapObject(PersistentLevel).IsImport());
		REQUIRE(Tables.MapObject(ImportUnderExport).IsImport());

		FPackageFileSummary CrossSummary = MakeCurrentSummary();
		FMemoryReader Reader(CrossBytes, /*bIsPersistent*/ true);
		FIndex Index;
		REQUIRE(ReadIndexForTest(Reader, Offset, CrossSummary, Tables, Index));
		REQUIRE(Index.Entries.Num() == 2);

		// Full paths, not under this package's name
		CHECK(Index.GetObjectPathName(Index.Entries[0].ObjectIndex) == FString(TEXT("/Temp/PackageStructuredMetadataTest/Map.Map:PersistentLevel.ExternalObject")));
		CHECK(Index.GetObjectPathName(Index.Entries[0].ObjectIndex) == ExternalObject->GetPathName());
		CHECK(Index.GetObjectPathName(Index.Entries[1].ObjectIndex) == ExternalObjectSub->GetPathName());
		CHECK(Index.GetObjectPathName(Tables.MapObject(ImportUnderExport)) == ImportUnderExport->GetPathName());

		const FEntry* SubEntry = FindEntry(Index, ExternalObjectSub, FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(SubEntry != nullptr);
		FPackageStructuredMetadataTestStructA Read;
		REQUIRE(ReadPayload(Reader, Index, *SubEntry, Read));
		CHECK(Read.ObjectRef == ImportUnderExport);
	}

	SECTION("A payload with a reference, name or custom version the package does not have is dropped with an ensure")
	{
		// The warnings are expected
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);

		// The tables map the package itself to null
		FPackageStructuredMetadataTestStructA WithPackageRef = A;
		WithPackageRef.ObjectRef = Package;
		{
			FEnsureScopeNoBreak EnsureScope;
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(WithPackageRef));
			Builder.Add(ObjC, FConstStructView::Make(A));
			CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapName) == 1);
		}

		const auto MapNameExceptWorld = [&Tables](FName Name) { return Name == FName(TEXT("World")) ? INDEX_NONE : Tables.MapName(Name); };
		{
			FEnsureScopeNoBreak EnsureScope;
			FBuilder Builder;
			Builder.Add(ObjA, FConstStructView::Make(A));
			Builder.Add(ObjC, FConstStructView::Make(C));
			CHECK(Builder.Build(MapObject, MapSoftObjectPath, MapNameExceptWorld) == 1);
		}

		const auto MapSoftObjectPathExceptA = [&Tables, &A](const FSoftObjectPath& Path) { return Path == A.Path ? INDEX_NONE : Tables.MapSoftObjectPath(Path); };
		{
			FEnsureScopeNoBreak EnsureScope;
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
			FEnsureScopeNoBreak EnsureScope;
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
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);
		// Imports and null cannot own an entry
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
		CHECK(Index.GetObjectPathName(Index.Entries[0].ObjectIndex) == ObjA->GetPathName());
		CHECK(Index.GetObjectPathName(Index.Entries[1].ObjectIndex) == ObjA->GetPathName());

		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[0], ReadA));
		CHECK(ReadA == A);
		FInstancedStruct ReadB;
		REQUIRE(ReadPayload(Reader, Index, Index.Entries[1], ReadB));
		CHECK(ReadB.GetScriptStruct() == FPackageStructuredMetadataTestStructB::StaticStruct());
	}

	SECTION("Add rejects a struct type added twice for the same object, and unsupported structs")
	{
		// One entry per object and struct type; native structs without a native Serialize only
		FPackageStructuredMetadataTestStructA SecondA = A;
		SecondA.Int = A.Int + 1;
		FPackageStructuredMetadataTestVersionedStruct NativeSerializer;
		FEnsureScopeNoBreak EnsureScope;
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

		const FEntry* EntryA = FindEntry(Index, ObjA, FPackageStructuredMetadataTestStructA::StaticStruct());
		REQUIRE(EntryA != nullptr);
		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(ReadPayload(Reader, Index, *EntryA, ReadA));
		CHECK(ReadA == A);
		CHECK(FindEntry(Index, ObjBSub, FPackageStructuredMetadataTestStructA::StaticStruct()) != nullptr);
	}

#if WITH_OFFSET_TABLE
	SECTION("Section is located through the package offset table")
	{
		// As SavePackage writes it: a table reserved after a preamble, spans opened while writing, then the table rewritten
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

		// FReader reads the same section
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
		CHECK(Section.GetEntries()[0].ObjectPath == FSoftObjectPath(ObjA));
		CHECK(Section.GetEntries()[0].StructPath == FPackageStructuredMetadataTestStructA::StaticStruct()->GetStructPathName());
		FPackageStructuredMetadataTestStructA ReaderA;
		REQUIRE(Section.Read(FSoftObjectPath(ObjA), ReaderA));
		CHECK(ReaderA == A);
		CHECK_FALSE(Section.Read(FSoftObjectPath(ObjBSub), ReaderA));
		CHECK(Section.GetEntries()[0].Struct == FPackageStructuredMetadataTestStructA::StaticStruct());
		FInstancedStruct NoStruct;
		CHECK_FALSE(Section.Read(FSoftObjectPath(ObjA), nullptr, NoStruct));

		// Export paths need the package name (the warning is expected)
		{
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogPackageStructuredMetadata, ELogVerbosity::Error);
			FPackageSource Unnamed = Source;
			Unnamed.PackageName = NAME_None;
			FReader UnnamedSection;
			CHECK_FALSE(UnnamedSection.Open(Unnamed));
			FIndex UnnamedIndex = Index;
			UnnamedIndex.PackageName = NAME_None;
			CHECK(UnnamedIndex.GetObjectPathName(UnnamedIndex.Entries[0].ObjectIndex).IsEmpty());
		}

		// A struct renamed since the save is found under its new name
		{
			const UScriptStruct* StructA = FPackageStructuredMetadataTestStructA::StaticStruct();
			const FPackageIndex StructImport = Tables.MapObject(StructA);
			REQUIRE(StructImport.IsImport());
			// The rename edits Tables in place, which Source views: restored on exit, so the rest of this section reads the struct under its own name
			const FName OriginalStructName = Tables.ImportMap[StructImport.ToImport()].ObjectName;
			Tables.ImportMap[StructImport.ToImport()].ObjectName = TEXT("PackageStructuredMetadataTestStructARenamed");
			ON_SCOPE_EXIT { Tables.ImportMap[StructImport.ToImport()].ObjectName = OriginalStructName; };
			const FString OldStructPath = FString::Printf(TEXT("%s.PackageStructuredMetadataTestStructARenamed"), *StructA->GetOutermost()->GetName());
			const FCoreRedirect Redirect(ECoreRedirectFlags::Type_Struct, OldStructPath, StructA->GetPathName());
			REQUIRE(FCoreRedirects::AddRedirectList(MakeArrayView(&Redirect, 1), TEXT("PackageStructuredMetadataTest")));
			ON_SCOPE_EXIT { FCoreRedirects::RemoveRedirectList(MakeArrayView(&Redirect, 1), TEXT("PackageStructuredMetadataTest")); };

			Source.ImportMap = Tables.ImportMap;
			FReader Renamed;
			REQUIRE(Renamed.Open(Source));
			REQUIRE(Renamed.GetEntries().Num() == 1);
			CHECK(Renamed.GetEntries()[0].StructPath == FTopLevelAssetPath(OldStructPath));
			CHECK(Renamed.GetEntries()[0].Struct == StructA);
			FPackageStructuredMetadataTestStructA RenamedA;
			REQUIRE(Renamed.Read(FSoftObjectPath(ObjA), RenamedA));
			CHECK(RenamedA == A);
		}

		// A row whose size disagrees with the index is rejected; SizeLow is the row's last 4 bytes, after the 16-byte header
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

	SECTION("FReader reads every entry by index or by path")
	{
		IConsoleVariable* TableCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
		REQUIRE(TableCVar != nullptr);
		const bool bTableWasEnabled = TableCVar->GetBool();
		TableCVar->Set(true, ECVF_SetByCode);
		ON_SCOPE_EXIT { TableCVar->Set(bTableWasEnabled, ECVF_SetByCode); };

		// Two levels below an export, so the object path has a dotted subpath
		UObject* ObjBSubDeep = NewObject<UPackageStructuredMetadataTestObject>(ObjBSub, TEXT("Deep"));
		// An external object, whose chain is rooted in an import (its level in another package)
		UPackage* MapPackage = CreatePackage(TEXT("/Temp/PackageStructuredMetadataTest/ReaderMap"));
		MapPackage->SetFlags(RF_Transient);
		UObject* World = NewObject<UPackageStructuredMetadataTestObject>(MapPackage, TEXT("ReaderMap"));
		UObject* PersistentLevel = NewObject<UPackageStructuredMetadataTestObject>(World, TEXT("PersistentLevel"));
		UObject* ExternalObject = NewObject<UPackageStructuredMetadataTestObject>(PersistentLevel, TEXT("ExternalObject"));
		ExternalObject->SetExternalPackage(Package);

		TArray<uint8> TableBytes;
		FMemoryWriter Ar(TableBytes, /*bIsPersistent*/ true);
		uint32 Preamble = 0xdeadbeef;
		Ar << Preamble;

		FPackageOffsetTableBuilder Builder;
		const uint32 PrimarySize = Builder.WritePrimary(Ar);
		REQUIRE(PrimarySize > 0);
		const int64 TableOffset = Ar.Tell() - PrimarySize;

		FPackageFileSummary TableSummary = MakeCurrentSummary();
		{
			FPackageOffsetTableBuilder::FSpanScope Span = Builder.Open(SpotName, Ar);
			FBuilder SpanBuilder;
			SpanBuilder.Add(ObjA, FConstStructView::Make(A));
			SpanBuilder.Add(ObjBSub, FConstStructView::Make(A));
			SpanBuilder.Add(ObjBSub, FConstStructView::Make(B));
			SpanBuilder.Add(ObjBSubDeep, FConstStructView::Make(A));
			SpanBuilder.Add(ObjC, FConstStructView::Make(C));
			SpanBuilder.Add(ExternalObject, FConstStructView::Make(B));
			REQUIRE(SpanBuilder.Build(MapObject, MapSoftObjectPath, MapName) == 6);
			TableSummary.SetCustomVersionContainer(SpanBuilder.GetCustomVersions());
			SpanBuilder.WriteTo(Ar);
		}
		const int64 EndOfFile = Ar.Tell();
		Ar.Seek(TableOffset);
		REQUIRE(Builder.WritePrimary(Ar) == PrimarySize);
		Ar.Seek(EndOfFile);
		TableSummary.OffsetTableOffset = (uint32)TableOffset;

		FMemoryReader Reader(TableBytes, /*bIsPersistent*/ true);
		FPackageOffsetTable Table;
		REQUIRE(TableSummary.ReadOffsetTable(Reader, Table));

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

		// Export order (Deep and ExternalObject became exports after ObjC); object paths match the objects' own
		const TConstArrayView<FReader::FEntryInfo> Entries = Section.GetEntries();
		REQUIRE(Entries.Num() == 6);
		const UScriptStruct* StructA = FPackageStructuredMetadataTestStructA::StaticStruct();
		CHECK(Entries[0].ObjectPath == FSoftObjectPath(ObjA));
		CHECK(Entries[1].ObjectPath == FSoftObjectPath(ObjBSub));
		CHECK(Entries[1].ObjectPath.ToString() == ObjBSub->GetPathName());
		CHECK(Entries[3].ObjectPath == FSoftObjectPath(ObjC));
		CHECK(Entries[4].ObjectPath == FSoftObjectPath(ObjBSubDeep));
		CHECK(Entries[4].ObjectPath.ToString() == ObjBSubDeep->GetPathName());
		CHECK(Entries[5].ObjectPath == FSoftObjectPath(ExternalObject));
		CHECK(Entries[5].ObjectPath.ToString() == ExternalObject->GetPathName());
		CHECK(Entries[0].Struct == StructA);
		CHECK(Entries[1].Struct == StructA);
		CHECK(Entries[2].Struct == FPackageStructuredMetadataTestStructB::StaticStruct());
		CHECK(Entries[3].Struct == FPackageStructuredMetadataTestStructC::StaticStruct());
		CHECK(Entries[4].Struct == StructA);
		CHECK(Entries[0].StructPath == StructA->GetStructPathName());
		CHECK(Entries[4].StructPath == StructA->GetStructPathName());

		// By index, in any order
		FPackageStructuredMetadataTestStructC ReadC;
		REQUIRE(Section.ReadEntry(3, &ReadC));
		CHECK(ReadC.Versioned.Value == 7);
		FPackageStructuredMetadataTestStructB ReadSubB;
		REQUIRE(Section.ReadEntry(2, &ReadSubB));
		CHECK(ReadSubB.Transform.Equals(B.Transform));
		FPackageStructuredMetadataTestStructA ReadDeepA;
		REQUIRE(Section.ReadEntry(4, &ReadDeepA));
		CHECK(ReadDeepA == A);
		FPackageStructuredMetadataTestStructB ReadExternalB;
		REQUIRE(Section.ReadEntry(5, &ReadExternalB));
		CHECK(ReadExternalB.Transform.Equals(B.Transform));
		CHECK_FALSE(Section.ReadEntry(6, &ReadDeepA));
		CHECK_FALSE(Section.ReadEntry(INDEX_NONE, &ReadDeepA));
		CHECK_FALSE(Section.ReadEntry(0, nullptr));

		// By path after by index
		FPackageStructuredMetadataTestStructB ByPathB;
		REQUIRE(Section.Read(FSoftObjectPath(ObjBSub), ByPathB));
		CHECK(ByPathB.Transform.Equals(B.Transform));
		CHECK_FALSE(Section.Read(FSoftObjectPath(ObjA), ByPathB));
		FInstancedStruct ByPathC;
		REQUIRE(Section.Read(FSoftObjectPath(ObjC), FPackageStructuredMetadataTestStructC::StaticStruct(), ByPathC));
		CHECK(ByPathC.Get<FPackageStructuredMetadataTestStructC>().Versioned.Value == 7);

		FPackageStructuredMetadataTestStructB ByPathExternalB;
		REQUIRE(Section.Read(FSoftObjectPath(ExternalObject), ByPathExternalB));

		// Reopening starts over: a package without the section has no entries, and no paths left from the previous one
		FPackageOffsetTable EmptyTable;
		FPackageSource EmptySource = Source;
		EmptySource.OffsetTable = &EmptyTable;
		REQUIRE(Section.Open(EmptySource));
		CHECK(Section.GetEntries().IsEmpty());
		CHECK_FALSE(Section.Read(FSoftObjectPath(ObjBSub), ByPathB));
		REQUIRE(Section.Open(Source));
		FPackageStructuredMetadataTestStructA ReadA;
		REQUIRE(Section.ReadEntry(0, &ReadA));
		CHECK(ReadA == A);
		REQUIRE(Section.Read(FSoftObjectPath(ObjBSub), ByPathB));
	}
#endif // WITH_OFFSET_TABLE
}

} // namespace UE::PackageStructuredMetadata::Tests

#endif // WITH_TESTS
