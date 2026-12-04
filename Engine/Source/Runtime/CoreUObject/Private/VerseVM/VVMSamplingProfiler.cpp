// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMSamplingProfiler.h"
#include "VVMInterpreterProfiler.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Fork.h"
#include "Misc/PathViews.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMNativeProcedure.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMUniqueString.h"

#include "Trace/Detail/Channel.h"
#include "Trace/Trace.inl"

namespace Verse
{
COREUOBJECT_API extern FOpErr StopInterpreterSentry;

class AUTORTFM_DISABLE FVerseChannel : public UE::Trace::FChannel
{
public:
#if UE_TRACE_MINIMAL_ENABLED
	virtual bool OnToggle(bool bRequestedState,
		const TCHAR** OutReason) override
	{
		// A disable request never needs a sampler created; the startup channel
		// sweep disables all channels before any trace exists.
		if (!bRequestedState)
		{
			return true;
		}
		FSamplingProfiler* Sampler = GetSamplingProfiler();
		if (!Sampler)
		{
			Sampler = new FSamplingProfiler();
			SetSamplingProfiler(Sampler);
			UE_LOGF(LogVerseVM, Log, "Created Verse sampling profiler");
		}
		return true;
	}

	virtual void OnToggled(bool bNewState) override
	{
		FSamplingProfiler* Sampler = GetSamplingProfiler();
		if (Sampler == nullptr)
		{
			return;
		}

		if (bNewState)
		{
			UE_LOGF(LogVerseVM, Log, "Starting Verse sampling profiler");
			Sampler->Start();
		}
		else
		{
			UE_LOGF(LogVerseVM, Log, "Pausing Verse sampling profiler");
			Sampler->Pause();
		}
	}
#endif // UE_TRACE_MINIMAL_ENABLED
};

UE_TRACE_MINIMAL_CHANNEL_CUSTOM_DEFINE(VerseChannel, FVerseChannel,
	"Verse sampling profiler", false);

AUTORTFM_DISABLE static bool IsVerseTraceEnabled()
{
#if UE_TRACE_MINIMAL_ENABLED
	return UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(VerseChannel);
#else
	return false;
#endif
}

// One per traced id, sent again on each new connection. An id stands for a name, file and definition line, so a function and
// its closures have separate ids. FilePath (see FSamplingProfiler::GetTracedFilePath) and Line are empty and 0 for native
// functions, compiler-generated procedures and procedures without a definition line.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, DeclareString)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Id)
UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, Name)
UE_TRACE_MINIMAL_EVENT_FIELD(UE::Trace::WideString, FilePath)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Line)
UE_TRACE_MINIMAL_EVENT_END()

// RunningSince: when the sampled context last entered the VM from the top level, in cycles. SleepGap: how long the
// Sampling thread slept before requesting the sample, in cycles; 0 if it wasn't requested.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, BytecodeSample)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, BytecodeOffset)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Line)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, RunningSince)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, SleepGap)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32[], Callstack)
UE_TRACE_MINIMAL_EVENT_END()

// Line: of the call into the native function, when known. RunningSince and SleepGap: as for BytecodeSample.
UE_TRACE_MINIMAL_EVENT_BEGIN(Verse, NativeSample)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycles)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, BytecodeOffset)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Line)
UE_TRACE_MINIMAL_EVENT_FIELD(uint64, RunningSince)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32, SleepGap)
UE_TRACE_MINIMAL_EVENT_FIELD(uint32[], Callstack)
UE_TRACE_MINIMAL_EVENT_END()

// The sleep is traced as a 32-bit cycle count, saturated: that covers seconds even with a 1 GHz clock.
AUTORTFM_DISABLE static uint32 SaturateCycles(uint64 Cycles)
{
	return static_cast<uint32>(FMath::Min<uint64>(Cycles, MAX_uint32));
}

// The computation watchdog's start time, FPlatformTime::Seconds() when the context last entered the VM from the top
// level, as a Cycles64() time no later than Cycles.
AUTORTFM_DISABLE static uint64 GetRunningSinceCycles(const std::atomic<double>& WatchdogStartTime, uint64 Cycles)
{
	const double StartSeconds = WatchdogStartTime.load(std::memory_order_relaxed);
	if (StartSeconds == 0.0)
	{
		return Cycles;
	}

	// StartSeconds comes from FPlatformTime::Seconds(); remove its platform offset and round to the nearest cycle.
	const double StartSecondsNoOffset = FMath::Max(StartSeconds - FPlatformTime::GetSecondsTimeOffset(), 0.0);
	const uint64 StartCycles = static_cast<uint64>(StartSecondsNoOffset / FPlatformTime::GetSecondsPerCycle64() + 0.5);
	return FMath::Min(StartCycles, Cycles);
}

