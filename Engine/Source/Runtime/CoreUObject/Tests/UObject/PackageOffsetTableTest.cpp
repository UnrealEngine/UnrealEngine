// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"

namespace UE::PackageOffsetTable::Tests
{

////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTableReadPastEndTest, "CoreUObject::FPackageOffsetTableReadPastEnd", "[Core][UObject][PackageOffsetTable]")
{
	// Positioned in the last bytes, where aligning lands past the end: file archives treat that seek as fatal
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(5);
	FMemoryReader Reader(Bytes);
	Reader.Seek(Bytes.Num());
	FPackageOffsetTable Table;
	CHECK_FALSE(Table.Read(Reader));
	CHECK(Reader.Tell() <= Reader.TotalSize());
}

////////////////////////////////////////////////////////////////////////////////
// Blocks are encoded by hand so the read side is also tested at WITH_OFFSET_TABLE 0, where the builder writes nothing.
// Entry bytes: FourCc [0..3], Version [4], EntrySize [5], OffsetHigh [6], SizeHigh [7], OffsetLow [8..11], SizeLow [12..15]
static void AppendEntry(
	TArray<uint8>& Bytes,
	const char (&FourCc)[5],
	uint8 Version,
	uint8 EntrySize,
	FPackageOffsetTable::FSpan Span)
{
	uint8 Entry[16] = {};
	FMemory::Memcpy(Entry, FourCc, 4);
	Entry[4] = Version;
	Entry[5] = EntrySize;
	Entry[6] = uint8(Span.Offset >> 32);
	Entry[7] = uint8(Span.Size >> 32);
	const uint32 OffsetLow = uint32(Span.Offset);
	const uint32 SizeLow = uint32(Span.Size);
	FMemory::Memcpy(Entry + 8, &OffsetLow, sizeof(OffsetLow));
	FMemory::Memcpy(Entry + 12, &SizeLow, sizeof(SizeLow));
	Bytes.Append(Entry, sizeof(Entry));
}

////////////////////////////////////////////////////////////////////////////////
static const char BlockKeys[3][5] = { "AA01", "BB02", "AA01" };
static const FPackageOffsetTable::FSpan BlockSpans[3] = { { 100, 4 }, { 0x12'3456'7890ll, 0x1'0000'0002ll }, { 200, 8 } };

////////////////////////////////////////////////////////////////////////////////
// A primary block holding BlockKeys and BlockSpans, the third row duplicating the first one's FourCC
static TArray<uint8> MakeBlock(int64 OverflowOffset)
{
	TArray<uint8> Bytes;
	AppendEntry(Bytes, "SPOT", 1, 16, { .Offset = OverflowOffset, .Size = 4 * 16 });
	for (int32 Index = 0; Index < 3; ++Index)
	{
		AppendEntry(Bytes, BlockKeys[Index], 0, 0, BlockSpans[Index]);
	}
	return Bytes;
}

////////////////////////////////////////////////////////////////////////////////
static void SetBlockSize(TArray<uint8>& Bytes, uint32 BlockSize)
{
	FMemory::Memcpy(Bytes.GetData() + 12, &BlockSize, sizeof(BlockSize));
}

////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTableViewTest, "CoreUObject::FPackageOffsetTableView", "[Core][UObject][PackageOffsetTable]")
{
	const int64 OverflowOffset = 0x2000;
	const TArray<uint8> Block = MakeBlock(OverflowOffset);

	// The view reads the memory in place, so each case copies its block to a chosen alignment
	alignas(16) uint8 Storage[4 + 4 * 16];
	auto MakeAt = [&Storage](const TArray<uint8>& Bytes, int32 Offset)
	{
		check(Offset + Bytes.Num() <= int32(sizeof(Storage)));
		FMemory::Memcpy(Storage + Offset, Bytes.GetData(), Bytes.Num());
		return FPackageOffsetTableView::Make(MakeMemoryView(Storage + Offset, Bytes.Num()));
	};

	// 4 bytes in: aligned for FEntry, not to 8 or 16
	const FPackageOffsetTableView View = MakeAt(Block, 4);
	REQUIRE(View.IsValid());
	CHECK(View.Num() == 3);
	CHECK(View.GetOverflowOffset() == OverflowOffset);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FPackageOffsetTable::FSlot Slot = View.Get(uint32(Index));
		CHECK(FMemory::Memcmp(Slot.FourCc, BlockKeys[Index], 4) == 0);
		CHECK(Slot.Span.Offset == BlockSpans[Index].Offset);
		CHECK(Slot.Span.Size == BlockSpans[Index].Size);
	}
	CHECK(View.Get(3).Span.Offset < 0);

