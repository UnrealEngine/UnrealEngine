// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderRuntimeColumnsDXIL.h"
#include "DXBCShaderFormatHelper.h"
#include "Materialization/LLVMClusterCommon.h"
#include "GPUReshape/LLVM/LLVMBitStreamReader.h"
#include "GPUReshape/LLVM/LLVMBitStreamWriter.h"
#include "GPUReshape/LLVM/LLVMBlockMetadata.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"

inline constexpr uint32 GColumnBlobAlignment = 8;
inline constexpr uint32 GColumnContainerIdentifier = 0x43425844;
inline constexpr uint32 GColumnChecksumBytes = 16;

static uint64 ColumnKey(EColumnKind Kind, uint32 BlockId, uint32 RecordId, uint32 Slot)
{
	return (static_cast<uint64>(Kind) << GColumnKeyKindShift) | (static_cast<uint64>(BlockId & 0xFF) << GColumnKeyBlockShift) | (static_cast<uint64>(RecordId) << GColumnKeyRecordShift) | Slot;
}

static EColumnKind OpsKind(uint32 BlockId)
{
	switch (static_cast<LLVMReservedBlock>(BlockId))
	{
		case LLVMReservedBlock::Module:
			return EColumnKind::OpsModule;
		case LLVMReservedBlock::Type:
			return EColumnKind::OpsType;
		case LLVMReservedBlock::Constants:
			return EColumnKind::OpsConstants;
		case LLVMReservedBlock::Metadata:
		case LLVMReservedBlock::MetadataAttachment:
			return EColumnKind::OpsMetadata;
		case LLVMReservedBlock::Function:
			return EColumnKind::OpsFunction;
		default:
			return EColumnKind::OpsOther;
	}
}

static bool ReadBlobStreams(const uint8* Blob, uint64 BlobBytes, FColumnBlobStreams& Out)
{
	LLVMBitStreamReader Header(Blob, static_cast<uint32>((BlobBytes + sizeof(uint64) - 1) / sizeof(uint64)));
	Out.ItemCount = Header.VBR<uint32>(GClusterHeaderVBRWidth);
	Header.AlignDWord();
	Out.RankBytes = Header.VBR<uint32>(GClusterHeaderVBRWidth);
	Out.NearBytes = Header.VBR<uint32>(GClusterHeaderVBRWidth);
	Out.FarBytes = Header.VBR<uint32>(GClusterHeaderVBRWidth);
	Header.AlignDWord();
	Out.HeaderBytes = static_cast<uint32>(Header.GetSafeData() - Blob);

	const uint64 TagBytes = (Out.ItemCount + 8 - 1) / 8;
	return !Header.IsError() && Out.HeaderBytes + 2 * TagBytes + Out.RankBytes + Out.NearBytes + Out.FarBytes <= BlobBytes;
}

static void WriteTagRuns(const uint8* Bits, uint32 Count, TArray<uint8>& Out)
{
	uint32 Run = 0;
	bool bCurrent = false;
	for (uint32 i = 0; i < Count; i++)
	{
		const bool bBit = (Bits[i / 8] >> (i % 8)) & 1u;
		if (bBit == bCurrent)
		{
			Run++;
			continue;
		}

		ShaderColumnWriteVarUInt(Out, Run);
		Run = 1;
		bCurrent = bBit;
	}

	ShaderColumnWriteVarUInt(Out, Run);
}

static bool ReadTagRuns(FShaderColumnCursor& Cursor, uint32 Count, uint8* Bits)
{
	uint32 Position = 0;
	bool bCurrent = false;
	for (;;)
	{
		uint32 Run;
		if (!ShaderColumnReadVarUInt32(Cursor, Run) || Run > Count - Position)
		{
			return false;
		}

		if (bCurrent && Bits)
		{
			for (uint32 i = Position; i < Position + Run; i++)
			{
				Bits[i / 8] |= static_cast<uint8>(1u << (i % 8));
			}
		}

		Position += Run;
		if (Position == Count)
		{
			return true;
		}

		bCurrent = !bCurrent;
	}
}

