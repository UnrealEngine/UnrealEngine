// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"

#include "HAL/IConsoleManager.h"
#include "HAL/Platform.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/SavePackage/SaveContext.h"

////////////////////////////////////////////////////////////////////////////////
static constexpr uint32 OffsetTableMagic		= 0x54'4f'50'53;
static constexpr uint32 OffsetTableVersion		= 1;



////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FEntry
{
	uint8				FourCc[FFourCc::CcNum];
	union {
		struct {		/* header */
			uint8		Version;
			uint8		EntrySize;
		};
		struct {		/* row */
			uint16		Reserved;
		};
	};
	uint8				OffsetHigh;
	uint8				SizeHigh;
	uint32				OffsetLow;
	uint32				SizeLow;
	void				ReadWrite(FArchive& Archive);

protected:
	int64				GetOffset() const;
	int64				GetSize() const;
};

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTable::FEntry::ReadWrite(FArchive& Archive)
{
	static_assert(alignof(FEntry) <= alignof(uint32));

	Archive.Serialize(FourCc, sizeof(FourCc));
	Archive << Reserved;
	Archive << OffsetHigh;
	Archive << SizeHigh;
	Archive << OffsetLow;
	Archive << SizeLow;
}

////////////////////////////////////////////////////////////////////////////////
int64 FPackageOffsetTable::FEntry::GetOffset() const
{
	int64 Ret = int64(OffsetHigh) << 32;
	Ret |= OffsetLow;
	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
int64 FPackageOffsetTable::FEntry::GetSize() const
{
	int64 Ret = int64(SizeHigh) << 32;
	Ret |= SizeLow;
	return Ret;
}



////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FRow
	: public FEntry
{
	using FEntry::GetOffset;
	using FEntry::GetSize;
	bool IsValid() const;
};

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::FRow::IsValid() const
{
	uint32 Zero = 0;
	return std::memcmp(FourCc, &Zero, sizeof(FourCc)) != 0;
}



////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FHeader
	: public FEntry
{
				FHeader() = default;
				FHeader(uint32 RowNum);
	bool		IsValid() const;
	bool		IsLayoutValid(int64 RemainingBytes) const;
	int64		GetOverflowOffset() const	{ return GetOffset(); }
	uint32		GetNumRows() const;
};

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FHeader::FHeader(uint32 RowNum)
{
	static_assert(PLATFORM_LITTLE_ENDIAN);
	std::memcpy(FourCc, &OffsetTableMagic, sizeof(FourCc));
	EntrySize = sizeof(FEntry);
	Version = OffsetTableVersion;
	SizeHigh = 0;
	SizeLow = (RowNum + 1) * sizeof(FEntry);
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::FHeader::IsValid() const
{
	uint32 Magic;
	std::memcpy(&Magic, FourCc, sizeof(FourCc));
	return Magic == OffsetTableMagic;
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::FHeader::IsLayoutValid(int64 RemainingBytes) const
{
	// Header fields come from the file. Rows are fixed size, so the block must be the header plus a whole number of rows that
	// fit in what is left of the archive; GetNumRows relies on this and asserts otherwise.
	const int64 EntryBytes = int64(sizeof(FEntry));
	const int64 BlockBytes = FEntry::GetSize();
	return EntrySize == sizeof(FEntry)
		&& BlockBytes >= EntryBytes
		&& BlockBytes % EntryBytes == 0
		&& BlockBytes - EntryBytes <= RemainingBytes;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FPackageOffsetTable::FHeader::GetNumRows() const
{
	check(EntrySize > 0);
	check(FEntry::GetSize() >= EntrySize);
	uint32 Ret = uint32(FEntry::GetSize() / EntrySize);
	return Ret - 1;
}



////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FFourCc::FFourCc(const char (&FourCc)[FFourCc::CcNum + 1])
{
	std::memcpy(Value, FourCc, sizeof(Value));
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FPackageOffsetTable() = default;
FPackageOffsetTable::~FPackageOffsetTable() = default;

////////////////////////////////////////////////////////////////////////////////
uint32 FPackageOffsetTable::Num() const
{
	return uint32(Rows.Num());
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FSlot FPackageOffsetTable::Get(uint32 Index) const
{
	static_assert(sizeof(FSlot::FourCc) == sizeof(FRow::FourCc));

	FSlot Ret = {};

	if (Index >= Num())
	{
		return Ret;
	}

	const FRow& Row = Rows[Index];
	Ret = { .Span = { .Offset = Row.GetOffset(), .Size = Row.GetSize() } };
	std::memcpy(&Ret.FourCc, Row.FourCc, sizeof(Ret.FourCc));
	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FSpan FPackageOffsetTable::Find(FFourCc FourCc) const
{
	for (const FRow& Row : Rows)
	{
		if (std::memcmp(Row.FourCc, FourCc.Value, sizeof(Row.FourCc)) != 0)
		{
			continue;
		}

		int64 Offset = Row.GetOffset();
		int64 Size = Row.GetSize();
		return { .Offset = Offset, .Size = Size };
	}

	return {};
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::Read(FArchive& Archive)
{
	Reset();

	const int64 AlignedStart = Align(Archive.Tell(), alignof(FHeader));
	if (AlignedStart > Archive.TotalSize())
	{
		return false;
	}
	Archive.Seek(AlignedStart);

	auto Return = [this, &Archive, StartPos=Archive.Tell()] (bool bValue)
	{
		if (!bValue)
		{
			Reset();
			Archive.Seek(StartPos);
		}
		return bValue;
	};

	bool bIsPrimary = true;
	while (true)
	{
		if (int64 Remaining = Archive.TotalSize() - Archive.Tell(); Remaining < int64(sizeof(FHeader)))
		{
			return Return(false);
		}

		const int64 HeaderStart = Archive.Tell();
		FHeader Header;
		Header.ReadWrite(Archive);
		if (!Header.IsValid())
		{
			return Return(false);
		}
		if (!Header.IsLayoutValid(Archive.TotalSize() - Archive.Tell()))
		{
			return Return(false);
		}

		uint32 NumRows = Header.GetNumRows();
		if (bIsPrimary)
		{
			PrimaryNum = NumRows;
			OverflowOffset = Header.GetOverflowOffset();
			bIsPrimary = false;
		}
		else
		{
			++OverflowBlockNum;
			OverflowRowNum += NumRows;
		}
		Rows.Reserve(Rows.Num() + NumRows);

		FRow Row;
		for (uint32 i = 0; i < NumRows; ++i)
		{
			Row.ReadWrite(Archive);
			if (Row.IsValid())
			{
				Rows.Add(Row);
			}
		}
		if (Archive.IsError())
		{
			return Return(false);
		}

		if (int64 NextOffset = Header.GetOverflowOffset(); NextOffset)
		{
			// Overflow blocks are written after everything they follow, so a valid chain only moves forward; this also bounds the loop
			if (NextOffset <= HeaderStart || NextOffset >= Archive.TotalSize())
			{
				return Return(false);
			}
			Archive.Seek(NextOffset);
			continue;
		}

		return Return(true);
	};
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTable::Reset()
{
	Rows.Reset();
	OverflowOffset = 0;
	PrimaryNum = 0;
	OverflowBlockNum = 0;
	OverflowRowNum = 0;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FPackageOffsetTable::GetPrimaryNum() const
{
	return PrimaryNum;
}

////////////////////////////////////////////////////////////////////////////////
int64 FPackageOffsetTable::GetOverflowOffset() const
{
	return OverflowOffset;
}

#if WITH_TESTS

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

#endif // WITH_TESTS



#if WITH_OFFSET_TABLE

////////////////////////////////////////////////////////////////////////////////
static bool GPackageOffsetTableEnabled = false;
static FAutoConsoleVariableRef CVar_PackageOffsetTableEnabled(
	TEXT("save.PackageOffsetTableEnabled"),
	GPackageOffsetTableEnabled,
	TEXT("Enables the writing of an offset table when saving packages")
);

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FSpanScope::~FSpanScope()
{
	if (Index == INDEX_NONE)
	{
		return;
	}

	if (bNoDiscard)
	{
		Table->Close(*this, *Archive);
		return;
	}

	Table->CloseOrDiscard(*this, *Archive);
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FSpanScope::FSpanScope(FSpanScope&& Rhs)
{
	Swap(Table, Rhs.Table);
	Swap(Archive, Rhs.Archive);
	Swap(Index, Rhs.Index);
	Swap(bNoDiscard, Rhs.bNoDiscard);
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FSpanScope&& FPackageOffsetTableBuilder::FSpanScope::NoDiscard() &&
{
	bNoDiscard = true;
	return MoveTemp(*this);
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FPackageOffsetTableBuilder(uint32 InPrimaryNum)
{
	PrimaryNum = InPrimaryNum;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FPackageOffsetTableBuilder(const FPackageOffsetTable& ReadTable)
: FPackageOffsetTable(ReadTable)
, bFromRead(true)
{
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTableBuilder::CanRewrite() const
{
	check(bFromRead);

	// The layout WriteOverflow reproduces: every primary slot used and at most one overflow block holding exactly the remaining
	// rows, so each block is rewritten over itself at its original size
	if (OverflowBlockNum == 0)
	{
		return true;
	}
	return OverflowBlockNum == 1 && uint32(Rows.Num()) == PrimaryNum + OverflowRowNum;
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTableBuilder::IsEnabled() const
{
	return bFromRead || GPackageOffsetTableEnabled;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FSpanScope FPackageOffsetTableBuilder::Open(FFourCc FourCc, FArchive& Archive)
{
	if (!IsEnabled())
	{
		return {};
	}

	// A table started from a read one is rewritten over the original blocks, so it cannot grow
	check(!bFromRead);

	check(bIsOpen == false);
	bIsOpen = true;

	int32 Index = Rows.Num();

	int64 Pos = Archive.Tell();
	check((Pos & 0xffff'ff00'0000'0000ll) == 0);
	FRow Row = {};
	Row.OffsetHigh = uint8(Pos >> 32);
	Row.OffsetLow = uint32(Pos);
	std::memcpy(Row.FourCc, FourCc.Value, sizeof(Row.FourCc));
	Rows.Add(Row);

	FSpanScope Ret;
	Ret.Table = this;
	Ret.Archive = &Archive;
	Ret.Index = Index;
	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::Close(const FSpanScope& OpenSpan, FArchive& Archive)
{
	check(OpenSpan.Index < uint32(Rows.Num()));
	check(&Archive != nullptr);

	check(bIsOpen == true);
	bIsOpen = false;
	
	FRow& Row = Rows[OpenSpan.Index];

	int64 Size = Archive.Tell() - Row.GetOffset();
	check((Size & 0xffff'ff00'0000'0000ll) == 0);

	Row.SizeLow = uint32(Size);
	Row.SizeHigh = uint8(Size >> 32);
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::Discard(const FSpanScope& OpenSpan)
{
	check(OpenSpan.Index + 1 == Rows.Num());

	check(bIsOpen == true);
	bIsOpen = false;

	Rows.Pop();
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::CloseOrDiscard(const FSpanScope& OpenSpan, FArchive& Archive)
{
	check(OpenSpan.Index < uint32(Rows.Num()));

	FRow& Row = Rows[OpenSpan.Index];
	int64 Size = Archive.Tell() - Row.GetOffset();
	if (Size == 0)
	{
		return Discard(OpenSpan);
	}

	Close(OpenSpan, Archive);
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::WriteRows(FArchive& Archive, TConstArrayView<FRow> RowsView) const
{
	for (const FRow& Row : RowsView)
	{
		FRow(Row).ReadWrite(Archive);
	}
}

////////////////////////////////////////////////////////////////////////////////
uint32 FPackageOffsetTableBuilder::WritePrimary(FArchive& Archive)
{
	if (!IsEnabled())
	{
		return 0;
	}

	// Align to uint32 before writing the table
	Archive.Seek(Align(Archive.Tell(), alignof(FHeader)));
	int64 TableStart = Archive.Tell();

	FHeader Header(PrimaryNum);
	Header.OffsetHigh = uint8(OverflowOffset >> 32ll);
	Header.OffsetLow = uint32(OverflowOffset);
	Header.ReadWrite(Archive);

	TConstArrayView<FRow> RowsView(Rows);
	RowsView = RowsView.Left(PrimaryNum);

	WriteRows(Archive, RowsView);

	for (uint32 i = RowsView.Num(); i < PrimaryNum; ++i)
	{
		FRow{}.ReadWrite(Archive);
	}

	return uint32(Archive.Tell() - TableStart);
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::WriteOverflow(FArchive& Archive)
{
	if (!IsEnabled())
	{
		return;
	}

	TConstArrayView<FRow> RowsView(Rows);
	RowsView = RowsView.Mid(PrimaryNum);
	if (RowsView.IsEmpty())
	{
		return;
	}

	if (bFromRead)
	{
		// The block keeps its place relative to what precedes it, which may have moved by any amount; readers do not align to it
		check(OverflowOffset > 0);
		Archive.Seek(OverflowOffset);
	}
	else
	{
		Archive.Seek(Align(Archive.Tell(), alignof(uint32)));
		OverflowOffset = Archive.Tell();
	}

	FHeader Header(RowsView.Num());
	Header.OffsetHigh = 0;
	Header.OffsetLow = 0;
	Header.ReadWrite(Archive);

	WriteRows(Archive, RowsView);
}

////////////////////////////////////////////////////////////////////////////////
uint32 FPackageOffsetTableBuilder::GetPrimarySize() const
{
	return (PrimaryNum + 1) * sizeof(FEntry);
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::Relocate(int64 OffsetFrom, int64 OffsetDelta)
{
	if (OffsetDelta == 0)
	{
		return;
	}

	for (FRow& Row : Rows)
	{
		int64 Offset = Row.GetOffset();
		if (Offset > OffsetFrom)
		{
			Offset += OffsetDelta;
			check((Offset & 0xffff'ff00'0000'0000ll) == 0);
			Row.OffsetHigh = uint8(Offset >> 32);
			Row.OffsetLow = uint32(Offset);
		}
	}

	if (OverflowOffset > OffsetFrom)
	{
		OverflowOffset += OffsetDelta;
	}
}

////////////////////////////////////////////////////////////////////////////////
void FPackageOffsetTableBuilder::GrowSpansAt(int64 Offset, int64 SizeDelta)
{
	if (SizeDelta == 0)
	{
		return;
	}

	for (FRow& Row : Rows)
	{
		int64 SpanOffset = Row.GetOffset();
		int64 SpanSize = Row.GetSize();
		if (SpanOffset <= Offset && Offset < SpanOffset + SpanSize)
		{
			SpanSize += SizeDelta;
			check(SpanSize >= 0 && (SpanSize & 0xffff'ff00'0000'0000ll) == 0);
			Row.SizeHigh = uint8(SpanSize >> 32);
			Row.SizeLow = uint32(SpanSize);
		}
	}
}



#if WITH_TESTS

////////////////////////////////////////////////////////////////////////////////
static void SpotTest(uint32 FixedNum)
{
	bool EnableStateRestore = GPackageOffsetTableEnabled;
	GPackageOffsetTableEnabled = true;
	ON_SCOPE_EXIT { GPackageOffsetTableEnabled = EnableStateRestore; };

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
	bool EnableStateRestore = GPackageOffsetTableEnabled;
	GPackageOffsetTableEnabled = true;
	ON_SCOPE_EXIT { GPackageOffsetTableEnabled = EnableStateRestore; };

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

#endif // WITH_TESTS

#endif // WITH_OFFSET_TABLE