	const FPackageOffsetTable::FSpan Second = View.Find(FPackageOffsetTable::FFourCc("BB02"));
	CHECK(Second.Offset == BlockSpans[1].Offset);
	CHECK(Second.Size == BlockSpans[1].Size);
	const FPackageOffsetTable::FSpan Duplicated = View.Find(FPackageOffsetTable::FFourCc("AA01"));
	CHECK(Duplicated.Offset == BlockSpans[0].Offset);
	CHECK(Duplicated.Size == BlockSpans[0].Size);
	CHECK(View.Find(FPackageOffsetTable::FFourCc("CC03")).Offset < 0);

	// An empty view has no rows
	{
		const FPackageOffsetTableView Empty;
		CHECK_FALSE(Empty.IsValid());
		CHECK(Empty.Num() == 0);
		CHECK(Empty.GetOverflowOffset() == 0);
		CHECK(Empty.Get(0).Span.Offset < 0);
		CHECK(Empty.Find(FPackageOffsetTable::FFourCc("AA01")).Offset < 0);
	}

	// Unaligned memory, and each malformed block, is not viewed
	CHECK_FALSE(MakeAt(Block, 1).IsValid());
	CHECK_FALSE(MakeAt(Block, 2).IsValid());
	{
		TArray<uint8> Malformed = Block;
		Malformed[0] = 'X';
		CHECK_FALSE(MakeAt(Malformed, 0).IsValid());
	}
	{
		TArray<uint8> Malformed = Block;
		Malformed[4] = 2;
		CHECK_FALSE(MakeAt(Malformed, 0).IsValid());
	}
	{
		TArray<uint8> Malformed = Block;
		Malformed[5] = 8;
		CHECK_FALSE(MakeAt(Malformed, 0).IsValid());
	}
	{
		TArray<uint8> Malformed = Block;
		SetBlockSize(Malformed, 24);
		CHECK_FALSE(MakeAt(Malformed, 0).IsValid());
	}
	{
		TArray<uint8> Malformed = Block;
		SetBlockSize(Malformed, 8);
		CHECK_FALSE(MakeAt(Malformed, 0).IsValid());
	}
	CHECK_FALSE(MakeAt(TArray<uint8>(Block.GetData(), Block.Num() - 1), 0).IsValid());
	CHECK_FALSE(MakeAt(TArray<uint8>(Block.GetData(), 15), 0).IsValid());

	// An unused row counts but is never found
	{
		TArray<uint8> WithUnused;
		AppendEntry(WithUnused, "SPOT", 1, 16, { .Offset = 0, .Size = 3 * 16 });
		AppendEntry(WithUnused, "AA01", 0, 0, BlockSpans[0]);
		AppendEntry(WithUnused, "\0\0\0\0", 0, 0, { .Offset = 0, .Size = 0 });
		const FPackageOffsetTableView UnusedView = MakeAt(WithUnused, 0);
		REQUIRE(UnusedView.IsValid());
		CHECK(UnusedView.Num() == 2);
		CHECK(UnusedView.GetOverflowOffset() == 0);
		CHECK(UnusedView.Find(FPackageOffsetTable::FFourCc("AA01")).Offset == BlockSpans[0].Offset);
		CHECK(UnusedView.Find(FPackageOffsetTable::FFourCc("\0\0\0\0")).Offset < 0);
	}

#if WITH_OFFSET_TABLE
	// The hand-encoded block is the one the builder writes
	{
		FPackageOffsetTableBuilder Builder(3, OverflowOffset);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Builder.AddSpan(FPackageOffsetTable::FFourCc(BlockKeys[Index]), BlockSpans[Index]);
		}
		TArray<uint8> Written;
		FMemoryWriter Writer(Written);
		CHECK(Builder.WritePrimary(Writer) == uint32(Block.Num()));
		CHECK(Written == Block);
	}
#endif
}

#if WITH_OFFSET_TABLE

////////////////////////////////////////////////////////////////////////////////
// The tests write tables through non-cooking archives, which save.PackageOffsetTableEnabled gates
struct FScopedOffsetTableEnabled
{
	FScopedOffsetTableEnabled()
	: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("save.PackageOffsetTableEnabled")))
	{
		check(CVar != nullptr);
		bWasEnabled = CVar->GetBool();
		CVar->Set(true, ECVF_SetByCode);
	}

	~FScopedOffsetTableEnabled()
	{
		CVar->Set(bWasEnabled, ECVF_SetByCode);
	}

	IConsoleVariable*	CVar;
	bool				bWasEnabled = false;
};