// The trace channel toggle can set this at runtime while VM threads read it.
// The lock is cheap enough because the interpreter only reads it on the handshake slow path.
static FSamplingProfiler* GSamplingProfiler = nullptr;
static UE::FMutex GSamplingProfilerMutex;

FSamplingProfiler* GetSamplingProfiler()
{
	UE::TUniqueLock Lock(GSamplingProfilerMutex);
	return GSamplingProfiler;
}

FSamplingProfiler* GetRunningSamplingProfiler()
{
	FSamplingProfiler* SamplingProfiler = GetSamplingProfiler();
	return SamplingProfiler && SamplingProfiler->bIsRunning ? SamplingProfiler : nullptr;
}

void SetSamplingProfiler(FSamplingProfiler* SamplingProfiler)
{
	V_DIE_UNLESS(SamplingProfiler);
	UE::TUniqueLock Lock(GSamplingProfilerMutex);
	V_DIE_IF(GSamplingProfiler);
	GSamplingProfiler = SamplingProfiler;
}

#if UE_TRACE_MINIMAL_ENABLED
AUTORTFM_DISABLE static void StopSamplerForEndedTrace()
{
	FSamplingProfiler* Sampler = GetSamplingProfiler();
	if (Sampler == nullptr)
	{
		return;
	}

	UE_LOGF(LogVerseVM, Log, "Trace ended, stopping Verse sampling profiler");
	Sampler->Stop();
}

AUTORTFM_DISABLE static void HandleTraceStopped(FTraceAuxiliary::EConnectionType, const FString&)
{
	StopSamplerForEndedTrace();
}

AUTORTFM_DISABLE static void HandleTraceConnected()
{
	FSamplingProfiler* Sampler = GetSamplingProfiler();
	if (Sampler == nullptr)
	{
		return;
	}

	Sampler->RedeclareTracedProcedures();
}

AUTORTFM_DISABLE static void HandleTraceStarted(FTraceAuxiliary::EConnectionType, const FString&)
{
	// Requesting a channel state it already has does not call OnToggled, so a trace that ended
	// without the channel being cycled off would otherwise never restart the sampler.
	if (!UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(VerseChannel))
	{
		return;
	}

	FSamplingProfiler* Sampler = GetSamplingProfiler();
	if (Sampler == nullptr)
	{
		return;
	}

	UE_LOGF(LogVerseVM, Log, "Trace started, starting Verse sampling profiler");
	Sampler->Start();
}
#endif // UE_TRACE_MINIMAL_ENABLED

// ***** Processor *****
void FSamplingProfiler::FProcessor::Start(FSamplingProfiler* InProfiler)
{
	Profiler = InProfiler;
	Thread = TUniquePtr<FRunnableThread>(FForkProcessHelper::CreateForkableThread(
		this, TEXT("Verse VM Sampling Profiler (Processor)")));
}

uint32 FSamplingProfiler::FProcessor::Run()
{
	while (true)
	{
		UE::FEventCountToken Token = Profiler->WaitEvent.PrepareWait();
		if (Profiler->bStopRequested)
		{
			return 0;
		}

		if (Profiler->bPauseRequested)
		{
			Profiler->WaitEvent.Wait(Token);
			continue;
		}

		// Wait 100ms between processing to hopefully batch up some samples
		FPlatformProcess::Sleep(100.0f / 1000.0f);

		Profiler->ProcessSamples();
	}
}

// ***** Sampler *****
FSamplingProfiler::FSamplingProfiler()
{
#if UE_TRACE_MINIMAL_ENABLED
	// OnTraceStopped does not fire when TraceLog itself ends the
	// trace, so we need both.
	FTraceAuxiliary::OnTraceStopped.AddStatic(&HandleTraceStopped);
	FTraceAuxiliary::OnClosed.AddStatic(&StopSamplerForEndedTrace);

	// The channel toggle is not a reliable restart hook, so drive the restart off the trace itself.
	FTraceAuxiliary::OnTraceStarted.AddStatic(&HandleTraceStarted);

	// Strings are declared only when first sampled, so every connection (a new trace, a secure peer attaching after
	// the trace started, a snapshot) needs the declarations sent before the samples that refer to them.
	FTraceAuxiliary::OnConnection.AddStatic(&HandleTraceConnected);
#endif // UE_TRACE_MINIMAL_ENABLED

	Start();
}

