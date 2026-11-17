// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageOffsetTableBuilder.h"

#include "HAL/IConsoleManager.h"
#include "HAL/Platform.h"
#include "Serialization/Archive.h"
#include "Templates/AlignmentTemplates.h"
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
FPackageOffsetTable::FFourCc::FFourCc(const char (&FourCc)[FFourCc::CcNum])
{
	std::memcpy(Value, FourCc, sizeof(Value));
}

////////////////////////////////////////////////////////////////////////////////
// Cooks record only these: the structural rows describe the cooked .uasset layout, which does not ship
static const FPackageOffsetTable::FFourCc GKnownRuntimeFourCcs[] = {
	"ness",
#if WITH_TESTS
	"test",
#endif
};

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::IsKnownRuntimeFourCc(FFourCc FourCc)
{
	for (const FFourCc& Known : GKnownRuntimeFourCcs)
	{
		if (std::memcmp(Known.Value, FourCc.Value, sizeof(Known.Value)) == 0)
		{
			return true;
		}
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FPackageOffsetTable() = default;
FPackageOffsetTable::~FPackageOffsetTable() = default;
FPackageOffsetTable::FPackageOffsetTable(const FPackageOffsetTable& Rhs) = default;
FPackageOffsetTable::FPackageOffsetTable(FPackageOffsetTable&& Rhs) = default;
FPackageOffsetTable& FPackageOffsetTable::operator = (const FPackageOffsetTable& Rhs) = default;
FPackageOffsetTable& FPackageOffsetTable::operator = (FPackageOffsetTable&& Rhs) = default;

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
	return ReadBlocks(Archive, false);
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::ReadPrimary(FArchive& Archive)
{
	return ReadBlocks(Archive, true);
}

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTable::ReadBlocks(FArchive& Archive, bool bPrimaryOnly)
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

		if (bPrimaryOnly)
		{
			return Return(true);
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



////////////////////////////////////////////////////////////////////////////////
/** A block where it lies in package memory: the header entry, which holds the row count, then the rows */
struct FPackageOffsetTable::FBlock
{
	const FHeader&			GetHeader() const;
	TConstArrayView<FRow>	GetRows() const;
};

////////////////////////////////////////////////////////////////////////////////
const FPackageOffsetTable::FHeader& FPackageOffsetTable::FBlock::GetHeader() const
{
	return *reinterpret_cast<const FHeader*>(this);
}

////////////////////////////////////////////////////////////////////////////////
TConstArrayView<FPackageOffsetTable::FRow> FPackageOffsetTable::FBlock::GetRows() const
{
	return MakeArrayView(reinterpret_cast<const FRow*>(this) + 1, int32(GetHeader().GetNumRows()));
}



////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableView FPackageOffsetTableView::Make(FMemoryView Memory)
{
	// The block is read in place, so the in-memory entry must be the serialized one
	static_assert(sizeof(FPackageOffsetTable::FEntry) == 16);
	static_assert(PLATFORM_LITTLE_ENDIAN);

	if (Memory.GetSize() < sizeof(FPackageOffsetTable::FHeader) || !IsAligned(Memory.GetData(), alignof(FPackageOffsetTable::FEntry)))
	{
		return {};
	}

	const FPackageOffsetTable::FBlock* Block = static_cast<const FPackageOffsetTable::FBlock*>(Memory.GetData());
	const FPackageOffsetTable::FHeader& Header = Block->GetHeader();
	if (!Header.IsValid() || Header.Version != OffsetTableVersion)
	{
		return {};
	}
	if (!Header.IsLayoutValid(int64(Memory.GetSize() - sizeof(Header))))
	{
		return {};
	}

	FPackageOffsetTableView View;
	View.Block = Block;
	return View;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FPackageOffsetTableView::Num() const
{
	return Block != nullptr ? Block->GetHeader().GetNumRows() : 0;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FSlot FPackageOffsetTableView::Get(uint32 Index) const
{
	FPackageOffsetTable::FSlot Ret = {};
	if (Index >= Num())
	{
		return Ret;
	}

	const FPackageOffsetTable::FRow& Row = Block->GetRows()[Index];
	Ret = { .Span = { .Offset = Row.GetOffset(), .Size = Row.GetSize() } };
	std::memcpy(&Ret.FourCc, Row.FourCc, sizeof(Ret.FourCc));
	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTable::FSpan FPackageOffsetTableView::Find(FPackageOffsetTable::FFourCc FourCc) const
{
	if (Block == nullptr)
	{
		return {};
	}

	for (const FPackageOffsetTable::FRow& Row : Block->GetRows())
	{
		if (Row.IsValid() && std::memcmp(Row.FourCc, FourCc.Value, sizeof(Row.FourCc)) == 0)
		{
			return { .Offset = Row.GetOffset(), .Size = Row.GetSize() };
		}
	}

	return {};
}

////////////////////////////////////////////////////////////////////////////////
int64 FPackageOffsetTableView::GetOverflowOffset() const
{
	return Block != nullptr ? Block->GetHeader().GetOverflowOffset() : 0;
}



#if WITH_OFFSET_TABLE

////////////////////////////////////////////////////////////////////////////////
static bool GPackageOffsetTableEnabled = false;
static FAutoConsoleVariableRef CVar_PackageOffsetTableEnabled(
	TEXT("save.PackageOffsetTableEnabled"),
	GPackageOffsetTableEnabled,
	TEXT("Enables the writing of an offset table when saving packages")
);

////////////////////////////////////////////////////////////////////////////////
static bool GCookRuntimePackageOffsetTable = false;
static FAutoConsoleVariableRef CVar_CookRuntimePackageOffsetTable(
	TEXT("cook.RuntimePackageOffsetTable"),
	GCookRuntimePackageOffsetTable,
	TEXT("Enables the writing of an offset table in cooked packages, which carries their runtime sections to the Zen offset table")
);

////////////////////////////////////////////////////////////////////////////////
bool FPackageOffsetTableBuilder::IsCookedTableEnabled()
{
	return GCookRuntimePackageOffsetTable;
}

////////////////////////////////////////////////////////////////////////////////
static void WriteAlignmentPadding(FArchive& Archive, int64 Alignment)
{
	// Written rather than seeked over: a seek past the end of a memory writer leaves the gap uninitialized, so saved bytes
	// would not be deterministic
	const int64 Pos = Archive.Tell();
	const int64 PadSize = Align(Pos, Alignment) - Pos;
	uint8 Zeros[8] = {};
	check(PadSize < int64(sizeof(Zeros)));
	Archive.Serialize(Zeros, PadSize);
}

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
FPackageOffsetTableBuilder::FPackageOffsetTableBuilder(uint32 InPrimaryNum, int64 InOverflowOffset)
: bFromRead(true)
{
	PrimaryNum = InPrimaryNum;
	OverflowOffset = InOverflowOffset;
	Rows.Reserve(InPrimaryNum);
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
bool FPackageOffsetTableBuilder::IsEnabled(const FArchive& Archive) const
{
	if (bFromRead)
	{
		return true;
	}
	return Archive.IsCooking() ? IsCookedTableEnabled() : GPackageOffsetTableEnabled;
}

////////////////////////////////////////////////////////////////////////////////
FPackageOffsetTableBuilder::FSpanScope FPackageOffsetTableBuilder::Open(FFourCc FourCc, FArchive& Archive)
{
	if (!IsEnabled(Archive))
	{
		return {};
	}

	if (Archive.IsCooking() && !IsKnownRuntimeFourCc(FourCc))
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
void FPackageOffsetTableBuilder::AddSpan(FFourCc FourCc, FSpan Span)
{
	// Only the primary block is built: the overflow block this table points at stays where it is
	check(bFromRead && uint32(Rows.Num()) < PrimaryNum);
	check(Span.Offset >= 0 && (Span.Offset & 0xffff'ff00'0000'0000ll) == 0);
	check(Span.Size >= 0 && (Span.Size & 0xffff'ff00'0000'0000ll) == 0);

	FRow Row = {};
	std::memcpy(Row.FourCc, FourCc.Value, sizeof(Row.FourCc));
	Row.OffsetHigh = uint8(Span.Offset >> 32);
	Row.OffsetLow = uint32(Span.Offset);
	Row.SizeHigh = uint8(Span.Size >> 32);
	Row.SizeLow = uint32(Span.Size);
	Rows.Add(Row);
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
	if (!IsEnabled(Archive))
	{
		return 0;
	}

	WriteAlignmentPadding(Archive, alignof(FHeader));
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
	if (!IsEnabled(Archive))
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
		WriteAlignmentPadding(Archive, alignof(FHeader));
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
void FPackageOffsetTableBuilder::RelocateOverflow(int64 OffsetDelta)
{
	TArrayView<FRow> RowsView(Rows);
	for (FRow& Row : RowsView.Mid(PrimaryNum))
	{
		int64 Offset = Row.GetOffset() + OffsetDelta;
		check(Offset >= 0 && (Offset & 0xffff'ff00'0000'0000ll) == 0);
		Row.OffsetHigh = uint8(Offset >> 32);
		Row.OffsetLow = uint32(Offset);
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


#endif // WITH_OFFSET_TABLE
