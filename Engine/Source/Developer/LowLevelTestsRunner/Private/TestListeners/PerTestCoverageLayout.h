// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"

#if UE_WITH_CODE_COVERAGE_METHOD_ONLY

namespace UE::LowLevelTests
{

// Decoded __llvm_profile_data record layout (see DiscoverCoverageCounterLayout), not assumed from a
// vendored struct - trailing fields (value-profiling, MC/DC bitmaps) vary across LLVM versions and a wrong
// guess would misattribute counters to the wrong function. NameRefs/CounterGlobalOffset/NumCounters are
// parallel arrays, one entry per function record.
//
// NameRefs are clang's PGO name hash (low 64 bits of MD5 of getPGOFuncName()) - for externally-visible
// functions that's just MD5(mangled name), matching lcov FN: records, so a consumer can recompute the hash
// offline instead of parsing __llvm_profile_names. Static/internal-linkage functions get a source-path-
// prefixed PGO name instead ("<file>:<name>"), which won't hash-match, so they get no test attribution.
struct FCoverageCounterLayout
{
	bool bValid = false;
	size_t Stride = 0;
	bool bRelativeCounterPtr = false;
	TArray<uint64> NameRefs;
	TArray<uint64> CounterGlobalOffset;
	TArray<uint32> NumCounters;

	// Global counter index -> owning function's index into NameRefs/CounterGlobalOffset/NumCounters, one
	// entry per live counter. Built once TryDecode self-validates the layout.
	TArray<uint32> CounterIndexToFunctionIndex;
};

// Tries known record strides/addressing-modes against the live process's profiling sections, keeping
// whichever self-validates (see PerTestCoverageLayout.cpp). Returns bValid=false (warning logged) if none
// do - callers must treat that as per-test attribution unavailable, not fall back to a guess.
FCoverageCounterLayout DiscoverCoverageCounterLayout();

// Raw bounds of the live process's flat profiling counters array. Only meaningful when the profiling
// runtime is linked in (UE_WITH_CODE_COVERAGE_METHOD_ONLY, -CodeCoverage -CodeCoverageMethodOnly).
uint64* GetProfileCountersBegin();
uint64* GetProfileCountersEnd();

} // UE::LowLevelTests

#endif // UE_WITH_CODE_COVERAGE_METHOD_ONLY
