// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "PixelFormat.h"
#include "RHIAccess.h"
#include "RHIFwd.h"
#include "Templates/SharedPointer.h"

#include <atomic>

class FRHICommandListImmediate;
class FRHIGPUTextureReadback;

// What a caller files a readback under, handed back unchanged with its pixels; the ring never reads it.
struct FPlayCheckReadbackTag
{
	FString Key;
	int64 Cookie = -1;
	double Seconds = -1.0;
	// A time on the caller's own clock in 100 ns units; -1 when it has none.
	int64 TimeHns = -1;
};

// One readback the ring finished, or one that failed. Its identity is its Tag, never its position.
struct FPlayCheckReadbackFrame
{
	FPlayCheckReadbackTag Tag;
	// The region's rows packed tight in Format (UE::PlayCheck::GetSurfaceBytesPerPixel bytes a pixel); empty when it failed.
	TArray<uint8> SurfaceBytes;
	EPixelFormat Format = PF_Unknown;
	FIntPoint Size = FIntPoint::ZeroValue;
	// The order copies were enqueued in, from 1; 0 for a reservation failed before its copy.
	uint64 Sequence = 0;
	// GFrameCounterRenderThread when the copy was enqueued, and when its pixels were found on the CPU.
	uint64 CopyRenderFrame = 0;
	uint64 ReadyRenderFrame = 0;
	// Why it failed; empty when it did not.
	FString Error;

	bool HasPixels() const { return Error.IsEmpty(); }
};

struct FPlayCheckReadbackRingConfig
{
	// The name every staging texture and fence carries in Insights and memory reports.
	FName Name = TEXT("PlayCheckReadback");
	// Copies reserved or in flight at once; 0 takes capture.ReadbackRingDepth.
	int32 Depth = 0;
};

// Counts for the manifest and the log, as last published.
struct FPlayCheckReadbackRingStats
{
	int64 Copies = 0;
	int64 Failures = 0;
	// Reservations refused because every slot was taken: the caller dropped the frame.
	int64 FullRefusals = 0;
	// Of those, refused at once because no slot held a copy in flight, so none could free.
	int64 StalledRefusals = 0;
	// Reservations the game thread waited for because every slot was in flight, and how long each wait took.
	int64 Waits = 0;
	double WaitSecondsMax = 0.0;
	double WaitSecondsP95 = 0.0;
	// Reservations given past Depth after a wait timed out.
	int64 Overflows = 0;
	int32 MaxInFlight = 0;
	int64 StagingBytes = 0;
	int64 PeakStagingBytes = 0;
};

// FPlayCheckReadbackRing: reusable GPU->CPU staging textures that read frames back without flushing, and without waiting on
// the frame path unless every slot is taken. A copy is enqueued on the render thread behind whatever drew its source; once its fence has signalled its rows are
// copied out packed tight and its slot freed, so a slow harvester holds CPU memory only.
//
// A slot is reserved before it is filled, so no frame is promised into a full ring. TryReserve never blocks; ReserveOrWait
// (game thread) waits on the oldest copy's own fence, never for the GPU to go idle, and never with no copy in flight. A
// reservation is filled by EnqueueCopy_RenderThread or handed back by CancelReservation or FailReservation_RenderThread.
// Render commands hold the ring, so its owner can let go without flushing.
//
// Threads: TryReserve, CancelReservation, Harvest, IsFull, GetOutstandingCount and GetStats from any thread; ReserveOrWait,
// Poll and Stop from the game thread; the _RenderThread methods on the render thread.
class FPlayCheckReadbackRing : public TSharedFromThis<FPlayCheckReadbackRing, ESPMode::ThreadSafe>
{
public:
	static TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Create(const FPlayCheckReadbackRingConfig& Config);
	// Out-of-line because FRHIGPUTextureReadback is incomplete here.
	~FPlayCheckReadbackRing();

	FPlayCheckReadbackRing(const FPlayCheckReadbackRing&) = delete;
	FPlayCheckReadbackRing& operator=(const FPlayCheckReadbackRing&) = delete;

	enum class EReserveResult : uint8
	{
		Reserved,
		// Every slot was taken (TryReserve), or the wait ran out at the overflow cap (ReserveOrWait).
		Full,
		// ReserveOrWait: every slot was taken and none held a copy in flight, so no wait could free one.
		Stalled,
		// Stop has run.
		Stopped,
	};

	EReserveResult TryReserve();

