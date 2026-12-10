// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckReadbackRing.h"
#include "PlayCheckModule.h"
#include "PlayCheckWindowFrameReader.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHIResources.h"
#include "Tasks/Task.h"

static TAutoConsoleVariable<int32> CVarPlayCheckReadbackRingDepth(
	TEXT("capture.ReadbackRingDepth"),
	6,
	TEXT("GPU->CPU readbacks PlayCheck keeps in flight at once per filmed client (2-16, default 6). A copy usually lands within\n")
	TEXT("two engine frames, so 6 is not reached while the GPU keeps up; when it is, Fixed and Dilation wait for the oldest copy\n")
	TEXT("(warned of and counted in manifest.json) and Realtime drops and counts the frame. Read as a run begins."),
	ECVF_Default);

int32 UE::PlayCheck::GetReadbackRingDepth()
{
	return FMath::Clamp(CVarPlayCheckReadbackRingDepth.GetValueOnAnyThread(), 2, 16);
}

TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> FPlayCheckReadbackRing::Create(const FPlayCheckReadbackRingConfig& Config)
{
	return MakeShareable(new FPlayCheckReadbackRing(Config));
}

FPlayCheckReadbackRing::FPlayCheckReadbackRing(const FPlayCheckReadbackRingConfig& Config)
	: Name(Config.Name)
	, Depth(Config.Depth > 0 ? FMath::Clamp(Config.Depth, 2, MaxDepth) : UE::PlayCheck::GetReadbackRingDepth())
{
}

// The staging textures and fences are RHI resources, released through the RHI's deferred deletion from any thread.
FPlayCheckReadbackRing::~FPlayCheckReadbackRing() = default;

bool FPlayCheckReadbackRing::TryReserveUpTo(const int32 Limit)
{
	int32 Current = Reserved.load();
	while (Current < Limit)
	{
		if (Reserved.compare_exchange_weak(Current, Current + 1))
		{
			return true;
		}
	}
	return false;
}

FPlayCheckReadbackRing::EReserveResult FPlayCheckReadbackRing::TryReserve()
{
	if (bStopped.load())
	{
		return EReserveResult::Stopped;
	}
	if (TryReserveUpTo(Depth))
	{
		return EReserveResult::Reserved;
	}
	FScopeLock ScopeLock(&Lock);
	++Stats.FullRefusals;
	return EReserveResult::Full;
}

