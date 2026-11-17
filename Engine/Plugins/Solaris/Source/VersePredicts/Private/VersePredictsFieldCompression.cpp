// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsFieldCompression.h"

#include "Async/UniqueLock.h"
#include "Compression/lz4.h"
#include "HAL/LowLevelMemStats.h"
#include "HAL/LowLevelMemTracker.h"
#include "Serialization/MemoryWriter.h"
#include "VersePredictsContext.h"

DECLARE_LLM_MEMORY_STAT(TEXT("VersePredicts"), STAT_VersePredictsLLM, STATGROUP_LLMFULL);
DECLARE_LLM_MEMORY_STAT(TEXT("VersePredictsFieldCompression"), STAT_VersePredictsFieldCompressionLLM, STATGROUP_LLMFULL);
/** Children of Networking roll into its amount: only Networking feeds the summary stat, which each tag writing it would overwrite. */
LLM_DEFINE_TAG(VersePredicts, NAME_None, TEXT("Networking"), GET_STATFNAME(STAT_VersePredictsLLM), NAME_None);
LLM_DEFINE_TAG(VersePredictsFieldCompression, "FieldCompression", "VersePredicts", GET_STATFNAME(STAT_VersePredictsFieldCompressionLLM), NAME_None);

namespace VersePredictsNet
{
	namespace FieldCompressionPrivate
	{
		/** Node ID, section size and server frame of a raw section. */
		constexpr int32 RawSectionHeaderBytes = sizeof(int32) + sizeof(uint32) + sizeof(uint64);
		/** End-of-records cell and end-of-sections node ID. */
		constexpr int32 RawTrailerBytes = sizeof(uint64) + sizeof(int32);
		/** Node ID and server frame of a compressed section. */
		constexpr int32 CompressedSectionHeaderBytes = sizeof(int32) + sizeof(uint64);
		constexpr int32 MaxVarIntBytes = 3;
		/** The zero block size that ends a compressed packet, so one cut at a block boundary doesn't read as whole. */
		constexpr int32 EndOfBlocksBytes = 1;
		/** Cell, serial, sequence number, flags and field count, and one field's index and size. */
		constexpr int32 MinRecordBytes = sizeof(uint64) + sizeof(uint32) + sizeof(uint32) + sizeof(uint8) + sizeof(uint16) + sizeof(uint16) + sizeof(uint32);
		/** A record tried compressed on its own is tried only when it needs at most this ratio to fit: past it, the trial costs more than it can win. */
		constexpr int32 MaxAloneRatio = 8;
		constexpr int32 Acceleration = 1;

		static_assert(LZ4_COMPRESSBOUND(MaxFieldPacketRecordBytes) < (1 << (7 * MaxVarIntBytes)));

		int32 VarIntBytes(uint32 Value)
		{
			int32 NumBytes = 1;
			for (; Value >= 0x80; Value >>= 7)
			{
				++NumBytes;
			}
			return NumBytes;
		}

		void WriteVarInt(TArray<uint8>& Out, uint32 Value)
		{
			for (; Value >= 0x80; Value >>= 7)
			{
				Out.Add(static_cast<uint8>(Value | 0x80));
			}
			Out.Add(static_cast<uint8>(Value));
		}

		bool ReadVarInt(TConstArrayView<uint8> In, int32& InOutOffset, uint32& OutValue)
		{
			OutValue = 0;
			for (int32 Shift = 0; Shift < 7 * MaxVarIntBytes; Shift += 7)
			{
				if (InOutOffset >= In.Num())
				{
					return false;
				}
				const uint8 Byte = In[InOutOffset++];
				OutValue |= static_cast<uint32>(Byte & 0x7F) << Shift;
				if ((Byte & 0x80) == 0)
				{
					return true;
				}
			}
			return false;
		}

		template<typename T>
		void AppendPod(TArray<uint8>& Out, T Value)
		{
			Out.Append(reinterpret_cast<const uint8*>(&Value), sizeof(T));
		}

		template<typename T>
		bool ReadPod(TConstArrayView<uint8> In, int32& InOutOffset, T& OutValue)
		{
			if (In.Num() - InOutOffset < static_cast<int32>(sizeof(T)))
			{
				return false;
			}
			FMemory::Memcpy(&OutValue, In.GetData() + InOutOffset, sizeof(T));
			InOutOffset += sizeof(T);
			return true;
		}

		/** The largest raw size whose LZ4 worst case is at most CompressedBytes. */
		int32 MaxRawForCompressed(int32 CompressedBytes)
		{
			int32 RawBytes = FMath::Max(CompressedBytes - 16, 0);
			while (RawBytes > 0 && LZ4_COMPRESSBOUND(RawBytes) > CompressedBytes)
			{
				--RawBytes;
			}
			return RawBytes;
		}
	}