static bool LayoutBlob(const LLVMRecord& Record, FShaderColumnWriter& Writer)
{
	FColumnBlobStreams Streams;
	if (!ReadBlobStreams(Record.blob, Record.blobSize, Streams))
	{
		return false;
	}

	const uint32 TagBytes = (Streams.ItemCount + 8 - 1) / 8;
	const uint8* Tags = Record.blob + Streams.HeaderBytes;
	const uint8* Tags2 = Tags + TagBytes;
	const uint8* Rank = Tags2 + TagBytes;
	const uint8* Near = Rank + Streams.RankBytes;
	const uint8* Far = Near + Streams.NearBytes;

	Writer.Value(ColumnKey(EColumnKind::BlobHeader, 0, 0, 0), Streams.ItemCount);
	Writer.Value(ColumnKey(EColumnKind::BlobHeader, 0, 0, 0), Streams.RankBytes);
	Writer.Value(ColumnKey(EColumnKind::BlobHeader, 0, 0, 0), Streams.NearBytes);
	Writer.Value(ColumnKey(EColumnKind::BlobHeader, 0, 0, 0), Streams.FarBytes);
	WriteTagRuns(Tags, Streams.ItemCount, Writer.Column(ColumnKey(EColumnKind::Tags, 0, 0, 0)));
	WriteTagRuns(Tags2, Streams.ItemCount, Writer.Column(ColumnKey(EColumnKind::Tags2, 0, 0, 0)));
	Writer.Bytes(ColumnKey(EColumnKind::Rank, 0, 0, 0), Rank, Streams.RankBytes);
	Writer.Bytes(ColumnKey(EColumnKind::Near, 0, 0, 0), Near, Streams.NearBytes);
	Writer.Bytes(ColumnKey(EColumnKind::Far, 0, 0, 0), Far, Streams.FarBytes);

	return true;
}

static bool LayoutRecord(const LLVMRecord& Record, uint32 BlockId, FShaderColumnWriter& Writer)
{
	Writer.Value(ColumnKey(EColumnKind::FieldIds, BlockId, 0, 0), Record.id);

	// The cluster blob keeps its streams, no other record may carry one
	if (Record.id == GClusterBlobRecordId && BlockId == static_cast<uint32>(LLVMReservedBlock::Function))
	{
		return Record.blob && LayoutBlob(Record, Writer);
	}

	if (Record.blob)
	{
		return false;
	}

	Writer.Value(ColumnKey(EColumnKind::FieldCounts, BlockId, Record.id, 0), Record.opCount);

	const EColumnKind Ops = OpsKind(BlockId);
	for (uint32 Slot = 0; Slot < Record.opCount; Slot++)
	{
		if (Slot < GColumnFieldSlots)
		{
			Writer.Delta(ColumnKey(Ops, BlockId, Record.id, Slot), Record.ops[Slot]);
		}
		else
		{
			Writer.Value(ColumnKey(EColumnKind::FieldArrays, BlockId, Record.id, 0), Record.ops[Slot]);
		}
	}

	return true;
}

static bool LayoutBlock(const LLVMBlock& Block, FShaderColumnWriter& Writer)
{
	const uint64 LengthsKey = ColumnKey(EColumnKind::Lengths, Block.id, 0, 0);
	if (Block.abbreviationSize >= (1u << GColumnAbbreviationWidthBits))
	{
		return false;
	}

	// Abbreviation elements are not kept, the permutation defines its own
	uint32 KeptCount = 0;
	uint32 ChildCount = 0;
	for (const LLVMBlockElement& Element : Block.elements)
	{
		KeptCount += Element.Is(LLVMBlockElementType::Record) || Element.Is(LLVMBlockElementType::Block);
		ChildCount += Element.Is(LLVMBlockElementType::Block);
	}

	Writer.Value(LengthsKey, (static_cast<uint64>(KeptCount) << GColumnAbbreviationWidthBits) | Block.abbreviationSize);

	// Block info children are not elements, only their ids survive
	if (Block.id == static_cast<uint32>(LLVMReservedBlock::Info))
	{
		Writer.Value(LengthsKey, Block.blocks.Num());
		for (const LLVMBlock* Child : Block.blocks)
		{
			Writer.Value(LengthsKey, 0);
			Writer.Value(LengthsKey, Child->id);
		}

		return true;
	}

	// Child positions as record runs ahead of them
	Writer.Value(LengthsKey, ChildCount);

	uint32 Kept = 0;
	uint32 RunStart = 0;
	for (const LLVMBlockElement& Element : Block.elements)
	{
		if (Element.Is(LLVMBlockElementType::Block))
		{
			Writer.Value(LengthsKey, Kept - RunStart);
			Writer.Value(LengthsKey, Block.blocks[Element.id]->id);
			RunStart = Kept + 1;
		}

		Kept += Element.Is(LLVMBlockElementType::Record) || Element.Is(LLVMBlockElementType::Block);
	}

	for (const LLVMBlockElement& Element : Block.elements)
	{
		switch (static_cast<LLVMBlockElementType>(Element.type))
		{
			case LLVMBlockElementType::Record:
				if (!LayoutRecord(Block.records[Element.id], Block.id, Writer))
				{
					return false;
				}
				break;
			case LLVMBlockElementType::Block:
				if (!LayoutBlock(*Block.blocks[Element.id], Writer))
				{
					return false;
				}
				break;
			default:
				break;
		}
	}

	return true;
}

