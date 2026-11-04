// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackageStoreOptimizer.h"

#if WITH_TESTS && WITH_OFFSET_TABLE

#include "HAL/IConsoleManager.h"
#include "IO/IoBuffer.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ZenPackageHeader.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"

namespace UE::PackageStoreOptimizer::Tests
{

static constexpr uint32 TestSectionPayload = 0x5ec7'0000u;
static const char TestExportsData[] = "exports";

// A cooked package as a cook with runtime sections lays it out: summary, primary block, exports, sections (payload
// TestSectionPayload + index), overflow block
static TArray<uint8> WriteTestCookedPackage(uint32 PrimaryNum, TConstArrayView<FPackageOffsetTable::FFourCc> SectionFourCcs, uint32& OutHeaderSize)
{
	IConsoleVariable* TableEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled"));
	check(TableEnabled != nullptr);
	const bool bTableWasEnabled = TableEnabled->GetBool();
	TableEnabled->Set(true, ECVF_SetByCode);
	ON_SCOPE_EXIT { TableEnabled->Set(bTableWasEnabled, ECVF_SetByCode); };

	FPackageFileSummary Summary;
	Summary.Tag = PACKAGE_FILE_TAG;
	Summary.SetToLatestFileVersions(true);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Writer << Summary;
	FPackageOffsetTableBuilder Table(PrimaryNum);
	const uint32 PrimarySize = Table.WritePrimary(Writer);
	Summary.OffsetTableOffset = uint32(Writer.Tell() - PrimarySize);
	Summary.TotalHeaderSize = int32(Writer.Tell());

	Writer.Serialize(const_cast<char*>(TestExportsData), sizeof(TestExportsData));
	for (int32 Index = 0; Index < SectionFourCcs.Num(); ++Index)
	{
		FPackageOffsetTableBuilder::FSpanScope SectionSpan = Table.Open(SectionFourCcs[Index], Writer);
		uint32 Payload = TestSectionPayload + Index;
		Writer << Payload;
	}
	Table.WriteOverflow(Writer);

	const int64 End = Writer.Tell();
	Writer.Seek(0);
	Writer << Summary;
	Table.WritePrimary(Writer);
	check(Writer.Tell() == Summary.TotalHeaderSize);
	Writer.Seek(End);

	OutHeaderSize = uint32(Summary.TotalHeaderSize);
	return Bytes;
}

static FIoBuffer StageTestCookedPackage(const TArray<uint8>& CookedBytes, uint32 SourceHeaderSize)
{
	FPackageStoreOptimizer Optimizer;
	FIoBuffer CookedHeader(FIoBuffer::Wrap, CookedBytes.GetData(), SourceHeaderSize);
	FIoBuffer CookedExports(FIoBuffer::Wrap, CookedBytes.GetData() + SourceHeaderSize, CookedBytes.Num() - SourceHeaderSize);
	TUniquePtr<FPackageStorePackage> Package(Optimizer.CreatePackageFromCookedHeader(FName(TEXT("/Game/OffsetTableTest")), CookedHeader));
	return Optimizer.CreatePackageBuffer(Package.Get(), CookedExports);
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

} // namespace UE::PackageStoreOptimizer::Tests

TEST_CASE_NAMED(FPackageStoreOptimizerOffsetTableTest, "IoStoreUtilities::PackageStoreOptimizer::OffsetTable",
	"[IoStoreUtilities][PackageOffsetTable]")
{
	using namespace UE::PackageStoreOptimizer::Tests;
	using FFourCc = FPackageOffsetTable::FFourCc;

	SECTION("Primary only: known rows reach the Zen offset table, others are dropped")
	{
		const FFourCc FourCcs[] = { FFourCc("test"), FFourCc("zzzz") };
		uint32 SourceHeaderSize = 0;
		const TArray<uint8> Cooked = WriteTestCookedPackage(16, FourCcs, SourceHeaderSize);
		const FIoBuffer Chunk = StageTestCookedPackage(Cooked, SourceHeaderSize);

		FString Error;
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		const uint32 OffsetTableOffset = Header.PackageSummary->OffsetTableOffset;
		CHECK(OffsetTableOffset != 0);
		CHECK(OffsetTableOffset % alignof(uint32) == 0);
		CHECK(OffsetTableOffset < Header.PackageSummary->HeaderSize);
		CHECK(Header.OffsetTable.Num() == 1);
		CHECK(ReadTestPayload(Chunk, Header.OffsetTable.Find(FFourCc("test"))) == TestSectionPayload);
		CHECK_FALSE(bool(Header.OffsetTable.Find(FFourCc("zzzz"))));
		CHECK(FMemory::Memcmp(Chunk.Data() + Header.PackageSummary->HeaderSize, TestExportsData, sizeof(TestExportsData)) == 0);
	}

	SECTION("Overflow: primary and overflow rows are both rebased to the chunk")
	{
		const FFourCc FourCcs[] = { FFourCc("ness"), FFourCc("test") };
		uint32 SourceHeaderSize = 0;
		const TArray<uint8> Cooked = WriteTestCookedPackage(1, FourCcs, SourceHeaderSize);
		const FIoBuffer Chunk = StageTestCookedPackage(Cooked, SourceHeaderSize);

		FString Error;
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(Header.OffsetTable.Num() == 2);
		CHECK(Header.OffsetTable.GetPrimaryNum() == 1);
		CHECK(Header.OffsetTable.GetOverflowOffset() > Header.PackageSummary->HeaderSize);
		CHECK(ReadTestPayload(Chunk, Header.OffsetTable.Find(FFourCc("ness"))) == TestSectionPayload);
		CHECK(ReadTestPayload(Chunk, Header.OffsetTable.Find(FFourCc("test"))) == TestSectionPayload + 1);
	}

	SECTION("No known rows: no table and a zero slot")
	{
		const FFourCc FourCcs[] = { FFourCc("zzzz") };
		uint32 SourceHeaderSize = 0;
		const TArray<uint8> Cooked = WriteTestCookedPackage(16, FourCcs, SourceHeaderSize);
		const FIoBuffer Chunk = StageTestCookedPackage(Cooked, SourceHeaderSize);

		FString Error;
		const FZenPackageHeader Header = FZenPackageHeader::MakeView(Chunk.GetView(), Error);
		REQUIRE(Error.IsEmpty());
		CHECK(Header.PackageSummary->OffsetTableOffset == 0);
		CHECK(Header.OffsetTable.Num() == 0);
	}

	SECTION("Malformed: a corrupt offset table is reported")
	{
		const FFourCc FourCcs[] = { FFourCc("ness"), FFourCc("test") };
		uint32 SourceHeaderSize = 0;
		const TArray<uint8> Cooked = WriteTestCookedPackage(1, FourCcs, SourceHeaderSize);
		const FIoBuffer Chunk = StageTestCookedPackage(Cooked, SourceHeaderSize);
		const uint32 OffsetTableOffset = reinterpret_cast<const FZenPackageSummary*>(Chunk.Data())->OffsetTableOffset;
		REQUIRE(OffsetTableOffset != 0);

		// Table header bytes: FourCc [0..3], Version [4], EntrySize [5], OffsetHigh [6], SizeHigh [7], OffsetLow [8..11], SizeLow [12..15]
		auto IsReported = [&Chunk](TFunctionRef<void(uint8*)> Corrupt)
		{
			FIoBuffer Corrupted(FIoBuffer::Clone, Chunk.GetView());
			Corrupt(Corrupted.Data());
			FString Error;
			FZenPackageHeader::MakeView(Corrupted.GetView(), Error);
			return !Error.IsEmpty();
		};
		CHECK(IsReported([OffsetTableOffset](uint8* Data) { Data[OffsetTableOffset] ^= 0xff; }));
		CHECK(IsReported([OffsetTableOffset](uint8* Data) { Data[OffsetTableOffset + 5] = 0; }));
		CHECK(IsReported([OffsetTableOffset](uint8* Data) { FMemory::Memset(Data + OffsetTableOffset + 8, 0xff, 4); }));
		CHECK(IsReported([](uint8* Data)
		{
			FZenPackageSummary* Summary = reinterpret_cast<FZenPackageSummary*>(Data);
			Summary->OffsetTableOffset = Summary->HeaderSize;
		}));
	}
}

#endif // WITH_TESTS && WITH_OFFSET_TABLE