	/** One writer's buffers. The compression ones, LZ4 state included, are allocated by the first compressed packet. */
	struct FFieldPacketWriterBuffers::FScratch
	{
		/** The lane writes records through this archive, outside any scope of ours: Record grows here, under the tag. */
		class FRecordWriter final : public FMemoryWriter
		{
		public:
			using FMemoryWriter::FMemoryWriter;

			virtual void Serialize(void* Data, int64 Num) override
			{
				if (Offset + Num > Bytes.Max())
				{
					LLM_SCOPE_BYTAG(VersePredictsFieldCompression);
					Bytes.AddUninitialized(static_cast<int32>(Offset + Num - Bytes.Num()));
				}
				FMemoryWriter::Serialize(Data, Num);
			}
		};

		TUniquePtr<LZ4_stream_t> Stream;
		/** The records in the packet so far, contiguous and never reallocated: LZ4 matches against them where they are. */
		TArray<uint8> Raw;
		TArray<uint8> Record;
		/** At least the largest packet budget seen: a block that doesn't fit the packet is refused anyway. */
		TArray<uint8> Block;
		FRecordWriter RecordWriter{Record};

		void PrepareToCompress(int32 MaxBytes)
		{
			if (Stream && Raw.Max() >= MaxFieldPacketRecordBytes && Block.Num() >= MaxBytes)
			{
				return;
			}
			LLM_SCOPE_BYTAG(VersePredictsFieldCompression);
			if (!Stream)
			{
				Stream = MakeUnique<LZ4_stream_t>();
				LZ4_initStream(Stream.Get(), sizeof(LZ4_stream_t));
			}
			Raw.Reserve(MaxFieldPacketRecordBytes);
			if (Block.Num() < MaxBytes)
			{
				Block.Reserve(MaxBytes);
				Block.SetNumUninitialized(MaxBytes, EAllowShrinking::No);
			}
		}
	};

	FFieldPacketWriterBuffers::FFieldPacketWriterBuffers() = default;

	FFieldPacketWriterBuffers::~FFieldPacketWriterBuffers()
	{
		if (!ensureMsgf(FreeScratches.Num() == Scratches.Num(), TEXT("A field packet writer outlives the buffers it writes in")))
		{
			LeakScratchesInUse();
		}
	}

	void FFieldPacketWriterBuffers::Trim()
	{
		UE::TUniqueLock Lock(Mutex);
		if (!ensureMsgf(FreeScratches.Num() == Scratches.Num(), TEXT("Field packet buffers trimmed while a writer writes in them")))
		{
			return;
		}
		FreeScratches.Empty();
		Scratches.Empty();
	}

	void FFieldPacketWriterBuffers::LeakScratchesInUse()
	{
		for (TUniquePtr<FScratch>& Scratch : Scratches)
		{
			if (!FreeScratches.Contains(Scratch.Get()))
			{
				// A live writer still uses it: leaked rather than freed under the writer.
				(void)Scratch.Release();
			}
		}
	}

	FFieldPacketWriterBuffers::FScratch& FFieldPacketWriterBuffers::Acquire()
	{
		UE::TUniqueLock Lock(Mutex);
		if (FreeScratches.IsEmpty())
		{
			LLM_SCOPE_BYTAG(VersePredictsFieldCompression);
			FScratch& Scratch = *Scratches.Add_GetRef(MakeUnique<FScratch>());
			FreeScratches.Reserve(Scratches.Num());
			return Scratch;
		}
		return *FreeScratches.Pop(EAllowShrinking::No);
	}

	void FFieldPacketWriterBuffers::Release(FScratch& Scratch)
	{
		UE::TUniqueLock Lock(Mutex);
		FreeScratches.Add(&Scratch);
	}

	FFieldPacketWriter::FFieldPacketWriter(FFieldPacketWriterBuffers& InBuffers, TArray<uint8>& InOutBytes, int32 InMaxBytes, bool bInCompress)
		: Buffers(InBuffers)
		, Bytes(InOutBytes)
		, Scratch(InBuffers.Acquire())
		, MaxBytes(InMaxBytes)
		, bCompress(bInCompress)
	{
	}

	FFieldPacketWriter::~FFieldPacketWriter()
	{
		Buffers.Release(Scratch);
	}