bool FShaderRuntimeColumnsDXIL::LayoutShader(const FShaderRuntimeGroupShader& Shader, bool bByteAlignedRecords, FShaderColumnWriter& Writer)
{
	FBitcodeArena& Arena = FBitcodeArena::Get();
	FBitcodeArenaMark Mark(Arena);

	FShaderFormatChunksDXBC Chunks;
	DecomposeShaderChunksDXBC(Shader.ShaderCode, Shader.Frequency, Chunks);

	DXBCPhysicalBlockScan DXBCScan(Arena);
	if (!DXBCScan.Scan(Chunks.ShaderChunk.GetData(), Chunks.ShaderChunk.Num()))
	{
		return false;
	}

	DXBCPhysicalBlock* DXILBlock = DXBCScan.GetPhysicalBlock(DXBCPhysicalBlockType::DXIL);
	if (!DXILBlock || DXILBlock->length < sizeof(DXILHeader))
	{
		return false;
	}

	DXILPhysicalBlockScan Scan(Arena);
	Scan.SetRecordByteAlignment(bByteAlignedRecords);
	if (!Scan.Scan(DXILBlock->ptr, DXILBlock->length))
	{
		return false;
	}

	// Bytes around the container
	const uint8* Base = Shader.ShaderCode.GetData();
	const int64 PrefixBytes = Chunks.ShaderChunk.GetData() - Base;
	const int64 SuffixBytes = Shader.ShaderCode.Num() - PrefixBytes - Chunks.ShaderChunk.Num();
	const uint64 ContainerKey = ColumnKey(EColumnKind::Container, 0, 0, 0);
	const uint64 WrapperKey = ColumnKey(EColumnKind::Wrapper, 0, 0, 0);
	Writer.Value(ContainerKey, PrefixBytes);
	Writer.Bytes(WrapperKey, Base, PrefixBytes);
	Writer.Value(ContainerKey, SuffixBytes);
	Writer.Bytes(WrapperKey, Chunks.ShaderChunk.GetData() + Chunks.ShaderChunk.Num(), SuffixBytes);

	// Container header and parts
	Writer.Bytes(ContainerKey, DXBCScan.header.privateChecksum, GColumnChecksumBytes);
	Writer.Value(ContainerKey, DXBCScan.header.reserved);
	Writer.Value(ContainerKey, DXBCScan.GetSectionCount());
	for (uint32 i = 0; i < DXBCScan.GetSectionCount(); i++)
	{
		const uint32 FourCC = DXBCScan.GetSectionUnexposedType(i);
		Writer.Bytes(ContainerKey, &FourCC, sizeof(FourCC));
		if (FourCC == static_cast<uint32>(DXBCPhysicalBlockType::DXIL))
		{
			continue;
		}

		const DXBCPhysicalBlock& Part = DXBCScan.GetPhysicalBlock(i);
		Writer.Value(ContainerKey, Part.length);
		Writer.Bytes(ColumnKey(EColumnKind::Part, 0, FourCC, 0), Part.ptr, Part.length);
	}

	// Program header
	const DXILHeader* Header = reinterpret_cast<const DXILHeader*>(DXILBlock->ptr);
	const uint64 ModuleHeaderKey = ColumnKey(EColumnKind::ModuleHeader, 0, 0, 0);
	Writer.Bytes(ModuleHeaderKey, &Header->programVersion, sizeof(Header->programVersion));
	Writer.Bytes(ModuleHeaderKey, &Header->programType, sizeof(Header->programType));
	Writer.Bytes(ModuleHeaderKey, &Header->version, sizeof(Header->version));
	Writer.Value(ModuleHeaderKey, Header->codeOffset);

	return LayoutBlock(Scan.GetRoot(), Writer);
}

