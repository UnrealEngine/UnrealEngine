// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Async/EventCount.h"
#include "AutoRTFM/Defines.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/Optional.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMTask.h"

#include "Trace/Config.h"
#include "Trace/Detail/Channel.h"
#include "Trace/Trace.h"

struct FRandomStream;

namespace Verse
{
// Enabled via cmd-line arg `-trace=verse` passed to the program being sampled
UE_TRACE_MINIMAL_CHANNEL_CUSTOM_EXTERN(VerseChannel, FVerseChannel, COREUOBJECT_API)

/** One jittered interval: uniform within +/-JitterPercent of IntervalMicroseconds, and at least 1 us. */
COREUOBJECT_API uint32 SelectJitteredSamplingIntervalMicroseconds(uint32 IntervalMicroseconds, uint32 JitterPercent, FRandomStream& Stream);

/**
 * The deadline that follows PreviousDeadline, in cycles: one interval after it while that is still ahead of Now, which
 * keeps an on-time schedule free of drift, and otherwise one interval after Now, so an overrun never bursts to catch up.
 */
COREUOBJECT_API uint64 ComputeNextSampleDeadline(uint64 PreviousDeadline, uint64 Now, uint64 IntervalCycles);

// The sampling settings a sample was requested with, as traced by Verse.SamplerSettings.
struct AUTORTFM_DISABLE FSampledSettings
{
	uint32 IntervalMicroseconds = 0;
	uint8 JitterPercent = 0;
	bool bPreciseTiming = false;

	bool operator==(const FSampledSettings& Other) const = default;

	uint64 Pack() const
	{
		return uint64(IntervalMicroseconds) | (uint64(JitterPercent) << 32) | (uint64(bPreciseTiming) << 40);
	}

	static FSampledSettings Unpack(uint64 Packed)
	{
		return FSampledSettings{
			.IntervalMicroseconds = uint32(Packed),
			.JitterPercent = uint8(Packed >> 32),
			.bPreciseTiming = ((Packed >> 40) & 1) != 0,
		};
	}
};

// A sampled frame's callee as it's traced (see FTracedProcedureKey). Not the procedure itself: that would keep its constants,
// classes among them, alive until the sample is processed, past the collection that should free them.
struct AUTORTFM_DISABLE FSampledCallee
{
	TWriteBarrier<VUniqueString> Name;
	TWriteBarrier<VUniqueString> FilePath;
	uint32 Line{0};

	FSampledCallee(FAccessContext Context, VUniqueString* InName, VUniqueString* InFilePath, uint32 InLine)
		: Name(Context, InName)
		, FilePath(Context, InFilePath)
		, Line(InLine)
	{
	}
};

struct AUTORTFM_DISABLE FSampledFrame
{
	// Do not retain VFrame; stack frames do not outlive the sample.
	// Innermost first. Compiler-generated procedures are left out unless the stack has nothing else.
	TArray<FSampledCallee> Callstack;
	// The innermost visible frame's PC, or the native call, as an offset within its procedure and as a line; 0 if unknown.
	uint32 BytecodeOffset{0};
	uint32 Line{0};
	uint64 Cycles{0};
	// When the sampled context last entered the VM from the top level, as FPlatformTime::Cycles64().
	uint64 RunningSinceCycles{0};
	// How long the Sampling thread slept before requesting the sample, in cycles; 0 if it wasn't requested.
	uint32 SleepCycles{0};
	FSampledSettings Settings;
	// Last, where it packs with Settings instead of padding the front.
	bool bIsNativeCall{false};
	void MarkReferencedCells(FMarkStack& MarkStack)
	{
		for (uint32 Index = 0; Index < Callstack.Num(); ++Index)
		{
			MarkStack.MarkNonNull(Callstack[Index].Name.Get());
			MarkStack.Mark(Callstack[Index].FilePath.Get());
		}
	}
};

// What a traced id stands for. Closures carry the name and file of the function that created them, and their own line.
struct FTracedProcedureKey
{
	VUniqueString* Name = nullptr;
	// The procedure's FilePath as compiled, usually relative to its package; traced through GetTracedFilePath. Null for
	// native functions, compiler-generated procedures, and procedures without a definition line.
	VUniqueString* FilePath = nullptr;
	// The procedure's DefinitionLine; 0 when FilePath is null.
	uint32 Line = 0;

	friend bool operator==(const FTracedProcedureKey& Left, const FTracedProcedureKey& Right)
	{
		return Left.Name == Right.Name && Left.FilePath == Right.FilePath && Left.Line == Right.Line;
	}