	// TryReserve, but when every slot is taken waits for the oldest copy in flight to land, at most TimeoutSeconds in all;
	// past that one reservation is given beyond Depth, up to twice Depth, and past that it returns Full. Stalled, at once,
	// when no slot holds a copy in flight. OutWaitedSeconds is 0 when nothing was waited for.
	EReserveResult ReserveOrWait(double TimeoutSeconds, double& OutWaitedSeconds);

	void CancelReservation();

	// Fills one reservation: copies Rect of Source, which the caller has put in CopySrc. An empty or clipped-away Rect fails
	// the frame.
	void EnqueueCopy_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* Source, const FIntRect& Rect, FPlayCheckReadbackTag Tag);

	// EnqueueCopy_RenderThread with Source moved to CopySrc first and to SourceAccessAfter after.
	void EnqueueCopyWithTransitions_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* Source, const FIntRect& Rect,
		ERHIAccess SourceAccessAfter, FPlayCheckReadbackTag Tag);

	// Fills one reservation with a failure.
	void FailReservation_RenderThread(FPlayCheckReadbackTag Tag, const FString& Error);

	// Copies out every copy the GPU has finished, oldest first. Never waits.
	void Poll_RenderThread();

	// Enqueues Poll_RenderThread when anything is in flight.
	void Poll();

	// Moves out every frame finished or failed since the last call, in the order their copies were enqueued.
	void Harvest(TArray<FPlayCheckReadbackFrame>& OutFrames);

	// Reservations not yet filled, copies in flight and frames not yet harvested.
	int32 GetOutstandingCount() const;

	// Whether every slot is reserved or in flight.
	bool IsFull() const { return Reserved.load() >= Depth; }

	FPlayCheckReadbackRingStats GetStats() const;
	int32 GetDepth() const { return Depth; }
	FName GetName() const { return Name; }

	enum class EStopMode : uint8
	{
		// Copies still in flight fail at once.
		FailInFlight,
		// Each copy still in flight is waited for on its own fence, at most TimeoutSeconds in all (on D3D11 until it lands);
		// what is left fails.
		WaitForInFlight,
	};

	// Refuses every later reservation and settles every copy already enqueued; the game thread waits for that one render
	// command, and flushes rendering when it has not run in time, so every copy comes back read or failed. Unfilled
	// reservations stay with their owner. Safe to call more than once.
	void Stop(EStopMode Mode, double TimeoutSeconds = 2.0);

	bool IsStopped() const { return bStopped.load(); }

	static constexpr int32 MaxDepth = 64;

private:
	explicit FPlayCheckReadbackRing(const FPlayCheckReadbackRingConfig& Config);

	struct FSlot
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
	};

	struct FInFlight
	{
		int32 SlotIndex = INDEX_NONE;
		FPlayCheckReadbackTag Tag;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
		uint64 Sequence = 0;
		uint64 CopyRenderFrame = 0;
	};

	bool TryReserveUpTo(int32 Limit);
	void CopyOutOldest_RenderThread(bool bReady);
	// Waits for the oldest copy's fence: polled until it lands or DeadlineSeconds passes, or on D3D11 waited on.
	void WaitForOldest_RenderThread(FRHICommandListImmediate& RHICmdList, double DeadlineSeconds);
	// A free slot for Size and Format; FRHIGPUTextureReadback keeps its staging texture whatever the next copy is, so a slot
	// that held another size or format is made again.
	int32 TakeSlot_RenderThread(const FIntPoint& Size, EPixelFormat Format);
	void AddFinished(FPlayCheckReadbackFrame&& Frame, bool bFailed);
	void PublishStagingBytes_RenderThread();

	const FName Name;
	const int32 Depth;

	// Reservations given and not yet handed back: at most Depth, or twice Depth with overflows.
	std::atomic<int32> Reserved = 0;
	std::atomic<bool> bStopped = false;
	// Game thread only.
	bool bWaitWarned = false;
	bool bOverflowWarned = false;

	// Render thread only.
	TArray<FSlot> Slots;
	TArray<int32> FreeSlots;
	TArray<FInFlight> InFlight;
	uint64 NextSequence = 1;
	std::atomic<int32> InFlightCount = 0;

	// Guards Finished, Stats and WaitSeconds.
	mutable FCriticalSection Lock;
	TArray<FPlayCheckReadbackFrame> Finished;
	FPlayCheckReadbackRingStats Stats;
	TArray<double> WaitSeconds;
};

namespace UE::PlayCheck
{
	// capture.ReadbackRingDepth, clamped to [2, 16].
	int32 GetReadbackRingDepth();
}
