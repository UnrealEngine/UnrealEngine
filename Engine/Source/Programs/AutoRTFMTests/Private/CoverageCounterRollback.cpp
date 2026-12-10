// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An aborted transaction must not roll back the counters of the compiler's coverage
// instrumentation: a fuzzer or coverage run has to see the code an aborted transaction ran.
// The AutoRTFM compiler skips those stores when it instruments closed code (see
// Engine/Source/Programs/EpicClang/Docs/AutoRTFM.md, InstrumentClosedFunctions, and the IR-level
// check in Lit/AutoRTFM/InstrumentationWrites/InstrProfCounters.cpp). These tests check the same
// thing end to end, in a build made with -CodeCoverage.
//
// A coverage build instruments one of two ways, and the tests read whichever is linked in:
//  - LLVM source-based coverage (-fprofile-instr-generate), on Windows, and on Linux when
//    UE_LINUX_USE_LIBCXX=0. The counters are read in place, through compiler-rt.
//  - gcov (--coverage), on Linux with the bundled libc++, the default there. gcov counters are
//    not addressable, so they are dumped with __gcov_dump() into a temporary GCOV_PREFIX and this
//    file's .gcda is read back.
//
// Every module may be instrumented, and the AutoRTFM runtime's own counters move while a
// transaction runs, in open code that is never rolled back. So the tests do not look at a total:
// they require one counter to have moved by at least the probe loop's iteration count. Only the
// probe loop's own counter can, because the loop counts in a stack local, which needs no rollback
// record, and makes a single recorded write when it is done.

#if AUTORTFMTESTS_WITH_CODE_COVERAGE

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <cstdint>
#include <cstdio>

#if PLATFORM_WINDOWS
// Windows coverage builds always use LLVM source-based coverage, so the profile runtime is always
// linked. (A weak external that stays unresolved is not something COFF does well.)
#define AUTORTFMTESTS_COVERAGE_WEAK
#else
// On ELF either runtime may be missing, and a missing one resolves to null.
#define AUTORTFMTESTS_COVERAGE_WEAK __attribute__((weak))
#endif

extern "C"
{
	AUTORTFMTESTS_COVERAGE_WEAK uint64_t* __llvm_profile_begin_counters(void);
	AUTORTFMTESTS_COVERAGE_WEAK uint64_t* __llvm_profile_end_counters(void);
#if !PLATFORM_WINDOWS
	AUTORTFMTESTS_COVERAGE_WEAK void __gcov_dump(void);
#endif
}

namespace AutoRTFMTestsCoverage
{
// Large enough that nothing but the probe loop's own counter moves this far in one test.
constexpr int ProbeIterations = 100003;

// Written once, in closed code, after the probe loop. An abort must restore it, which shows
// that the loop really ran closed and that the abort really rolled its writes back.
int ProbeResult = 0;

// Loops in closed code. The loop body's coverage counter goes up by Iterations; the count
// itself lives on the stack, so no write in the loop needs a rollback record.
__attribute__((noinline)) int ProbeLoop(int Iterations)
{
	int Count = 0;
	for (int I = 0; I < Iterations; I++)
	{
		Count++;
	}
	return Count;
}

bool HasLLVMProfileCounters()
{
	return __llvm_profile_begin_counters != nullptr
		&& __llvm_profile_end_counters != nullptr
		&& __llvm_profile_end_counters() > __llvm_profile_begin_counters();
}

// Every LLVM profile counter of the process, in place. On COFF, compiler-rt returns one byte
// past the section's start marker and the counters begin at the next 8-byte boundary.
void SnapshotLLVMProfileCounters(TArray<uint64>& Out)
{
	const uintptr_t RawBegin = reinterpret_cast<uintptr_t>(__llvm_profile_begin_counters());
	// uint64 rather than uint64_t: on Linux one is unsigned long long and the other unsigned long.
	const uint64* Begin = reinterpret_cast<const uint64*>((RawBegin + 7) & ~uintptr_t(7));
	const uint64* End = reinterpret_cast<const uint64*>(__llvm_profile_end_counters());
	Out.Reset();
	Out.Append(Begin, static_cast<int32>(End - Begin));
}

#if !PLATFORM_WINDOWS
bool HasGcov()
{
	return __gcov_dump != nullptr;
}

// .gcda record tags, named as in compiler-rt's GCDAProfiling.c, which writes the files.
constexpr uint32 GcovTagEndOfFile = 0;
constexpr uint32 GcovTagFunction = 0x01000000u;
constexpr uint32 GcovTagCounterArcs = 0x01a10000u;
constexpr uint32 GcovTagObjectSummary = 0xa1000000u;
constexpr uint32 GcovTagProgramSummary = 0xa3000000u;

bool IsGcdaTag(uint32 Tag)
{
	return Tag == GcovTagEndOfFile || Tag == GcovTagFunction || Tag == GcovTagCounterArcs
		|| Tag == GcovTagObjectSummary || Tag == GcovTagProgramSummary;
}

uint32 ReadGcdaWord(const TArray<uint8>& Data, int64 Offset)
{
	uint32 Word = 0;
	FMemory::Memcpy(&Word, Data.GetData() + Offset, sizeof(Word));
	return Word;
}

// The arc counters of one .gcda file, in file order. A record's length is in 4-byte words in
// older gcov formats and in bytes from GCC 12's on, so take whichever reading ends at another
// record or at the end of the file.
bool ParseGcdaCounters(const TArray<uint8>& Data, TArray<uint64>& Out)
{
	Out.Reset();
	const int64 Size = Data.Num();
	int64 Offset = 12; // Magic, version, stamp.
	while (Offset + 8 <= Size)
	{
		const uint32 Tag = ReadGcdaWord(Data, Offset);
		const uint32 Length = ReadGcdaWord(Data, Offset + 4);
		Offset += 8;
		if (Tag == GcovTagEndOfFile)
		{
			return true;
		}

		auto EndsWell = [&](int64 RecordEnd)
		{
			return RecordEnd == Size || (RecordEnd + 8 <= Size && IsGcdaTag(ReadGcdaWord(Data, RecordEnd)));
		};
		int64 ByteLength = 0;
		if (EndsWell(Offset + int64(Length) * 4))
		{
			ByteLength = int64(Length) * 4;
		}
		else if (Length % 4 == 0 && EndsWell(Offset + Length))
		{
			ByteLength = Length;
		}
		else
		{
			return false;
		}

		if (Tag == GcovTagCounterArcs)
		{
			for (int64 Counter = 0; Counter + 8 <= ByteLength; Counter += 8)
			{
				const uint64 Low = ReadGcdaWord(Data, Offset + Counter);
				const uint64 High = ReadGcdaWord(Data, Offset + Counter + 4);
				Out.Add(Low | (High << 32));
			}
		}
		Offset += ByteLength;
	}
	return Offset == Size;
}

// Dumps every gcov counter into a fresh temporary GCOV_PREFIX and reads back this file's.
// The prefix is put back afterwards, so the dump the process makes at exit still goes where
// the run expects it, and the counts this dump wrote are not merged into it.
bool SnapshotGcovCounters(TArray<uint64>& Out)
{
	const FString Prefix = FPaths::Combine(FPlatformProcess::UserTempDir(),
		FString::Printf(TEXT("AutoRTFMTestsCoverage-%s"), *FGuid::NewGuid().ToString()));
	const FString OldPrefix = FPlatformMisc::GetEnvironmentVariable(TEXT("GCOV_PREFIX"));

	FPlatformMisc::SetEnvironmentVar(TEXT("GCOV_PREFIX"), *Prefix);
	__gcov_dump();
	FPlatformMisc::SetEnvironmentVar(TEXT("GCOV_PREFIX"), *OldPrefix);

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Prefix, TEXT("CoverageCounterRollback*.gcda"), true, false);
	bool bParsed = false;
	if (Files.Num() == 1)
	{
		TArray<uint8> Data;
		bParsed = FFileHelper::LoadFileToArray(Data, *Files[0]) && ParseGcdaCounters(Data, Out);
	}
	IFileManager::Get().DeleteDirectory(*Prefix, false, true);

