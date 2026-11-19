// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Async/EventCount.h"
#include "AutoRTFM/Defines.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Templates/UniquePtr.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMTask.h"

#include "Trace/Config.h"
#include "Trace/Detail/Channel.h"
#include "Trace/Trace.h"

namespace Verse
{
// Enabled via cmd-line arg `-trace=verse` passed to the program being sampled
UE_TRACE_MINIMAL_CHANNEL_CUSTOM_EXTERN(VerseChannel, FVerseChannel, COREUOBJECT_API)

struct AUTORTFM_DISABLE FSampledFrame
{
	// Do not retain VFrame; stack frames do not outlive the sample.
	bool bIsNativeCall{false};
	TArray<TWriteBarrier<VUniqueString>> Callstack;
	TWriteBarrier<VProcedure> Procedure; // top frame; for native samples, the native call's caller, if known
	uint32 BytecodeOffset{0};            // top frame PC, or the native call, within Procedure
	uint64 Cycles{0};
	// When the sampled context last entered the VM from the top level, as FPlatformTime::Cycles64().
	uint64 RunningSinceCycles{0};
	// How long the Sampling thread slept before requesting the sample, in cycles; 0 if it wasn't requested.
	uint32 SleepCycles{0};
	void MarkReferencedCells(FMarkStack& MarkStack)
	{
		MarkStack.Mark(Procedure.Get());
		for (uint32 Index = 0; Index < Callstack.Num(); ++Index)
		{
			MarkStack.MarkNonNull(Callstack[Index].Get());
		}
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
	void Pause() { bPauseRequested.store(true, std::memory_order_seq_cst); }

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

	void RedeclareTracedStrings();

	TUniquePtr<FRunnableThread> Thread;
	FProcessor Processor;

	TArray<FSampledFrame> Samples; // Written by Sample() under SampleMutex

	// Preallocated so Sample() and SampleNativeCall() avoid malloc while the sampled thread is stopped.
	TArray<TWriteBarrier<VUniqueString>> NextSampleCallstackBuffer;

	// Strings already declared to trace. Ids stay stable while a tail buffer exists.
	uint32 StringIdCounter = 0;
	TMap<VUniqueString*, uint32> TracedStringIds;

	std::atomic<bool> bIsRunning = false;
	// Set before each sample request to how long the Sampling thread slept before it, in cycles. The thread that takes the
	// sample exchanges it for 0.
	std::atomic<uint32> SampleRequestSleepCycles = 0;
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
