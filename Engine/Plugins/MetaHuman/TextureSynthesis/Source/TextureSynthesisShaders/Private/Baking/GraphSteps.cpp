// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/GraphSteps.h"

#include "Baking/GraphStepsPrivate.h"
#include "Containers/StringView.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RHIGPUReadback.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace UE::TextureSynthesis::Baking
{
const TArray<FShaderType*>& GetTextureSynthesisShaderTypes()
{
	static const TArray<FShaderType*> Types = []()
	{
		const FStringView ShaderDirectory = TEXTVIEW("/Plugin/TextureSynthesis/");
		TArray<FShaderType*> Found;
		for (FShaderType* Type : FShaderType::GetSortedTypes(FShaderType::EShaderTypeForDynamicCast::Global))
		{
			if (FStringView(Type->GetShaderFilename()).StartsWith(ShaderDirectory))
			{
				Found.Add(Type);
			}
		}
		checkf(!Found.IsEmpty(), TEXT("No global shader type of the texture synthesis is registered."));
		return Found;
	}();
	return Types;
}

namespace GraphStepsPrivate
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
std::atomic<const FGlobalShaderMap*> ShaderMapOverrideForTests{nullptr};
#endif

const FGlobalShaderMap* GetShaderMapToCheck()
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
	if (const FGlobalShaderMap* Override = ShaderMapOverrideForTests.load())
	{
		return Override;
	}
#endif
	return GetGlobalShaderMap(GMaxRHIShaderPlatform);
}
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
FScopedShaderMapOverrideForTests::FScopedShaderMapOverrideForTests(const FGlobalShaderMap& ShaderMap)
	: Previous(GraphStepsPrivate::ShaderMapOverrideForTests.exchange(&ShaderMap))
{
	check(IsInGameThread());
}

FScopedShaderMapOverrideForTests::~FScopedShaderMapOverrideForTests()
{
	GraphStepsPrivate::ShaderMapOverrideForTests.store(Previous);
}
#endif

bool HasTextureSynthesisShaders(const FGlobalShaderMap* ShaderMap, FString& OutError)
{
	for (FShaderType* Type : GetTextureSynthesisShaderTypes())
	{
		// None of the shaders has permutations.
		if (ShaderMap == nullptr || !ShaderMap->HasShader(Type, 0))
		{
			OutError = FString::Printf(TEXT("The texture synthesis compute shader %s is not in the global shader map. A cooked project needs ")
				TEXT("r.TextureSynthesis.CookShaders=1 in [SystemSettings] of its DefaultEngine.ini and a recook."), Type->GetName());
			return false;
		}
	}
	return true;
}

bool CanRunComputeGraphs(FString& OutError)
{
	if (!FApp::CanEverRender() || !GDynamicRHI || !IsFeatureLevelSupported(GMaxRHIShaderPlatform, ERHIFeatureLevel::SM5))
	{
		OutError = TEXT("The GPU passes need a shader model 5 RHI. Commandlets need -AllowCommandletRendering and no -nullrhi.");
		return false;
	}
	// The global shader map changes on the game thread (a shader recompile) and is used on the render thread, so only
	// those threads read it; a worker's graphs check it in their render command (RunGraphFromWorker).
	if (!IsInGameThread() && !IsInRenderingThread())
	{
		return true;
	}
	return HasTextureSynthesisShaders(GraphStepsPrivate::GetShaderMapToCheck(), OutError);
}

bool IsSupportedGPUImageSize(FIntPoint Size, FString& OutError)
{
	// The largest buffer of an image holds one float4 per texel; its byte count must fit the uint32 sizes of the RHI and
	// of the readback requests.
	const int64 NumTexels = static_cast<int64>(Size.X) * Size.Y;
	if (Size.X <= 0 || Size.Y <= 0 || Size.X > MaxGPUImageSide || Size.Y > MaxGPUImageSide || NumTexels * static_cast<int64>(sizeof(FVector4f)) > MAX_uint32)
	{
		OutError = FString::Printf(TEXT("The image size %d x %d is not supported: each side must be 1 to %d texels."), Size.X, Size.Y, MaxGPUImageSide);
		return false;
	}
	return true;
}

