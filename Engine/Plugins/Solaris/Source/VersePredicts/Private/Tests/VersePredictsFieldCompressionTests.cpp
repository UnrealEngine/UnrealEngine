// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsFieldCompression.h"

#include "Async/Fundamental/Scheduler.h"
#include "Compression/lz4.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Serialization/Archive.h"
#include "Tasks/Task.h"
#include "VersePredictsContext.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

namespace VersePredictsFieldCompressionTests
{
	/** A record shaped like the lane's: cell, serial, sequence number, flags, two fields. bNoisy fills the values with random bytes. */
	TArray<uint8> MakeRecord(FRandomStream& Random, uint64 Cell, uint32 Seq, int32 ValueBytes, bool bNoisy)
	{
		TArray<uint8> Record;
		auto Append = [&Record](const void* Data, int32 NumBytes)
		{
			Record.Append(static_cast<const uint8*>(Data), NumBytes);
		};
		const uint32 Serial = Seq * 3;
		const uint8 Flags = 0;
		const uint16 NumFields = 2;
		Append(&Cell, sizeof(Cell));
		Append(&Serial, sizeof(Serial));
		Append(&Seq, sizeof(Seq));
		Append(&Flags, sizeof(Flags));
		Append(&NumFields, sizeof(NumFields));
		for (uint16 Field = 0; Field < NumFields; ++Field)
		{
			const uint32 NumBytes = static_cast<uint32>(ValueBytes);
			Append(&Field, sizeof(Field));
			Append(&NumBytes, sizeof(NumBytes));
			for (int32 Index = 0; Index < ValueBytes; ++Index)
			{
				Record.Add(bNoisy ? static_cast<uint8>(Random.RandHelper(256)) : static_cast<uint8>((Index * 7 + Field) & 0x1F));
			}
		}
		return Record;
	}

	/** Commits the records that fit, in order, stopping at the first one that doesn't; returns the records it committed, concatenated. */
	TArray<uint8> FillPacket(VersePredictsNet::FFieldPacketWriter& Writer, const TArray<TArray<uint8>>& Records, int32& OutNumCommitted)
	{
		TArray<uint8> Committed;
		OutNumCommitted = 0;
		for (const TArray<uint8>& Record : Records)
		{
			if (!Writer.CanTakeMore())
			{
				break;
			}
			Writer.BeginRecord().Serialize(const_cast<uint8*>(Record.GetData()), Record.Num());
			if (!Writer.TryCommitRecord())
			{
				break;
			}
			Committed.Append(Record);
			++OutNumCommitted;
		}
		return Committed;
	}

	/** Whether Packet decodes to one section of NodeID, ServerFrame and exactly Committed. */
	bool DecodesExactly(TConstArrayView<uint8> Packet, TArray<uint8>& DecodeBuffer, int32 NodeID, uint64 ServerFrame, TConstArrayView<uint8> Committed)
	{
		int32 NumSections = 0;
		bool bMatches = false;
		const bool bDecoded = VersePredictsNet::DecodeFieldPacket(Packet, DecodeBuffer, [&NumSections, &bMatches, NodeID, ServerFrame, Committed](int32 SectionNodeID, TConstArrayView<uint8> Section)
		{
			++NumSections;
			uint64 SectionFrame = 0;
			uint64 EndOfRecords = 1;
			const int32 RecordBytes = Section.Num() - 2 * static_cast<int32>(sizeof(uint64));
			if (RecordBytes >= 0)
			{
				FMemory::Memcpy(&SectionFrame, Section.GetData(), sizeof(uint64));
				FMemory::Memcpy(&EndOfRecords, Section.GetData() + sizeof(uint64) + RecordBytes, sizeof(uint64));
			}
			bMatches = SectionNodeID == NodeID && SectionFrame == ServerFrame && EndOfRecords == 0 && RecordBytes == Committed.Num()
				&& FMemory::Memcmp(Section.GetData() + sizeof(uint64), Committed.GetData(), Committed.Num()) == 0;
		});
		return bDecoded && NumSections == 1 && bMatches;
	}

