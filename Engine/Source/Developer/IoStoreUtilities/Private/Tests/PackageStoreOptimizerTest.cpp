// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PackageStoreOptimizer.h"

#if WITH_TESTS && WITH_OFFSET_TABLE

#include "HAL/IConsoleManager.h"
#include "IO/IoBuffer.h"
#include "Misc/ScopeExit.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ZenPackageHeader.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"

namespace UE::PackageStoreOptimizer::Tests
{

using FFourCc = FPackageOffsetTable::FFourCc;

static constexpr uint32 TestSectionPayload = 0x5ec7'0000u;
static constexpr uint32 TestBulkDataPayload = 0xb01c'0000u;
static constexpr int64 TestEndOfFileBulkDataOffset = 0x1000;
static const char TestExportsData[] = "exports";

struct FTestCookedPackageDesc
{
	/** Rows of the cooked primary block; sections beyond it go to the overflow block */
	uint32 PrimaryNum = 16;
	TConstArrayView<FFourCc> SectionFourCcs;
	bool bVersioned = false;
	/** Zero bytes ending the cooked header, to vary SourceHeaderSize */
	uint32 HeaderPadding = 0;
	/**
	 * Inline bulk data payloads (TestBulkDataPayload + index), handed to the optimizer in a buffer of their own as the Zen
	 * store writer does. With any, the lookup table ends with one more entry, for a payload at the end of the file.
	 */
	uint32 InlineBulkDataNum = 0;
};

// A cooked package as a cook with runtime sections lays it out: summary, primary block, exports, sections (payload
// TestSectionPayload + index), overflow block
static TArray<uint8> WriteTestCookedPackage(const FTestCookedPackageDesc& Desc, uint32& OutHeaderSize)
{
	IConsoleVariable* TableEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
	check(TableEnabled != nullptr);
	const bool bTableWasEnabled = TableEnabled->GetBool();
	TableEnabled->Set(true, ECVF_SetByCode);
	ON_SCOPE_EXIT { TableEnabled->Set(bTableWasEnabled, ECVF_SetByCode); };

	FPackageFileSummary Summary;
	Summary.Tag = PACKAGE_FILE_TAG;
	Summary.SetToLatestFileVersions(!Desc.bVersioned);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << Summary;
	FPackageOffsetTableBuilder Table(Desc.PrimaryNum);
	const uint32 PrimarySize = Table.WritePrimary(Writer);
	Summary.OffsetTableOffset = uint32(Writer.Tell() - PrimarySize);
	if (Desc.InlineBulkDataNum > 0)
	{
		TArray<FObjectDataResource> DataResources;
		for (uint32 Index = 0; Index <= Desc.InlineBulkDataNum; ++Index)
		{
			const bool bInline = Index < Desc.InlineBulkDataNum;
			FObjectDataResource& DataResource = DataResources.AddDefaulted_GetRef();
			DataResource.SerialOffset = bInline ? int64(Index * sizeof(uint32)) : TestEndOfFileBulkDataOffset;
			DataResource.SerialSize = sizeof(uint32);
			DataResource.RawSize = sizeof(uint32);
			DataResource.LegacyBulkDataFlags = bInline ? uint32(BULKDATA_None) : uint32(BULKDATA_PayloadAtEndOfFile);
		}
		Summary.DataResourceOffset = int32(Writer.Tell());
		FObjectDataResource::Serialize(Writer, DataResources);
	}
	const uint8 Zero[4] = {};
	check(Desc.HeaderPadding <= sizeof(Zero));
	Writer.Serialize(const_cast<uint8*>(Zero), Desc.HeaderPadding);
	Summary.TotalHeaderSize = int32(Writer.Tell());

	Writer.Serialize(const_cast<char*>(TestExportsData), sizeof(TestExportsData));
	for (int32 Index = 0; Index < Desc.SectionFourCcs.Num(); ++Index)
	{
		FPackageOffsetTableBuilder::FSpanScope SectionSpan = Table.Open(Desc.SectionFourCcs[Index], Writer);
		uint32 Payload = TestSectionPayload + Index;
		Writer << Payload;
	}
	Summary.BulkDataStartOffset = Writer.Tell();
	Table.WriteOverflow(Writer);

	const int64 End = Writer.Tell();
	Writer.Seek(0);
	Writer << Summary;
	Table.WritePrimary(Writer);
	check(Writer.Tell() == int64(Summary.OffsetTableOffset) + PrimarySize);
	Writer.Seek(End);

	OutHeaderSize = uint32(Summary.TotalHeaderSize);
	return Bytes;
}

static FIoBuffer StageTestCookedPackage(const FTestCookedPackageDesc& Desc)
{
	uint32 SourceHeaderSize = 0;
	const TArray<uint8> CookedBytes = WriteTestCookedPackage(Desc, SourceHeaderSize);

	FPackageStoreOptimizer Optimizer;
	FIoBuffer CookedHeader(FIoBuffer::Wrap, CookedBytes.GetData(), SourceHeaderSize);
	FIoBuffer CookedExports(FIoBuffer::Wrap, CookedBytes.GetData() + SourceHeaderSize, CookedBytes.Num() - SourceHeaderSize);
	TUniquePtr<FPackageStorePackage> Package(Optimizer.CreatePackageFromCookedHeader(FName(TEXT("/Game/OffsetTableTest")), CookedHeader));

	TArray<uint32> InlineBulkData;
	for (uint32 Index = 0; Index < Desc.InlineBulkDataNum; ++Index)
	{
		InlineBulkData.Add(TestBulkDataPayload + Index);
	}
	FIoBuffer InlineBulkDataBuffer(FIoBuffer::Wrap, InlineBulkData.GetData(), InlineBulkData.Num() * sizeof(uint32));
	return Optimizer.CreatePackageBuffer(Package.Get(), CookedExports, InlineBulkDataBuffer);
}

static uint32 ReadUInt32(const FIoBuffer& Chunk, int64 Offset)
{
	uint32 Value = 0;
	if (Offset >= 0 && uint64(Offset) + sizeof(Value) <= Chunk.DataSize())
	{
		FMemory::Memcpy(&Value, Chunk.Data() + Offset, sizeof(Value));
	}
	return Value;
}

// How many times Bytes is found in Chunk
static int32 CountOccurrences(const FIoBuffer& Chunk, FMemoryView Bytes)
{
	int32 Count = 0;
	for (uint64 Offset = 0; Offset + Bytes.GetSize() <= Chunk.DataSize(); ++Offset)
	{
		Count += FMemory::Memcmp(Chunk.Data() + Offset, Bytes.GetData(), Bytes.GetSize()) == 0 ? 1 : 0;
	}
	return Count;
}

static uint32 ReadTestPayload(const FIoBuffer& Chunk, FPackageOffsetTable::FSpan Span)
{
	uint32 Payload = 0;
	if (Span.Size == sizeof(Payload) && Span.Offset >= 0 && uint64(Span.Offset) + sizeof(Payload) <= Chunk.DataSize())
	{
		FMemory::Memcpy(&Payload, Chunk.Data() + Span.Offset, sizeof(Payload));
	}
	return Payload;
}

static TArray<FString> GetRowFourCcs(const FPackageOffsetTableView& Table)
{
	TArray<FString> FourCcs;
	for (uint32 Index = 0; Index < Table.Num(); ++Index)
	{
		FourCcs.Add(FString::ConstructFromPtrSize(Table.Get(Index).FourCc, FFourCc::CcNum));
	}
	return FourCcs;
}

// The rows of a staged test package: the kept runtime rows, then the header's required rows and its versioning row, then
// the rows of the bulkdata lookup table and the inline bulkdata payloads. The test package has no cells, so it has none of
// their rows
static TArray<FString> GetExpectedFourCcs(TConstArrayView<FFourCc> RuntimeRows, bool bVersioned, bool bBulkData = false)
{
	TArray<FString> FourCcs;
	for (FFourCc FourCc : RuntimeRows)
	{
		FourCcs.Add(FString::ConstructFromPtrSize(FourCc.Value, FFourCc::CcNum));
	}
	// Spelled out, not taken from FZenPackageHeader, so that a wrong FourCC or requirement there fails the tests
	if (bVersioned)
	{
		FourCcs.Add(TEXT("zver"));
	}
	FourCcs.Append({ TEXT("znam"), TEXT("zieh"), TEXT("zimp"), TEXT("zexp"), TEXT("zebe"), TEXT("zdbh"), TEXT("zdbe"), TEXT("zipn") });
	if (bBulkData)
	{
		FourCcs.Append({ TEXT("zbdm"), TEXT("zibd") });
	}
	return FourCcs;
}

static FPackageOffsetTable::FSpan FindRow(const FZenPackageHeader& Header, EZenPackageRow Row)
{
	return Header.OffsetTable.Find(FZenPackageHeader::GetRowFourCc(Row));
}

// Byte offset in the chunk of the primary block's row Index; entry bytes: FourCc [0..3], Version or Reserved [4..5],
// OffsetHigh [6], SizeHigh [7], OffsetLow [8..11], SizeLow [12..15]
static uint64 GetRowEntryOffset(uint32 Index)
{
	return sizeof(FZenPackageSummary) + (uint64(Index) + 1) * 16;
}

static uint32 FindRowIndex(const FPackageOffsetTableView& Table, FFourCc FourCc)
{
	for (uint32 Index = 0; Index < Table.Num(); ++Index)
	{
		if (FMemory::Memcmp(Table.Get(Index).FourCc, FourCc.Value, sizeof(FourCc.Value)) == 0)
		{
			return Index;
		}
	}
	return ~0u;
}

// The error MakeView reports for a copy of Chunk changed by Corrupt
static FString GetCorruptError(const FIoBuffer& Chunk, TFunctionRef<void(uint8*)> Corrupt)
{
	FIoBuffer Corrupted(FIoBuffer::Clone, Chunk.GetView());
	Corrupt(Corrupted.Data());
	FString Error;
	FZenPackageHeader::MakeView(Corrupted.GetView(), Error);
	return Error;
}

} // namespace UE::PackageStoreOptimizer::Tests