namespace GraphStepsPrivate
{
TAutoConsoleVariable<float> CVarWorkerReadbackTimeoutSeconds(
	TEXT("TextureSynthesis.WorkerReadbackTimeoutSeconds"),
	60.0f,
	TEXT("The longest time in seconds that a thread other than the game thread waits for the GPU work and the readbacks of one texture synthesis render graph."),
	ECVF_Default);

TAutoConsoleVariable<int32> CVarWorkerReadbackPollsBeforeWait(
	TEXT("TextureSynthesis.WorkerReadbackPollsBeforeWait"),
	100,
	TEXT("Polls (about 1 ms apart) of the GPU fence of a texture synthesis render graph run from a task before the polls are made about 4 ms apart.\n")
	TEXT("Each poll is one render command that checks the fence once and submits to the GPU (some RHIs, D3D11, signal fences only while the RHI makes\n")
	TEXT("progress); the render thread never waits for the GPU. The polls count against TextureSynthesis.WorkerReadbackTimeoutSeconds."),
	ECVF_Default);

/** The pause of the waiting thread between two polls, for the first polls and after them. */
constexpr double FastPollIntervalSeconds = 0.001;
constexpr double SlowPollIntervalSeconds = 0.004;

/** The state of one render command of a worker graph. */
enum class ECommandState : int32
{
	Pending,
	Running,
	/** The caller stopped waiting before the command started; the command does nothing. */
	Abandoned,
	Done,
};

/** The GPU work and the readbacks of one graph run from a thread other than the game thread; shared with its render commands. */
struct FWorkerGraphState
{
	FWorkerGraphState() = default;
	UE_NONCOPYABLE(FWorkerGraphState)

