// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifndef WITH_VERSE_VM_SELF_PROFILER
#define WITH_VERSE_VM_SELF_PROFILER 0
#endif

#include "AutoRTFM.h"
#include "CoreTypes.h"
#include "HAL/PreprocessorHelpers.h"

#if WITH_VERSE_VM_SELF_PROFILER
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Utf8String.h"
#include "Misc/AssertionMacros.h"
#include "VerseVM/VVMBytecode.h"

#include <atomic>
#endif

namespace Verse
{
struct VNativeProcedure;
struct VProcedure;

enum class EInterpreterICMiss : uint8
{
	FirstFill,
	Changed,
	Count,
};

#if WITH_VERSE_VM_SELF_PROFILER

struct AUTORTFM_DISABLE FSiteRecord
{
	FSiteRecord(EOpcode InOpcode, uint32 InBytecodeOffset, uint32 InSourceLine)
		: Opcode{InOpcode}
		, BytecodeOffset{InBytecodeOffset}
		, SourceLine{InSourceLine}
	{
	}

	uint64 ICMissCount(EInterpreterICMiss Category) const
	{
		return ICMissCounts[static_cast<uint32>(Category)];
	}

	uint64 ICMissTotal() const
	{
		uint64 Total = 0;
		for (uint64 Count : ICMissCounts)
		{
			Total += Count;
		}
		return Total;
	}

	EOpcode Opcode;
	uint32 BytecodeOffset;
	uint32 SourceLine;
	uint64 DispatchCount{};
	uint64 SampleCount{};
	uint64 ICMissCounts[static_cast<uint32>(EInterpreterICMiss::Count)]{};
};

struct AUTORTFM_DISABLE FProcedureRecord
{
	explicit FProcedureRecord(VProcedure& Procedure);

	FUtf8String Name;
	FUtf8String FilePath;
	FUtf8String RenderedSite;
	uint64 DispatchCount{};
	TMap<uint64, TUniquePtr<FSiteRecord>> Sites;
};

struct AUTORTFM_DISABLE FNativeRecord
{
	explicit FNativeRecord(VNativeProcedure& NativeProcedure);

	FUtf8String Name;
	uint64 CallCount{};
	uint64 SampleCount{};
};

struct FInterpreterProfilerReporter;

class AUTORTFM_DISABLE FInterpreterProfiler final
{
public:
	void EnterScope()
	{
		const bool bStartSampling = Start();
		uint64* PreviousAttribution = bStartSampling
										? &HostSampleCount
										: ActiveSampleCounter.load(std::memory_order_acquire);

		FEntryState EntryState{PreviousAttribution, PreviousOpcode};
		EntryStates.Add(EntryState);
		ActiveSampleCounter.store(&VMEntrySampleCount, std::memory_order_release);
		PreviousOpcode = EOpcode::OpcodeCount;

		if (bStartSampling)
		{
			StartSampling();
		}
	}

	void ExitScope()
	{
		checkSlow(!EntryStates.IsEmpty());
		FEntryState EntryState{EntryStates.Pop(EAllowShrinking::No)};
		PreviousOpcode = EntryState.PreviousOpcode;
		ActiveSampleCounter.store(EntryState.Attribution, std::memory_order_release);
	}

	void RecordDispatch(VProcedure& Procedure, EOpcode Opcode, uint32 BytecodeOffset, bool bSuspension)
	{
		const uint32 OpcodeIndex = static_cast<uint32>(Opcode);
		++TotalDispatches;
		++OpcodeDispatchCounts[OpcodeIndex];
		SuspensionDispatches += bSuspension ? 1 : 0;

		FProcedureRecord* ProcedureRecord = GetProcedureRecord(Procedure);
		FSiteRecord* SiteRecord = GetSiteRecord(*ProcedureRecord, Procedure, Opcode, BytecodeOffset);
		++ProcedureRecord->DispatchCount;
		++SiteRecord->DispatchCount;

		if (PreviousOpcode != EOpcode::OpcodeCount)
		{
			const uint32 PreviousIndex = static_cast<uint32>(PreviousOpcode);
			++OpcodeTransitionCounts[PreviousIndex * OpcodeCount + OpcodeIndex];
		}
		PreviousOpcode = Opcode;
		ActiveSampleCounter.store(&SiteRecord->SampleCount, std::memory_order_release);
	}

	void RecordVerseCall()
	{
		++VerseCalls;
	}

	void RecordEagerCallWithSelf(bool bFastPath)
	{
		if (bFastPath)
		{
			++EagerCallWithSelfFastCount;
		}
		else
		{
			++EagerCallWithSelfSlowCount;
		}
	}

	void RecordICMiss(VProcedure& Procedure, EOpcode Opcode, uint32 BytecodeOffset, EInterpreterICMiss Category)
	{
		++OpcodeICMissCounts[static_cast<uint32>(Opcode)];
		FProcedureRecord* ProcedureRecord = GetProcedureRecord(Procedure);
		FSiteRecord* SiteRecord = GetSiteRecord(*ProcedureRecord, Procedure, Opcode, BytecodeOffset);
		++SiteRecord->ICMissCounts[static_cast<uint32>(Category)];
	}