void FSamplingProfiler::Start()
{
	// Stopping is asynchronous and the previous thread can still be exiting;
	// wait so the restart below sees bThreadExited.
	if (Thread && bStopRequested.load(std::memory_order_acquire))
	{
		Thread->WaitForCompletion();
	}

	if (bThreadExited.exchange(false, std::memory_order_acq_rel))
	{
		Thread.Reset();

		// The processor exits without a final drain, so leftover samples from the
		// ended trace would be emitted into the new one with stale timestamps.
		UE::TUniqueLock SampleLock(SampleMutex);
		Samples.Reset();
	}

	bPauseRequested.store(false, std::memory_order_seq_cst);
	bStopRequested.store(false, std::memory_order_seq_cst);

	if (!Thread)
	{
		// Make forkable as otherwise we don't actually run on UEFN's
		// single-threaded servers
		Thread =
			TUniquePtr<FRunnableThread>(FForkProcessHelper::CreateForkableThread(
				this, TEXT("Verse VM Sampling Profiler (Sampling)")));
	}

	if (IsVerseTraceEnabled() && !Processor.Thread)
	{
		Processor.Start(this);
	}

	// Wakes a thread that was parked by Pause().
	WaitEvent.Notify();
}

void FSamplingProfiler::StopAndWaitForExit()
{
	Stop();
	if (Thread)
	{
		Thread->WaitForCompletion();
		Thread.Reset();
	}
}

static constexpr uint32 ExpectedMaxCallstackDepth = 64;

uint32 FSamplingProfiler::Run()
{
	// The Verse channel can be enabled before the VM heap exists (e.g. an early Insights connection),
	// which would start this thread before FContextImpl can allocate.
	while (!FHeap::IsInitialized())
	{
		if (bStopRequested)
		{
			return 0;
		}
		FPlatformProcess::Sleep(1.0f / 1000.0f);
	}

	FIOContext::Create([this](FIOContext Context) {
		bIsRunning = true;
		while (true)
		{
			UE::FEventCountToken Token = WaitEvent.PrepareWait();
			if (bStopRequested)
			{
				break;
			}

			if (bPauseRequested)
			{
				bIsRunning = false;
				WaitEvent.Wait(Token);
				bIsRunning = true;
				continue;
			}

			const uint64 SleepStartCycles = FPlatformTime::Cycles64();
			FPlatformProcess::Sleep(1.0f / 1000.0f);
			// Only the sleep: a wait below for a context that had left the VM isn't time it ran Verse unsampled.
			const uint32 SleepCycles = FMath::Max(SaturateCycles(FPlatformTime::Cycles64() - SleepStartCycles), 1u);

			VVM_PROFILE_SAMPLE();
			if (!IsVerseTraceEnabled())
			{
				continue;
			}

			TArray<FContextImpl*> Snapshot;
			{
				UE::TUniqueLock Lock(FContextImpl::LiveAndFreeContextsMutex);
				Snapshot = FContextImpl::LiveContexts->Array();
			}
			for (FContextImpl* Impl : Snapshot)
			{
				if (Impl->NativeFrame() != nullptr)
				{
					// TODO: This samples each context... but blocks on handshake which
					// drops our sample ~1ms rate per context We really need to request all
					// handshakes at once and then wait for them but we need to be careful
					// not to lock around 'HandshakeMutex'
					{
						UE::TUniqueLock Lock(SampleMutex);
						NextSampleCallstackBuffer.Reserve(ExpectedMaxCallstackDepth);
					}
					SampleRequestSleepCycles.store(SleepCycles, std::memory_order_seq_cst);
					FRunningContext LiveContext(Impl, EIsInHandshake::No);
					Context.PairHandshake(LiveContext, [](FHandshakeContext HandshakeContext) {});
				}
			}
		}
		bIsRunning = false;
	});
	return 0;
}