FPlayCheckReadbackRing::EReserveResult FPlayCheckReadbackRing::ReserveOrWait(const double TimeoutSeconds, double& OutWaitedSeconds)
{
	check(IsInGameThread());
	OutWaitedSeconds = 0.0;
	if (bStopped.load())
	{
		return EReserveResult::Stopped;
	}
	if (TryReserveUpTo(Depth))
	{
		return EReserveResult::Reserved;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckReadbackRing_WaitForSlot);
	const double StartSeconds = FPlatformTime::Seconds();
	const double DeadlineSeconds = StartSeconds + FMath::Max(0.0, TimeoutSeconds);
	bool bReserved = false;
	bool bStalled = false;
	bool bWaited = false;
	for (;;)
	{
		if (TryReserveUpTo(Depth))
		{
			bReserved = true;
			break;
		}
		// The game thread runs at most a frame ahead of the render thread, so slots all reserved and none in flight are
		// waiting for presents that did not come; nothing would free one. A copy counts as in flight until its slot is handed
		// back, so one that landed meanwhile has freed its slot for the second try.
		if (InFlightCount.load() == 0)
		{
			bReserved = TryReserveUpTo(Depth);
			bStalled = !bReserved;
			break;
		}
		if (FPlatformTime::Seconds() >= DeadlineSeconds)
		{
			break;
		}
		bWaited = true;
		// Enqueued behind every copy already enqueued, so the oldest one in flight is there to wait for.
		UE::Tasks::FTaskEvent Landed(UE_SOURCE_LOCATION);
		ENQUEUE_RENDER_COMMAND(PlayCheckReadbackRingWaitForSlot)(
			[Ring = AsShared(), Landed, DeadlineSeconds](FRHICommandListImmediate& RHICmdList) mutable
			{
				Ring->WaitForOldest_RenderThread(RHICmdList, DeadlineSeconds);
				Landed.Trigger();
			});
		if (!Landed.Wait(FTimespan::FromSeconds(FMath::Max(0.0, DeadlineSeconds - FPlatformTime::Seconds()))))
		{
			// The command holds the ring and the event and finishes on its own.
			break;
		}
	}
	OutWaitedSeconds = bWaited ? FPlatformTime::Seconds() - StartSeconds : 0.0;

	const bool bOverflow = !bReserved && !bStalled && TryReserveUpTo(Depth * 2);
	bReserved |= bOverflow;
	{
		FScopeLock ScopeLock(&Lock);
		if (bWaited)
		{
			++Stats.Waits;
			WaitSeconds.Add(OutWaitedSeconds);
			Stats.WaitSecondsMax = FMath::Max(Stats.WaitSecondsMax, OutWaitedSeconds);
		}
		Stats.Overflows += bOverflow ? 1 : 0;
		Stats.FullRefusals += bReserved ? 0 : 1;
		Stats.StalledRefusals += bStalled && !bReserved ? 1 : 0;
	}
	if (bWaited && !bWaitWarned)
	{
		bWaitWarned = true;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckReadbackRing %ls: all %d readbacks were in flight, so a frame waited %.1f ms for the oldest copy's fence -- the GPU is pacing the capture (said once per ring; every wait is counted)",
			*Name.ToString(), Depth, OutWaitedSeconds * 1000.0);
	}
	if (bOverflow && !bOverflowWarned)
	{
		bOverflowWarned = true;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckReadbackRing %ls: all %d readbacks stayed in flight for %.0f ms -- reading this frame through an extra staging texture rather than drop it (said once per ring)",
			*Name.ToString(), Depth, OutWaitedSeconds * 1000.0);
	}
	return bReserved ? EReserveResult::Reserved : bStalled ? EReserveResult::Stalled : EReserveResult::Full;
}

void FPlayCheckReadbackRing::CancelReservation()
{
	const int32 Previous = Reserved.fetch_sub(1);
	check(Previous > 0);
}

int32 FPlayCheckReadbackRing::TakeSlot_RenderThread(const FIntPoint& Size, const EPixelFormat Format)
{
	check(IsInRenderingThread());
	for (int32 FreeIndex = FreeSlots.Num() - 1; FreeIndex >= 0; --FreeIndex)
	{
		const FSlot& Slot = Slots[FreeSlots[FreeIndex]];
		if (Slot.Size == Size && Slot.Format == Format)
		{
			const int32 SlotIndex = FreeSlots[FreeIndex];
			FreeSlots.RemoveAtSwap(FreeIndex);
			return SlotIndex;
		}
	}
	// Reservations bound the copies, so the slots made never outnumber them.
	const int32 SlotIndex = FreeSlots.IsEmpty() ? Slots.AddDefaulted() : FreeSlots.Pop();
	FSlot& Slot = Slots[SlotIndex];
	Slot.Readback = MakeUnique<FRHIGPUTextureReadback>(Name);
	Slot.Size = Size;
	Slot.Format = Format;
	return SlotIndex;
}

void FPlayCheckReadbackRing::EnqueueCopyWithTransitions_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* const Source,
	const FIntRect& Rect, const ERHIAccess SourceAccessAfter, FPlayCheckReadbackTag Tag)
{
	check(IsInRenderingThread());
	if (Source == nullptr)
	{
		FailReservation_RenderThread(MoveTemp(Tag), TEXT("its source texture was gone when its copy came due"));
		return;
	}
	// EnqueueCopy transitions only its staging texture.
	RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::Unknown, ERHIAccess::CopySrc));
	EnqueueCopy_RenderThread(RHICmdList, Source, Rect, MoveTemp(Tag));
	RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::CopySrc, SourceAccessAfter));
}

