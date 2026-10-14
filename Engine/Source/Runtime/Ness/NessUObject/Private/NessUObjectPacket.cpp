// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessLinker.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectPacketInternal.h"
#include "NessWrite.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "UObject/LinkerLoad.h"
#include "UObject/LinkerSave.h"
#include "UObject/OverridableManager.h"
#include "UObject/PackageOffsetTable.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
bool			ShouldSavePartialExports();


////////////////////////////////////////////////////////////////////////////////
enum ENessMarker : uint32
{
	Open	= 0x524d524d,
	Close	= 0x726d726d,
};

static const FPackageOffsetTable::FFourCc PacketSpotFourCc("ness");

////////////////////////////////////////////////////////////////////////////////
FUObjectPacket CreateUObjectPacket(const FLinkerSave& LinkerSave)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreateUObjectPacket);

	SchemaBindPendingDataDefinedTypes();

	FLinkerPropertyBatch Properties(LinkerSave);
	FLinkerPropertyBindings Customs(Properties, GUE.Customs);
	FBatchSaver BatchSaver(Customs.Overlay, LinkerSave.ExportMap.Num());
	FUnsupportedStructCache Cache(GUE.UnsupportedStructs, Customs.Overlay, GUE.Schemas);

	for (const FObjectExport& Export : LinkerSave.ExportMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SaveExport);

		if (UField* Field = Cast<UField>(Export.Object))
		{
			check(!FOverridableManager::Get().GetOverriddenProperties(Export.Object));
			const UClass* Class = FindEffectiveClass(Field->GetClass());
			checkf(Class, TEXT("UStruct and UEnum are custom bound so every field class has an effective class"));
			const FBindId Id = GUEIds.Indexer.IndexBindId(IndexType(Class));
			if (UStruct* Struct = Cast<UStruct>(Field))
			{
				CacheParametricProperties(Struct);
				BatchSaver.SaveStructMeta(Id, Struct);
			}
			else
			{
				BatchSaver.SaveEnumMeta(Id, CastChecked<UEnum>(Field));
			}
			continue;
		}

		const UClass* Class = FindEffectiveClass(Export.Object->GetClass());
		if (!Class)
		{
			FBindId Id = GUEIds.Indexer.IndexBindId(IndexType(Export.Object->GetClass()));
			BatchSaver.Skip(Id, Export.Object);
			continue;
		}
		FBindId Id = GUEIds.Indexer.IndexBindId(IndexType(Class));
		check(GUE.Schemas.FindStruct(Id));
		if (!ShouldSavePartialExports() && Cache.IsUnsupported(Id))
		{
			BatchSaver.Skip(Id, Export.Object);
		}
		else if (const FOverriddenPropertySet* Overriddes = FOverridableManager::Get().GetOverriddenProperties(Export.Object))
		{
			BatchSaver.SaveObjectWithOverrides(Id, Export.Object, *Overriddes, Export.Object->GetArchetype());
		}
		else
		{
			BatchSaver.Save(Id, Export.Object, Export.Object->GetArchetype(), EObjectState::Properties);
		}
	}

	BatchSaver.SavePropertyBags();

	TRACE_CPUPROFILER_EVENT_SCOPE(BatchWrite);
	FUObjectPacket Ret = BatchSaver.Write();

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
void WriteUObjectPacket(FArchive& Archive, const FUObjectPacket& Packet)
{
	check(Packet.IsValid());

	FMemoryView View(Packet);

	uint32 Markers[] = { ENessMarker::Open, ENessMarker::Close };
	uint32 BlobSize = uint32(View.GetSize());
	void* WriteOnlyPtr = (void*)(View.GetData());

	Archive << Markers[0];
	Archive << BlobSize;
	Archive.Serialize(WriteOnlyPtr, BlobSize);
	Archive << Markers[1];
}