void FSamplingProfiler::Exit()
{
	// Wait for the processor thread to finish
	if (Processor.Thread)
	{
		Processor.Thread->WaitForCompletion();
		Processor.Thread = nullptr;
	}

	// The processor was the only writer, so this is the last point the table can change. A tail or
	// snapshot can still hold samples that reference the current ids, so keep them while one exists.
	// The id counter keeps counting so a re-issued id can never collide with one still in flight.
	if (!UE::Trace::IsTailing())
	{
		UE::TUniqueLock Lock(ProcessingMutex);
		UE_LOGF(LogVerseVM, Log, "Sampler stopped, dropping %d traced procedure declarations", TracedProcedureIds.Num());
		TracedProcedureIds.Reset();
	}

	bThreadExited.store(true, std::memory_order_release);
}

namespace
{
// The innermost Verse frame of a sampled stack that isn't compiler-generated, to take the sample's line from. For a native
// on top, that's its call site.
struct FLineFrame
{
	VProcedure* Procedure = nullptr;
	FOp* PC = nullptr;
};
} // namespace

// Procedures without a definition line get no file: their FilePath may be a name.
AUTORTFM_DISABLE static FTracedProcedureKey GetTracedProcedureKey(VProcedure& Procedure)
{
	VUniqueString* FilePath = Procedure.FilePath.Get();
	if (Procedure.DefinitionLine == 0 || !FilePath || FilePath->AsStringView().IsEmpty())
	{
		return FTracedProcedureKey{Procedure.Name.Get(), nullptr, 0};
	}
	return FTracedProcedureKey{Procedure.Name.Get(), FilePath, Procedure.DefinitionLine};
}

AUTORTFM_DISABLE static TArray<FSampledCallee> CollectCallstack(FSamplingProfiler& Profiler, FRunningContext Context, FLineFrame& OutLineFrame)
{
	TArray<FSampledCallee> Callstack;
	{
		UE::TUniqueLock Lock(Profiler.SampleMutex);
		Callstack = MoveTemp(Profiler.NextSampleCallstackBuffer);
	}
	VProcedure* InnermostHidden = nullptr;
	Context.WalkCallstack([&Callstack, &OutLineFrame, &InnermostHidden, Context](VValue Callee, FOp* PC, VFrame* Frame) {
		if (VProcedure* Procedure = Callee.DynamicCast<VProcedure>())
		{
			if (Procedure->Name && !Procedure->Name->AsStringView().IsEmpty())
			{
				if (Procedure->bIsCompilerGenerated)
				{
					if (!InnermostHidden)
					{
						InnermostHidden = Procedure;
					}
				}
				else
				{
					const FTracedProcedureKey Key = GetTracedProcedureKey(*Procedure);
					Callstack.Emplace(Context, Key.Name, Key.FilePath, Key.Line);
					if (!OutLineFrame.Procedure && PC && Procedure->GetOpsBegin() <= PC && PC < Procedure->GetOpsEnd())
					{
						OutLineFrame = FLineFrame{Procedure, PC};
					}
				}
			}
		}
		else if (VNativeProcedure* NativeProcedure = Callee.DynamicCast<VNativeProcedure>())
		{
			if (NativeProcedure->Name && !NativeProcedure->Name->AsStringView().IsEmpty())
			{
				Callstack.Emplace(Context, NativeProcedure->Name.Get(), nullptr, 0u);
			}
		}
		return false;
	});
	if (Callstack.IsEmpty() && InnermostHidden)
	{
		Callstack.Emplace(Context, InnermostHidden->Name.Get(), nullptr, 0u);
	}
	return Callstack;
}

// The procedure of the native frame's caller, with the bytecode offset of its CallerPC in OutBytecodeOffset, or null if
// CallerPC isn't in that procedure.
AUTORTFM_DISABLE static VProcedure* FindNativeCallLine(const FNativeFrame& NativeFrame, uint32& OutBytecodeOffset)
{
	VFrame* CallerFrame = NativeFrame.CallerFrame;
	if (!CallerFrame || !CallerFrame->Procedure)
	{
		return nullptr;
	}
	VProcedure* Procedure = CallerFrame->Procedure.Get();
	const FOp* CallerPC = NativeFrame.CallerPC;
	if (CallerPC < Procedure->GetOpsBegin() || CallerPC >= Procedure->GetOpsEnd())
	{
		return nullptr;
	}
	OutBytecodeOffset = Procedure->BytecodeOffset(*CallerPC);
	return Procedure;
}

