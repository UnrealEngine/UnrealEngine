// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/WriteLog.h"
#include "Catch2Includes.h"
#include "HAL/Platform.h"
#include <cstddef>
#include <vector>

TEST_CASE("FWriteLog")
{
	AutoRTFM::FWriteLog WriteLog;

	auto NewBuffer = [](size_t Size) -> std::vector<std::byte>
	{
		std::vector<std::byte> Out(Size);
		uint64 Value = 0x978c49230979854f;
		for (size_t I = 0; I < Size; I++)
		{
			Out[I] = std::byte{Value & 0xff};
			Value = (Value * 31) ^ (Value >> 4);
		}
		return Out;
	};
	
	auto Check = [&](size_t EntrySize, size_t NumEntries)
	{
		// Populate the entries with pseudo random data
		std::vector<std::byte> Data = NewBuffer(EntrySize * NumEntries);
		std::vector<AutoRTFM::FWriteLogEntry> Entries;
		for (size_t I = 0; I < NumEntries; I++)
		{
			AutoRTFM::FWriteLogEntry Entry;
			Entry.Data = &Data[I * EntrySize];
			Entry.Size = EntrySize;
			Entry.LogicalAddress = reinterpret_cast<std::byte*>(static_cast<uintptr_t>(0x1234000 + I));
			Entry.bNoMemoryValidation = (static_cast<int>(Entry.Data[0]) & 0x10) != 0;
			Entries.push_back(Entry);
			WriteLog.Push(Entry);
		}

		REQUIRE(!WriteLog.IsEmpty());
		REQUIRE(WriteLog.Num() == NumEntries);
		REQUIRE(WriteLog.TotalSize() == Data.size());

		SECTION("Forwards iterator")
		{
			size_t Index = 0;
			for (AutoRTFM::FWriteLogEntry Got : WriteLog)
			{
				const AutoRTFM::FWriteLogEntry& Expect = Entries[Index];
				REQUIRE(Got.LogicalAddress == Expect.LogicalAddress);
				REQUIRE(Got.Size == Expect.Size);
				REQUIRE(memcmp(Got.Data, Expect.Data, Got.Size) == 0);
				REQUIRE(Got.bNoMemoryValidation == Expect.bNoMemoryValidation);
				Index++;
			}
		}

		SECTION("Reverse iterator")
		{
			size_t Index = NumEntries - 1;
			for (AutoRTFM::FWriteLog::ReverseIterator It = WriteLog.rbegin(); It != WriteLog.rend(); ++It)
			{
				AutoRTFM::FWriteLogEntry Got = *It;
				const AutoRTFM::FWriteLogEntry& Expect = Entries[Index];
				REQUIRE(Got.LogicalAddress == Expect.LogicalAddress);
				REQUIRE(Got.Size == Expect.Size);
				REQUIRE(memcmp(Got.Data, Expect.Data, Got.Size) == 0);
				REQUIRE(Got.bNoMemoryValidation == Expect.bNoMemoryValidation);
				Index--;
			}
		}

		SECTION("Reset")
		{
			WriteLog.Reset();
			REQUIRE(WriteLog.IsEmpty());
			REQUIRE(WriteLog.Num() == 0u);
			REQUIRE(WriteLog.TotalSize() == 0u);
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
		Check(/* EntrySize */ 1, /* NumEntries */ 32);
	}

	SECTION("EntrySize: 32, NumEntries: 65536")
	{
		Check(/* EntrySize */ 32, /* NumEntries */ 65536);
	}

	SECTION("EntrySize: 1024, NumEntries: 32")
	{
		Check(/* EntrySize */ 1024, /* NumEntries */ 32);
	}

	SECTION("EntrySize: FWriteLogEntry::MaxSize-1, NumEntries: 32")
	{
		Check(/* EntrySize */ AutoRTFM::FWriteLogEntry::MaxSize-1, /* NumEntries */ 32);
	}
	
	SECTION("EntrySize: FWriteLogEntry::MaxSize, NumEntries: 32")
	{
		Check(/* EntrySize */ AutoRTFM::FWriteLogEntry::MaxSize, /* NumEntries */ 32);
	}
}