TEST_CASE_NAMED(FZenHeaderLayoutTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::Layout", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	CHECK(sizeof(FZenPackageSummary) == 16);

	const FIoBuffer Chunk = StageTestCookedPackage({});
	const uint8* Data = Chunk.Data();
	CHECK(FMemory::Memcmp(Data + 16, "SPOT", 4) == 0);
	CHECK(Data[20] == 1);
	CHECK(Data[21] == 16);

	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	REQUIRE(Header.OffsetTable.IsValid());
	const FPackageOffsetTable::FSpan ImportedPackageNames = FindRow(Header, EZenPackageRow::ImportedPackageNames);
	CHECK(ImportedPackageNames.Offset + ImportedPackageNames.Size == int64(Header.PackageSummary->HeaderSize));
	CHECK(Header.PackageName == FName(TEXT("/Game/OffsetTableTest")));
	CHECK(FMemory::Memcmp(Data + Header.PackageSummary->HeaderSize, TestExportsData, sizeof(TestExportsData)) == 0);
}

TEST_CASE_NAMED(FZenHeaderRowOrderTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::RowOrder", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	auto GetRows = [](const FTestCookedPackageDesc& Desc)
	{
		const FIoBuffer Chunk = StageTestCookedPackage(Desc);
		FString Error;
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		if (!Error.IsEmpty() || !Header.OffsetTable.IsValid())
		{
			return TArray<FString>{ FString::Printf(TEXT("MakeView failed: %s"), *Error) };
		}
		return GetRowFourCcs(Header.OffsetTable);
	};

	CHECK(GetRows({}) == GetExpectedFourCcs({}, false));
	CHECK(GetRows({ .bVersioned = true }) == GetExpectedFourCcs({}, true));

	// Unknown FourCCs are dropped; kept runtime rows come first, in cooked order
	const FFourCc Sections[] = { FFourCc("test"), FFourCc("zzzz"), FFourCc("ness") };
	CHECK(GetRows({ .SectionFourCcs = Sections, .bVersioned = true }) == GetExpectedFourCcs({ FFourCc("test"), FFourCc("ness") }, true));
}

