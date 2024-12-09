// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/WriteLog.h"
#include "Catch2Includes.h"
#include "HAL/Platform.h"
#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

TEST_CASE("FWriteLog")
{
	std::mt19937 Rand(0x1234);
	AutoRTFM::FWriteLog WriteLog;

	// Returns a vector with the given size filled with random bytes
	auto RandomBuffer = [&Rand](size_t Size) -> std::vector<std::byte>
	{
		std::vector<std::byte> Out(Size);
		for (size_t I = 0; I < Size; I++)
		{
			Out[I] = static_cast<std::byte>(Rand() & 0xff);
		}
		return Out;
	};

	// Returns a std::vector<size_t> with NumEntries elements all equal to
	// EntrySize
	auto FixedSize = [](size_t EntrySize, size_t NumEntries)
	{
		return std::vector<size_t>(NumEntries, EntrySize);
	};

	// Returns a std::vector<size_t> with NumEntries elements with random values
	// between 1..AutoRTFM::FWriteLogEntry::MaxSize
	auto RandomSize = [&Rand](size_t NumEntries)
	{
		std::vector<size_t> EntrySizes(NumEntries);
		for (size_t& EntrySize : EntrySizes)
		{
			EntrySize = std::max<size_t>(1, Rand() & AutoRTFM::FWriteLogEntry::MaxSize);
		}
		return EntrySizes;
	};

	// The order in which to add data to the write log.
	enum class EEntryOrder
	{
		Forwards,  // Sequentially forward
		Backwards, // Sequentially backwards
		Random,    // Random order
	};

	auto CheckWithOrder = [&](std::vector<size_t> EntrySizes, EEntryOrder EntryOrder)
	{
		// Total number of write entries to test
		const size_t NumEntries = EntrySizes.size();

		// Total number of bytes to add to the write log
		const size_t TotalBufferSize = std::reduce(EntrySizes.begin(), EntrySizes.end());

		// Buffer of random data
		std::vector<std::byte> Data = RandomBuffer(TotalBufferSize);

		// An interval in Data
		struct FDataSpan
		{
			size_t Offset;
			size_t Size;
		};

		// Produce a list of data spans on Data. These will be added to the write log in order.
		std::vector<FDataSpan> DataSpans(NumEntries);
		{
			size_t Offset = 0;
			for (size_t I = 0; I < NumEntries; I++)
			{
				FDataSpan& DataSpan = DataSpans[I];
				DataSpan.Offset = Offset;
				DataSpan.Size = EntrySizes[I];
				Offset += EntrySizes[I];
			}
			
			// Shuffle the spans
			switch (EntryOrder)
			{
				case EEntryOrder::Forwards:
					break; // Already forwards
				case EEntryOrder::Backwards:
					std::reverse(std::begin(DataSpans), std::end(DataSpans));
					break;
				case EEntryOrder::Random:
					std::shuffle(std::begin(DataSpans), std::end(DataSpans), Rand);
					break;
			}
		}
		
		// Populate the write log and Entries with the expected write log entries
		std::vector<AutoRTFM::FWriteLogEntry> Entries;
		for (FDataSpan& DataSpan : DataSpans)
		{
			AutoRTFM::FWriteLogEntry Entry;
			Entry.Data = &Data[DataSpan.Offset];
			Entry.Size = DataSpan.Size;
			Entry.LogicalAddress = reinterpret_cast<std::byte*>(static_cast<uintptr_t>(0x1234000 + DataSpan.Offset));
			Entry.bNoMemoryValidation = (static_cast<int>(Entry.Data[0]) & 0x10) != 0;
			Entries.push_back(Entry);
			WriteLog.Push(Entry);
		}

		REQUIRE(!WriteLog.IsEmpty());
		REQUIRE(WriteLog.Num() <= NumEntries); // WriteLog may append back-to-back entries.
		REQUIRE(WriteLog.TotalSize() == Data.size());

		SECTION("Forwards iterator")
		{
			size_t EntryIndex = 0;
			for (AutoRTFM::FWriteLogEntry Got : WriteLog)
			{
				size_t Offset = 0;
				while (Offset < Got.Size)
				{
					const AutoRTFM::FWriteLogEntry& Expect = Entries[EntryIndex];
					REQUIRE(Got.LogicalAddress + Offset == Expect.LogicalAddress);
					REQUIRE(Got.bNoMemoryValidation == Expect.bNoMemoryValidation);
					REQUIRE(Expect.Size + Offset <= Got.Size);
					REQUIRE(memcmp(Got.Data + Offset, Expect.Data, Expect.Size) == 0);
					EntryIndex++;
					Offset += Expect.Size;
				}
				REQUIRE(Offset == Got.Size);
			}
			REQUIRE(EntryIndex == Entries.size());
		}

		SECTION("Reverse iterator")
		{
			size_t EntryIndex = Entries.size() - 1;
			for (AutoRTFM::FWriteLog::ReverseIterator It = WriteLog.rbegin(); It != WriteLog.rend(); ++It)
			{
				const AutoRTFM::FWriteLogEntry Got = *It;
				size_t Offset = Got.Size;
				while (Offset > 0)
				{
					const AutoRTFM::FWriteLogEntry& Expect = Entries[EntryIndex];
					Offset -= Expect.Size;
					REQUIRE(Offset < Got.Size);
					REQUIRE(Got.LogicalAddress + Offset == Expect.LogicalAddress);
					REQUIRE(Got.bNoMemoryValidation == Expect.bNoMemoryValidation);
					REQUIRE(Expect.Size + Offset <= Got.Size);
					REQUIRE(memcmp(Got.Data + Offset, Expect.Data, Expect.Size) == 0);
					EntryIndex--;
				}
			}
			REQUIRE(EntryIndex + 1 == 0);
		}

		SECTION("Reset")
		{
			WriteLog.Reset();
			REQUIRE(WriteLog.IsEmpty());
			REQUIRE(WriteLog.Num() == 0u);
			REQUIRE(WriteLog.TotalSize() == 0u);
		}
	};
	
	auto Check = [&](std::vector<size_t> EntrySizes)
	{
		SECTION("Forwards")
		{
			CheckWithOrder(std::move(EntrySizes), EEntryOrder::Forwards);
		}
		SECTION("Backwards")
		{
			CheckWithOrder(std::move(EntrySizes), EEntryOrder::Backwards);
		}
		SECTION("Random")
		{
			CheckWithOrder(std::move(EntrySizes), EEntryOrder::Random);
		}
	};

	SECTION("Empty")
	{
		REQUIRE(WriteLog.IsEmpty());
		REQUIRE(WriteLog.Num() == 0u);
		REQUIRE(WriteLog.TotalSize() == 0u);
	}

	SECTION("EntrySize: 1, NumEntries: 32")
	{
		Check(FixedSize(/* EntrySize */ 1, /* NumEntries */ 32));
	}

	SECTION("EntrySize: 32, NumEntries: 65536")
	{
		Check(FixedSize(/* EntrySize */ 32, /* NumEntries */ 65536));
	}

	SECTION("EntrySize: 1024, NumEntries: 32")
	{
		Check(FixedSize(/* EntrySize */ 1024, /* NumEntries */ 32));
	}

	SECTION("EntrySize: FWriteLogEntry::MaxSize-1, NumEntries: 32")
	{
		Check(FixedSize(/* EntrySize */ AutoRTFM::FWriteLogEntry::MaxSize-1, /* NumEntries */ 32));
	}

	SECTION("EntrySize: FWriteLogEntry::MaxSize, NumEntries: 32")
	{
		Check(FixedSize(/* EntrySize */ AutoRTFM::FWriteLogEntry::MaxSize, /* NumEntries */ 32));
	}

	SECTION("EntrySize: random, NumEntries: 32")
	{
		Check(RandomSize(/* NumEntries */ 32));
	}
}
