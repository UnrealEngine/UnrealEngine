// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessLinker.h"
#include "NessRestoreOverridableInternal.h"
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectPacketInternal.h"
#include "NessWrite.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "UObject/LinkerLoad.h"
#include "UObject/LinkerSave.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/OverridableManager.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
FType			IndexType(const UField*);
FType			IndexMetaType(const UField*);
const UStruct*	SkipEmptyBases(const UStruct*);
bool			IsStrictSave();
bool			IsUnsupportedStruct(FBindId Id);



////////////////////////////////////////////////////////////////////////////////
enum ENessMarker : uint32
{
	Open	= 0x524d524d,
	Close	= 0x726d726d,
};

static const FPackageOffsetTable::FFourCc PacketSpotFourCc("ness");

FBindId IndexEffectiveStructBindId(const UStruct* Struct)
{
	const UStruct* EffectiveStruct = SkipEmptyBases(Struct);
	return GUE.Names.IndexBindId(IndexType(EffectiveStruct));
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacket CreateUObjectPacket(const FLinkerSave& LinkerSave)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreateUObjectPacket);

	TArray<UField*, TInlineAllocator<16>> UncapturedFields;
	for (const FObjectExport& Export : LinkerSave.ExportMap)
	{
		UObject* Object = Export.Object;
		if (!Object->HasAnyFlags(RF_LoadCompleted))
		{
			if (UField* Field = Cast<UField>(Object))
			{
				UncapturedFields.Add(Field);
			}
		}
	}
	BindUncapturedTypes(UncapturedFields);

	FLinkerPropertyBatch Properties(LinkerSave);
	FLinkerPropertyBindings Customs(Properties, GUE.Customs);
	FBatchSaver BatchSaver(Customs.Overlay, LinkerSave.ExportMap.Num());

	for (const FObjectExport& Export : LinkerSave.ExportMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SaveExport);

		if (UField* Field = Cast<UField>(Export.Object))
		{
			check(!FOverridableManager::Get().GetOverriddenProperties(Export.Object));
			FBindId Id = GUE.Names.IndexBindId(IndexMetaType(Field));
			if (GUE.Customs.FindStruct(Id))
			{
				if (UStruct* Struct = Cast<UStruct>(Field))
				{
					BatchSaver.SaveStructMeta(Id, Struct);
				}
				else
				{
					BatchSaver.SaveEnumMeta(Id, CastChecked<UEnum>(Field));
				}
				continue;
			}
		}

		FBindId Id = IndexEffectiveStructBindId(Export.Object->GetClass());
		if (IsStrictSave() && IsUnsupportedStruct(Id))
		{
			// The unsupported type will save and load via its legacy stream
			BatchSaver.Skip(Id, Export.Object);
		}
		else if (const FOverriddenPropertySet* Overriddes = FOverridableManager::Get().GetOverriddenProperties(Export.Object))
		{
			BatchSaver.SaveObjectWithOverrides(Id, Export.Object, *Overriddes, Export.Object->GetArchetype());
		}
		else if (GUE.Schemas.FindStruct(Id))
		{
			BatchSaver.Save(Id, Export.Object, Export.Object->GetArchetype());
		}
		else
		{
			BatchSaver.Skip(Id, Export.Object);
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
	Toc.FUObjectPacketTocBase::Read(Data);
}

////////////////////////////////////////////////////////////////////////////////
FMemoryView FUObjectPacket::GetSchemas() const
{
	FMemoryView View = Toc.Find(FMagics::Schemas, *this);
	return View.RightChop(sizeof(uint32)); // the chop skips data's leading size uint32
}

FByteReader FUObjectPacket::GetNameStream() const
{
	return FByteReader(Toc.Find(FMagics::Names, *this));
}

FByteReader FUObjectPacket::GetValueStream() const
{
	return FByteReader(Toc.Find(FMagics::Values, *this));
}

FByteReader FUObjectPacket::GetObjectMapStream() const
{
	return FByteReader(Toc.Find(FMagics::ObjectMap, *this));
}

FByteReader FUObjectPacket::GetDefaultInstanceStream() const
{
	return FByteReader(Toc.Find(FMagics::Defaults, *this));
}

