// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMSamplingProfiler.h"

#include "Async/UniqueLock.h"
#include "HAL/PlatformProcess.h"
#include "HAL/RunnableThread.h"
#include "VerseVM/VVMLog.h"

namespace Verse
{

static FSamplingProfiler* GSamplingProfiler = nullptr;

FSamplingProfiler* GetSamplingProfiler()
{
	return GSamplingProfiler;
}

void SetSamplingProfiler(FSamplingProfiler* SamplingProfiler)
{
	V_DIE_IF(GSamplingProfiler);
	V_DIE_UNLESS(SamplingProfiler);
	StoreStoreFence();
	GSamplingProfiler = SamplingProfiler;
	FContext::AttachedSamplingProfiler();
}

FSamplingProfiler::FSamplingProfiler()
{
	Thread = TUniquePtr<FRunnableThread>(FRunnableThread::Create(this, TEXT("Verse VM Sampling Profiler")));
}

uint32 FSamplingProfiler::Run()
{
	while (1)
	{
		FPlatformProcess::Sleep(1.0f / 1000.0f);

		VProcedure* Procedure = ProcedureToSample;
		FOp* PC = PCToSample;
		if (!Procedure || !Procedure->ContainsPC(PC))
		{
			continue;
		}

		UE::TUniqueLock Lock(Mutex);
		++Samples.FindOrAdd(FSampledFrame{Procedure, Procedure->BytecodeOffset(*PC)}, 0);
	}

	return 0;
}

void FSamplingProfiler::MarkReferencedCells(FMarkStack& MarkStack)
{
	UE::TUniqueLock Lock(Mutex);
	for (auto Pair : Samples)
	{
		MarkStack.MarkNonNull(Pair.Key.Procedure);
	}
	MarkStack.Mark(ProcedureToSample);
}

void FSamplingProfiler::Dump()
{
	TArray<TTuple<VProcedure*, uint32, uint32>> BytecodeSamples;
	TMap<VProcedure*, uint32> FunctionSamples;
	TArray<TTuple<VProcedure*, uint32>> FunctionSamplesSorted;

	{
		UE::TUniqueLock Lock(Mutex);
		for (auto Pair : Samples)
		{
			VProcedure* Procedure = Pair.Key.Procedure;
			uint32 BytecodeOffset = Pair.Key.BytecodeOffset;
			uint32 Count = Pair.Value;
			BytecodeSamples.Push(TTuple<VProcedure*, uint32, uint32>(Procedure, BytecodeOffset, Count));
			FunctionSamples.FindOrAdd(Procedure, 0) += Count;
		}
	}

	for (auto Pair : FunctionSamples)
	{
		FunctionSamplesSorted.Push(TTuple<VProcedure*, uint32>(Pair.Key, Pair.Value));
	}

	BytecodeSamples.Sort([](auto& Lhs, auto& Rhs) {
		return Lhs.template Get<2>() > Rhs.template Get<2>();
	});
	FunctionSamplesSorted.Sort([](auto& Lhs, auto& Rhs) {
		return Lhs.template Get<1>() > Rhs.template Get<1>();
	});

	static constexpr uint32 MaxPrints = 25;
	uint32 NumPrints = 0;

	UE_LOG(LogVerseVM, Display, TEXT("\n"));
	UE_LOG(LogVerseVM, Display, TEXT("----------------------------------\n"));
	UE_LOG(LogVerseVM, Display, TEXT("Top Functions\n"));
	for (auto Tuple : FunctionSamplesSorted)
	{
		VProcedure* Procedure = Tuple.template Get<0>();
		uint32 Count = Tuple.template Get<1>();
		UE_LOG(LogVerseVM, Display, TEXT("%s %u"), *FString(Procedure->Name->AsStringView()), Count);
		if (++NumPrints > MaxPrints)
		{
			UE_LOG(LogVerseVM, Display, TEXT("..."));
			break;
		}
	}
	UE_LOG(LogVerseVM, Display, TEXT("\n"));
	UE_LOG(LogVerseVM, Display, TEXT("----------------------------------\n"));
	UE_LOG(LogVerseVM, Display, TEXT("Top Bytecodes\n"));

	NumPrints = 0;
	for (auto Tuple : BytecodeSamples)
	{
		VProcedure* Procedure = Tuple.template Get<0>();
		uint32 BytecodeOffset = Tuple.template Get<1>();
		uint32 Count = Tuple.template Get<2>();
		const FLocation* Location = Procedure->GetLocation(BytecodeOffset);
		UE_LOG(LogVerseVM, Display, TEXT("%s/bc#%u/line#%u %u"), *FString(Procedure->Name->AsStringView()), BytecodeOffset, Location ? Location->Line : 0u, Count);

		if (++NumPrints > MaxPrints)
		{
			UE_LOG(LogVerseVM, Display, TEXT("..."));
			break;
		}
	}
	UE_LOG(LogVerseVM, Display, TEXT("\n"));
	UE_LOG(LogVerseVM, Display, TEXT("----------------------------------\n"));
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