FColumnFormatCache& FShaderRuntimeColumnsDXIL::FormatCache(FShaderColumnGroupState& State, const FShaderColumnCursors& Cursors)
{
	FScopeLock ScopeLock(&State.Lock);
	if (State.FormatCache)
	{
		return static_cast<FColumnFormatCache&>(*State.FormatCache);
	}

	FColumnFormatCache* Cache = new FColumnFormatCache();
	for (int32 i = 0; i < GColumnCachedBlockIds; i++)
	{
		Cache->LengthsColumns[i] = INDEX_NONE;
		Cache->FieldIdsColumns[i] = INDEX_NONE;
		Cache->RecordLimits[i] = 0;
	}

	// Record slots per block only as far as the field count columns reach
	for (int32 i = 0; i < Cursors.ColumnCount; i++)
	{
		const uint64 Key = Cursors.Keys[i];
		const uint32 BlockId = static_cast<uint32>((Key >> GColumnKeyBlockShift) & 0xFF);
		const uint32 RecordId = static_cast<uint32>((Key >> GColumnKeyRecordShift) & 0xFFFFFFFF);
		if (static_cast<EColumnKind>(Key >> GColumnKeyKindShift) == EColumnKind::FieldCounts && BlockId < GColumnCachedBlockIds && RecordId < GColumnCachedRecordIds)
		{
			Cache->RecordLimits[BlockId] = FMath::Max(Cache->RecordLimits[BlockId], static_cast<int32>(RecordId) + 1);
		}
	}

	int32 Slots = 0;
	for (int32 i = 0; i < GColumnCachedBlockIds; i++)
	{
		Cache->RecordBases[i] = Slots;
		Slots += Cache->RecordLimits[i];
	}

	Cache->RecordColumns.SetNumUninitialized(Slots);
	FMemory::Memset(Cache->RecordColumns.GetData(), 0xFF, Cache->RecordColumns.Num() * sizeof(FColumnRecordCache));

	// Every lookup resolved here, the cache is read only after this
	for (int32 i = 0; i < Cursors.ColumnCount; i++)
	{
		const uint64 Key = Cursors.Keys[i];
		const EColumnKind Kind = static_cast<EColumnKind>(Key >> GColumnKeyKindShift);
		const uint32 BlockId = static_cast<uint32>((Key >> GColumnKeyBlockShift) & 0xFF);
		const uint32 RecordId = static_cast<uint32>((Key >> GColumnKeyRecordShift) & 0xFFFFFFFF);
		const uint32 Slot = static_cast<uint32>(Key & 0xFFFF);
		if (BlockId >= GColumnCachedBlockIds)
		{
			continue;
		}

		FColumnRecordCache* Record = static_cast<int32>(RecordId) < Cache->RecordLimits[BlockId] ? &Cache->RecordColumns[Cache->RecordBases[BlockId] + RecordId] : nullptr;
		switch (Kind)
		{
			case EColumnKind::Lengths:
				Cache->LengthsColumns[BlockId] = i;
				break;
			case EColumnKind::FieldIds:
				Cache->FieldIdsColumns[BlockId] = i;
				break;
			case EColumnKind::FieldCounts:
				if (Record)
				{
					Record->Counts = i;
				}
				break;
			case EColumnKind::FieldArrays:
				if (Record)
				{
					Record->Arrays = i;
				}
				break;
			case EColumnKind::OpsModule:
			case EColumnKind::OpsType:
			case EColumnKind::OpsConstants:
			case EColumnKind::OpsMetadata:
			case EColumnKind::OpsFunction:
			case EColumnKind::OpsOther:
				if (Record && Slot == 0)
				{
					Record->Ops = i;
				}
				break;
			default:
				break;
		}
	}

	State.FormatCache.Reset(Cache);

	return *Cache;
}

FColumnDecoderDXIL::FColumnDecoderDXIL(FShaderColumnCursors& InCursors, FColumnFormatCache& InCache, FBitcodeArena* InArena)
	: Cursors(InCursors)
	, Cache(InCache)
	, Arena(InArena)
{
}

bool FColumnDecoderDXIL::Skip()
{
	return DecodeContainer<false>(nullptr, nullptr) && DecodeModule<false>(nullptr);
}

bool FColumnDecoderDXIL::ReadContainer(DXBCPhysicalBlockScan& DXBCScan, FColumnShaderView& View)
{
	return DecodeContainer<true>(&DXBCScan, &View);
}

bool FColumnDecoderDXIL::ReadModule(DXILPhysicalBlockScan& Scan)
{
	return DecodeModule<true>(&Scan);
}