	bool FFieldPacketWriter::BeginSection(int32 NodeID, uint64 ServerFrame)
	{
		using namespace FieldCompressionPrivate;

		Bytes.Reset();
		NumRecords = 0;
		if (MaxBytes < 1 + RawSectionHeaderBytes + RawTrailerBytes + MinRecordBytes)
		{
			return false;
		}

		Bytes.Add(static_cast<uint8>(bCompress ? EFieldPacketFormat::LZ4 : EFieldPacketFormat::Raw));
		AppendPod(Bytes, NodeID);
		SectionStart = Bytes.Num();
		if (!bCompress)
		{
			AppendPod(Bytes, uint32{0});
		}
		AppendPod(Bytes, ServerFrame);

		if (bCompress)
		{
			Scratch.PrepareToCompress(MaxBytes);
			LZ4_resetStream_fast(Scratch.Stream.Get());
			Scratch.Raw.Reset();
			PendingStart = 0;
			bAloneFailed = false;
		}
		return true;
	}

	bool FFieldPacketWriter::CanTakeMore() const
	{
		using namespace FieldCompressionPrivate;

		if (!bCompress)
		{
			return MaxBytes - Bytes.Num() - RawTrailerBytes >= MinRecordBytes;
		}
		if (Scratch.Raw.Num() + MinRecordBytes > MaxFieldPacketRecordBytes)
		{
			return false;
		}
		const int32 FreeBytes = MaxBytes - EndOfBlocksBytes - Bytes.Num();
		return bAloneFailed ? MaxRawForCompressed(FreeBytes - MaxVarIntBytes) >= MinRecordBytes : FreeBytes > 1;
	}

	bool FFieldPacketWriter::MightFit(int32 RawBytes) const
	{
		using namespace FieldCompressionPrivate;

		if (!bCompress)
		{
			return Bytes.Num() + RawBytes + RawTrailerBytes <= MaxBytes;
		}
		if (Scratch.Raw.Num() + RawBytes > MaxFieldPacketRecordBytes)
		{
			return false;
		}
		if (FitsCompressed(Scratch.Raw.Num() - PendingStart + RawBytes) || FitsCompressed(RawBytes))
		{
			return true;
		}
		return !bAloneFailed && RawBytes <= (MaxBytes - EndOfBlocksBytes - Bytes.Num() - MaxVarIntBytes) * MaxAloneRatio;
	}

	int32 FFieldPacketWriter::MakeRoom()
	{
		using namespace FieldCompressionPrivate;

		if (!bCompress)
		{
			return FMath::Max(MaxBytes - Bytes.Num() - RawTrailerBytes, 0);
		}
		FlushPending();
		const int32 RawRoom = MaxRawForCompressed(MaxBytes - EndOfBlocksBytes - Bytes.Num() - MaxVarIntBytes);
		return FMath::Min(RawRoom, MaxFieldPacketRecordBytes - Scratch.Raw.Num());
	}

	FArchive& FFieldPacketWriter::BeginRecord()
	{
		Scratch.Record.Reset();
		Scratch.RecordWriter.Seek(0);
		return Scratch.RecordWriter;
	}

	bool FFieldPacketWriter::TryCommitRecord()
	{
		using namespace FieldCompressionPrivate;

		const int32 RecordBytes = Scratch.Record.Num();
		if (RecordBytes == 0)
		{
			return false;
		}

		if (!bCompress)
		{
			if (Bytes.Num() + RecordBytes + RawTrailerBytes > MaxBytes)
			{
				return false;
			}
			Bytes.Append(Scratch.Record);
			++NumRecords;
			return true;
		}

		if (Scratch.Raw.Num() + RecordBytes > MaxFieldPacketRecordBytes)
		{
			return false;
		}
		if (!FitsCompressed(Scratch.Raw.Num() - PendingStart + RecordBytes))
		{
			FlushPending();
			if (!FitsCompressed(RecordBytes))
			{
				return TryCommitAlone(RecordBytes);
			}
		}
		Scratch.Raw.Append(Scratch.Record);
		++NumRecords;
		return true;
	}

	bool FFieldPacketWriter::EndSection()
	{
		if (NumRecords == 0)
		{
			Bytes.Reset();
			return false;
		}

		if (bCompress)
		{
			FlushPending();
			FieldCompressionPrivate::WriteVarInt(Bytes, 0);
		}
		else
		{
			uint64 EndOfRecords = 0;
			int32 EndOfSections = FVersePredictsNode::InvalidID;
			FieldCompressionPrivate::AppendPod(Bytes, EndOfRecords);
			const uint32 SectionBytes = static_cast<uint32>(Bytes.Num() - SectionStart - sizeof(uint32));
			FMemory::Memcpy(Bytes.GetData() + SectionStart, &SectionBytes, sizeof(SectionBytes));
			FieldCompressionPrivate::AppendPod(Bytes, EndOfSections);
		}
		check(Bytes.Num() <= MaxBytes);
		return true;
	}