	/** Decodes Packet and checks it holds one section of NodeID, ServerFrame and exactly Committed. */
	bool DecodesTo(FAutomationTestBase& Test, const TCHAR* What, TConstArrayView<uint8> Packet, int32 NodeID, uint64 ServerFrame, TConstArrayView<uint8> Committed)
	{
		TArray<uint8> DecodeBuffer;
		return Test.TestTrue(FString::Printf(TEXT("%s: decodes to the committed records"), What), DecodesExactly(Packet, DecodeBuffer, NodeID, ServerFrame, Committed));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketRoundTripTest, "Verse.Predicts.FieldCompression.RoundTrip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	const int32 NodeID = 3;
	const uint64 ServerFrame = 0x123456789ull;
	VersePredictsNet::FFieldPacketWriterBuffers Buffers;
	for (const bool bNoisy : {false, true})
	{
		FRandomStream Random(bNoisy ? 7 : 11);
		TArray<TArray<uint8>> Records;
		for (int32 Index = 0; Index < 400; ++Index)
		{
			Records.Add(MakeRecord(Random, 0x100000000ull + Index, Index + 1, 8 + Random.RandHelper(48), bNoisy));
		}

		for (const int32 MaxBytes : {48, 64, 200, 916, 1400, 8000})
		{
			int32 NumCommitted[2] = {};
			for (const bool bCompress : {false, true})
			{
				const FString What = FString::Printf(TEXT("%s records, %d bytes, %s"), bNoisy ? TEXT("noisy") : TEXT("regular"), MaxBytes, bCompress ? TEXT("LZ4") : TEXT("raw"));
				TArray<uint8> Bytes;
				VersePredictsNet::FFieldPacketWriter Writer{Buffers, Bytes, MaxBytes, bCompress};
				if (!Writer.BeginSection(NodeID, ServerFrame))
				{
					TestTrue(*FString::Printf(TEXT("%s: only a packet too small for any record refuses a section"), *What), MaxBytes < 64);
					continue;
				}
				const TArray<uint8> Committed = FillPacket(Writer, Records, NumCommitted[bCompress]);
				const bool bHasRecords = Writer.EndSection();
				TestEqual(*FString::Printf(TEXT("%s: the section ends with records only if any went in"), *What), bHasRecords, NumCommitted[bCompress] > 0);
				TestTrue(*FString::Printf(TEXT("%s: the packet fits its budget"), *What), Bytes.Num() <= MaxBytes);
				if (MaxBytes >= 200)
				{
					TestTrue(*FString::Printf(TEXT("%s: records go in"), *What), NumCommitted[bCompress] > 0);
				}
				if (bHasRecords)
				{
					DecodesTo(*this, *What, Bytes, NodeID, ServerFrame, Committed);
				}
			}
			if (!bNoisy && MaxBytes >= 200)
			{
				TestTrue(*FString::Printf(TEXT("regular records, %d bytes: compression fits more records"), MaxBytes), NumCommitted[1] > NumCommitted[0]);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketRejectedRecordTest, "Verse.Predicts.FieldCompression.RejectedRecord",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketRejectedRecordTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	// A record tried on its own and dropped must leave nothing the next blocks match against: the client never sees it.
	FRandomStream Random(5);
	VersePredictsNet::FFieldPacketWriterBuffers Buffers;
	for (const int32 MaxBytes : {300, 916})
	{
		TArray<uint8> Bytes;
		VersePredictsNet::FFieldPacketWriter Writer{Buffers, Bytes, MaxBytes, /*bCompress*/ true};
		TestTrue(TEXT("the section starts"), Writer.BeginSection(1, 42));
		TArray<uint8> Committed;
		uint32 Seq = 1;
		auto CommitRegular = [&Writer, &Random, &Committed, &Seq]()
		{
			const TArray<uint8> Record = MakeRecord(Random, 77, Seq++, 24, /*bNoisy*/ false);
			Writer.BeginRecord().Serialize(const_cast<uint8*>(Record.GetData()), Record.Num());
			if (!Writer.TryCommitRecord())
			{
				return false;
			}
			Committed.Append(Record);
			return true;
		};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TestTrue(TEXT("the first records go in"), CommitRegular());
		}

		// Noise larger than the packet can't go in by its worst case or compressed on its own: it is tried alone and dropped. It ends with a
		// copy of the record that goes in next, whose noise matches nothing else and which lands where the dropped noise began: an encoder
		// still matching against the dropped bytes finds the copy past the record and breaks the decode.
		const TArray<uint8> Next = MakeRecord(Random, 79, Seq++, 40, /*bNoisy*/ true);
		TArray<uint8> Large = MakeRecord(Random, 78, Seq++, 1000, /*bNoisy*/ true);
		Large.Append(Next);
		Writer.BeginRecord().Serialize(Large.GetData(), Large.Num());
		TestFalse(TEXT("a record larger than the room left is dropped"), Writer.TryCommitRecord());
		Writer.BeginRecord().Serialize(const_cast<uint8*>(Next.GetData()), Next.Num());
		TestTrue(TEXT("the record copied into the dropped one goes in"), Writer.TryCommitRecord());
		Committed.Append(Next);

		int32 NumAfterDrop = 0;
		while (Writer.CanTakeMore() && CommitRegular())
		{
			++NumAfterDrop;
		}
		TestTrue(*FString::Printf(TEXT("records still go in after the dropped one (%d)"), NumAfterDrop), NumAfterDrop > 0);

		TestTrue(TEXT("the section has records"), Writer.EndSection());
		TestTrue(TEXT("the packet fits its budget"), Bytes.Num() <= MaxBytes);
		DecodesTo(*this, TEXT("after a dropped record"), Bytes, 1, 42, Committed);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketMalformedTest, "Verse.Predicts.FieldCompression.Malformed",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketMalformedTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	FRandomStream Random(9);
	TArray<TArray<uint8>> Records;
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Records.Add(MakeRecord(Random, 500 + Index, Index + 1, 16, /*bNoisy*/ false));
	}
	TArray<uint8> Bytes;
	VersePredictsNet::FFieldPacketWriterBuffers Buffers;
	VersePredictsNet::FFieldPacketWriter Writer{Buffers, Bytes, 916, /*bCompress*/ true};
	Writer.BeginSection(2, 9);
	int32 NumCommitted = 0;
	FillPacket(Writer, Records, NumCommitted);
	if (!TestTrue(TEXT("the packet to corrupt has records"), Writer.EndSection() && Bytes.Num() > 16))
	{
		return false;
	}

	TArray<uint8> DecodeBuffer;
	auto Decode = [&DecodeBuffer](TConstArrayView<uint8> Packet)
	{
		return VersePredictsNet::DecodeFieldPacket(Packet, DecodeBuffer, [](int32, TConstArrayView<uint8>) {});
	};
	TestFalse(TEXT("an empty packet is malformed"), Decode({}));
	TArray<uint8> UnknownFormat = Bytes;
	UnknownFormat[0] = static_cast<uint8>(VersePredictsNet::EFieldPacketFormat::Count);
	TestFalse(TEXT("an unknown format is malformed"), Decode(UnknownFormat));
	for (const int32 Truncated : {1, 5, 13, 14, 15})
	{
		TestFalse(*FString::Printf(TEXT("a packet cut to %d bytes is malformed"), Truncated), Decode(MakeArrayView(Bytes.GetData(), Truncated)));
	}
	TestFalse(TEXT("a packet cut at a block boundary, before its end, is malformed"), Decode(MakeArrayView(Bytes.GetData(), Bytes.Num() - 1)));
	TArray<uint8> Trailing = Bytes;
	Trailing.Add(0);
	TestFalse(TEXT("a packet with bytes after its end is malformed"), Decode(Trailing));

	// Corruption anywhere must fail or decode within bounds, never read or write outside them.
	for (int32 Trial = 0; Trial < 2000; ++Trial)
	{
		TArray<uint8> Corrupt = Bytes;
		const int32 NumFlips = 1 + Random.RandHelper(4);
		for (int32 Flip = 0; Flip < NumFlips; ++Flip)
		{
			Corrupt[1 + Random.RandHelper(Corrupt.Num() - 1)] ^= static_cast<uint8>(1 + Random.RandHelper(255));
		}
		VersePredictsNet::DecodeFieldPacket(Corrupt, DecodeBuffer, [this](int32, TConstArrayView<uint8> Section)
		{
			TestTrue(TEXT("a decoded section is within the most a packet decodes to"), Section.Num() <= VersePredictsNet::MaxFieldPacketRecordBytes + 2 * static_cast<int32>(sizeof(uint64)));
		});
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketRecordLimitTest, "Verse.Predicts.FieldCompression.RecordLimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketRecordLimitTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	// Records that compress to almost nothing fill the LZ4 window before the packet: the writer stops at the window, the decoder takes it.
	FRandomStream Random(13);
	TArray<TArray<uint8>> Records;
	for (int32 Index = 0; Index < 1000; ++Index)
	{
		Records.Add(MakeRecord(Random, 42, 7, 200, /*bNoisy*/ false));
	}
	TArray<uint8> Bytes;
	VersePredictsNet::FFieldPacketWriterBuffers Buffers;
	VersePredictsNet::FFieldPacketWriter Writer{Buffers, Bytes, 65535, /*bCompress*/ true};
	Writer.BeginSection(4, 5);
	int32 NumCommitted = 0;
	const TArray<uint8> Committed = FillPacket(Writer, Records, NumCommitted);
	TestTrue(TEXT("the section has records"), Writer.EndSection());
	TestTrue(*FString::Printf(TEXT("the records stop at the window (%d bytes)"), Committed.Num()), Committed.Num() <= VersePredictsNet::MaxFieldPacketRecordBytes && Committed.Num() > VersePredictsNet::MaxFieldPacketRecordBytes - Records[0].Num());
	TestTrue(TEXT("the packet is far smaller than its budget"), Bytes.Num() < 65535 / 4);
	DecodesTo(*this, TEXT("a packet at the window"), Bytes, 4, 5, Committed);

	// A packet whose blocks decode past the window is malformed, however it was made.
	TArray<uint8> Zeros;
	Zeros.SetNumZeroed(VersePredictsNet::MaxFieldPacketRecordBytes + 4096);
	TArray<uint8> Oversized;
	Oversized.Add(static_cast<uint8>(VersePredictsNet::EFieldPacketFormat::LZ4));
	const int32 NodeID = 4;
	const uint64 ServerFrame = 5;
	Oversized.Append(reinterpret_cast<const uint8*>(&NodeID), sizeof(NodeID));
	Oversized.Append(reinterpret_cast<const uint8*>(&ServerFrame), sizeof(ServerFrame));
	LZ4_stream_t Stream;
	LZ4_initStream(&Stream, sizeof(Stream));
	TArray<uint8> Block;
	Block.SetNumUninitialized(LZ4_COMPRESSBOUND(16 * 1024));
	for (int32 Offset = 0; Offset < Zeros.Num(); Offset += 16 * 1024)
	{
		const int32 BlockRaw = FMath::Min(16 * 1024, Zeros.Num() - Offset);
		const int32 BlockBytes = LZ4_compress_fast_continue(&Stream, reinterpret_cast<const char*>(Zeros.GetData() + Offset), reinterpret_cast<char*>(Block.GetData()), BlockRaw, Block.Num(), 1);
		check(BlockBytes > 0 && BlockBytes < 0x4000);
		Oversized.Add(static_cast<uint8>((BlockBytes & 0x7F) | 0x80));
		Oversized.Add(static_cast<uint8>(BlockBytes >> 7));
		Oversized.Append(Block.GetData(), BlockBytes);
	}
	Oversized.Add(0);
	TArray<uint8> DecodeBuffer;
	TestFalse(TEXT("a packet that decodes past the window is malformed"), VersePredictsNet::DecodeFieldPacket(Oversized, DecodeBuffer, [](int32, TConstArrayView<uint8>) {}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketRawSectionsTest, "Verse.Predicts.FieldCompression.RawSections",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketRawSectionsTest::RunTest(const FString& Parameters)
{
	// The raw form keeps the lane's layout, several sections included, so a server with compression off is read as before.
	TArray<uint8> Packet;
	Packet.Add(static_cast<uint8>(VersePredictsNet::EFieldPacketFormat::Raw));
	auto AppendSection = [&Packet](int32 NodeID, TConstArrayView<uint8> Section)
	{
		const uint32 SectionBytes = static_cast<uint32>(Section.Num());
		Packet.Append(reinterpret_cast<const uint8*>(&NodeID), sizeof(NodeID));
		Packet.Append(reinterpret_cast<const uint8*>(&SectionBytes), sizeof(SectionBytes));
		Packet.Append(Section);
	};
	const uint8 First[] = {1, 2, 3, 4, 5, 6, 7, 8, 0, 0, 0, 0, 0, 0, 0, 0};
	const uint8 Second[] = {9, 9, 9, 9, 9, 9, 9, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0xAA};
	AppendSection(1, First);
	AppendSection(2, Second);
	const int32 EndOfSections = FVersePredictsNode::InvalidID;
	Packet.Append(reinterpret_cast<const uint8*>(&EndOfSections), sizeof(EndOfSections));

	TArray<TPair<int32, int32>> Seen;
	TArray<uint8> DecodeBuffer;
	const bool bDecoded = VersePredictsNet::DecodeFieldPacket(Packet, DecodeBuffer, [&Seen](int32 NodeID, TConstArrayView<uint8> Section)
	{
		Seen.Emplace(NodeID, Section.Num());
	});
	TestTrue(TEXT("a raw packet with two sections decodes"), bDecoded);
	TestTrue(TEXT("each section comes with its node and size"), Seen.Num() == 2 && Seen[0] == TPair<int32, int32>(1, UE_ARRAY_COUNT(First)) && Seen[1] == TPair<int32, int32>(2, UE_ARRAY_COUNT(Second)));

	TArray<uint8> Overrun = Packet;
	const uint32 TooLong = 1000;
	FMemory::Memcpy(Overrun.GetData() + 1 + sizeof(int32), &TooLong, sizeof(TooLong));
	TestFalse(TEXT("a section longer than the packet is malformed"), VersePredictsNet::DecodeFieldPacket(Overrun, DecodeBuffer, [](int32, TConstArrayView<uint8>) {}));
	TArray<uint8> Trailing = Packet;
	Trailing.Add(0);
	TestFalse(TEXT("a raw packet with bytes after its end is malformed"), VersePredictsNet::DecodeFieldPacket(Trailing, DecodeBuffer, [](int32, TConstArrayView<uint8>) {}));
	TestFalse(TEXT("a raw packet without its end is malformed"), VersePredictsNet::DecodeFieldPacket(MakeArrayView(Packet.GetData(), Packet.Num() - sizeof(int32)), DecodeBuffer, [](int32, TConstArrayView<uint8>) {}));
	TestTrue(TEXT("raw packets decode without the buffer"), DecodeBuffer.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketInterleavedWritersTest, "Verse.Predicts.FieldCompression.InterleavedWriters",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketInterleavedWritersTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	FRandomStream Random(17);
	TArray<TArray<uint8>> Records[2];
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Records[0].Add(MakeRecord(Random, 1000 + Index, Index + 1, 24, /*bNoisy*/ false));
		Records[1].Add(MakeRecord(Random, 5000 + Index, Index + 1, 32, /*bNoisy*/ true));
	}

	VersePredictsNet::FFieldPacketWriterBuffers Buffers;
	for (int32 Round = 0; Round < 2; ++Round)
	{
		TArray<uint8> Bytes[2];
		TArray<uint8> Committed[2];
		VersePredictsNet::FFieldPacketWriter First{Buffers, Bytes[0], 916, /*bCompress*/ true};
		VersePredictsNet::FFieldPacketWriter Second{Buffers, Bytes[1], 916, /*bCompress*/ true};
		VersePredictsNet::FFieldPacketWriter* Writers[2] = {&First, &Second};
		TestTrue(TEXT("both sections start"), First.BeginSection(1, 10) && Second.BeginSection(2, 20));
		for (int32 Index = 0; Index < 200; ++Index)
		{
			for (int32 Which = 0; Which < 2; ++Which)
			{
				VersePredictsNet::FFieldPacketWriter& Writer = *Writers[Which];
				if (!Writer.CanTakeMore())
				{
					continue;
				}
				const TArray<uint8>& Record = Records[Which][Index];
				Writer.BeginRecord().Serialize(const_cast<uint8*>(Record.GetData()), Record.Num());
				if (Writer.TryCommitRecord())
				{
					Committed[Which].Append(Record);
				}
			}
		}
		TestTrue(TEXT("both sections have records"), First.EndSection() && Second.EndSection());
		DecodesTo(*this, TEXT("the first of two interleaved writers"), Bytes[0], 1, 10, Committed[0]);
		DecodesTo(*this, TEXT("the second of two interleaved writers"), Bytes[1], 2, 20, Committed[1]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPacketParallelWritersTest, "Verse.Predicts.FieldCompression.ParallelWriters",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPacketParallelWritersTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	constexpr int32 NumTasks = 16;
	constexpr int32 NumRounds = 40;
	TArray<TArray<uint8>> Records;
	FRandomStream Random(19);
	for (int32 Index = 0; Index < 300; ++Index)
	{
		Records.Add(MakeRecord(Random, 2000 + Index, Index + 1, 8 + Random.RandHelper(40), /*bNoisy*/ Index % 3 == 0));
	}

	VersePredictsNet::FFieldPacketWriterBuffers Buffers;
	int32 PeakWriters = 0;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		std::atomic<int32> NumFailed{0};
		std::atomic<int32> NumLiveWriters{0};
		std::atomic<int32> PassPeakWriters{0};
		auto WriteRounds = [&Buffers, &Records, &NumFailed, &NumLiveWriters, &PassPeakWriters](int32 Task)
		{
			TArray<uint8> DecodeBuffer;
			for (int32 Round = 0; Round < NumRounds; ++Round)
			{
				const int32 First = (Task * 7 + Round * 13) % Records.Num();
				TArray<TArray<uint8>> Slice;
				for (int32 Index = 0; Index < 60; ++Index)
				{
					Slice.Add(Records[(First + Index) % Records.Num()]);
				}
				TArray<uint8> Bytes;
				TArray<uint8> Committed;
				{
					VersePredictsNet::FFieldPacketWriter Writer{Buffers, Bytes, 600 + Task * 37, /*bCompress*/ Round % 4 != 0};
					const int32 LiveWriters = ++NumLiveWriters;
					int32 Peak = PassPeakWriters.load();
					while (LiveWriters > Peak && !PassPeakWriters.compare_exchange_weak(Peak, LiveWriters))
					{
					}
					int32 NumCommitted = 0;
					const bool bBegan = Writer.BeginSection(Task + 1, Round);
					if (bBegan)
					{
						Committed = FillPacket(Writer, Slice, NumCommitted);
					}
					const bool bEnded = bBegan && Writer.EndSection();
					--NumLiveWriters;
					if (!bEnded)
					{
						++NumFailed;
						continue;
					}
				}
				if (!DecodesExactly(Bytes, DecodeBuffer, Task + 1, Round, Committed))
				{
					++NumFailed;
				}
			}
		};

		// Tasks, as the net driver's parallel connection tick launches them: ParallelFor runs on one thread on a dedicated server.
		TArray<UE::Tasks::TTask<void>> Tasks;
		for (int32 Task = 0; Task < NumTasks; ++Task)
		{
			Tasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, [&WriteRounds, Task]() { WriteRounds(Task); }));
		}
		UE::Tasks::Wait(Tasks);
		TestEqual(*FString::Printf(TEXT("pass %d: every packet written in parallel decodes to its own records"), Pass), NumFailed.load(), 0);
		PeakWriters = FMath::Max(PeakWriters, PassPeakWriters.load());
		Buffers.Trim();
	}
	// Scheduling decides whether writers overlap, so the peak is reported rather than asserted.
	AddInfo(FString::Printf(TEXT("At most %d writers were alive at once, on %u task workers"), PeakWriters, LowLevelTasks::FScheduler::Get().GetNumWorkers()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVersePredictsFieldPayloadTest, "Verse.Predicts.FieldCompression.Payload",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FVersePredictsFieldPayloadTest::RunTest(const FString& Parameters)
{
	using namespace VersePredictsFieldCompressionTests;

	FRandomStream Random(3);
	TArray64<uint8> Raw;
	for (int32 Index = 0; Index < 40; ++Index)
	{
		Raw.Append(MakeRecord(Random, 900 + Index, Index + 1, 3000, /*bNoisy*/ false));
	}

	TArray64<uint8> Compressed;
	if (!TestTrue(TEXT("a regular payload compresses"), VersePredictsNet::CompressFieldPayload(Raw, Compressed)))
	{
		return false;
	}
	TestTrue(TEXT("and gets smaller"), Compressed.Num() < Raw.Num());
	TArray64<uint8> Decompressed;
	TestTrue(TEXT("it decompresses"), VersePredictsNet::DecompressFieldPayload(Compressed, Decompressed));
	TestTrue(TEXT("to the same bytes"), Decompressed == Raw);
	TArray64<uint8> OverLimit = Compressed;
	const int32 TooManyBytes = static_cast<int32>(VersePredictsNet::MaxFieldPayloadRawBytes) + 1;
	FMemory::Memcpy(OverLimit.GetData(), &TooManyBytes, sizeof(int32));
	TestFalse(TEXT("a payload that claims more than the limit is refused"), VersePredictsNet::DecompressFieldPayload(OverLimit, Decompressed));
	TestFalse(TEXT("a truncated payload is refused"), VersePredictsNet::DecompressFieldPayload(TConstArrayView64<uint8>(Compressed.GetData(), Compressed.Num() - 1), Decompressed));
	TArray64<uint8> Implausible = Compressed;
	Implausible.SetNum(sizeof(int32) + 16);
	const int32 ImplausibleBytes = 1000000;
	FMemory::Memcpy(Implausible.GetData(), &ImplausibleBytes, sizeof(int32));
	TArray64<uint8> Untouched;
	TestFalse(TEXT("a payload that claims more than LZ4 can decode from its size is refused"), VersePredictsNet::DecompressFieldPayload(Implausible, Untouched));
	TestEqual(TEXT("and nothing is allocated for what it claims"), Untouched.Max(), static_cast<int64>(0));

	TArray64<uint8> Zeros;
	Zeros.SetNumZeroed(8 * 1024 * 1024);
	TArray64<uint8> CompressedZeros;
	TestTrue(TEXT("zeros compress"), VersePredictsNet::CompressFieldPayload(Zeros, CompressedZeros));
	TestTrue(TEXT("a payload near LZ4's highest ratio decompresses"), VersePredictsNet::DecompressFieldPayload(CompressedZeros, Decompressed) && Decompressed == Zeros);

	TArray64<uint8> Noise;
	for (int32 Index = 0; Index < 4096; ++Index)
	{
		Noise.Add(static_cast<uint8>(Random.RandHelper(256)));
	}
	TArray64<uint8> Unchanged = {1, 2, 3};
	TestFalse(TEXT("a payload that doesn't shrink stays raw"), VersePredictsNet::CompressFieldPayload(Noise, Unchanged));
	TestTrue(TEXT("and the output is untouched"), Unchanged == TArray64<uint8>{1, 2, 3});
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