FShaderColumnCursor* FColumnDecoderDXIL::Cursor(EColumnKind Kind, uint32 BlockId, uint32 RecordId, uint32 Slot)
{
	return Cursors.Find(ColumnKey(Kind, BlockId, RecordId, Slot));
}

FShaderColumnCursor* FColumnDecoderDXIL::CachedCursor(int32& Slot, EColumnKind Kind, uint32 BlockId, uint32 RecordId)
{
	if (Slot == INDEX_NONE)
	{
		Slot = Cursors.FindColumn(ColumnKey(Kind, BlockId, RecordId, 0));
	}

	return Slot != INDEX_NONE ? &Cursors.Columns[Slot] : nullptr;
}

template<bool bBuild>
bool FColumnDecoderDXIL::DecodeContainer(DXBCPhysicalBlockScan* DXBCScan, FColumnShaderView* View)
{
	FShaderColumnCursor* Container = Cursor(EColumnKind::Container);
	FShaderColumnCursor* Wrapper = Cursor(EColumnKind::Wrapper);
	if (!Container || !Wrapper)
	{
		return false;
	}

	// Bytes around the container
	uint32 PrefixBytes;
	uint32 SuffixBytes;
	const uint8* Prefix;
	const uint8* Suffix;
	if (!ShaderColumnReadVarUInt32(*Container, PrefixBytes) || !ShaderColumnReadBytes(*Wrapper, PrefixBytes, Prefix) ||
		!ShaderColumnReadVarUInt32(*Container, SuffixBytes) || !ShaderColumnReadBytes(*Wrapper, SuffixBytes, Suffix))
	{
		return false;
	}

	if constexpr (bBuild)
	{
		View->Prefix = TConstArrayView<uint8>(Prefix, static_cast<int32>(PrefixBytes));
		View->Suffix = TConstArrayView<uint8>(Suffix, static_cast<int32>(SuffixBytes));
	}

	// Container header
	const uint8* Checksum;
	uint32 Reserved;
	uint32 SectionCount;
	if (!ShaderColumnReadBytes(*Container, GColumnChecksumBytes, Checksum) || !ShaderColumnReadVarUInt32(*Container, Reserved) || !ShaderColumnReadVarUInt32(*Container, SectionCount))
	{
		return false;
	}

	if constexpr (bBuild)
	{
		DXBCScan->header.identifier = GColumnContainerIdentifier;
		FMemory::Memcpy(DXBCScan->header.privateChecksum, Checksum, GColumnChecksumBytes);
		DXBCScan->header.reserved = Reserved;
		DXBCScan->header.byteCount = 0;
		DXBCScan->header.chunkCount = SectionCount;
	}

	// Parts, the bitcode part is produced by the materialization
	for (uint32 i = 0; i < SectionCount; i++)
	{
		const uint8* FourCCBytes;
		if (!ShaderColumnReadBytes(*Container, sizeof(uint32), FourCCBytes))
		{
			return false;
		}

		uint32 FourCC;
		FMemory::Memcpy(&FourCC, FourCCBytes, sizeof(FourCC));
		if (FourCC == static_cast<uint32>(DXBCPhysicalBlockType::DXIL))
		{
			if constexpr (bBuild)
			{
				DXBCScan->AddPhysicalBlock(DXBCPhysicalBlockType::DXIL);
			}

			continue;
		}

		uint32 Length;
		const uint8* Bytes;
		FShaderColumnCursor* Part = Cursor(EColumnKind::Part, 0, FourCC);
		if (!Part || !ShaderColumnReadVarUInt32(*Container, Length) || !ShaderColumnReadBytes(*Part, Length, Bytes))
		{
			return false;
		}

		if constexpr (bBuild)
		{
			DXBCPhysicalBlock& Block = DXBCScan->AddPhysicalBlock(static_cast<DXBCPhysicalBlockType>(FourCC));
			Block.ptr = Bytes;
			Block.length = Length;
		}
	}

	return true;
}

