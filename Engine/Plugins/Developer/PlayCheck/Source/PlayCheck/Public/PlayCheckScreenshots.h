// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API PLAYCHECK_API

class FPlayCheckReadbackRing;
class FPlayCheckWindowFrameReader;
class FViewport;
class UGameViewportClient;
class UTextureRenderTarget2D;
class UWorld;

enum class EPlayCheckScreenshotSource : uint8
{
	// A player's viewport render target as its next draw leaves it: the 3D view and the HUD canvas, without Slate or UMG.
	Viewport,
	// A player's viewport as its window next presents it, UI included. A window that presents nothing gives none.
	Window,
	// A UTextureRenderTarget2D as it stands once the engine frame's draws are enqueued; a multisampled one as resolved.
	// Linear colour, 8-bit or float, is sRGB-encoded for the PNG and colour its target already encodes for display is
	// written as stored, so one image comes out the same whatever format holds it.
	RenderTarget,
};

struct FPlayCheckScreenshotRequest
{
	EPlayCheckScreenshotSource Source = EPlayCheckScreenshotSource::Viewport;
	// Viewport and Window: the player's viewport client.
	TWeakObjectPtr<UGameViewportClient> ViewportClient;
	// RenderTarget: the texture, and the world whose clocks stamp the result (null leaves their sentinels).
	TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
	TWeakObjectPtr<UWorld> ClockWorld;
	// The PNG to write; its directory is made.
	FString PngPath;
	// How long the request waits for a draw it can be read from.
	double TimeoutSeconds = 5.0;
};

// One screenshot, or why there is none. The clocks are those of the draw the pixels came from, in the fields and sentinels
// a capture's frame_timings[] rows and mp4_frames.jsonl lines use, so EngineFrame joins a screenshot to a capture's frame.
// With an Error there are no pixels, so Size and every clock keep their sentinels.
struct FPlayCheckScreenshot
{
	// Empty when PngPath was written.
	FString Error;
	FString PngPath;
	// The source's own size; nothing is scaled.
	FIntPoint Size = FIntPoint::ZeroValue;
	EPlayCheckScreenshotSource Source = EPlayCheckScreenshotSource::Viewport;
	// engine_frame: GFrameCounter of the draw.
	int64 EngineFrame = -1;
	// wall_clock_time: FPlatformTime::Seconds() on the game thread at that draw.
	double WallClockSeconds = -1.0;
	// world_elapsed_time, world_tick_counter and world_time_seconds of the drawn world.
	double WorldElapsedTime = -1.0;
	int32 WorldTickCounter = -1;
	double WorldTimeSeconds = -1.0;

	bool IsOk() const { return Error.IsEmpty(); }
};

// Screenshots on request that cost the frame nothing: a request is copied on the render thread behind its source's next
// draw into the service's own FPlayCheckReadbackRing, read back once the GPU has finished it, and converted and
// PNG-compressed on a worker. Nothing flushes rendering commands or waits for the GPU; with every slot taken the request
// stands over to a later draw. The ring is the service's own, so a running capture's readbacks never wait behind a screenshot.
// A Window request takes its slot as its window presents, so windows that present nothing hold none.
//
// Game thread only. A future completes inside Tick or Shutdown, never inside a draw, so its continuation may request again.
class FPlayCheckScreenshots
{
public:
	// InRing replaces the service's own ring, for a test that fills it.
	explicit FPlayCheckScreenshots(TSharedPtr<FPlayCheckReadbackRing, ESPMode::ThreadSafe> InRing = nullptr);
	~FPlayCheckScreenshots();

	FPlayCheckScreenshots(const FPlayCheckScreenshots&) = delete;
	FPlayCheckScreenshots& operator=(const FPlayCheckScreenshots&) = delete;

	// Never blocks. A request that names no live source or one that cannot be read completes at once with the reason and
	// takes no readback slot.
	UE_API TFuture<FPlayCheckScreenshot> Request(const FPlayCheckScreenshotRequest& Request);

	// Completes every request still waiting, a PNG being written once it is, and refuses every later one. The service stays
	// valid, so a continuation that requests again is refused rather than reaching a service already gone.
	void Shutdown();

	// Copies render targets, collects what was read back, and completes the requests that finished or timed out. Once an
	// engine frame, after its viewports drew.
	void Tick();

	// Bound to UGameViewportClient::OnViewportRendered; a test calls it for a viewport nothing draws.
	void HandleViewportRendered(FViewport* RenderedViewport);

#if WITH_DEV_AUTOMATION_TESTS
	int32 GetPendingCount() const { return Pending.Num(); }
	void SetMaxReadbackSeconds(const double Seconds) { MaxReadbackSeconds = Seconds; }
#endif

	// Requests holding pixels at once: in the ring or being encoded. Past it a copy stands over to a later draw, so many
	// large requests wait as requests, not as surfaces. One frame's presents may pass it by the ring's depth.
	static constexpr int32 MaxReading = 8;
	static constexpr int32 MaxReadbackTicks = 30;
	// How long the service's own ring keeps its staging textures with nothing asked.
	static constexpr double IdleRingSeconds = 10.0;

private:
	struct FPending;

	void EnsureRing();
	// False, leaving the cause, when MaxReading requests hold pixels.
	bool HasRoomToRead(FPending& Waiting) const;
	// False, leaving the cause, when there is no room to read or every slot is taken.
	bool ReserveSlot(FPending& Waiting);
	void StampClocks(FPending& Waiting, UWorld* World) const;
	void CopyRenderTargets();
	void CollectWindowFailures();
	void CollectReadbacks();
	void CollectEncodes();
	void ExpireWaiting(double NowSeconds);
	void ExpireReadbacks(double NowSeconds);
	bool EnsureWindowReader();
	FPending* FindPending(const FString& Key);
	// Takes Pending[Index] out, to be completed with Error once Tick has finished with the list.
	void Finish(int32 Index, FString Error);
	void CompleteFinished();

	TArray<TUniquePtr<FPending>> Pending;
	TArray<TUniquePtr<FPending>> Finished;
	uint64 NextId = 1;
	bool bShuttingDown = false;

	// Readbacks the service's own ring keeps in flight; a request that finds them taken is copied at a later draw.
	static constexpr int32 RingDepth = 4;
	TSharedPtr<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring;
	const bool bOwnsRing;
	double LastBusySeconds = 0.0;
	// A copy the GPU has not handed back after this long and MaxReadbackTicks ticks fails its request.
	double MaxReadbackSeconds = 10.0;
	// Started by the first Window request and kept: stopping it flushes rendering commands.
	TUniquePtr<FPlayCheckWindowFrameReader> WindowReader;
	FDelegateHandle ViewportRenderedHandle;
};

#undef UE_API