void FPlayCheckReadbackRing::EnqueueCopy_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* const Source, const FIntRect& Rect,
	FPlayCheckReadbackTag Tag)
{
	check(IsInRenderingThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckReadbackRing_EnqueueCopy);
	if (Source == nullptr)
	{
		FailReservation_RenderThread(MoveTemp(Tag), TEXT("its source texture was gone when its copy came due"));
		return;
	}
	if (GUsingNullRHI)
	{
		// The null RHI writes no fence and maps nothing.
		FailReservation_RenderThread(MoveTemp(Tag), TEXT("the null RHI reads nothing back"));
		return;
	}
	FIntRect Clipped = Rect;
	Clipped.Clip(FIntRect(FIntPoint::ZeroValue, Source->GetSizeXY()));
	if (Clipped.Width() <= 0 || Clipped.Height() <= 0)
	{
		// EnqueueCopy reads an empty size as the whole texture.
		FailReservation_RenderThread(MoveTemp(Tag), FString::Printf(TEXT("its region %s is empty inside the %dx%d source"),
			*Rect.ToString(), Source->GetSizeXY().X, Source->GetSizeXY().Y));
		return;
	}
	const EPixelFormat Format = Source->GetFormat();
	const int32 SlotIndex = TakeSlot_RenderThread(Clipped.Size(), Format);
	Slots[SlotIndex].Readback->EnqueueCopy(RHICmdList, Source, FIntVector(Clipped.Min.X, Clipped.Min.Y, 0), 0,
		FIntVector(Clipped.Width(), Clipped.Height(), 1));

	FInFlight& Copy = InFlight.AddDefaulted_GetRef();
	Copy.SlotIndex = SlotIndex;
	Copy.Tag = MoveTemp(Tag);
	Copy.Size = Clipped.Size();
	Copy.Format = Format;
	Copy.Sequence = NextSequence++;
	Copy.CopyRenderFrame = GFrameCounterRenderThread;
	InFlightCount.store(InFlight.Num());
	{
		FScopeLock ScopeLock(&Lock);
		++Stats.Copies;
		Stats.MaxInFlight = FMath::Max(Stats.MaxInFlight, InFlight.Num());
	}
	PublishStagingBytes_RenderThread();
}

void FPlayCheckReadbackRing::FailReservation_RenderThread(FPlayCheckReadbackTag Tag, const FString& Error)
{
	FPlayCheckReadbackFrame Frame;
	Frame.Tag = MoveTemp(Tag);
	Frame.Error = Error;
	AddFinished(MoveTemp(Frame), /*bFailed=*/true);
	CancelReservation();
}

void FPlayCheckReadbackRing::Poll_RenderThread()
{
	check(IsInRenderingThread());
	// Copies finish on one queue in the order they were enqueued, so the ready ones are a prefix.
	while (!InFlight.IsEmpty() && Slots[InFlight[0].SlotIndex].Readback->IsReady())
	{
		CopyOutOldest_RenderThread(/*bReady=*/true);
	}
}