TEST_CASE_NAMED(FZenHeaderRuntimeRowTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::RuntimeRow", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	const FFourCc Sections[] = { FFourCc("test") };
	const FIoBuffer Chunk = StageTestCookedPackage({ .SectionFourCcs = Sections });
	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(ReadTestPayload(Chunk, Header.OffsetTable.Find(FFourCc("test"))) == TestSectionPayload);
	CHECK(Header.OffsetTable.GetOverflowOffset() == 0);
}

TEST_CASE_NAMED(FZenHeaderOverflowTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::Overflow", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	// Each cooked header size modulo 4 once, so some of them need the Zen header padded for the overflow block to stay aligned
	const FFourCc Sections[] = { FFourCc("ness"), FFourCc("test") };
	bool bPadded = false;
	for (uint32 HeaderPadding = 0; HeaderPadding < 4; ++HeaderPadding)
	{
		const FIoBuffer Chunk = StageTestCookedPackage({ .PrimaryNum = 1, .SectionFourCcs = Sections, .HeaderPadding = HeaderPadding });
		FString Error;
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(ReadTestPayload(Chunk, Header.OffsetTable.Find(FFourCc("ness"))) == TestSectionPayload);
		CHECK_FALSE(bool(Header.OffsetTable.Find(FFourCc("test"))));

		const int64 OverflowOffset = Header.OffsetTable.GetOverflowOffset();
		REQUIRE(OverflowOffset > int64(Header.PackageSummary->HeaderSize));
		CHECK(OverflowOffset % alignof(uint32) == 0);
		const FPackageOffsetTableView Overflow = FPackageOffsetTableView::Make(Chunk.GetView().RightChop(uint64(OverflowOffset)));
		REQUIRE(Overflow.IsValid());
		CHECK(Overflow.Num() == 1);
		CHECK(ReadTestPayload(Chunk, Overflow.Find(FFourCc("test"))) == TestSectionPayload + 1);

		const FPackageOffsetTable::FSpan ImportedPackageNames = FindRow(Header, EZenPackageRow::ImportedPackageNames);
		const int64 Padding = int64(Header.PackageSummary->HeaderSize) - (ImportedPackageNames.Offset + ImportedPackageNames.Size);
		CHECK((Padding >= 0 && Padding < 4));
		bPadded |= Padding > 0;
	}
	CHECK(bPadded);

	// Without an overflow block there is no padding
	const FIoBuffer Chunk = StageTestCookedPackage({});
	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(Header.OffsetTable.GetOverflowOffset() == 0);
	const FPackageOffsetTable::FSpan ImportedPackageNames = FindRow(Header, EZenPackageRow::ImportedPackageNames);
	CHECK(ImportedPackageNames.Offset + ImportedPackageNames.Size == int64(Header.PackageSummary->HeaderSize));
}

