// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/Set.h"
#include "HAL/Runnable.h"
#include "VerseVM/VVMProcedure.h"

namespace Verse
{

struct FSampledFrame
{
	VProcedure* Procedure;
	uint32 BytecodeOffset;
	bool operator==(const FSampledFrame& Other) const
	{
		return Procedure == Other.Procedure && BytecodeOffset == Other.BytecodeOffset;
	}
};

inline uint32 GetTypeHash(const FSampledFrame& Sample)
{
	return HashCombineFast(PointerHash(Sample.Procedure), GetTypeHashHelper(Sample.BytecodeOffset));
}

// This sampling profiler is good enough for us to start profiling things at our desk.
// However, if we want to turn this into something we can ship in a user facing way, we'll
// need to:
// - No longer assume a single mutator. Maybe this is OK in a UEFN context, but it quickly becomes
//   not OK if we end up running the VM with multiple mutators.
// - Add some capability to pause/resume the sampling profiler thread. Right now, when we spawn
//   the sampling thread, it'll sample forever, even if no mutator is executing.
//   We'd want to build in the ability to pause/resume the sampling thread to not waste CPU cycles.
struct FSamplingProfiler : FRunnable
{
	FSamplingProfiler();
	uint32 Run() override;
	// TODO: Implement Stop()/Exit()?

	// These fields are written to by the mutator(s) without locking Mutex.
	// I don't think there is a GC race here, but we should think about it more before shipping this to customers.
	// The race could be around:
	// - GC is in AttemptToTerminate, traverses the SamplingProfiler, and finds no new things to mark
	// - Mutator stores P into ProcedureToSample
	// - GC terminates
	// - Then sampling thread takes a sample of P
	// Are we guaranteed that P is marked? I think so, otherwise we wouldn't have terminated
	// the GC. Because if the mutator had a live pointer to P, and then terminated, P must be
	// marked due to GC invariants.
	//
	// There is a more fundamental reason this race won't matter right now: Frame will write barrier
	// its Procedure when the Frame is created. And we'll only see Procedures after a Frame
	// points at that Procedure.
	VProcedure* ProcedureToSample{nullptr};
	FOp* PCToSample{nullptr};

	// This protects against races on Samples.
	UE::FMutex Mutex;
	TMap<FSampledFrame, uint32> Samples;

	void Dump();

	void MarkReferencedCells(FMarkStack&);

	TUniquePtr<FRunnableThread> Thread;
};

COREUOBJECT_API FSamplingProfiler* GetSamplingProfiler();
COREUOBJECT_API void SetSamplingProfiler(FSamplingProfiler*);

} // namespace Verse

#endif