void FSamplingProfiler::Sample(FRunningContext Context, uint32 SleepCycles)
{
	if (!IsVerseTraceEnabled())
	{
		return;
	}

	FOp* PC = nullptr;
	VFrame* Frame = nullptr;
	VTask* Task = nullptr;
	Context.GetCurrentPC(PC, Frame, Task);
	if (!Frame || PC == &StopInterpreterSentry || Frame == VHeapFrame::GlobalEmptyFrame.Get())
	{
		// Top-level task wrap-up: State.Frame is GlobalEmptyFrame and the only
		// native frame is the EnterVM root with Callee=null, which would produce an
		// empty callstack. Drop the sample.
		return;
	}

	// Before walking the stack, which takes time.
	const uint64 Cycles = FPlatformTime::Cycles64();
	FLineFrame LineFrame;
	TArray<FSampledCallee> Callstack = CollectCallstack(*this, Context, LineFrame);

	// Do not retain Frame; stack frames do not outlive the sample.
	VProcedure* Procedure = Frame->Procedure.Get();
	if (Procedure->bIsCompilerGenerated && LineFrame.Procedure)
	{
		Procedure = LineFrame.Procedure;
		PC = LineFrame.PC;
	}
	const uint32 BytecodeOffset = Procedure->BytecodeOffset(*PC);
	const FLocation* Location = Procedure->GetLocation(BytecodeOffset);

	UE::TUniqueLock Lock(SampleMutex);
	Samples.Add(FSampledFrame{
		.bIsNativeCall = false,
		.Callstack = MoveTemp(Callstack),
		.BytecodeOffset = BytecodeOffset,
		.Line = Location ? Location->Line : 0u,
		.Cycles = Cycles,
		.RunningSinceCycles = GetRunningSinceCycles(Context.GetImpl()->StartTime, Cycles),
		.SleepCycles = SleepCycles,
	});
}

void FSamplingProfiler::SampleNativeCall(FRunningContext Context, uint32 SleepCycles, uint64 Cycles)
{
	if (!IsVerseTraceEnabled())
	{
		return;
	}

	FLineFrame LineFrame;
	TArray<FSampledCallee> Callstack = CollectCallstack(*this, Context, LineFrame);

	// Do not retain the caller's frame; stack frames do not outlive the sample.
	uint32 LineBytecodeOffset = 0;
	VProcedure* LineProcedure = FindNativeCallLine(*Context.NativeFrame(), LineBytecodeOffset);
	if (LineProcedure && LineProcedure->bIsCompilerGenerated && LineFrame.Procedure)
	{
		// The native's parameter wrapper: the call that counts is the wrapper's call site.
		LineProcedure = LineFrame.Procedure;
		LineBytecodeOffset = LineProcedure->BytecodeOffset(*LineFrame.PC);
	}
	const FLocation* Location = LineProcedure ? LineProcedure->GetLocation(LineBytecodeOffset) : nullptr;

	UE::TUniqueLock Lock(SampleMutex);
	Samples.Add(FSampledFrame{
		.bIsNativeCall = true,
		.Callstack = MoveTemp(Callstack),
		.BytecodeOffset = LineBytecodeOffset,
		.Line = Location ? Location->Line : 0u,
		.Cycles = Cycles,
		.RunningSinceCycles = GetRunningSinceCycles(Context.GetImpl()->StartTime, Cycles),
		.SleepCycles = SleepCycles,
	});
}

void FSamplingProfiler::MarkReferencedCells(FMarkStack& MarkStack)
{
	// Prevent GC collecting local copy's VCells in ProcessSamples()
	UE::TUniqueLock ProcessingLock(ProcessingMutex);
	for (const TPair<FTracedProcedureKey, uint32>& Pair : TracedProcedureIds)
	{
		MarkStack.MarkNonNull(Pair.Key.Name);
		MarkStack.Mark(Pair.Key.FilePath);
	}

	UE::TUniqueLock SampleLock(SampleMutex); // Prevent race against Sample()
	for (uint32 Index = 0; Index < Samples.Num(); ++Index)
	{
		Samples[Index].MarkReferencedCells(MarkStack);
	}
}