	TArray<FBufferReadbackRequest> Requests;
	TArray<TUniquePtr<FRHIGPUBufferReadback>> Readbacks;
	/** Written after the graph, so that the caller waits for the GPU work of the whole graph, also without readbacks. */
	FGPUFenceRHIRef GraphFence;
	bool bCopied = false;
	/** Set by the graph command when the global shader map lacks a shader of this module; the graph is then not built. */
	FString ShaderError;
	/** Set when a readback could not be mapped; the call then fails. */
	bool bReadbackFailed = false;
	/** Triggered at the end of each render command. It lives with the state, so that a command that runs after the caller stopped waiting triggers a valid event. */
	FEventRef CommandDone{EEventMode::AutoReset};
	/** The state of the latest render command. */
	std::atomic<ECommandState> Command{ECommandState::Done};
};

/** True when the GPU has finished the graph and written every readback. One poll, no wait. Render thread. */
bool IsGraphComplete(const FWorkerGraphState& State)
{
	if (!State.GraphFence.IsValid() || State.GraphFence->NumPendingWriteCommands.GetValue() != 0 || !State.GraphFence->Poll())
	{
		return false;
	}
	for (const TUniquePtr<FRHIGPUBufferReadback>& Readback : State.Readbacks)
	{
		if (!Readback->IsReady())
		{
			return false;
		}
	}
	return true;
}

/** Called first in a render command: false when the caller has stopped waiting, then the command must not touch the caller's data. */
bool BeginCommand(FWorkerGraphState& State)
{
	ECommandState Expected = ECommandState::Pending;
	if (!State.Command.compare_exchange_strong(Expected, ECommandState::Running))
	{
		State.CommandDone->Trigger();
		return false;
	}
	return true;
}

void EndCommand(FWorkerGraphState& State)
{
	State.Command.store(ECommandState::Done);
	State.CommandDone->Trigger();
}

/**
 * Waits until the latest render command has run, at most until DeadlineSeconds. When the deadline passes before the
 * command has started, the command is abandoned and false is returned. A command that has started is waited for to its
 * end: its work is bounded (the graph build, or one poll and a copy).
 */
bool WaitForCommand(FWorkerGraphState& State, double DeadlineSeconds)
{
	while (State.Command.load() != ECommandState::Done)
	{
		const double RemainingSeconds = DeadlineSeconds - FPlatformTime::Seconds();
		if (RemainingSeconds <= 0.0)
		{
			ECommandState Expected = ECommandState::Pending;
			if (State.Command.compare_exchange_strong(Expected, ECommandState::Abandoned))
			{
				return false;
			}
			while (State.Command.load() != ECommandState::Done)
			{
				State.CommandDone->Wait();
			}
			return true;
		}
		// A trigger of an earlier command may still be set; the loop then checks the state again. The wait is clamped to
		// the millisecond range of the event, so that a very long timeout does not overflow it.
		const double WaitMilliseconds = FMath::Clamp(FMath::CeilToDouble(RemainingSeconds * 1000.0), 1.0, static_cast<double>(MAX_uint32 - 1));
		State.CommandDone->Wait(static_cast<uint32>(WaitMilliseconds));
	}
	return true;
}

/** Copies every readback into its destination once the graph is complete. Render thread. */
void CopyReadbacks(FWorkerGraphState& State)
{
	for (int32 Index = 0; Index < State.Requests.Num(); ++Index)
	{
		const FBufferReadbackRequest& Request = State.Requests[Index];
		const void* Mapped = State.Readbacks[Index]->Lock(Request.NumBytes);
		if (Mapped)
		{
			FMemory::Memcpy(Request.Destination, Mapped, Request.NumBytes);
		}
		else
		{
			State.bReadbackFailed = true;
		}
		State.Readbacks[Index]->Unlock();
	}
	State.bCopied = true;
}

/**
 * RunBlockingGraph on a thread other than the game thread. The graph, its asynchronous readbacks and a GPU fence are
 * enqueued; then this thread polls them with one render command at a time until the GPU has finished the graph, as the
 * game-thread path waits until the GPU is idle after each graph: so both paths run the graphs of a bake or a request one
 * after the other on the GPU. Each poll checks the fence once and submits to the GPU, which lets D3D11 poll its syncs;
 * the render thread never waits for the GPU, and this thread waits between the polls (about 1 ms apart for the first
 * TextureSynthesis.WorkerReadbackPollsBeforeWait polls, then about 4 ms). Every wait, also for the render commands,
 * counts against TextureSynthesis.WorkerReadbackTimeoutSeconds; then the call fails. The game thread never waits for the GPU.
 */
bool RunGraphFromWorker(TFunctionRef<void(FRDGBuilder&, TArray<FBufferReadbackRequest>&)> Build, double& OutSeconds, FString& OutError)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(TextureSynthesis.RunGraphFromWorker);
	const double StartSeconds = FPlatformTime::Seconds();
	const double TimeoutSeconds = FMath::Max(0.0, static_cast<double>(CVarWorkerReadbackTimeoutSeconds.GetValueOnAnyThread()));
	const double DeadlineSeconds = StartSeconds + TimeoutSeconds;
	const int32 PollsBeforeWait = FMath::Max(0, CVarWorkerReadbackPollsBeforeWait.GetValueOnAnyThread());
	const TSharedRef<FWorkerGraphState> State = MakeShared<FWorkerGraphState>();
	// Build reads the caller's data by reference, so the caller waits until the render command has run it, or abandons the
	// command before it starts.
	State->Command.store(ECommandState::Pending);
	ENQUEUE_RENDER_COMMAND(TextureSynthesisWorkerGraph)([&Build, State](FRHICommandListImmediate& RHICmdList)
	{
		if (!BeginCommand(*State))
		{
			return;
		}
		// Checked here, where the shader map is read safely; the worker's CanRunComputeGraphs does not read it.
		if (!HasTextureSynthesisShaders(GetShaderMapToCheck(), State->ShaderError))
		{
			EndCommand(*State);
			return;
		}
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TextureSynthesis"));
		Build(GraphBuilder, State->Requests);
		for (const FBufferReadbackRequest& Request : State->Requests)
		{
			check(Request.Buffer && Request.Destination && Request.NumBytes > 0);
			State->Readbacks.Add(MakeUnique<FRHIGPUBufferReadback>(TEXT("TextureSynthesis.Readback")));
			AddEnqueueCopyPass(GraphBuilder, State->Readbacks.Last().Get(), Request.Buffer, Request.NumBytes);
		}
		GraphBuilder.Execute();
		State->GraphFence = RHICreateGPUFence(TEXT("TextureSynthesis.GraphFence"));
		RHICmdList.WriteGPUFence(State->GraphFence);
		// The work goes to the GPU now, without waiting for the end of a frame.
		RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread, ERHISubmitFlags::SubmitToGPU);
		EndCommand(*State);
	});
	bool bCommandsRan = WaitForCommand(*State, DeadlineSeconds);
	if (bCommandsRan && !State->ShaderError.IsEmpty())
	{
		OutSeconds = FPlatformTime::Seconds() - StartSeconds;
		OutError = State->ShaderError;
		return false;
	}

	// The copies into the destinations run on the render thread while this thread waits, so the destinations stay valid.
	bool bCopied = false;
	for (int32 Poll = 0; bCommandsRan && !bCopied && FPlatformTime::Seconds() < DeadlineSeconds; ++Poll)
	{
		State->Command.store(ECommandState::Pending);
		ENQUEUE_RENDER_COMMAND(TextureSynthesisWorkerReadbackPoll)([State](FRHICommandListImmediate& RHICmdList)
		{
			if (!BeginCommand(*State))
			{
				return;
			}
			TRACE_CPUPROFILER_EVENT_SCOPE(TextureSynthesis.WorkerReadbackPoll);
			if (IsGraphComplete(*State))
			{
				CopyReadbacks(*State);
			}
			else
			{
				// Fences signal only while the RHI thread makes progress and submits.
				RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread, ERHISubmitFlags::SubmitToGPU);
			}
			EndCommand(*State);
		});
		bCommandsRan = WaitForCommand(*State, DeadlineSeconds);
		bCopied = bCommandsRan && State->bCopied;
		if (bCommandsRan && !bCopied)
		{
			const double IntervalSeconds = Poll < PollsBeforeWait ? FastPollIntervalSeconds : SlowPollIntervalSeconds;
			FPlatformProcess::SleepNoStats(static_cast<float>(FMath::Min(IntervalSeconds, FMath::Max(DeadlineSeconds - FPlatformTime::Seconds(), 0.0))));
		}
	}
	// The readback objects and the fence belong to the render thread.
	ENQUEUE_RENDER_COMMAND(TextureSynthesisWorkerReadbackRelease)([State](FRHICommandListImmediate&)
	{
		State->Readbacks.Empty();
		State->GraphFence.SafeRelease();
	});
	OutSeconds = FPlatformTime::Seconds() - StartSeconds;
	if (!bCopied)
	{
		OutError = FString::Printf(TEXT("The GPU work or a readback of a render graph did not complete within %.0f s (TextureSynthesis.WorkerReadbackTimeoutSeconds)."), TimeoutSeconds);
		return false;
	}
	if (State->bReadbackFailed)
	{
		OutError = TEXT("A GPU readback of a render graph could not be mapped.");
		return false;
	}
	return true;
}
}