	bool FFieldPacketWriter::FitsCompressed(int32 RawBytes) const
	{
		return Bytes.Num() + FieldCompressionPrivate::MaxVarIntBytes + LZ4_COMPRESSBOUND(RawBytes) <= MaxBytes - FieldCompressionPrivate::EndOfBlocksBytes;
	}

	void FFieldPacketWriter::FlushPending()
	{
		const int32 PendingBytes = Scratch.Raw.Num() - PendingStart;
		if (PendingBytes == 0)
		{
			return;
		}
		const int32 CompressedBytes = LZ4_compress_fast_continue(Scratch.Stream.Get(), reinterpret_cast<const char*>(Scratch.Raw.GetData() + PendingStart),
			reinterpret_cast<char*>(Scratch.Block.GetData()), PendingBytes, Scratch.Block.Num(), FieldCompressionPrivate::Acceleration);
		check(CompressedBytes > 0);
		AppendBlock(CompressedBytes);
		check(Bytes.Num() <= MaxBytes - FieldCompressionPrivate::EndOfBlocksBytes);
	}

	bool FFieldPacketWriter::TryCommitAlone(int32 RecordBytes)
	{
		using namespace FieldCompressionPrivate;

		if (bAloneFailed || RecordBytes > (MaxBytes - EndOfBlocksBytes - Bytes.Num() - MaxVarIntBytes) * MaxAloneRatio)
		{
			return false;
		}

		const int32 RecordStart = Scratch.Raw.Num();
		Scratch.Raw.Append(Scratch.Record);
		const int32 CompressedBytes = LZ4_compress_fast_continue(Scratch.Stream.Get(), reinterpret_cast<const char*>(Scratch.Raw.GetData() + RecordStart),
			reinterpret_cast<char*>(Scratch.Block.GetData()), RecordBytes, Scratch.Block.Num(), FieldCompressionPrivate::Acceleration);
		if (CompressedBytes > 0 && Bytes.Num() + FieldCompressionPrivate::VarIntBytes(CompressedBytes) + CompressedBytes <= MaxBytes - FieldCompressionPrivate::EndOfBlocksBytes)
		{
			AppendBlock(CompressedBytes);
			++NumRecords;
			return true;
		}

		// The stream state now matches against the dropped record, which the client never sees: rebuild it from the blocks sent.
		bAloneFailed = true;
		Scratch.Raw.SetNum(RecordStart, EAllowShrinking::No);
		LZ4_loadDict(Scratch.Stream.Get(), reinterpret_cast<const char*>(Scratch.Raw.GetData()), Scratch.Raw.Num());
		return false;
	}

	void FFieldPacketWriter::AppendBlock(int32 CompressedBytes)
	{
		FieldCompressionPrivate::WriteVarInt(Bytes, static_cast<uint32>(CompressedBytes));
		Bytes.Append(Scratch.Block.GetData(), CompressedBytes);
		PendingStart = Scratch.Raw.Num();
	}