FString FSamplingProfiler::GetTracedFilePath(FStringView FilePath)
{
	FString Path(FilePath);
	Path.ReplaceCharInline(TEXT('\\'), TEXT('/'));

	bool bLeavesPackageDirectory = !FPathViews::IsRelativePath(Path) || Path.Contains(TEXT(":"));
	if (!bLeavesPackageDirectory)
	{
		FPathViews::IterateComponents(Path, [&bLeavesPackageDirectory](FStringView Component) {
			bLeavesPackageDirectory |= Component.Equals(TEXTVIEW(".."));
		});
	}
	if (bLeavesPackageDirectory)
	{
		return FString(FPathViews::GetCleanFilename(Path));
	}
	return Path;
}

AUTORTFM_DISABLE static FString GetTracedFilePathForKey(const FTracedProcedureKey& Key)
{
	return Key.FilePath ? FSamplingProfiler::GetTracedFilePath(Key.FilePath->AsString()) : FString();
}

AUTORTFM_DISABLE static void DeclareTracedProcedure(const FTracedProcedureKey& Key, uint32 Id, const FString& TracedFilePath)
{
	UE_TRACE_MINIMAL_LOG(Verse, DeclareString, VerseChannel)
		<< DeclareString.Id(Id)
		<< DeclareString.Name(*Key.Name->AsString())
		<< DeclareString.FilePath(*TracedFilePath)
		<< DeclareString.Line(Key.Line);
}

void FSamplingProfiler::RedeclareTracedProcedures()
{
	UE::TUniqueLock Lock(ProcessingMutex);
	UE_LOGF(LogVerseVM, Log, "Trace connected, re-declaring %d traced procedures", TracedProcedureIds.Num());
	TMap<VUniqueString*, FString> TracedFilePaths;
	for (const TPair<FTracedProcedureKey, uint32>& Pair : TracedProcedureIds)
	{
		const FString* TracedFilePath = TracedFilePaths.Find(Pair.Key.FilePath);
		if (!TracedFilePath)
		{
			TracedFilePath = &TracedFilePaths.Add(Pair.Key.FilePath, GetTracedFilePathForKey(Pair.Key));
		}
		DeclareTracedProcedure(Pair.Key, Pair.Value, *TracedFilePath);
	}
}

void FSamplingProfiler::ProcessSamples()
{
	UE::TUniqueLock GCLock(ProcessingMutex);

	TArray<FSampledFrame> LocalSamples;
	{
		UE::TUniqueLock Lock(SampleMutex);
		LocalSamples = MoveTemp(Samples);
	}

	auto FindOrDeclareId = [this](const FSampledCallee& Callee) -> uint32 {
		const FTracedProcedureKey Key{Callee.Name.Get(), Callee.FilePath.Get(), Callee.Line};
		if (const uint32* Id = TracedProcedureIds.Find(Key))
		{
			return *Id;
		}
		const uint32 Id = ++TracedProcedureIdCounter;
		TracedProcedureIds.Add(Key, Id);
		DeclareTracedProcedure(Key, Id, GetTracedFilePathForKey(Key));
		return Id;
	};

	TArray<uint32> CallstackIds;
	for (uint32 Index = 0; Index < LocalSamples.Num(); ++Index)
	{
		FSampledFrame& Sample = LocalSamples[Index];

		CallstackIds.Reset(Sample.Callstack.Num());
		for (const FSampledCallee& Callee : Sample.Callstack)
		{
			CallstackIds.Add(FindOrDeclareId(Callee));
		}

		if (Sample.bIsNativeCall)
		{
			UE_TRACE_MINIMAL_LOG(Verse, NativeSample, VerseChannel)
				<< NativeSample.Cycles(Sample.Cycles)
				<< NativeSample.BytecodeOffset(Sample.BytecodeOffset)
				<< NativeSample.Line(Sample.Line)
				<< NativeSample.RunningSince(Sample.RunningSinceCycles)
				<< NativeSample.SleepGap(Sample.SleepCycles)
				<< NativeSample.Callstack(CallstackIds.GetData(), CallstackIds.Num());
		}
		else
		{
			UE_TRACE_MINIMAL_LOG(Verse, BytecodeSample, VerseChannel)
				<< BytecodeSample.Cycles(Sample.Cycles)
				<< BytecodeSample.BytecodeOffset(Sample.BytecodeOffset)
				<< BytecodeSample.Line(Sample.Line)
				<< BytecodeSample.RunningSince(Sample.RunningSinceCycles)
				<< BytecodeSample.SleepGap(Sample.SleepCycles)
				<< BytecodeSample.Callstack(CallstackIds.GetData(),
					   CallstackIds.Num());
		}
	}
}

} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