bool RunBlockingGraph(TFunctionRef<void(FRDGBuilder&, TArray<FBufferReadbackRequest>&)> Build, double& OutSeconds, FString& OutError)
{
	if (!CanRunComputeGraphs(OutError))
	{
		return false;
	}
	if (!IsInGameThread())
	{
		return GraphStepsPrivate::RunGraphFromWorker(Build, OutSeconds, OutError);
	}
	const double StartSeconds = FPlatformTime::Seconds();
	bool bReadbacksComplete = true;
	// One graph on the immediate command list, a wait until the GPU is idle, then the readback copies on the render thread
	// while the game thread waits in FlushRenderingCommands.
	ENQUEUE_RENDER_COMMAND(TextureSynthesisBlockingGraph)([&Build, &bReadbacksComplete](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TextureSynthesis"));
		TArray<FBufferReadbackRequest> Requests;
		Build(GraphBuilder, Requests);
		TArray<TUniquePtr<FRHIGPUBufferReadback>> Readbacks;
		for (const FBufferReadbackRequest& Request : Requests)
		{
			check(Request.Buffer && Request.Destination && Request.NumBytes > 0);
			Readbacks.Add(MakeUnique<FRHIGPUBufferReadback>(TEXT("TextureSynthesis.Readback")));
			AddEnqueueCopyPass(GraphBuilder, Readbacks.Last().Get(), Request.Buffer, Request.NumBytes);
		}
		GraphBuilder.Execute();
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		// Idle GPU does not mean signaled readback fences: D3D11 signals them only when the RHI polls its syncs, which Wait does.
		for (const TUniquePtr<FRHIGPUBufferReadback>& Readback : Readbacks)
		{
			Readback->Wait(RHICmdList, FRHIGPUMask::All());
		}
		for (int32 Index = 0; Index < Requests.Num(); ++Index)
		{
			if (!Readbacks[Index]->IsReady())
			{
				bReadbacksComplete = false;
				continue;
			}
			const void* Mapped = Readbacks[Index]->Lock(Requests[Index].NumBytes);
			if (Mapped)
			{
				FMemory::Memcpy(Requests[Index].Destination, Mapped, Requests[Index].NumBytes);
			}
			else
			{
				bReadbacksComplete = false;
			}
			Readbacks[Index]->Unlock();
		}
	});
	FlushRenderingCommands();
	OutSeconds = FPlatformTime::Seconds() - StartSeconds;
	if (!bReadbacksComplete)
	{
		OutError = TEXT("A GPU readback did not complete.");
		return false;
	}
	return true;
}

