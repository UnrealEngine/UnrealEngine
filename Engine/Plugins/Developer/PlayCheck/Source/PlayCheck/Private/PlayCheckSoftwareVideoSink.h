// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/Runnable.h"
#include "PixelFormat.h"
#include "PlayCheckRealtimeRecorder.h"

#include <atomic>

class FEvent;
class FPlayCheckMp4Encoder;
class FRunnableThread;

// One frame for FPlayCheckSoftwareVideoSink: a readback's rows packed tight in their own format, its time on the mp4's clock,
// and what it shows.
struct FPlayCheckSoftwareVideoFrame
{
	TArray<uint8> SurfaceBytes;
	EPixelFormat Format = PF_Unknown;
	FIntPoint Size = FIntPoint::ZeroValue;
	// 100 ns units from the mp4's first frame.
	int64 TimeHns = 0;
	int64 EngineFrame = -1;
	double PresentWallClockSeconds = -1.0;
};

// FPlayCheckSoftwareVideoSink: the Realtime recorder's encoder without a hardware one. Frames already on the CPU are encoded by
// FPlayCheckMp4Encoder on the sink's own thread, which owns the encoder's COM objects; at most MaxQueuedFrames wait, and Submit
// refuses more. Times are snapped to the mp4's clock and kept rising, so the frames listed are the times the mp4 holds. A
// keyframe is asked for a second after the last one asked for, so one lands about every second unless the encoder falls
// behind; the frames listed carry the keyframes the file holds.
//
// Game thread: Start, Submit, Finish, Abandon.
class FPlayCheckSoftwareVideoSink : public FRunnable
{
public:
	static constexpr int32 MaxQueuedFrames = 8;
	// Media Foundation's H.264 encoder refuses a side of 32 or less; an odd side is padded to even.
	static constexpr int32 MinFrameSide = 33;

	FPlayCheckSoftwareVideoSink();
	virtual ~FPlayCheckSoftwareVideoSink() override;

	FPlayCheckSoftwareVideoSink(const FPlayCheckSoftwareVideoSink&) = delete;
	FPlayCheckSoftwareVideoSink& operator=(const FPlayCheckSoftwareVideoSink&) = delete;

	// Starts the worker; the encoder opens on it at the first frame's size, with a GOP of at most KeyframeIntervalFrames.
	// False, with GetError set, when Media Foundation is not installed or the thread cannot start.
	bool Start(const FString& AbsoluteMp4Path, int32 Fps, int32 KeyframeIntervalFrames);

	// Queues Frame for the worker. False, the frame dropped, when MaxQueuedFrames are still waiting at DeadlineSeconds
	// (FPlatformTime; a past deadline never waits) or the encode has failed.
	bool Submit(FPlayCheckSoftwareVideoFrame&& Frame, double DeadlineSeconds = 0.0);

	struct FOutcome
	{
		bool bOk = false;
		FString Error;
		// What the mp4 changed that does not fail it.
		FString Note;
		// Frames given to Submit, and of those the frames the mp4 holds; the rest are dropped.
		int32 FramesSubmitted = 0;
		int32 FramesWritten = 0;
		int32 DroppedFrames = 0;
		// Frames moved one tick after the frame before them.
		int32 RetimedFrames = 0;
		FIntPoint EncodedSize = FIntPoint::ZeroValue;
		// Every frame written, in mp4 order.
		TArray<FPlayCheckMuxedFrame> MuxedFrames;
	};

	// Encodes what is queued, finalizes the mp4 and joins the worker. Once only. A container that could not be finalized or
	// published is kept as a partial file, which Error names.
	FOutcome Finish();

	// Drops what is queued, abandons the partial file and joins the worker.
	void Abandon();

	const FString& GetError() const { return StartError; }

	// TimeHns on the mp4's clock at Fps: the nearest tick, in 100 ns units.
	static int64 SnapToMp4Clock(int64 TimeHns, int32 Fps);
	// When frame FrameNumber of a recording at Fps starts on the mp4's clock, in 100 ns units: whole frames apart there,
	// whatever Fps is.
	static int64 GetFrameTimeOnMp4Clock(int64 FrameNumber, int32 Fps);

	//~ FRunnable
	virtual uint32 Run() override;
	virtual void Stop() override;

private:
	void WriteFrame_Worker(FPlayCheckSoftwareVideoFrame&& Frame);
	// Writes Held, lasting until the tick NextTicks (one frame at the record rate when that is not later).
	void WriteHeld_Worker(int64 NextTicks);
	void FinishOnWorker();

	static int64 HnsToMp4Ticks(int64 TimeHns, int32 Fps);
	static int64 Mp4TicksToHns(int64 Ticks, int32 Fps);

	FString Mp4Path;
	int32 Fps = 30;
	int32 KeyframeIntervalFrames = 30;
	FString StartError;

	FRunnableThread* Thread = nullptr;
	FEvent* WakeEvent = nullptr;

	// Guards Queue and the requests the game thread sets.
	FCriticalSection QueueLock;
	TArray<FPlayCheckSoftwareVideoFrame> Queue;
	// Frames the worker has taken from Queue and not yet written, Held included.
	int32 FramesTakenUnwritten = 0;
	bool bEndRequested = false;
	bool bAbandonRequested = false;
	std::atomic<bool> bFailed = false;
	// Game thread.
	int32 FramesSubmitted = 0;

	// The worker's until it has exited, then the game thread's.
	TUniquePtr<FPlayCheckMp4Encoder> Encoder;
	TOptional<FPlayCheckSoftwareVideoFrame> Held;
	int64 HeldTicks = 0;
	int64 LastTicks = -1;
	double LastKeyframeSeconds = 0.0;
	int32 FailedWrites = 0;
	FOutcome Outcome;
	bool bFinished = false;
};