////////////////////////////////////////////////////////////////////////////////
void WriteUObjectPacket(FLinkerSave& Linker, const FUObjectPacket& Packet)
{
	check(Packet.IsValid());

	FArchive* Saver = Linker.Saver;
	check(Saver != nullptr);

	uint8 Bytes[8] = {};
	Saver->Serialize(Bytes, -Saver->Tell() & 7ll);

	FPackageOffsetTableBuilder::FSpanScope SpotSpan = Linker.OffsetTable.Open(PacketSpotFourCc, *Saver);
	WriteUObjectPacket(*Saver, Packet);
}

////////////////////////////////////////////////////////////////////////////////
int64 FindUObjectPacket(const FLinkerLoad& Linker)
{
	const FPackageOffsetTable& OffsetTable = Linker.OffsetTable;
	FPackageOffsetTable::FSpan AuxSpan = OffsetTable.Find(PacketSpotFourCc);
	if (!AuxSpan)
	{
		return -1;
	}

	return AuxSpan.Offset;
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacket ReadUObjectPacket(const FLinkerSave& Linker)
{
	// To find and load the spot and get the NSS packet we need reading archive. The
	// saving linker is writing by nature. Here we rely on prior knowledge/assumption
	// that async saving is in use and that means a memory archive.
	check(Linker.GetDebugName() == TEXT("$$Memory$$"));

	FLargeMemoryWriter& MemoryWriter = *(FLargeMemoryWriter*)(Linker.Saver);
	FMemoryView View = MemoryWriter.GetView();
	FLargeMemoryReader MemoryReader((const uint8*)(View.GetData()), View.GetSize());

	uint32 Value;
	MemoryReader << Value;
	if (Value != PACKAGE_FILE_TAG)
	{
		return {};
	}

	MemoryReader << Value;
	Value = (Value & 0x7fff'ffff) >> 8;
	if (Value == 0x007f'ffff)
	{
		return {};
	}
	MemoryReader.Seek(Value);

	FPackageOffsetTable Spot;
	if (!Spot.Read(MemoryReader))
	{
		return {};
	}

	return ReadUObjectPacket(MemoryReader, &Spot);
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacket ReadUObjectPacket(FArchive& Archive, const FPackageOffsetTable* Spot)
{
	int64 RestorePos = -1;
	ON_SCOPE_EXIT { if (RestorePos >= 0) Archive.Seek(RestorePos); };

	if (Spot != nullptr)
	{
		FPackageOffsetTable::FSpan SpotSpan = Spot->Find(PacketSpotFourCc);
		if (!SpotSpan)
		{
			return {};
		}

		RestorePos = Archive.Tell();
		Archive.Seek(SpotSpan.Offset);
	}

	check(Archive.IsLoading());

	uint32 Marker, Size;

	Archive << Marker;
	check(Marker == ENessMarker::Open);

	Archive << Size;

	TArray64<uint8> Data;
	Data.SetNumUninitialized(Size);
	Archive.Serialize(Data.GetData(), Size);

	Archive << Marker;
	check(Marker == ENessMarker::Close);

	FUObjectPacket Packet(MoveTemp(Data));
	return Packet;
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacket ReadUObjectPacket(FLinkerLoad& Linker, int64 Pos)
{
	if (Pos < 0)
	{
		Pos = FindUObjectPacket(Linker);
		if (Pos < 0)
		{
			return {};
		}
	}

	FArchive* Loader = Linker.GetLoader_Unsafe();
	check(Loader != nullptr);

	int64 RestorePos = Loader->Tell();
	Loader->Seek(Pos);
	FUObjectPacket Packet = ReadUObjectPacket(*Loader);
	Loader->Seek(RestorePos);
	return Packet;
}



////////////////////////////////////////////////////////////////////////////////
FUObjectPacket::FUObjectPacket(FBufferType&& Rhs)
: Data(MoveTemp(Rhs))
{
	Toc.Read(Data);
}

////////////////////////////////////////////////////////////////////////////////
FMemoryView FUObjectPacket::GetSchemas() const
{
	FMemoryView View = Toc.Find(FMagics::Schemas, *this);
	return View.RightChop(sizeof(uint32)); // the chop skips data's leading size uint32
}

FMemoryView FUObjectPacket::GetNameStream() const
{
	return Toc.Find(FMagics::Names, *this);
}

FMemoryView FUObjectPacket::GetValueStream() const
{
	return Toc.Find(FMagics::Values, *this);
}

FMemoryView FUObjectPacket::GetObjectMapStream() const
{
	return Toc.Find(FMagics::ObjectMap, *this);
}

FMemoryView FUObjectPacket::GetDefaultInstanceStream() const
{
	return Toc.Find(FMagics::Defaults, *this);
}

FMemoryView FUObjectPacket::GetPropertyBagStream() const
{
	return Toc.Find(FMagics::PropBags, *this);
}



////////////////////////////////////////////////////////////////////////////////
struct FUObjectPacketToc::FTocEntry
{
	char	Magic[3];
	uint8	SpanCount_PadSize;
	uint32	Offset;
};



////////////////////////////////////////////////////////////////////////////////
struct FUObjectPacketBuilder::FMark
{
	uint64		Offset : 56;
	uint64		SpanCount : 5;
	uint64		PadSize : 3;
	FMagic		Magic;
};

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketBuilder::FSection::~FSection()
{
	if (Builder == nullptr)
	{
		return;
	}

	check(Index < uint32(Builder->Marks.Num()));

	/* If need be we could record size here */
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketBuilder::FUObjectPacketBuilder(FDestType& InDest)
: Dest(&InDest)
{
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketBuilder::~FUObjectPacketBuilder()
{
	check(Dest == nullptr);
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketBuilder::FSection FUObjectPacketBuilder::Enter(FMagic Magic)
{
	check(Dest != nullptr);

	uint32 PadSize = -int32(Dest->Num()) & 7;

	WriteAlignmentPadding<uint64>(*Dest);
	WriteInt(*Dest, Magic);

	FMark Mark = {
		.Offset = uint64(Dest->Num()),
		.PadSize = PadSize,
		.Magic = Magic,
	};
	Marks.Add(Mark);

	FSection Ret;
	Ret.Builder = this;
	Ret.Index = Marks.Num() - 1;
	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
void FUObjectPacketBuilder::Finish()
{
	check(Dest != nullptr);

	// Terminal
	Enter(FMagics::End);

	// ToC
	WriteAlignmentPadding<uint64>(*Dest);
	for (const FMark& Mark : Marks)
	{
		// As each section is aligned to eight bytes prior to writing the magic
		// we can expect least-significant bits to be a known value. Those bits
		// can be discarded and we can fit plenty of offset in a uint32.
		uint64 Offset = Mark.Offset;
		check((Offset & 0x07) == sizeof(FMagic));

		Offset >>= 3;
		check((Offset & 0xffff'ffff'0000'0000ull) == 0);
		check((Mark.Magic & (~0u << (FMagics::MagicSize * 8))) == 0);

		uint32 SpanCount_PadSize;
		SpanCount_PadSize = 1 << 5; // a placeholder should sections need to nest (not impl'd).
		SpanCount_PadSize |= Mark.PadSize;

		FUObjectPacketToc::FTocEntry Entry = {
			.SpanCount_PadSize = uint8(SpanCount_PadSize),
			.Offset = uint32(Offset),
		};
		std::memcpy(Entry.Magic, &Mark.Magic, sizeof(Entry.Magic));

		WriteData(*Dest, &Entry, sizeof(Entry));
	}

	// Footer
	uint32 Count = Marks.Num();
	WriteInt(*Dest, Count);
	WriteInt(*Dest, FMagics::Footer);

	check(Dest->Last() == 0x00);
	Dest->Last() = Version;

	Dest = nullptr;
	Marks.Empty();
}



////////////////////////////////////////////////////////////////////////////////
static bool TestMagic(FUObjectPacketToc::FMagic Candidate, const char (&Magic)[3])
{
	char Temp[3];
	std::memcpy(Temp, &Candidate, sizeof(Temp));
	return std::memcmp(Temp, Magic, sizeof(Temp)) == 0;
}

////////////////////////////////////////////////////////////////////////////////
bool FUObjectPacketToc::Read(FMemoryView Data)
{
	PTRINT Offset = Data.GetSize() - sizeof(FTocEntry);
	if (Offset < 0 || (Offset & 7))
	{
		return false;
	}

	Start = PTRINT(Data.GetData());
	End = ~(Start + Offset);
	return true;
}

////////////////////////////////////////////////////////////////////////////////
bool FUObjectPacketToc::Validate() const
{
	struct FFooter
	{
		uint32	Count;
		char	Magic[3];
		uint8	Version;
	};

	static_assert(alignof(FTocEntry) == alignof(FFooter));

	if (End >= 0)
	{
		return true;
	}

	PTRINT Addr = ~End;
	PTRINT Base = Start;
	Start = End = 0;
	const auto* Footer = (FFooter*)Addr;

	if (Footer->Version != 1)
	{
		return false;
	}

	if (!TestMagic(FMagics::Footer, Footer->Magic))
	{
		return false;
	}

	if (Footer->Count < 2)
	{
		return false;
	}

	PTRINT Entries = PTRINT((FTocEntry*)Footer - Footer->Count);
	if (Entries < Base)
	{
		return false;
	}

	End = Addr - sizeof(FTocEntry);
	uint64 Size = uint64(End - Base);
	Start = Entries;

	auto Fail = [this] () { Start = End = 0; return false; };
	for (uint32 i = 0, n = Num(); i < n; ++i)
	{
		FLocation Location = GetLocation(i);
		if (Location.Offset >= Size)					return Fail();
		if (Location.Size < 0)							return Fail();
		if (Location.Offset + Location.Size >= Size)	return Fail();
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FUObjectPacketToc::Num() const
{
	Validate();
	return (End - Start) / sizeof(FTocEntry);
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketToc::FMagicLocation FUObjectPacketToc::Get(uint32 Index) const
{
	if (Index >= Num())
	{
		return {};
	}

	FMagicLocation Ret = { .Location = GetLocation(Index) };

	const FTocEntry* Cursor = (FTocEntry*)Start + Index;
	std::memcpy(&Ret.Magic, Cursor->Magic, sizeof(Cursor->Magic));

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketToc::FLocation FUObjectPacketToc::GetLocation(uint32 Index) const
{
	if (Index >= Num())
	{
		return {};
	}

	const FTocEntry* Cursor = (FTocEntry*)Start + Index;

	uint64 Offset = (uint64(Cursor->Offset) << 3) | sizeof(uint32);

	uint32 SpanCount = Cursor->SpanCount_PadSize >> 5;
	Cursor += SpanCount;
	if (Cursor >= (FTocEntry*)End + 1)
	{
		return {};
	}

	uint32 PadSize = Cursor->SpanCount_PadSize & 7;
	uint64 Size = uint64(Cursor->Offset) << 3;
	Size -= Offset;
	Size -= PadSize;

	return FLocation{ .Offset = Offset, .Size = int64(Size) };
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketToc::FLocation FUObjectPacketToc::Find(FMagic Magic) const
{
	for (uint32 i = 0, n = Num(); i < n; ++i)
	{
		const FTocEntry* Entry = (FTocEntry*)Start + i;
		if (!TestMagic(Magic, Entry->Magic))
		{
			continue;
		}

		return GetLocation(i);
	}

	return {};
}

////////////////////////////////////////////////////////////////////////////////
FMemoryView FUObjectPacketToc::Find(FMagic Magic, FMemoryView Data) const
{
	FLocation Location = Find(Magic);
	if (!Location.IsValid())
	{
		return {};
	}

	return Data.Mid(Location.Offset, Location.Size);
}

} // namespace UE::Ness