FByteReader FUObjectPacket::GetPropertyBagStream() const
{
	return FByteReader(Toc.Find(FMagics::PropBags, *this));
}



////////////////////////////////////////////////////////////////////////////////
struct FUObjectPacketTocBase::FTocEntry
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

		FUObjectPacketTocBase::FTocEntry Entry = {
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
static bool TestMagic(FUObjectPacketTocBase::FMagic Candidate, const char (&Magic)[3])
{
	char Temp[3];
	std::memcpy(Temp, &Candidate, sizeof(Temp));
	return std::memcmp(Temp, Magic, sizeof(Temp)) == 0;
}

////////////////////////////////////////////////////////////////////////////////
int32 FUObjectPacketTocBase::Read(FMemoryView Data)
{
	struct FFooter
	{
		uint32	Count;
		char	Magic[3];
		uint8	Version;
	};

	static_assert(alignof(FTocEntry) == alignof(FFooter));
	static_assert(sizeof(FTocEntry::Magic) == sizeof(FMark::Magic));

	Marks.Empty();

	if (Data.GetSize() < sizeof(FFooter))
	{
		return -1;
	}

	const auto* Cursor = (uint8*)Data.GetData();
	const auto* Footer = (FFooter*)(Cursor + Data.GetSize() - sizeof(FFooter));

	if (Footer->Version != 1)
	{
		return -1;
	}

	if (!TestMagic(FMagics::Footer, Footer->Magic))
	{
		return -1;
	}

	const auto* Entries = (FTocEntry*)Footer - Footer->Count;
	if (PTRINT(Entries) < PTRINT(Cursor))
	{
		return -1;
	}

	for (const FTocEntry& Entry : TArrayView(Entries, Footer->Count))
	{
		FMark Mark = {
			.Offset = (uint64(Entry.Offset) << 3) | sizeof(uint32),
			.PadSize = uint8(Entry.SpanCount_PadSize & 7),
			.SpanCount = uint8(Entry.SpanCount_PadSize >> 5),
		};
		std::memcpy(Mark.Magic, Entry.Magic, sizeof(Mark.Magic));
		Marks.Add(Mark);
	}

	for (uint32 i = 0, n = Num(); i < n; ++i)
	{
		FLocation Location = GetLocation(i);
		uint64 Size = Data.GetSize();
		if (Location.Offset >= Size)					return -1;
		if (Location.Offset + Location.Size >= Size)	return -1;
	}

	return Footer->Count;
}

////////////////////////////////////////////////////////////////////////////////
uint32 FUObjectPacketTocBase::Num() const
{
	return FMath::Max(Marks.Num() - 1, 0);
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketTocBase::FMagicLocation FUObjectPacketTocBase::Get(uint32 Index) const
{
	check(Index < Num());
	FMagicLocation Ret = { .Location = GetLocation(Index) };
	std::memcpy(&Ret.Magic, Marks[Index].Magic, sizeof(Marks[Index].Magic));
	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketTocBase::FLocation FUObjectPacketTocBase::GetLocation(uint32 Index) const
{
	check(Index < Num());

	const FMark* Mark = Marks.GetData() + Index;

	uint64 Offset = Mark->Offset;

	++Mark;
	uint64 Size = Mark->Offset - Offset - sizeof(uint32) - Mark->PadSize;

	return FLocation{ .Offset = Offset, .Size = int64(Size) };
}

////////////////////////////////////////////////////////////////////////////////
FUObjectPacketTocBase::FLocation FUObjectPacketTocBase::Find(FMagic Magic) const
{
	for (uint32 i = 0, n = Num(); i < n; ++i)
	{
		const FMark& Mark = Marks[i];
		if (!TestMagic(Magic, Mark.Magic))
		{
			continue;
		}

		return GetLocation(i);
	}

	return {};
}

////////////////////////////////////////////////////////////////////////////////
FMemoryView FUObjectPacketTocBase::Find(FMagic Magic, FMemoryView Data) const
{
	FLocation Location = Find(Magic);
	if (!Location.IsValid())
	{
		return {};
	}

	return Data.Mid(Location.Offset, Location.Size);
}

} // namespace UE::Ness