	void RecordNativeCall(VNativeProcedure& NativeProcedure)
	{
		FNativeRecord* NativeRecord = GetNativeRecord(NativeProcedure);
		++NativeCalls;
		++NativeRecord->CallCount;
		ActiveSampleCounter.store(&NativeRecord->SampleCount, std::memory_order_release);
	}

	void RecordSample()
	{
		uint64* SampleCounter = ActiveSampleCounter.load(std::memory_order_acquire);
		if (SampleCounter)
		{
			++*SampleCounter;
		}
	}

	void StopAndReport();

private:
	friend struct FInterpreterProfilerReporter;

	static constexpr uint32 OpcodeCount = static_cast<uint32>(EOpcode::OpcodeCount);

	struct FEntryState
	{
		uint64* Attribution;
		EOpcode PreviousOpcode;
	};

	bool Start();
	void StartSampling();
	FProcedureRecord* GetProcedureRecord(VProcedure& Procedure);
	FSiteRecord* GetSiteRecord(
		FProcedureRecord& ProcedureRecord, VProcedure& Procedure, EOpcode Opcode, uint32 BytecodeOffset);
	FNativeRecord* GetNativeRecord(VNativeProcedure& NativeProcedure);

	uint64 TotalDispatches{};
	uint64 SuspensionDispatches{};
	uint64 VerseCalls{};
	uint64 NativeCalls{};
	uint64 EagerCallWithSelfFastCount{};
	uint64 EagerCallWithSelfSlowCount{};
	uint64 OpcodeDispatchCounts[OpcodeCount]{};
	uint64 OpcodeICMissCounts[OpcodeCount]{};
	uint64 OpcodeTransitionCounts[OpcodeCount * OpcodeCount]{};
	TMap<const VProcedure*, TUniquePtr<FProcedureRecord>> ProcedureRecords;
	TMap<const VNativeProcedure*, TUniquePtr<FNativeRecord>> NativeRecords;
	FProcedureRecord* CachedProcedureRecord{};
	uint64 CachedSiteKey{};
	FSiteRecord* CachedSiteRecord{};
	uint64 HostSampleCount{};
	uint64 VMEntrySampleCount{};
	std::atomic<uint64*> ActiveSampleCounter{nullptr};
	EOpcode PreviousOpcode{EOpcode::OpcodeCount};
	TArray<FEntryState> EntryStates;
	double StartTimeSeconds{};
	bool bStarted{};
	bool bReportWritten{};
};

extern FInterpreterProfiler GInterpreterProfiler;

struct AUTORTFM_DISABLE FInterpreterProfileEntryScope final
{
	FInterpreterProfileEntryScope()
	{
		GInterpreterProfiler.EnterScope();
	}

	~FInterpreterProfileEntryScope()
	{
		GInterpreterProfiler.ExitScope();
	}

	FInterpreterProfileEntryScope(const FInterpreterProfileEntryScope&) = delete;
	FInterpreterProfileEntryScope& operator=(const FInterpreterProfileEntryScope&) = delete;
};

#endif
} // namespace Verse

#if WITH_VERSE_VM_SELF_PROFILER

#define VVM_PROFILE_DISPATCH(Procedure, Opcode, BytecodeOffset) \
	Verse::GInterpreterProfiler.RecordDispatch(Procedure, Opcode, BytecodeOffset, false)
#define VVM_PROFILE_SUSPENSION_DISPATCH(Procedure, Opcode, BytecodeOffset) \
	Verse::GInterpreterProfiler.RecordDispatch(Procedure, Opcode, BytecodeOffset, true)
#define VVM_PROFILE_VERSE_CALL() Verse::GInterpreterProfiler.RecordVerseCall()
#define VVM_PROFILE_EAGER_CALL_WITH_SELF(bFastPath) \
	Verse::GInterpreterProfiler.RecordEagerCallWithSelf(bFastPath)
#define VVM_PROFILE_NATIVE_CALL(NativeProcedure) \
	Verse::GInterpreterProfiler.RecordNativeCall(NativeProcedure)
#define VVM_PROFILE_ENTRY_SCOPE() \
	[[maybe_unused]] Verse::FInterpreterProfileEntryScope UE_JOIN(InterpreterProfileEntryScope_, __COUNTER__)
#define VVM_PROFILE_IC_MISS(Procedure, Opcode, BytecodeOffset, Category) \
	Verse::GInterpreterProfiler.RecordICMiss(Procedure, Opcode, BytecodeOffset, Category)
#define VVM_PROFILE_SAMPLE() Verse::GInterpreterProfiler.RecordSample()

#else

#define VVM_PROFILE_DISPATCH(...)
#define VVM_PROFILE_SUSPENSION_DISPATCH(...)
#define VVM_PROFILE_VERSE_CALL()
#define VVM_PROFILE_EAGER_CALL_WITH_SELF(...)
#define VVM_PROFILE_NATIVE_CALL(...)
#define VVM_PROFILE_ENTRY_SCOPE()
#define VVM_PROFILE_IC_MISS(...)
#define VVM_PROFILE_SAMPLE()

#endif