	bool DecodeFieldPacket(TConstArrayView<uint8> Packet, TArray<uint8>& DecodeBuffer, TFunctionRef<void(int32 NodeID, TConstArrayView<uint8> Section)> OnSection)
	{
		using namespace FieldCompressionPrivate;

		if (Packet.IsEmpty() || Packet[0] >= static_cast<uint8>(EFieldPacketFormat::Count))
		{
			return false;
		}

		int32 Offset = 1;
		if (Packet[0] == static_cast<uint8>(EFieldPacketFormat::Raw))
		{
			for (;;)
			{
				int32 NodeID = FVersePredictsNode::InvalidID;
				uint32 SectionBytes = 0;
				if (!ReadPod(Packet, Offset, NodeID))
				{
					return false;
				}
				if (NodeID == FVersePredictsNode::InvalidID)
				{
					return Offset == Packet.Num();
				}
				if (!ReadPod(Packet, Offset, SectionBytes) || SectionBytes > static_cast<uint32>(Packet.Num() - Offset))
				{
					return false;
				}
				OnSection(NodeID, Packet.Mid(Offset, static_cast<int32>(SectionBytes)));
				Offset += static_cast<int32>(SectionBytes);
			}
		}

		int32 NodeID = FVersePredictsNode::InvalidID;
		uint64 ServerFrame = 0;
		if (!ReadPod(Packet, Offset, NodeID) || !ReadPod(Packet, Offset, ServerFrame) || NodeID == FVersePredictsNode::InvalidID)
		{
			return false;
		}

		constexpr int32 MaxSectionBytes = sizeof(uint64) + MaxFieldPacketRecordBytes + sizeof(uint64);
		if (DecodeBuffer.Num() < MaxSectionBytes)
		{
			LLM_SCOPE_BYTAG(VersePredictsFieldCompression);
			DecodeBuffer.SetNumUninitialized(MaxSectionBytes);
		}
		FMemory::Memcpy(DecodeBuffer.GetData(), &ServerFrame, sizeof(uint64));
		char* const Records = reinterpret_cast<char*>(DecodeBuffer.GetData() + sizeof(uint64));
		int32 RecordBytes = 0;
		LZ4_streamDecode_t DecodeStream;
		LZ4_setStreamDecode(&DecodeStream, nullptr, 0);
		for (;;)
		{
			uint32 BlockBytes = 0;
			if (!ReadVarInt(Packet, Offset, BlockBytes) || BlockBytes > static_cast<uint32>(Packet.Num() - Offset))
			{
				return false;
			}
			if (BlockBytes == 0)
			{
				break;
			}
			const int32 Decoded = LZ4_decompress_safe_continue(&DecodeStream, reinterpret_cast<const char*>(Packet.GetData() + Offset), Records + RecordBytes,
				static_cast<int32>(BlockBytes), MaxFieldPacketRecordBytes - RecordBytes);
			if (Decoded <= 0)
			{
				return false;
			}
			RecordBytes += Decoded;
			Offset += static_cast<int32>(BlockBytes);
		}
		if (RecordBytes == 0 || Offset != Packet.Num())
		{
			return false;
		}
		const uint64 EndOfRecords = 0;
		FMemory::Memcpy(Records + RecordBytes, &EndOfRecords, sizeof(uint64));
		OnSection(NodeID, TConstArrayView<uint8>(DecodeBuffer.GetData(), static_cast<int32>(sizeof(uint64)) + RecordBytes + static_cast<int32>(sizeof(uint64))));
		return true;
	}

	bool CompressFieldPayload(TConstArrayView64<uint8> Raw, TArray64<uint8>& Out)
	{
		if (Raw.IsEmpty() || Raw.Num() > MaxFieldPayloadRawBytes)
		{
			return false;
		}
		LLM_SCOPE_BYTAG(VersePredictsFieldCompression);
		const int32 RawBytes = static_cast<int32>(Raw.Num());
		TArray64<uint8> Compressed;
		Compressed.SetNumUninitialized(sizeof(int32) + LZ4_compressBound(RawBytes));
		FMemory::Memcpy(Compressed.GetData(), &RawBytes, sizeof(int32));
		const int32 CompressedBytes = LZ4_compress_default(reinterpret_cast<const char*>(Raw.GetData()), reinterpret_cast<char*>(Compressed.GetData() + sizeof(int32)),
			RawBytes, static_cast<int32>(Compressed.Num() - sizeof(int32)));
		if (CompressedBytes <= 0 || static_cast<int64>(sizeof(int32)) + CompressedBytes >= Raw.Num())
		{
			return false;
		}
		Compressed.SetNum(sizeof(int32) + CompressedBytes, EAllowShrinking::No);
		Out = MoveTemp(Compressed);
		return true;
	}

	bool DecompressFieldPayload(TConstArrayView64<uint8> Compressed, TArray64<uint8>& OutRaw)
	{
		int32 RawBytes = 0;
		if (Compressed.Num() <= static_cast<int64>(sizeof(int32)) || Compressed.Num() > LZ4_MAX_INPUT_SIZE)
		{
			return false;
		}
		FMemory::Memcpy(&RawBytes, Compressed.GetData(), sizeof(int32));
		// LZ4 decodes to less than 255 bytes per byte it reads: a larger size is corrupt and isn't allocated.
		const int64 MaxDecodedBytes = (Compressed.Num() - static_cast<int64>(sizeof(int32))) * 255;
		if (RawBytes <= 0 || RawBytes > MaxFieldPayloadRawBytes || RawBytes > MaxDecodedBytes)
		{
			return false;
		}
		LLM_SCOPE_BYTAG(VersePredictsFieldCompression);
		OutRaw.SetNumUninitialized(RawBytes);
		const int32 Decoded = LZ4_decompress_safe(reinterpret_cast<const char*>(Compressed.GetData() + sizeof(int32)), reinterpret_cast<char*>(OutRaw.GetData()),
			static_cast<int32>(Compressed.Num() - sizeof(int32)), RawBytes);
		return Decoded == RawBytes;
	}
}