template<bool bBuild>
bool FColumnDecoderDXIL::DecodeModule(DXILPhysicalBlockScan* Scan)
{
	FShaderColumnCursor* ModuleHeader = Cursor(EColumnKind::ModuleHeader);
	if (!ModuleHeader)
	{
		return false;
	}

	// Program header
	const uint8* ProgramVersion;
	const uint8* ProgramType;
	const uint8* Version;
	uint32 CodeOffset;
	if (!ShaderColumnReadBytes(*ModuleHeader, sizeof(uint16), ProgramVersion) || !ShaderColumnReadBytes(*ModuleHeader, sizeof(uint16), ProgramType) ||
		!ShaderColumnReadBytes(*ModuleHeader, sizeof(uint32), Version) || !ShaderColumnReadVarUInt32(*ModuleHeader, CodeOffset))
	{
		return false;
	}

	LLVMBlock* Root = nullptr;
	if constexpr (bBuild)
	{
		DXILHeader Header{};
		FMemory::Memcpy(&Header.programVersion, ProgramVersion, sizeof(Header.programVersion));
		FMemory::Memcpy(&Header.programType, ProgramType, sizeof(Header.programType));
		FMemory::Memcpy(&Header.version, Version, sizeof(Header.version));
		Header.identifier = static_cast<uint32>(DXBCPhysicalBlockType::DXIL);
		Header.codeOffset = CodeOffset;
		Scan->SetHeader(Header);
		Root = &Scan->GetRoot();
	}

	for (LLVMBlockMetadata*& Metadata : MetadataBlocks)
	{
		Metadata = nullptr;
	}

	UidCounter = 0;
	return DecodeBlock<bBuild>(Root, static_cast<uint32>(LLVMReservedBlock::Module));
}

template<bool bBuild>
bool FColumnDecoderDXIL::DecodeBlock(LLVMBlock* Block, uint32 BlockId)
{
	FShaderColumnCursor* Lengths = BlockId < GColumnCachedBlockIds ? CachedCursor(Cache.LengthsColumns[BlockId], EColumnKind::Lengths, BlockId) : Cursor(EColumnKind::Lengths, BlockId);
	if (!Lengths)
	{
		return false;
	}

	uint64 Header;
	uint32 ChildCount;
	if (!ShaderColumnReadVarUInt(*Lengths, Header) || !ShaderColumnReadVarUInt32(*Lengths, ChildCount))
	{
		return false;
	}

	const uint32 ElementCount = static_cast<uint32>(Header >> GColumnAbbreviationWidthBits);
	const uint32 AbbreviationSize = static_cast<uint32>(Header & ((1u << GColumnAbbreviationWidthBits) - 1));
	if (ChildCount > ElementCount && BlockId != static_cast<uint32>(LLVMReservedBlock::Info))
	{
		return false;
	}

	if constexpr (bBuild)
	{
		Block->id = BlockId;
		Block->uid = UidCounter++;
		Block->abbreviationSize = AbbreviationSize;
		Block->metadata = BlockId < GColumnCachedBlockIds ? MetadataBlocks[BlockId] : nullptr;
	}

	// Block info children carry only their id
	if (BlockId == static_cast<uint32>(LLVMReservedBlock::Info))
	{
		for (uint32 i = 0; i < ChildCount; i++)
		{
			uint32 Run;
			uint32 ChildId;
			if (!ShaderColumnReadVarUInt32(*Lengths, Run) || !ShaderColumnReadVarUInt32(*Lengths, ChildId))
			{
				return false;
			}

			if constexpr (bBuild)
			{
				LLVMBlockMetadata* Metadata = new LLVMBlockMetadata();
				Metadata->id = ChildId;
				Metadata->uid = UidCounter++;
				Block->blocks.Add(Metadata);
				if (ChildId < GColumnCachedBlockIds)
				{
					MetadataBlocks[ChildId] = Metadata;
				}
			}
		}

		return true;
	}

	// Child positions
	TArray<uint32, TInlineAllocator<16>> ChildPositions;
	TArray<uint32, TInlineAllocator<16>> ChildIds;
	ChildPositions.SetNumUninitialized(ChildCount);
	ChildIds.SetNumUninitialized(ChildCount);

	uint32 Position = 0;
	for (uint32 i = 0; i < ChildCount; i++)
	{
		uint32 Run;
		if (!ShaderColumnReadVarUInt32(*Lengths, Run) || !ShaderColumnReadVarUInt32(*Lengths, ChildIds[i]) || Run >= ElementCount - Position)
		{
			return false;
		}

		Position += Run;
		ChildPositions[i] = Position;
		Position++;
	}

	FShaderColumnCursor* FieldIds = BlockId < GColumnCachedBlockIds ? CachedCursor(Cache.FieldIdsColumns[BlockId], EColumnKind::FieldIds, BlockId) : Cursor(EColumnKind::FieldIds, BlockId);
	if (!FieldIds && ElementCount > ChildCount)
	{
		return false;
	}

	if constexpr (bBuild)
	{
		Block->elements.Reserve(ElementCount);
		Block->records.Reserve(ElementCount - ChildCount);
		Block->blocks.Reserve(ChildCount);
	}

	// Elements in order
	uint32 NextChild = 0;
	for (uint32 i = 0; i < ElementCount; i++)
	{
		if (NextChild < ChildCount && ChildPositions[NextChild] == i)
		{
			LLVMBlock* Child = nullptr;
			if constexpr (bBuild)
			{
				Child = new LLVMBlock();
				Block->AddBlock(Child);
			}

			if (!DecodeBlock<bBuild>(Child, ChildIds[NextChild++]))
			{
				return false;
			}

			continue;
		}

		uint32 RecordId;
		if (!FieldIds || !ShaderColumnReadVarUInt32(*FieldIds, RecordId))
		{
			return false;
		}

		LLVMRecord* Record = nullptr;
		if constexpr (bBuild)
		{
			Block->AddRecord(LLVMRecord());
			Record = &Block->records.Last();
			Record->id = RecordId;
		}

		if (!DecodeRecord<bBuild>(Record, BlockId, RecordId))
		{
			return false;
		}
	}

	return true;
}