TEST_CASE_NAMED(FZenHeaderOverflowOnlyTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::OverflowOnly", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	// No runtime row kept in the cooked primary: the Zen primary holds the header's rows and points at the overflow block
	const FFourCc Sections[] = { FFourCc("ness"), FFourCc("test") };
	const FIoBuffer Chunk = StageTestCookedPackage({ .PrimaryNum = 0, .SectionFourCcs = Sections, .bVersioned = true });
	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(GetRowFourCcs(Header.OffsetTable) == GetExpectedFourCcs({}, true));
	const int64 OverflowOffset = Header.OffsetTable.GetOverflowOffset();
	REQUIRE(OverflowOffset > int64(Header.PackageSummary->HeaderSize));
	CHECK(OverflowOffset % alignof(uint32) == 0);

	const FPackageOffsetTableView Overflow = FPackageOffsetTableView::Make(Chunk.GetView().RightChop(uint64(OverflowOffset)));
	REQUIRE(Overflow.IsValid());
	CHECK(Overflow.Num() == 2);
	CHECK(ReadTestPayload(Chunk, Overflow.Find(FFourCc("ness"))) == TestSectionPayload);
	CHECK(ReadTestPayload(Chunk, Overflow.Find(FFourCc("test"))) == TestSectionPayload + 1);
}