FRDGBufferRef FPersistentBuffers::Get(FRDGBuilder& GraphBuilder, FName Name)
{
	if (const FRDGBufferRef* Found = InGraph.Find(Name))
	{
		return *Found;
	}
	const TUniquePtr<TRefCountPtr<FRDGPooledBuffer>>* Slot = Pooled.Find(Name);
	checkf(Slot && Slot->IsValid() && (*Slot)->IsValid(), TEXT("No buffer named %s exists."), *Name.ToString());
	const FRDGBufferRef Buffer = GraphBuilder.RegisterExternalBuffer(**Slot);
	InGraph.Add(Name, Buffer);
	return Buffer;
}

bool FPersistentBuffers::Contains(FName Name) const
{
	if (InGraph.Contains(Name))
	{
		return true;
	}
	const TUniquePtr<TRefCountPtr<FRDGPooledBuffer>>* Slot = Pooled.Find(Name);
	return Slot && Slot->IsValid() && (*Slot)->IsValid();
}

void FPersistentBuffers::Set(FName Name, FRDGBufferRef Buffer)
{
	check(Buffer);
	InGraph.Add(Name, Buffer);
	Produced.AddUnique(Name);
}

void FPersistentBuffers::ExtractAll(FRDGBuilder& GraphBuilder)
{
	Extract(GraphBuilder, Produced);
}

void FPersistentBuffers::Extract(FRDGBuilder& GraphBuilder, TConstArrayView<FName> Names)
{
	for (const FName Name : Names)
	{
		const FRDGBufferRef* Buffer = InGraph.Find(Name);
		check(Buffer);
		TUniquePtr<TRefCountPtr<FRDGPooledBuffer>>& Slot = Pooled.FindOrAdd(Name);
		if (!Slot.IsValid())
		{
			Slot = MakeUnique<TRefCountPtr<FRDGPooledBuffer>>();
		}
		GraphBuilder.QueueBufferExtraction(*Buffer, Slot.Get());
	}
}

void FPersistentBuffers::EndGraph()
{
	InGraph.Reset();
	Produced.Reset();
}

TRefCountPtr<FRDGPooledBuffer> FPersistentBuffers::GetPooled(FName Name) const
{
	const TUniquePtr<TRefCountPtr<FRDGPooledBuffer>>* Slot = Pooled.Find(Name);
	return Slot && Slot->IsValid() ? **Slot : TRefCountPtr<FRDGPooledBuffer>();
}

TArray<TRefCountPtr<FRDGPooledBuffer>> FPersistentBuffers::TakeAllPooled()
{
	TArray<TRefCountPtr<FRDGPooledBuffer>> Result;
	for (TPair<FName, TUniquePtr<TRefCountPtr<FRDGPooledBuffer>>>& Pair : Pooled)
	{
		if (Pair.Value.IsValid() && Pair.Value->IsValid())
		{
			Result.Add(MoveTemp(*Pair.Value));
		}
	}
	Pooled.Reset();
	InGraph.Reset();
	Produced.Reset();
	return Result;
}

void ReleasePooledBuffersOnRenderThread(TArray<TRefCountPtr<FRDGPooledBuffer>>&& Buffers)
{
	if (Buffers.IsEmpty())
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(TextureSynthesisReleasePooledBuffers)([Released = MoveTemp(Buffers)](FRHICommandListImmediate&) mutable
	{
		Released.Empty();
	});
}

void ReleasePooledTextureOnRenderThread(TRefCountPtr<IPooledRenderTarget>&& Texture)
{
	if (!Texture.IsValid())
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(TextureSynthesisReleasePooledTexture)([Released = MoveTemp(Texture)](FRHICommandListImmediate&) mutable
	{
		Released.SafeRelease();
	});
}
}