	if (!bParsed)
	{
		printf("CoverageCounterRollback: expected one readable .gcda for this test under %s, found %d\n",
			TCHAR_TO_UTF8(*Prefix), Files.Num());
	}
	return bParsed && Out.Num() > 0;
}
#endif

// Every counter this test can see: in place for LLVM coverage, dumped for gcov. False when
// the build has neither, which a -CodeCoverage build should never be.
bool SnapshotCounters(TArray<uint64>& Out)
{
	if (HasLLVMProfileCounters())
	{
		SnapshotLLVMProfileCounters(Out);
		return true;
	}
#if !PLATFORM_WINDOWS
	if (HasGcov())
	{
		return SnapshotGcovCounters(Out);
	}
#endif
	return false;
}

// The most any one counter moved between two snapshots of the same layout.
uint64 LargestCounterIncrease(const TArray<uint64>& Before, const TArray<uint64>& After)
{
	uint64 Largest = 0;
	for (int32 Index = 0; Index < Before.Num(); Index++)
	{
		if (After[Index] > Before[Index])
		{
			Largest = FMath::Max(Largest, After[Index] - Before[Index]);
		}
	}
	return Largest;
}

// Runs Body between two snapshots and checks that the probe loop's counter kept every
// iteration it made.
template<typename BodyType>
void CheckProbeCounted(const BodyType& Body)
{
	TArray<uint64> Before;
	TArray<uint64> After;
	REQUIRE(SnapshotCounters(Before));

	Body();

	REQUIRE(SnapshotCounters(After));
	REQUIRE(Before.Num() == After.Num());
	const uint64 Largest = LargestCounterIncrease(Before, After);
	printf("CoverageCounterRollback: %d counters, largest increase %llu, probe made %d iterations\n",
		Before.Num(), static_cast<unsigned long long>(Largest), ProbeIterations);
	REQUIRE(Largest >= uint64(ProbeIterations));
}
}

TEST_CASE("CoverageCounterRollback.Commit")
{
	using namespace AutoRTFMTestsCoverage;
	ProbeResult = 0;

	CheckProbeCounted([]
	{
		AutoRTFM::Testing::Commit([]
		{
			ProbeResult = ProbeLoop(ProbeIterations);
		});
	});

	REQUIRE(ProbeResult == ProbeIterations);
}

TEST_CASE("CoverageCounterRollback.Abort")
{
	using namespace AutoRTFMTestsCoverage;
	ProbeResult = 0;

	CheckProbeCounted([]
	{
		AutoRTFM::Testing::Abort([]
		{
			ProbeResult = ProbeLoop(ProbeIterations);
			AutoRTFM::AbortTransaction();
		});
	});

	REQUIRE(ProbeResult == 0);
}

TEST_CASE("CoverageCounterRollback.NestedAbort")
{
	using namespace AutoRTFMTestsCoverage;
	ProbeResult = 0;
	AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

	CheckProbeCounted([&]
	{
		AutoRTFM::Testing::Commit([&]
		{
			InnerResult = AutoRTFM::Transact([]
			{
				ProbeResult = ProbeLoop(ProbeIterations);
				AutoRTFM::AbortTransaction();
			});
		});
	});

	REQUIRE(AutoRTFM::HasAborted(InnerResult));
	REQUIRE(ProbeResult == 0);
}

#endif // AUTORTFMTESTS_WITH_CODE_COVERAGE