////////////////////////////////////////////////////////////////////////////////
static void SpotTest(uint32 FixedNum)
{
	FScopedOffsetTableEnabled TableEnabled;

	// A set of test FourCc codes
	static const char Keys[17][5] = {
		"AA01", "BB02", "CC03", "DD04", "EE05",
		"FF06", "GG07", "HH08", "II09", "JJ10",
		"KK11", "LL12", "MM13", "NN14", "OO15",
		"PP16", "QQ17",
	};

	// Mimic SavePackage2's three-pass layout: dummy header, then the offset
	// table preallocated up-front, then payload, then overflow at the tail,
	// then seek back and rewrite the primary table now that the overflow
	// position is known.
	TArray<uint8> Buffer;
	FMemoryWriter Writer(Buffer);

	FPackageOffsetTableBuilder Builder(FixedNum);

	// Pass 1a: dummy header so the offset table isn't first in the file
	uint32 DummyHeader = 0xdeadbeefu;
	Writer << DummyHeader;

	// Pass 1b: preallocate the primary table; Rows is still empty, so this
	// reserves space whose size depends only on FixedNum
	const uint32 PrimarySize = Builder.WritePrimary(Writer);
	check(PrimarySize > 0);
	const int64 PrimaryOffset = Writer.Tell() - PrimarySize;

	// Pass 2: write the payload, opening spans as we go
	for (const auto& Key : Keys)
	{
		auto Scope = Builder.Open(FPackageOffsetTable::FFourCc(Key), Writer);
		Writer.Serialize(const_cast<char*>(Key), 4);
	}

	// Pass 2 (cont): write overflow at the tail; OverflowOffset now known
	Builder.WriteOverflow(Writer);
	const int64 EndOfFile = Writer.Tell();

	// Pass 3: seek back and rewrite the primary table over the reservation,
	// this time carrying the real rows + overflow pointer
	Writer.Seek(PrimaryOffset);
	const uint32 RewrittenPrimarySize = Builder.WritePrimary(Writer);
	check(RewrittenPrimarySize == PrimarySize);
	Writer.Seek(EndOfFile);

	// Read
	FMemoryReader Reader(Buffer);
	Reader.Seek(PrimaryOffset);

	FPackageOffsetTable Table;
	const bool bOk = Table.Read(Reader);
	check(bOk);

	for (const auto& Key : Keys)
	{
		const FPackageOffsetTable::FSpan Span = Table.Find(FPackageOffsetTable::FFourCc(Key));
		check(bool(Span));
		check(Span.Size == 4);

		char Content[4] = {};
		Reader.Seek(Span.Offset);
		Reader.Serialize(Content, 4);
		check(FMemory::Memcmp(Content, Key, 4) == 0);
	}
}

TEST_CASE_NAMED(FPackageOffsetTableTestBasic, "CoreUObject::FPackageOffsetTable", "[Core][UObject][PackageOffsetTable]")
{
	SpotTest(1);
	SpotTest(8);
	SpotTest(16);
	SpotTest(32);
}

////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTableMalformedTest, "CoreUObject::FPackageOffsetTableMalformed", "[Core][UObject][PackageOffsetTable]")
{
	FScopedOffsetTableEnabled TableEnabled;

	// A valid table with two rows after a dummy header, laid out like SavePackage does
	TArray<uint8> Valid;
	int32 Base = 0;
	{
		FMemoryWriter Writer(Valid);
		FPackageOffsetTableBuilder Builder(4);
		uint32 DummyHeader = 0xdeadbeefu;
		Writer << DummyHeader;
		const uint32 PrimarySize = Builder.WritePrimary(Writer);
		Base = int32(Writer.Tell() - PrimarySize);
		static const char Keys[2][5] = { "AA01", "BB02" };
		for (const auto& Key : Keys)
		{
			auto Scope = Builder.Open(FPackageOffsetTable::FFourCc(Key), Writer);
			Writer.Serialize(const_cast<char*>(Key), 4);
		}
		Builder.WriteOverflow(Writer);
		const int64 End = Writer.Tell();
		Writer.Seek(Base);
		Builder.WritePrimary(Writer);
		Writer.Seek(End);
	}

	auto ReadAt = [Base](const TArray<uint8>& Bytes)
	{
		FMemoryReader Reader(Bytes);
		Reader.Seek(Base);
		FPackageOffsetTable Table;
		return Table.Read(Reader);
	};
	CHECK(ReadAt(Valid));

	// Header bytes: FourCc [0..3], Version [4], EntrySize [5], OffsetHigh [6], SizeHigh [7], OffsetLow [8..11], SizeLow [12..15]

	// Zero entry size: GetNumRows used to divide by it
	{
		TArray<uint8> Bytes = Valid;
		Bytes[Base + 5] = 0;
		CHECK_FALSE(ReadAt(Bytes));
	}

	// Row count far beyond the archive: used to reserve gigabytes
	{
		TArray<uint8> Bytes = Valid;
		const uint32 HugeSizeLow = 0xfffffff0u;
		FMemory::Memcpy(Bytes.GetData() + Base + 12, &HugeSizeLow, sizeof(HugeSizeLow));
		Bytes[Base + 7] = 0xff;
		CHECK_FALSE(ReadAt(Bytes));
	}

	// Overflow pointing back at the block itself: used to loop forever
	{
		TArray<uint8> Bytes = Valid;
		const uint32 SelfOffset = uint32(Base);
		FMemory::Memcpy(Bytes.GetData() + Base + 8, &SelfOffset, sizeof(SelfOffset));
		CHECK_FALSE(ReadAt(Bytes));
	}

	// Truncated in the middle of the rows
	{
		TArray<uint8> Bytes = Valid;
		Bytes.SetNum(Base + 20);
		CHECK_FALSE(ReadAt(Bytes));
	}
}