TEST_CASE_NAMED(FZenHeaderMalformedTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::Malformed", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	const FFourCc Sections[] = { FFourCc("test") };
	const FIoBuffer Chunk = StageTestCookedPackage({ .SectionFourCcs = Sections, .bVersioned = true });
	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	const FPackageOffsetTableView& Table = Header.OffsetTable;
	const uint32 RuntimeRow = FindRowIndex(Table, FFourCc("test"));
	const uint32 NameMapRow = FindRowIndex(Table, FZenPackageHeader::GetRowFourCc(EZenPackageRow::NameMap));
	const uint32 VersioningRow = FindRowIndex(Table, FZenPackageHeader::GetRowFourCc(EZenPackageRow::Versioning));
	const uint32 ImportMapRow = FindRowIndex(Table, FZenPackageHeader::GetRowFourCc(EZenPackageRow::ImportMap));
	const uint32 ExportMapRow = FindRowIndex(Table, FZenPackageHeader::GetRowFourCc(EZenPackageRow::ExportMap));
	REQUIRE(RuntimeRow < Table.Num());
	REQUIRE(NameMapRow < Table.Num());
	REQUIRE(VersioningRow < Table.Num());
	REQUIRE(ImportMapRow < Table.Num());
	REQUIRE(ExportMapRow < Table.Num());

	auto IsCorrupt = [&Chunk](TFunctionRef<void(uint8*)> Corrupt)
	{
		return GetCorruptError(Chunk, Corrupt).StartsWith(TEXT("Corrupt Zen header"));
	};

	// A missing required row
	CHECK(IsCorrupt([ImportMapRow](uint8* Data) { FMemory::Memcpy(Data + GetRowEntryOffset(ImportMapRow), "xxxx", 4); }));

	// A duplicated row, required then not, written over the runtime row so that no row goes missing
	CHECK(IsCorrupt([RuntimeRow](uint8* Data) { FMemory::Memcpy(Data + GetRowEntryOffset(RuntimeRow), "znam", 4); }));
	CHECK(IsCorrupt([RuntimeRow](uint8* Data) { FMemory::Memcpy(Data + GetRowEntryOffset(RuntimeRow), "zver", 4); }));

	// Bad magic
	CHECK(IsCorrupt([](uint8* Data) { Data[sizeof(FZenPackageSummary)] ^= 0xff; }));

	// An export map that is not a whole number of entries
	CHECK(IsCorrupt([ExportMapRow](uint8* Data)
	{
		uint32 SizeLow = 0;
		FMemory::Memcpy(&SizeLow, Data + GetRowEntryOffset(ExportMapRow) + 12, sizeof(SizeLow));
		++SizeLow;
		FMemory::Memcpy(Data + GetRowEntryOffset(ExportMapRow) + 12, &SizeLow, sizeof(SizeLow));
	}));

	// A versioning row that is not the versioning info's size
	CHECK(IsCorrupt([VersioningRow](uint8* Data)
	{
		uint32 SizeLow = 0;
		FMemory::Memcpy(&SizeLow, Data + GetRowEntryOffset(VersioningRow) + 12, sizeof(SizeLow));
		--SizeLow;
		FMemory::Memcpy(Data + GetRowEntryOffset(VersioningRow) + 12, &SizeLow, sizeof(SizeLow));
	}));

	// A view too short for the summary
	FZenPackageHeader::MakeView(MakeMemoryView(Chunk.Data(), sizeof(FZenPackageSummary) - 1), Error);
	CHECK_FALSE(Error.IsEmpty());

	// A header size smaller than the summary
	CHECK(IsCorrupt([](uint8* Data) { FMemory::Memzero(Data, sizeof(uint32)); }));

	// A header row in the chunk but past the header: the name map, copied whole to the end of the chunk
	const FPackageOffsetTable::FSpan NameMap = FindRow(Header, EZenPackageRow::NameMap);
	REQUIRE(NameMap.Size > 0);
	TArray<uint8> Moved(Chunk.Data(), int32(Chunk.DataSize()));
	const uint32 MovedOffset = uint32(Moved.Num());
	Moved.Append(Chunk.Data() + NameMap.Offset, int32(NameMap.Size));
	FMemory::Memcpy(Moved.GetData() + GetRowEntryOffset(NameMapRow) + 8, &MovedOffset, sizeof(MovedOffset));
	FZenPackageHeader::MakeView(MakeMemoryView(Moved), Error);
	CHECK(Error.StartsWith(TEXT("Corrupt Zen header")));
}

TEST_CASE_NAMED(FZenHeaderHeaderOnlyTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::HeaderOnly", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	const FFourCc Sections[] = { FFourCc("ness"), FFourCc("test") };
	const FIoBuffer Chunk = StageTestCookedPackage({ .PrimaryNum = 1, .SectionFourCcs = Sections, .bVersioned = true });
	const uint32 HeaderSize = reinterpret_cast<const FZenPackageSummary*>(Chunk.Data())->HeaderSize;
	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(MakeMemoryView(Chunk.Data(), HeaderSize), Error);
	CHECK(Error.IsEmpty());
	CHECK(Header.PackageName == FName(TEXT("/Game/OffsetTableTest")));
	CHECK(Header.VersioningInfo.IsSet());
}