void FPlayCheckReadbackRing::CopyOutOldest_RenderThread(const bool bReady)
{
	check(!InFlight.IsEmpty());
	FInFlight Copy = MoveTemp(InFlight[0]);
	InFlight.RemoveAt(0);
	FSlot& Slot = Slots[Copy.SlotIndex];

	FPlayCheckReadbackFrame Frame;
	Frame.Tag = MoveTemp(Copy.Tag);
	Frame.Format = Copy.Format;
	Frame.Size = Copy.Size;
	Frame.Sequence = Copy.Sequence;
	Frame.CopyRenderFrame = Copy.CopyRenderFrame;
	Frame.ReadyRenderFrame = GFrameCounterRenderThread;
	if (!bReady)
	{
		Frame.Error = TEXT("its copy had not reached the CPU when the readback was stopped");
	}
	else
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckReadbackRing_CopyOut);
		// The fence has signalled, so the map neither flushes nor waits.
		int32 RowPitchInPixels = 0;
		const void* const Data = Slot.Readback->Lock(RowPitchInPixels);
		if (Data == nullptr || RowPitchInPixels < Copy.Size.X)
		{
			if (Data != nullptr)
			{
				Slot.Readback->Unlock();
			}
			Frame.Error = FString::Printf(TEXT("its staging copy could not be read (row pitch %d for %d pixels)"), RowPitchInPixels, Copy.Size.X);
		}
		else
		{
			const int64 BytesPerPixel = UE::PlayCheck::GetSurfaceBytesPerPixel(Copy.Format);
			const int64 RowBytes = static_cast<int64>(Copy.Size.X) * BytesPerPixel;
			const int64 PitchBytes = static_cast<int64>(RowPitchInPixels) * BytesPerPixel;
			check(RowBytes * Copy.Size.Y <= MAX_int32);
			Frame.SurfaceBytes.SetNumUninitialized(static_cast<int32>(RowBytes * Copy.Size.Y));
			const uint8* const SourceBytes = static_cast<const uint8*>(Data);
			for (int32 Row = 0; Row < Copy.Size.Y; ++Row)
			{
				FMemory::Memcpy(Frame.SurfaceBytes.GetData() + Row * RowBytes, SourceBytes + Row * PitchBytes, RowBytes);
			}
			Slot.Readback->Unlock();
		}
	}
	FreeSlots.Add(Copy.SlotIndex);
	const bool bFailed = !Frame.Error.IsEmpty();
	AddFinished(MoveTemp(Frame), bFailed);
	CancelReservation();
	// Only once its slot is back, so ReserveOrWait never sees nothing in flight with that slot still taken.
	InFlightCount.store(InFlight.Num());
}

void FPlayCheckReadbackRing::WaitForOldest_RenderThread(FRHICommandListImmediate& RHICmdList, const double DeadlineSeconds)
{
	check(IsInRenderingThread());
	Poll_RenderThread();
	if (InFlight.IsEmpty())
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckReadbackRing_WaitForOldestCopy);
	FRHIGPUTextureReadback& Oldest = *Slots[InFlight[0].SlotIndex].Readback;
	if (RHIGetInterfaceType() == ERHIInterfaceType::D3D11)
	{
		// D3D11 signals a fence only while submitting or waiting on it.
		Oldest.Wait(RHICmdList, FRHIGPUMask::All());
	}
	else
	{
		// Only that one fence is polled, never the GPU going idle, and never past the deadline; dispatched every millisecond so
		// the copy is submitted and an RHI that signals fences only on submission still sees it land.
		double NextDispatchSeconds = 0.0;
		while (!Oldest.IsReady() && FPlatformTime::Seconds() < DeadlineSeconds)
		{
			if (FPlatformTime::Seconds() >= NextDispatchSeconds)
			{
				RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
				NextDispatchSeconds = FPlatformTime::Seconds() + 0.001;
			}
			FPlatformProcess::SleepNoStats(0.0002f);
		}
	}
	Poll_RenderThread();
}

void FPlayCheckReadbackRing::Poll()
{
	check(IsInGameThread());
	if (InFlightCount.load() == 0)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(PlayCheckReadbackRingPoll)(
		[Ring = AsShared()](FRHICommandListImmediate& /*RHICmdList*/)
		{
			Ring->Poll_RenderThread();
		});
}

void FPlayCheckReadbackRing::AddFinished(FPlayCheckReadbackFrame&& Frame, const bool bFailed)
{
	FScopeLock ScopeLock(&Lock);
	Stats.Failures += bFailed ? 1 : 0;
	Finished.Add(MoveTemp(Frame));
}