	friend uint32 GetTypeHash(const FTracedProcedureKey& Key)
	{
		return HashCombineFast(HashCombineFast(::GetTypeHash(Key.Name), ::GetTypeHash(Key.FilePath)), ::GetTypeHash(Key.Line));
	}
};

// - TODO: Redact non-user visible callstacks
struct AUTORTFM_DISABLE FSamplingProfiler final : FRunnable
{
	struct AUTORTFM_DISABLE FProcessor final : FRunnable
	{
		COREUOBJECT_API void Start(FSamplingProfiler* InProfiler);
		COREUOBJECT_API uint32 Run() override;

		FSamplingProfiler* Profiler = nullptr;
		TUniquePtr<FRunnableThread> Thread;
	};

	COREUOBJECT_API FSamplingProfiler();

	COREUOBJECT_API void Start();
	COREUOBJECT_API void StopAndWaitForExit();
	void Pause()
	{
		bPauseRequested.store(true, std::memory_order_seq_cst);
		WaitEvent.Notify();
	}

	// FRunnable Interface
	COREUOBJECT_API uint32 Run() override;
	void Stop() override
	{
		bStopRequested.store(true, std::memory_order_seq_cst);
		WaitEvent.Notify();
	}
	COREUOBJECT_API void Exit() override;
	// ~FRunnable Interface

	// Samples the stack from the op the context's current interpreter is running.
	void Sample(FRunningContext Context, uint32 SleepCycles);
	// Samples the native call on top of the stack, as of Cycles, at its native frame's caller. Call only while no
	// interpreter is current.
	void SampleNativeCall(FRunningContext Context, uint32 SleepCycles, uint64 Cycles);
	void ProcessSamples();
	void MarkReferencedCells(FMarkStack&);

	void RedeclareTracedProcedures();

	// The file path traced for a procedure: package-relative with '/' separators, or only the file name when the path is
	// absolute or leaves its package directory, so no machine's directory layout is traced.
	AUTORTFM_ENABLE static COREUOBJECT_API FString GetTracedFilePath(FStringView FilePath);

	TUniquePtr<FRunnableThread> Thread;
	FProcessor Processor;

	TArray<FSampledFrame> Samples; // Written by Sample() under SampleMutex

	// The batch ProcessSamples() is writing out, swapped with Samples to keep both allocations. Touched only under
	// ProcessingMutex and emptied before it is released: MarkReferencedCells() marks only Samples.
	TArray<FSampledFrame> ProcessingSamples;

	// Preallocated so Sample() and SampleNativeCall() avoid malloc while the sampled thread is stopped.
	TArray<FSampledCallee> NextSampleCallstackBuffer;

	// Procedures already declared to trace. Ids stay while a tail buffer exists, so a Verse change that moves a function adds an
	// id for its new line.
	uint32 TracedProcedureIdCounter = 0;
	TMap<FTracedProcedureKey, uint32> TracedProcedureIds;

	// The last Verse.SamplerSettings traced, with the Cycles of the sample that triggered it, re-traced on connection for
	// the tail. Kept like TracedProcedureIds while a tail exists. Under ProcessingMutex.
	struct FTracedSamplerSettings
	{
		FSampledSettings Settings;
		uint64 Cycles = 0;
	};
	TOptional<FTracedSamplerSettings> LastTracedSettings;
	// Set by Start(): samples processed while the channel was off had their settings event dropped, so the next sample
	// traces its settings even when they match. Atomic so Start() never waits for a batch being processed.
	std::atomic<bool> bTraceSettingsWithNextSample = true;

	std::atomic<bool> bIsRunning = false;
	// Set before each sample request to how long the Sampling thread slept before it, in cycles. The thread that takes the
	// sample exchanges it for 0.
	std::atomic<uint32> SampleRequestSleepCycles = 0;
	// Set before each sample request to the settings it was made with, as FSampledSettings::Pack().
	std::atomic<uint64> SampleRequestSettings = 0;
	std::atomic<bool> bStopRequested = false;
	std::atomic<bool> bPauseRequested = false;

	std::atomic<bool> bThreadExited = false;

	UE::FMutex SampleMutex;     // Sample() (mutator) VS ProcessSamples() (processor)
	UE::FMutex ProcessingMutex; // MarkReferencedCells() VS ProcessSamples() (processor)
	UE::FEventCount WaitEvent;
};

COREUOBJECT_API FSamplingProfiler* GetSamplingProfiler();
COREUOBJECT_API FSamplingProfiler* GetRunningSamplingProfiler();
COREUOBJECT_API void SetSamplingProfiler(FSamplingProfiler*);

} // namespace Verse

#endif