////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTablePrimaryOverflowTest, "CoreUObject::FPackageOffsetTablePrimaryOverflow", "[Core][UObject][PackageOffsetTable]")
{
	FScopedOffsetTableEnabled TableEnabled;

	// One primary row and two overflow rows; HeaderEnd stands for the end of a package header that the overflow block follows
	static const char Keys[3][5] = { "AA01", "BB02", "CC03" };
	TArray<uint8> Bytes;
	int64 Base = 0;
	int64 HeaderEnd = 0;
	{
		FMemoryWriter Writer(Bytes);
		FPackageOffsetTableBuilder Builder(1);
		uint32 DummyHeader = 0xdeadbeefu;
		Writer << DummyHeader;
		const uint32 PrimarySize = Builder.WritePrimary(Writer);
		Base = Writer.Tell() - PrimarySize;
		HeaderEnd = Writer.Tell();
		for (const auto& Key : Keys)
		{
			auto Scope = Builder.Open(FPackageOffsetTable::FFourCc(Key), Writer);
			Writer.Serialize(const_cast<char*>(Key), 4);
		}
		Builder.WriteOverflow(Writer);
		const int64 End = Writer.Tell();
		Writer.Seek(Base);
		Builder.WritePrimary(Writer);
		Writer.Seek(End);
	}

	// ReadPrimary needs only the header; Read fails there because the overflow block is out of reach
	{
		TArray<uint8> HeaderBytes(Bytes.GetData(), int32(HeaderEnd));
		FMemoryReader Reader(HeaderBytes);
		Reader.Seek(Base);
		FPackageOffsetTable Table;
		CHECK_FALSE(Table.Read(Reader));
		Reader.Seek(Base);
		REQUIRE(Table.ReadPrimary(Reader));
		CHECK(Table.Num() == 1);
		CHECK(Table.GetPrimaryNum() == 1);
		CHECK(Table.GetOverflowOffset() >= HeaderEnd);
		CHECK(bool(Table.Find(FPackageOffsetTable::FFourCc(Keys[0]))));
		CHECK_FALSE(bool(Table.Find(FPackageOffsetTable::FFourCc(Keys[1]))));
	}

	// RelocateOverflow moves the overflow rows only, and the rewritten block reads back
	{
		FMemoryReader Reader(Bytes);
		Reader.Seek(Base);
		FPackageOffsetTable Table;
		REQUIRE(Table.Read(Reader));
		REQUIRE(Table.Num() == 3);

		FPackageOffsetTableBuilder Builder(Table);
		REQUIRE(Builder.CanRewrite());
		const int64 Delta = 100;
		Builder.RelocateOverflow(Delta);
		FMemoryWriter Writer(Bytes);
		Builder.WriteOverflow(Writer);

		FMemoryReader Rereader(Bytes);
		Rereader.Seek(Base);
		FPackageOffsetTable Relocated;
		REQUIRE(Relocated.Read(Rereader));
		REQUIRE(Relocated.Num() == 3);
		CHECK(Relocated.Get(0).Span.Offset == Table.Get(0).Span.Offset);
		CHECK(Relocated.Get(1).Span.Offset == Table.Get(1).Span.Offset + Delta);
		CHECK(Relocated.Get(2).Span.Offset == Table.Get(2).Span.Offset + Delta);
		CHECK(Relocated.Get(2).Span.Size == 4);
	}
}