template<bool bBuild>
bool FColumnDecoderDXIL::DecodeRecord(LLVMRecord* Record, uint32 BlockId, uint32 RecordId)
{
	if (RecordId == GClusterBlobRecordId && BlockId == static_cast<uint32>(LLVMReservedBlock::Function))
	{
		return DecodeBlob<bBuild>(Record);
	}

	// Column lookups cached per block and record id
	FColumnRecordCache Uncached;
	FColumnRecordCache& RecordCache = BlockId < GColumnCachedBlockIds && static_cast<int32>(RecordId) < Cache.RecordLimits[BlockId] ? Cache.RecordColumns[Cache.RecordBases[BlockId] + RecordId] : Uncached;
	FShaderColumnCursor* Counts = CachedCursor(RecordCache.Counts, EColumnKind::FieldCounts, BlockId, RecordId);
	if (!Counts)
	{
		return false;
	}

	uint32 OpCount;
	if (!ShaderColumnReadVarUInt32(*Counts, OpCount))
	{
		return false;
	}

	uint64_t* Ops = nullptr;
	if constexpr (bBuild)
	{
		Record->opCount = OpCount;
		if (OpCount > 0)
		{
			Ops = reinterpret_cast<uint64_t*>(Arena->Allocate(sizeof(uint64_t) * OpCount, alignof(uint64_t)));
			Record->ops = Ops;
		}
	}

	if (OpCount == 0)
	{
		return true;
	}

	// Slot columns sit back to back in key order
	const EColumnKind OpsKindOfBlock = OpsKind(BlockId);
	if (RecordCache.Ops == INDEX_NONE)
	{
		RecordCache.Ops = Cursors.FindColumn(ColumnKey(OpsKindOfBlock, BlockId, RecordId, 0));
		if (RecordCache.Ops == INDEX_NONE)
		{
			return false;
		}
	}

	const uint32 SlotCount = FMath::Min(OpCount, GColumnFieldSlots);
	const uint64 SlotKey = ColumnKey(OpsKindOfBlock, BlockId, RecordId, 0);
	const int32 LastSlot = RecordCache.Ops + static_cast<int32>(SlotCount) - 1;
	if (LastSlot >= Cursors.ColumnCount || Cursors.Keys[LastSlot] != SlotKey + SlotCount - 1)
	{
		return false;
	}

	// A walk only moves the cursors, deltas restart at the next shader anyway
	for (uint32 Slot = 0; Slot < SlotCount; Slot++)
	{
		FShaderColumnCursor& Slots = Cursors.Columns[RecordCache.Ops + Slot];
		if constexpr (!bBuild)
		{
			if (!ShaderColumnSkipVarUInt(Slots))
			{
				return false;
			}

			continue;
		}

		uint64 Encoded;
		if (!ShaderColumnReadVarUInt(Slots, Encoded))
		{
			return false;
		}

		Slots.Last += static_cast<uint64>(ShaderColumnZigZagDecode(Encoded));
		Ops[Slot] = Slots.Last;
	}

	if (OpCount <= GColumnFieldSlots)
	{
		return true;
	}

	FShaderColumnCursor* Arrays = CachedCursor(RecordCache.Arrays, EColumnKind::FieldArrays, BlockId, RecordId);
	if (!Arrays)
	{
		return false;
	}

	for (uint32 Slot = GColumnFieldSlots; Slot < OpCount; Slot++)
	{
		if constexpr (!bBuild)
		{
			if (!ShaderColumnSkipVarUInt(*Arrays))
			{
				return false;
			}

			continue;
		}

		uint64 Value;
		if (!ShaderColumnReadVarUInt(*Arrays, Value))
		{
			return false;
		}

		Ops[Slot] = Value;
	}

	return true;
}

