// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerTestCoverageLayout.h"

#if UE_WITH_CODE_COVERAGE_METHOD_ONLY

#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"

// Public compiler-rt entry points (see InstrProfData.inc / InstrProfilingPlatform*.c) - stable across LLVM
// versions, unlike the __llvm_profile_data record shape itself (see below, why we don't vendor that struct).
extern "C"
{
	uint64_t* __llvm_profile_begin_counters(void);
	uint64_t* __llvm_profile_end_counters(void);
	const char* __llvm_profile_begin_data(void);
	const char* __llvm_profile_end_data(void);
}

namespace UE::LowLevelTests
{

// Separate from EventListener.cpp's LogLowLevelTests - DEFINE_LOG_CATEGORY_STATIC scopes that one to its
// own translation unit only.
DEFINE_LOG_CATEGORY_STATIC(LogLowLevelTestsCoverage, Log, VeryVerbose);

uint64* GetProfileCountersBegin()
{
	return __llvm_profile_begin_counters();
}

uint64* GetProfileCountersEnd()
{
	return __llvm_profile_end_counters();
}

namespace
{
	// Candidate byte strides for one __llvm_profile_data record. Base fields are NameRef+FuncHash+CounterPtr
	// (8 each) = 24; newer LLVM adds BitmapPtr/FunctionPointer plus a NumCounters+NumValueSites tail (e.g.
	// LLVM 20 with MC/DC lands at 48). TryDecode below proves which applies; widen this list for a new
	// toolchain rather than guess.
	constexpr size_t CandidateStrides[] = { 24, 32, 40, 48, 56, 64 };

	// Resolves a record's raw counter-pointer field to a 0-based counter index, trying both addressing modes
	// toolchains use (absolute pointer, or byte offset relative to the record). False if out of bounds.
	bool ResolveCounterPtr(uint64 CounterPtrRaw, const uint8* RecordAddress, const uint64* CountersBegin,
		const uint64* CountersEnd, bool bTryRelative, uint64& OutGlobalIndex)
	{
		const uint64* Candidate = bTryRelative
			? reinterpret_cast<const uint64*>(reinterpret_cast<const uint8*>(RecordAddress) + CounterPtrRaw)
			: reinterpret_cast<const uint64*>(CounterPtrRaw);
		if (Candidate < CountersBegin || Candidate >= CountersEnd)
		{
			return false;
		}
		OutGlobalIndex = static_cast<uint64>(Candidate - CountersBegin);
		return true;
	}

	// Tries one (Stride, addressing-mode) combination. Self-validates: every record's counter offset must be
	// unique, and sorted offsets must form a gapless [0, NumCounters) sequence - i.e. every counter belongs
	// to exactly one function with none left over. That sequence property, not the guessed stride, is the proof.
	bool TryDecode(size_t Stride, bool bTryRelative, const uint8* DataBegin, const uint8* DataEnd,
		const uint64* CountersBegin, const uint64* CountersEnd, FCoverageCounterLayout& OutLayout)
	{
		OutLayout = FCoverageCounterLayout();

		if (DataBegin >= DataEnd || CountersBegin >= CountersEnd)
		{
			return false;
		}
		if (static_cast<size_t>(DataEnd - DataBegin) % Stride != 0)
		{
			return false; // record count must divide the section evenly, or this stride is wrong
		}

		for (const uint8* Record = DataBegin; Record + Stride <= DataEnd; Record += Stride)
		{
			uint64 NameRef = 0, CounterPtrRaw = 0;
			FMemory::Memcpy(&NameRef, Record, sizeof(uint64));
			FMemory::Memcpy(&CounterPtrRaw, Record + 16, sizeof(uint64)); // +8 skips FuncHash

			uint64 GlobalIndex;
			if (!ResolveCounterPtr(CounterPtrRaw, Record, CountersBegin, CountersEnd, bTryRelative, GlobalIndex))
			{
				return false;
			}
			OutLayout.NameRefs.Add(NameRef);
			OutLayout.CounterGlobalOffset.Add(GlobalIndex);
		}

		TArray<int32> Order;
		Order.SetNum(OutLayout.CounterGlobalOffset.Num());
		for (int32 i = 0; i < Order.Num(); ++i)
		{
			Order[i] = i;
		}
		Order.Sort([&OutLayout](int32 A, int32 B) { return OutLayout.CounterGlobalOffset[A] < OutLayout.CounterGlobalOffset[B]; });

		uint64 Expected = 0;
		OutLayout.NumCounters.SetNumZeroed(OutLayout.NameRefs.Num());
		for (int32 i = 0; i < Order.Num(); ++i)
		{
			if (OutLayout.CounterGlobalOffset[Order[i]] != Expected)
			{
				return false; // gap or overlap - wrong guess
			}
			uint64 NextStart = (i + 1 < Order.Num())
				? OutLayout.CounterGlobalOffset[Order[i + 1]]
				: static_cast<uint64>(CountersEnd - CountersBegin);
			if (NextStart <= Expected)
			{
				return false; // duplicate offset (zero-width or overlapping) - wrong guess
			}
			OutLayout.NumCounters[Order[i]] = static_cast<uint32>(NextStart - Expected);
			Expected = NextStart;
		}
		if (Expected != static_cast<uint64>(CountersEnd - CountersBegin))
		{
			return false; // didn't reach the end exactly - wrong guess
		}

		OutLayout.CounterIndexToFunctionIndex.SetNumUninitialized(OutLayout.CounterGlobalOffset.Num() > 0 ? static_cast<int32>(CountersEnd - CountersBegin) : 0);
		for (int32 i = 0; i < Order.Num(); ++i)
		{
			uint64 Start = OutLayout.CounterGlobalOffset[Order[i]];
			uint32 Count = OutLayout.NumCounters[Order[i]];
			for (uint64 j = Start; j < Start + Count; ++j)
			{
				OutLayout.CounterIndexToFunctionIndex[static_cast<int32>(j)] = Order[i];
			}
		}

		OutLayout.Stride = Stride;
		OutLayout.bRelativeCounterPtr = bTryRelative;
		OutLayout.bValid = true;
		return true;
	}
}

FCoverageCounterLayout DiscoverCoverageCounterLayout()
{
	const uint8* DataBegin = reinterpret_cast<const uint8*>(__llvm_profile_begin_data());
	const uint8* DataEnd = reinterpret_cast<const uint8*>(__llvm_profile_end_data());
	const uint64* CountersBegin = __llvm_profile_begin_counters();
	const uint64* CountersEnd = __llvm_profile_end_counters();

	for (size_t Stride : CandidateStrides)
	{
		for (bool bRelative : { false, true })
		{
			FCoverageCounterLayout Layout;
			if (TryDecode(Stride, bRelative, DataBegin, DataEnd, CountersBegin, CountersEnd, Layout))
			{
				UE_LOGF(LogLowLevelTestsCoverage, Log,
					"Per-test coverage: decoded profile record layout (stride=%" SIZE_T_FMT ", relative=%d, %d functions, %" SIZE_T_FMT " counters).",
					Stride, bRelative ? 1 : 0, Layout.NameRefs.Num(), static_cast<size_t>(CountersEnd - CountersBegin));
				return Layout;
			}
		}
	}

	UE_LOGF(LogLowLevelTestsCoverage, Warning,
		"Per-test coverage: could not self-validate a profile record layout against this build's LLVM version; disabling per-test attribution for this run.");
	return FCoverageCounterLayout();
}

} // UE::LowLevelTests

#endif // UE_WITH_CODE_COVERAGE_METHOD_ONLY