////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTableKnownRuntimeTest, "CoreUObject::FPackageOffsetTableKnownRuntime", "[Core][UObject][PackageOffsetTable]")
{
	CHECK(FPackageOffsetTable::IsKnownRuntimeFourCc(FPackageOffsetTable::FFourCc("ness")));
	CHECK(FPackageOffsetTable::IsKnownRuntimeFourCc(FPackageOffsetTable::FFourCc("test")));
	CHECK_FALSE(FPackageOffsetTable::IsKnownRuntimeFourCc(FPackageOffsetTable::FFourCc("uexp")));
	CHECK_FALSE(FPackageOffsetTable::IsKnownRuntimeFourCc(FPackageOffsetTable::FFourCc("stmd")));
}


////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTablePaddingTest, "CoreUObject::FPackageOffsetTablePadding", "[Core][UObject][PackageOffsetTable]")
{
	FScopedOffsetTableEnabled TableEnabled;

	// Spare capacity holding garbage stands for reused memory: the alignment gaps before both blocks must be written as zeros
	TArray<uint8> Bytes;
	Bytes.Init(0xcd, 256);
	Bytes.SetNum(5, EAllowShrinking::No);
	FMemoryWriter Writer(Bytes);
	Writer.Seek(Bytes.Num());

	FPackageOffsetTableBuilder Builder(1);
	const uint32 PrimarySize = Builder.WritePrimary(Writer);
	const int64 PrimaryOffset = Writer.Tell() - PrimarySize;
	REQUIRE(PrimaryOffset == 8);
	CHECK(Bytes[5] == 0);
	CHECK(Bytes[6] == 0);
	CHECK(Bytes[7] == 0);

	static const char Keys[2][5] = { "AA01", "BB02" };
	for (const auto& Key : Keys)
	{
		auto Scope = Builder.Open(FPackageOffsetTable::FFourCc(Key), Writer);
		Writer.Serialize(const_cast<char*>(Key), 3);
	}
	const int64 PayloadEnd = Writer.Tell();
	Builder.WriteOverflow(Writer);
	const int64 OverflowOffset = Builder.GetOverflowOffset();
	REQUIRE(OverflowOffset > PayloadEnd);
	CHECK(OverflowOffset % alignof(uint32) == 0);
	for (int64 Index = PayloadEnd; Index < OverflowOffset; ++Index)
	{
		CHECK(Bytes[int32(Index)] == 0);
	}
}

////////////////////////////////////////////////////////////////////////////////
TEST_CASE_NAMED(FPackageOffsetTableAddSpanTest, "CoreUObject::FPackageOffsetTableAddSpan", "[Core][UObject][PackageOffsetTable]")
{
	// No FScopedOffsetTableEnabled: a table of added spans writes regardless of save.PackageOffsetTableEnabled
	const FPackageOffsetTable::FSpan Spans[2] = { { 100, 4 }, { 0x12'3456'7890ll, 0x1'0000'0002ll } };
	static const char Keys[2][5] = { "AA01", "BB02" };
	const int64 OverflowOffset = 0x2000;

	FPackageOffsetTableBuilder Builder(2, OverflowOffset);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Builder.AddSpan(FPackageOffsetTable::FFourCc(Keys[Index]), Spans[Index]);
	}

	// The primary block holds exactly the added rows and points at the given overflow block
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	uint32 DummyHeader = 0xdeadbeefu;
	Writer << DummyHeader;
	const uint32 PrimarySize = Builder.WritePrimary(Writer);
	CHECK(PrimarySize == Builder.GetPrimarySize());
	CHECK(PrimarySize == 3 * 16);

	FMemoryReader Reader(Bytes);
	Reader.Seek(Bytes.Num() - PrimarySize);
	FPackageOffsetTable Table;
	REQUIRE(Table.ReadPrimary(Reader));
	CHECK(Table.GetPrimaryNum() == 2);
	CHECK(Table.GetOverflowOffset() == OverflowOffset);
	REQUIRE(Table.Num() == 2);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const FPackageOffsetTable::FSpan Span = Table.Find(FPackageOffsetTable::FFourCc(Keys[Index]));
		CHECK(Span.Offset == Spans[Index].Offset);
		CHECK(Span.Size == Spans[Index].Size);
	}
}

#endif // WITH_OFFSET_TABLE

} // namespace UE::PackageOffsetTable::Tests

#endif // WITH_TESTS
