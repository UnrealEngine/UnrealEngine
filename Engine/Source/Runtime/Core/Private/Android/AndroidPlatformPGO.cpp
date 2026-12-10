// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"

#if PLATFORM_COMPILER_OPTIMIZATION_PG_PROFILING
extern "C" void __llvm_profile_reset_counters(void);
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(char*);

extern FString AndroidRelativeToAbsolutePath(bool bUseInternalBasePath, FString RelPath);

static uint64 PGOFileCounter = 0;
FString PGO_GetOutputDirectory()
{
	FString PGOOutputDirectory;
	if (FParse::Value(FCommandLine::Get(), TEXT("pgoprofileoutput="), PGOOutputDirectory))
	{
		return PGOOutputDirectory;
	}

	FString DefaultPGODir = AndroidRelativeToAbsolutePath(false, FPaths::ProjectSavedDir());
	UE_LOGF(LogAndroid, Warning, "No PGO output destination path specifed, defaulting to %ls", *DefaultPGODir);
	return DefaultPGODir;
}

static void PGO_ResetCounters()
{
	// Reset all counters, essentially restarting the profile run.

	UE_LOGF(LogAndroid, Log, "Resetting PGO counters.");
	__llvm_profile_reset_counters();
}

void PGO_WriteFile()
{
	static const FString OutputDirectory = PGO_GetOutputDirectory();
	FString OutputFileName = OutputDirectory + FString::Printf(TEXT("/%" UINT64_FMT ".profraw"), ++PGOFileCounter);

	UE_LOGF(LogAndroid, Log, "Writing out PGO results file: \"%ls\".", *OutputFileName);
	__llvm_profile_set_filename(TCHAR_TO_ANSI(*OutputFileName));

	if (__llvm_profile_write_file() != 0)
	{
		UE_LOGF(LogAndroid, Error, "Failed to write PGO output file.");
	}
	else
	{
		UE_LOGF(LogAndroid, Log, "PGO results file written successfully.");
	}

	// Reset counters after writing a file so we don't count the
	// profiling data twice if another file is written out.
	PGO_ResetCounters();
}

// The NDK r27c arm64 prebuilt profile runtime is built without atomics, so its value profiler allocates and links
// value-profile nodes through the non-atomic lprofPtrFetchAdd/lprofBoolCmpXchg. Racing threads can then take
// the same node and link it to itself, and __llvm_profile_instrument_target spins forever on that self-loop.
// UBT links Android PGO profile builds with --wrap for both symbols (see AndroidToolChain.cs), so the
// runtime's calls resolve to these atomic versions (same signatures and semantics as compiler-rt's).
extern "C" UE_NO_PROFILE_ATTRIBUTE uint32 __wrap_lprofBoolCmpXchg(void** Ptr, void* OldV, void* NewV)
{
	return FPlatformAtomics::InterlockedCompareExchangePointer(Ptr, NewV, OldV) == OldV ? 1 : 0;
}

extern "C" UE_NO_PROFILE_ATTRIBUTE void* __wrap_lprofPtrFetchAdd(void** Mem, long ByteIncr)
{
	// Adds ByteIncr bytes (not pointer-scaled) and returns the previous pointer.
	return (void*)FPlatformAtomics::InterlockedAdd((volatile int64*)Mem, (int64)ByteIncr);
}
#endif //PLATFORM_COMPILER_OPTIMIZATION_PG_PROFILING