void FPlayCheckReadbackRing::Harvest(TArray<FPlayCheckReadbackFrame>& OutFrames)
{
	FScopeLock ScopeLock(&Lock);
	OutFrames.Append(MoveTemp(Finished));
	Finished.Reset();
}

int32 FPlayCheckReadbackRing::GetOutstandingCount() const
{
	// A reservation is handed back only after its frame is in Finished, so reading Finished second never misses one.
	const int32 Reservations = Reserved.load();
	FScopeLock ScopeLock(&Lock);
	return Reservations + Finished.Num();
}

FPlayCheckReadbackRingStats FPlayCheckReadbackRing::GetStats() const
{
	FScopeLock ScopeLock(&Lock);
	FPlayCheckReadbackRingStats Result = Stats;
	if (!WaitSeconds.IsEmpty())
	{
		TArray<double> Sorted = WaitSeconds;
		Sorted.Sort();
		Result.WaitSecondsP95 = Sorted[FMath::Min(Sorted.Num() - 1, FMath::FloorToInt(0.95 * Sorted.Num()))];
	}
	return Result;
}

void FPlayCheckReadbackRing::PublishStagingBytes_RenderThread()
{
	int64 Bytes = 0;
	for (const FSlot& Slot : Slots)
	{
		Bytes += Slot.Readback.IsValid() ? static_cast<int64>(Slot.Readback->GetGPUSizeBytes()) : 0;
	}
	FScopeLock ScopeLock(&Lock);
	Stats.StagingBytes = Bytes;
	Stats.PeakStagingBytes = FMath::Max(Stats.PeakStagingBytes, Bytes);
}

void FPlayCheckReadbackRing::Stop(const EStopMode Mode, const double TimeoutSeconds)
{
	check(IsInGameThread());
	if (bStopped.exchange(true))
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckReadbackRing_Stop);
	if (!GIsRHIInitialized)
	{
		// Without an RHI there is no render thread, so its state is this thread's, and nothing can be read.
		while (!InFlight.IsEmpty())
		{
			CopyOutOldest_RenderThread(/*bReady=*/false);
		}
		Slots.Reset();
		FreeSlots.Reset();
		return;
	}
	UE::Tasks::FTaskEvent Settled(UE_SOURCE_LOCATION);
	const double DeadlineSeconds = FPlatformTime::Seconds() + FMath::Max(0.0, TimeoutSeconds);
	ENQUEUE_RENDER_COMMAND(PlayCheckReadbackRingStop)(
		[Ring = AsShared(), Mode, DeadlineSeconds, Settled](FRHICommandListImmediate& RHICmdList) mutable
		{
			// Copies that already landed are read whatever the mode, even when this runs past the deadline.
			Ring->Poll_RenderThread();
			if (Mode == EStopMode::WaitForInFlight)
			{
				while (!Ring->InFlight.IsEmpty() && FPlatformTime::Seconds() < DeadlineSeconds)
				{
					const int32 Before = Ring->InFlight.Num();
					Ring->WaitForOldest_RenderThread(RHICmdList, DeadlineSeconds);
					if (Ring->InFlight.Num() == Before)
					{
						break;
					}
				}
			}
			while (!Ring->InFlight.IsEmpty())
			{
				Ring->CopyOutOldest_RenderThread(/*bReady=*/false);
			}
			// Released behind every copy that used them.
			Ring->Slots.Reset();
			Ring->FreeSlots.Reset();
			Ring->PublishStagingBytes_RenderThread();
			Settled.Trigger();
		});
	if (!Settled.Wait(FTimespan::FromSeconds(FMath::Max(0.0, TimeoutSeconds) + 1.0)))
	{
		// The render thread is behind; the command fails what has not landed by then, so every copy still comes back.
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckReadbackRing %ls: the render thread did not reach the ring's stop within %.1f s -- flushing rendering so its last copies come back",
			*Name.ToString(), TimeoutSeconds + 1.0);
		FlushRenderingCommands();
	}
}