template<bool bBuild>
bool FColumnDecoderDXIL::DecodeBlob(LLVMRecord* Record)
{
	FShaderColumnCursor* BlobHeader = Cursor(EColumnKind::BlobHeader);
	FShaderColumnCursor* Tags = Cursor(EColumnKind::Tags);
	FShaderColumnCursor* Tags2 = Cursor(EColumnKind::Tags2);
	FShaderColumnCursor* Rank = Cursor(EColumnKind::Rank);
	FShaderColumnCursor* Near = Cursor(EColumnKind::Near);
	FShaderColumnCursor* Far = Cursor(EColumnKind::Far);
	if (!BlobHeader || !Tags || !Tags2 || !Rank || !Near || !Far)
	{
		return false;
	}

	FColumnBlobStreams Streams;
	if (!ShaderColumnReadVarUInt32(*BlobHeader, Streams.ItemCount) || !ShaderColumnReadVarUInt32(*BlobHeader, Streams.RankBytes) ||
		!ShaderColumnReadVarUInt32(*BlobHeader, Streams.NearBytes) || !ShaderColumnReadVarUInt32(*BlobHeader, Streams.FarBytes))
	{
		return false;
	}

	const uint8* RankBytes;
	const uint8* NearBytes;
	const uint8* FarBytes;
	if (!ShaderColumnReadBytes(*Rank, Streams.RankBytes, RankBytes) || !ShaderColumnReadBytes(*Near, Streams.NearBytes, NearBytes) || !ShaderColumnReadBytes(*Far, Streams.FarBytes, FarBytes))
	{
		return false;
	}

	const uint32 TagBytes = (Streams.ItemCount + 8 - 1) / 8;
	if constexpr (!bBuild)
	{
		return ReadTagRuns(*Tags, Streams.ItemCount, nullptr) && ReadTagRuns(*Tags2, Streams.ItemCount, nullptr);
	}
	else
	{
		// Header in the shape the expansion reads
		DXStream HeaderStream;
		LLVMBitStreamWriter Header(HeaderStream);
		Header.VBR<uint32>(Streams.ItemCount, GClusterHeaderVBRWidth);
		Header.AlignDWord();
		Header.VBR<uint32>(Streams.RankBytes, GClusterHeaderVBRWidth);
		Header.VBR<uint32>(Streams.NearBytes, GClusterHeaderVBRWidth);
		Header.VBR<uint32>(Streams.FarBytes, GClusterHeaderVBRWidth);
		Header.AlignDWord();
		Header.Close();

		// Streams back to back in whole qwords
		const uint32 HeaderBytes = HeaderStream.GetByteSize();
		const uint32 BlobBytes = Align(HeaderBytes + 2 * TagBytes + Streams.RankBytes + Streams.NearBytes + Streams.FarBytes, GColumnBlobAlignment);
		uint8* Blob = Arena->Allocate(FMath::Max(GColumnBlobAlignment, BlobBytes), GColumnBlobAlignment);
		FMemory::Memzero(Blob, BlobBytes);
		FMemory::Memcpy(Blob, HeaderStream.GetData(), HeaderBytes);

		uint8* TagBits = Blob + HeaderBytes;
		if (!ReadTagRuns(*Tags, Streams.ItemCount, TagBits) || !ReadTagRuns(*Tags2, Streams.ItemCount, TagBits + TagBytes))
		{
			return false;
		}

		uint8* Streams3 = TagBits + 2 * TagBytes;
		FMemory::Memcpy(Streams3, RankBytes, Streams.RankBytes);
		FMemory::Memcpy(Streams3 + Streams.RankBytes, NearBytes, Streams.NearBytes);
		FMemory::Memcpy(Streams3 + Streams.RankBytes + Streams.NearBytes, FarBytes, Streams.FarBytes);

		Record->blob = Blob;
		Record->blobSize = BlobBytes;
		return true;
	}
}