TEST_CASE_NAMED(FZenHeaderVersioningRowTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::VersioningRow", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	// The versioning row alone says whether the package has versioning info
	FString Error;
	const FIoBuffer Unversioned = StageTestCookedPackage({});
	const FZenPackageHeader UnversionedHeader = FZenPackageHeader::MakeView(Unversioned.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK_FALSE(bool(FindRow(UnversionedHeader, EZenPackageRow::Versioning)));
	CHECK_FALSE(UnversionedHeader.VersioningInfo.IsSet());

	const FIoBuffer Versioned = StageTestCookedPackage({ .bVersioned = true });
	const FZenPackageHeader VersionedHeader = FZenPackageHeader::MakeView(Versioned.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	CHECK(FindRow(VersionedHeader, EZenPackageRow::Versioning).Size > 0);
	CHECK(VersionedHeader.VersioningInfo.IsSet());
}

TEST_CASE_NAMED(FZenHeaderEmptyRowsTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::EmptyRows", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	// No imports, exports, cells, bulk data or imported packages: a required row is there with an empty span in the header, a
	// row that is not required is left out, and both read as empty
	const FIoBuffer Chunk = StageTestCookedPackage({});
	FString Error;
	const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
	REQUIRE(Error.IsEmpty());
	const int64 PrimaryEnd = int64(sizeof(FZenPackageSummary)) + (int64(Header.OffsetTable.Num()) + 1) * 16;
	for (uint8 RowIndex = 0; RowIndex < uint8(EZenPackageRow::Count); ++RowIndex)
	{
		const EZenPackageRow Row = EZenPackageRow(RowIndex);
		const FPackageOffsetTable::FSpan Span = FindRow(Header, Row);
		CHECK(bool(Span) == FZenPackageHeader::IsRowRequired(Row));
		if (Span)
		{
			CHECK(Span.Offset >= PrimaryEnd);
			CHECK(Span.Offset + Span.Size <= int64(Header.PackageSummary->HeaderSize));
		}
	}
	CHECK(Header.BulkDataLookupTable.IsEmpty());
	CHECK(Header.ImportedPublicExportHashes.IsEmpty());
	CHECK(Header.ImportMap.IsEmpty());
	CHECK(Header.ExportMap.IsEmpty());
	CHECK(Header.CellImportMap.IsEmpty());
	CHECK(Header.CellExportMap.IsEmpty());
	CHECK(Header.ExportBundleEntries.IsEmpty());
	CHECK(Header.ImportedPackageNames.IsEmpty());
	CHECK(FindRow(Header, EZenPackageRow::ExportMap).Size == 0);
}

TEST_CASE_NAMED(FZenHeaderBulkDataTest, "IoStoreUtilities::PackageStoreOptimizer::ZenHeader::BulkData", "[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;

	// The lookup table and the inline payloads end the chunk, after the export data, the runtime sections and the overflow
	// block when there is one; the table is found by its row alone
	constexpr uint32 InlineNum = 3;
	const FFourCc Sections[] = { FFourCc("ness"), FFourCc("test") };
	for (const uint32 PrimaryNum : { 16u, 1u })
	{
		const bool bOverflow = PrimaryNum == 1;
		const FIoBuffer Chunk = StageTestCookedPackage({ .PrimaryNum = PrimaryNum, .SectionFourCcs = Sections, .InlineBulkDataNum = InlineNum });
		FString Error;
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(Header.bHasInlineBulkDataSection);
		CHECK(GetRowFourCcs(Header.OffsetTable) == GetExpectedFourCcs(MakeArrayView(Sections, bOverflow ? 1 : 2), false, true));

		int64 ExportDataEnd = 0;
		CHECK(ReadTestPayload(Chunk, Header.OffsetTable.Find(FFourCc("ness"))) == TestSectionPayload);
		if (bOverflow)
		{
			const int64 OverflowOffset = Header.OffsetTable.GetOverflowOffset();
			REQUIRE(OverflowOffset > int64(Header.PackageSummary->HeaderSize));
			const FPackageOffsetTableView Overflow = FPackageOffsetTableView::Make(Chunk.GetView().RightChop(uint64(OverflowOffset)));
			REQUIRE(Overflow.IsValid());
			CHECK(ReadTestPayload(Chunk, Overflow.Find(FFourCc("test"))) == TestSectionPayload + 1);
			ExportDataEnd = OverflowOffset + (int64(Overflow.Num()) + 1) * 16;
		}
		else
		{
			const FPackageOffsetTable::FSpan LastSection = Header.OffsetTable.Find(FFourCc("test"));
			CHECK(ReadTestPayload(Chunk, LastSection) == TestSectionPayload + 1);
			ExportDataEnd = LastSection.Offset + LastSection.Size;
		}

		const FPackageOffsetTable::FSpan TableSpan = FindRow(Header, EZenPackageRow::BulkDataLookupTable);
		REQUIRE(bool(TableSpan));
		CHECK(TableSpan.Offset == Align(ExportDataEnd, int64(sizeof(uint64))));
		CHECK(TableSpan.Size == int64((InlineNum + 1) * sizeof(FZenBulkDataLookupTableEntry)));
		const int64 PayloadsOffset = TableSpan.Offset + TableSpan.Size;
		const FPackageOffsetTable::FSpan PayloadsSpan = FindRow(Header, EZenPackageRow::InlineBulkData);
		REQUIRE(bool(PayloadsSpan));
		CHECK(PayloadsSpan.Offset == PayloadsOffset);
		CHECK(PayloadsSpan.Size == int64(InlineNum * sizeof(uint32)));
		CHECK(int64(Chunk.DataSize()) == PayloadsSpan.Offset + PayloadsSpan.Size);

		// The view is the chunk's table, which staging patches in place, and the chunk has no other copy of it
		REQUIRE(Header.BulkDataLookupTable.Num() == int32(InlineNum + 1));
		CHECK(reinterpret_cast<const uint8*>(Header.BulkDataLookupTable.GetData()) == Chunk.Data() + TableSpan.Offset);
		CHECK(CountOccurrences(Chunk, MakeMemoryView(Header.BulkDataLookupTable.GetData(), sizeof(FZenBulkDataLookupTableEntry))) == 1);

		for (uint32 Index = 0; Index < InlineNum; ++Index)
		{
			const FZenBulkDataLookupTableEntry& Entry = Header.BulkDataLookupTable[Index];
			CHECK(Entry.SerialOffset == PayloadsOffset + int64(Index * sizeof(uint32)));
			CHECK(Entry.SerialSize == int64(sizeof(uint32)));
			CHECK(ReadUInt32(Chunk, Entry.SerialOffset) == TestBulkDataPayload + Index);
		}
		CHECK(Header.BulkDataLookupTable[InlineNum].SerialOffset == TestEndOfFileBulkDataOffset);

		// Exactly the header reads without the table; any other view must hold all of it
		const uint32 HeaderSize = Header.PackageSummary->HeaderSize;
		const FZenPackageHeader HeaderOnly = FZenPackageHeader::MakeView(MakeMemoryView(Chunk.Data(), HeaderSize), Error);
		CHECK(Error.IsEmpty());
		CHECK(HeaderOnly.BulkDataLookupTable.IsEmpty());
		CHECK(bool(FindRow(HeaderOnly, EZenPackageRow::BulkDataLookupTable)));
		FZenPackageHeader::MakeView(MakeMemoryView(Chunk.Data(), uint64(PayloadsOffset) - 1), Error);
		CHECK(Error.StartsWith(TEXT("Corrupt Zen header")));
		FZenPackageHeader::MakeView(MakeMemoryView(Chunk.Data(), Chunk.DataSize() - 1), Error);
		CHECK(Error.StartsWith(TEXT("Corrupt Zen header")));

		// The payloads' row without the lookup table's
		const uint32 TableRow = FindRowIndex(Header.OffsetTable, FZenPackageHeader::GetRowFourCc(EZenPackageRow::BulkDataLookupTable));
		REQUIRE(TableRow < Header.OffsetTable.Num());
		Error = GetCorruptError(Chunk, [TableRow](uint8* Data) { FMemory::Memcpy(Data + GetRowEntryOffset(TableRow), "xxxx", 4); });
		CHECK(Error.StartsWith(TEXT("Corrupt Zen header")));
	}
}

#endif // WITH_TESTS && WITH_OFFSET_TABLE
