// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessLinker.h"
#include "NessRestoreOverridableInternal.h"
#include "NessUObjectLoadSave.h"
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
	Packet.ReadSectionToc();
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

} // namespace UE::Ness
