// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "PixelFormat.h"
#include "RHIFwd.h"
#include "HAL/CriticalSection.h"
#include "Tasks/Task.h"
#include <atomic>

class FPlayCheckDeckTexture;
class FPlayCheckMp4Muxer;
class FPlayCheckVideoEncoder;
struct FPlayCheckVideoPacket;
class FTextureRenderTargetResource;
class FViewport;
class UGameViewportClient;
class SWindow;
class SViewport;
class ISlateViewportProvider;
class FRHIGPUTextureReadback;
struct FPlayCheckShownDeck;

// Tunables for a realtime capture recording. Defaults give a ~30fps mp4 plus a sparser PNG
// sample stream (every 6th frame fed to the encoder) feeding the existing contact-sheet composer.
struct FPlayCheckRealtimeRecordOptions
{
	int32 RecordFps = 30;               // mp4 cadence; encoder feed is wall-clock throttled to this
	int32 BitrateKbps = 12000;          // NVENC target bitrate
	int32 SampleEveryEncodedFrames = 6; // 1 PNG sampled per N frames fed (passed the throttle), encoded or not
	int32 WarmupFrames = 0;             // discard the first N presented frames so TSR/Lumen converge first
	// Discard presents of engine frames before this one (a present of frame N carries GFrameCounterRenderThread N), drawn
	// before the live input display a capture just showed; 0 keeps every present.
	uint64 FirstFrameCounter = 0;
	// Film the viewport's render target each time the viewport renders, rather than its region of the window's backbuffer
	// at each present: the 3D view and HUD canvas at the render size, with the live input display composited in.
	bool bFilmRenderTarget = false;
};

// One frame written into the mp4, in mp4 order, so its index is its sample's index: the sample's time (from 0) and duration as
// muxed (100 ns units), whether it is a keyframe, and the engine frame and present wall clock of the frame it shows (-1
// when not known).
struct FPlayCheckMuxedFrame
{
	int64 TimeHns = 0;
	int64 DurationHns = 0;
	bool bKeyframe = false;
	int64 EngineFrame = -1;
	double PresentWallClockSeconds = -1.0;
};

// FPlayCheckRealtimeRecorder: captures the game viewport's region of its window's backbuffer in real
// time off the Slate OnBackBufferReadyToPresent hook (the GameplayMediaEncoder pattern). The region is
// the viewport widget's own rect in its window: the whole client area of a standalone game window, the
// window below its Slate title bar for New Editor Window PIE, and the viewport's panel when PIE plays
// in a level editor viewport, whose window is the editor's. Each presented frame is:
//   (a) fed to an NVENC H.264 encoder (wall-clock throttled to RecordFps) and muxed straight to
//       a real .mp4 via FPlayCheckMp4Muxer -- the "proper real-time video"; and
//   (b) every Nth fed frame -- encoded or not, so stills keep coming without NVENC -- asynchronously
//       read back to CPU and written as a PNG, reusing
//       the existing FPlayCheckBurstManager contact-sheet/manifest pipeline.
//
// Unlike the legacy FScreenshotRequest path, nothing here flushes the rendering thread or runs
// under slomo, so animation timing is preserved.
//
// With bFilmRenderTarget the frames come from the viewport's own render instead: each time it renders
// (UGameViewportClient::OnViewportRendered), one render command reads its render target on the render thread -- the
// viewport's own texture, or in -game, where it draws straight to its window, the backbuffer before Slate draws UMG over it
// -- and draws it into one composite texture with the live input display's Deck blended over it (UpdateDeck). The encoder
// and the stills both read that composite, so a minimized or hidden window still records and a resized panel changes
// nothing.
//
// Threading: all encoder + RHI readback work happens on the render thread inside the hook;
// completed CPU frames and encoded packets are handed to the game thread via locked queues. The game
// thread names each sampled frame and hands its PNG compression and write to a worker task; the mp4
// muxer runs on the game thread. Start()/Pump()/Stop() are game-thread only.
class FPlayCheckRealtimeRecorder
{
public:
	// Out-of-line because FPlayCheckMp4Muxer is incomplete here.
	FPlayCheckRealtimeRecorder();
	~FPlayCheckRealtimeRecorder();

	FPlayCheckRealtimeRecorder(const FPlayCheckRealtimeRecorder&) = delete;
	FPlayCheckRealtimeRecorder& operator=(const FPlayCheckRealtimeRecorder&) = delete;

	// Resolve GameViewport's window -- the filmed world's own viewport, never GEngine->GameViewport,
	// which under multi-client PIE is whichever client the editor last swapped in -- create the
	// (still-unopened) encoder, install the present hook. Returns false if there is no game viewport
	// window to capture. With bFilmRenderTarget only the viewport is needed, and the viewport-render
	// binding replaces the present hook; false when GameViewport has no viewport to record.
	bool Start(const UGameViewportClient* const GameViewport, const FString& OutputDirectory, const FString& Tag,
		const FString& RunTimestamp, const FPlayCheckRealtimeRecordOptions& InOptions);

	// Game thread: drain completed CPU frames -> PNG files, and encoded packets -> mp4 muxer.
	void Pump();

	// Game thread, while recording: the live input display's Deck as it is shown now, or unset when it is not. With
	// bFilmRenderTarget the Deck is drawn offscreen when it changed and blended into every later frame at its anchored rect;
	// unset removes it. Does nothing on the present hook, whose backbuffer already holds the overlay.
	void UpdateDeck(const TOptional<FPlayCheckShownDeck>& Shown);

	// Game thread: detach the hook, wait for the GPU and the PNG writes, drain the tail, finalize the mp4.
	// Only after a Start that returned true, and only once.
	void Stop();

	bool IsRecording() const { return bRecording; }
	// Frames fed to the encoder so far (every SampleEveryEncodedFrames-th one is a still), as the render thread last
	// published it. Any thread.
	int32 GetFedFrameCount() const { return PublishedFedFrameCount.load(std::memory_order_relaxed); }
	const TArray<FString>& GetDeliveredFrameFilenames() const { return DeliveredFrameFilenames; }
	const FString& GetMp4Status() const { return Mp4Status; }
	// Why the mp4 failed; empty unless GetMp4Status() is "failed".
	const FString& GetMp4Error() const { return Mp4Error; }
	// What an "ok" mp4 lacks or retimed, and what became of an earlier run's partial file.
	const FString& GetMp4Note() const { return Mp4Note; }
	FString GetMp4Path() const;

	// FPlatformTime::Seconds() when the backbuffer each delivered still was grabbed from was presented, by filename:
	// the moment its pixels were on screen, unlike its name, which is minted later on the game thread.
	const TMap<FString, double>& GetFrameWallClocks() const { return FrameWallClockByFilename; }
	// The engine frame each delivered still's pixels show, by filename: GFrameCounterRenderThread on the present that
	// was grabbed, which is the GFrameCounter of the game frame whose world state that present drew. It is what lets
	// the burst manager attach that frame's own clocks and camera to the still, however late the name was minted, and
	// place a staged shot's end on the first still drawn without it.
	const TMap<FString, uint64>& GetFrameEngineFrames() const { return FrameEngineFrameByFilename; }
	// FPlatformTime::Seconds() of the mp4's first sample, placing the mp4 on the wall clock beside another client's. When
	// no frame reached the mp4, when the first frame was fed to the encoder; -1 when none was. Read after Stop.
	double GetFirstEncodedFrameWallClock() const { return Mp4FirstSampleWallClock >= 0.0 ? Mp4FirstSampleWallClock : FirstEncodedFrameWallClock; }
	// The engine frame the last frame written into the mp4 was rendered from (GFrameCounterRenderThread), -1 when none
	// was: the mp4 holds nothing drawn after it. Read after Stop.
	int64 GetLastMp4EngineFrame() const { return LastMp4EngineFrame; }
	// Every frame written into the mp4, in order. Read after Stop.
	const TArray<FPlayCheckMuxedFrame>& GetMuxedFrames() const { return MuxedFrames; }
	// Whether NVENC was asked to open and refused -- a busy or exhausted encoder. Read after Stop.
	bool DidEncoderFailToOpen() const { return bEncoderOpenFailed; }

	// Whether the frame at NowSeconds needs a forced keyframe: the first, or about KeyframeIntervalSeconds after the last.
	static bool IsKeyframeDue(int32 FramesEncodedBefore, double NowSeconds, double PreviousKeyframeSeconds, double FrameInterval);
	static constexpr double KeyframeIntervalSeconds = 1.0;

#if WITH_DEV_AUTOMATION_TESTS
	// A packet as FPlayCheckVideoEncoder returns it: Annex-B H.264, TimestampHns after StartSeconds.
	struct FTestPacket
	{
		TArray<uint8> Data;
		int64 TimestampHns = 0;
		bool bKeyframe = false;
		int64 EngineFrame = -1;
	};
	// Tests only, on a recorder never started: mux Packets (time 0 at InStartSeconds) and finish the mp4 as Stop does.
	void MuxPacketsForTest(const FString& Mp4Path, int32 Width, int32 Height, double InStartSeconds, const TArray<FTestPacket>& Packets);
#endif
	// The size of the stills delivered (with bFilmRenderTarget always the composite's, which the mp4 is too; on the present
	// path the first one's, and a still of another size, after a resize, is warned of); 0,0 when none was. Read after Stop.
	FIntPoint GetFrameSize() const { return DeliveredFrameSize; }
	// The size the mp4 was encoded at (the capture size floored even); 0,0 when NVENC never opened. Read after Stop.
	FIntPoint GetEncodeSize() const { return FIntPoint(EncodeWidth, EncodeHeight); }
	// Frames sent to the encoder that the mp4 lacks: refused, dropped with the encoder's frames in flight full, or never
	// returned as a packet. Read after Stop.
	int32 GetEncoderDroppedFrameCount() const { return EncoderDroppedFrameCount; }
	// Frames the encoder encoded though their copy into its texture was not seen complete within its wait; each may show
	// part of an earlier frame. Read after Stop.
	int32 GetEncoderFenceTimeoutCount() const { return EncoderFenceTimeoutCount; }

private:
	// Render thread: the present-hook entry point.
	void OnBackBufferReady(SWindow& SlateWindow, ISlateViewportProvider& ViewportProvider);

	// Render thread helpers (called from inside OnBackBufferReady).
	void HarvestReadyReadbacks_RenderThread();
	void EncodeAndDrain_RenderThread(class FRHITexture* BackBuffer, double NowSeconds);
	void QueueEncodedPackets_RenderThread(const TArray<FPlayCheckVideoPacket>& Packets);
	// Copy/convert the region of the backbuffer at CaptureMin into EncodeTexture (B8G8R8A8_UNORM).
	// Same-format -> fast RHI copy; format mismatch (e.g. 10-bit HDR backbuffer) -> shader draw.
	void CopyToEncodeTexture_RenderThread(class FRHITexture* Source, const FIntPoint& CaptureMin);
	// The published viewport rect clipped to a backbuffer of Extent. False until the viewport is first
	// painted; the whole backbuffer once its widget is gone without a usable rect.
	bool ResolveCaptureRect_RenderThread(const FIntPoint& Extent, FIntRect& OutCaptureRect);
	// Opens NVENC at Size (even) and logs the source it films; sets bEncoderOpen or bEncoderOpenFailed. Render thread.
	bool OpenEncoder_RenderThread(const FIntPoint& Size, const FString& SourceDescription);

	// bFilmRenderTarget. Game thread, from UGameViewportClient::OnViewportRendered: enqueues the capture of TargetViewport's
	// render.
	void OnViewportRendered(FViewport* RenderedViewport);
	// Render thread: reads Viewport's render target (the frame's own texture, or -game's backbuffer) and films it.
	void CaptureViewport_RenderThread(FViewport& Viewport, const FIntPoint& RegionSize);
	// The present path's pacing, warm-up and sampling around the composite: Region, the viewport's render size floored
	// even, is drawn 1:1 into the composite, or scaled onto it once it differs from the size the composite was made at.
	void EncodeRenderTarget_RenderThread(FRHITexture* Source, const FIntPoint& RegionSize, double NowSeconds);
	// Draws Source's Region into CompositeTexture and blends the Deck over it. Source is left in SRVMask, the state
	// EndRenderFrame gives a separate target and in which -game's backbuffer is handed on to Slate; never in Present.
	void DrawComposite_RenderThread(FRHITexture* Source, const FIntPoint& Region);
	// The frame size the Deck is laid out against: the composite's once it exists, else the viewport's last render size.
	FIntPoint GetDeckFrameSize() const;

	// Game thread: publish the viewport widget's rect in its window's pixels, from its last paint.
	void PublishViewportRect();

	// Game thread, from Slate: stop matching TargetWindow once it is destroyed.
	void OnWindowBeingDestroyed(const SWindow& Window);

	// Game thread helpers.
	void WritePendingPngs();
	void WritePendingPackets();
	struct FEncodedPacket;
	void WritePacket(const FEncodedPacket& Packet);
	// Stop's mp4 half, once every packet is in: finalize the mp4 and record what the file holds.
	void FinishMp4(bool bEncoderWasOpen);
	// Moves finished PNG writes, in the order their frames were named, into DeliveredFrameFilenames;
	// bWait waits for every one still running.
	void HarvestPngWrites(bool bWait);

	// What a frame sent to the encoder shows, kept until its packet comes back.
	struct FSentFrame
	{
		int64 EngineFrame = -1;
		double PresentWallClockSeconds = -1.0;
	};

	struct FEncodedPacket
	{
		TArray<uint8> Data;
		int64 TimestampHns = 0;
		// The engine frame its frame was rendered from, -1 when it is not known.
		int64 EngineFrame = -1;
		// FPlatformTime::Seconds() in the present hook that grabbed its frame, -1 when it is not known; a still grabbed
		// from the same present records the same value.
		double PresentWallClockSeconds = -1.0;
		int32 Width = 0;
		int32 Height = 0;
		bool bKeyframe = false;
	};

	struct FCpuFrame
	{
		// The readback's rows as the GPU wrote them, packed tight, in Format. Converted to 8-bit BGRA on
		// the PNG worker: a per-pixel conversion of a 10-bit backbuffer cost the render thread about 15 ms
		// a still at 1080p, where this copy costs about one.
		TArray<uint8> SurfaceBytes;
		EPixelFormat Format = PF_Unknown;
		int32 Width = 0;
		int32 Height = 0;
		// The render-thread frame counter the backbuffer these pixels came from was presented on,
		// carried from FPendingReadback so the game thread can say how far behind the pixels the
		// filename it is about to mint is. This is the realtime path's half of the
		// request-to-pixels join (cvar capture.JoinDiagnostics), the measured reason no clock or
		// camera is READ at minting, and the key the burst manager joins this still to the readings
		// it took on the game thread for that engine frame.
		uint64 GrabFrameCounterRenderThread = 0;
		// FPlatformTime::Seconds() in the present hook that grabbed the pixels.
		double GrabWallClockSeconds = -1.0;
		// Every alpha is written 255 before the PNG is made: a render target's alpha is not opacity.
		bool bOpaque = false;
	};

	// A sampled frame named on the game thread whose PNG is compressed and written by Task.
	struct FPngWrite
	{
		FString Filename;
		UE::Tasks::TTask<bool> Task;
		// The surface the task holds until it finishes, counted against MaxPendingPngBytes.
		int64 Bytes = 0;
		FIntPoint Size = FIntPoint::ZeroValue;
	};

	struct FPendingReadback
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		int32 Width = 0;
		int32 Height = 0;
		EPixelFormat Format = PF_Unknown;
		uint64 GrabFrameCounterRenderThread = 0;
		double GrabWallClockSeconds = -1.0;
		bool bOpaque = false;
	};

	// Config / identity (set in Start, read-only thereafter).
	FString OutputDir;
	FString ActiveTag;
	FString ActiveRunTimestamp;
	FString Mp4AbsolutePath;
	FPlayCheckRealtimeRecordOptions Options;
	// Compared by address on the render thread, never dereferenced there. Cleared on the game thread when
	// Slate destroys the window, so a new window that reuses the address is never filmed in its place.
	std::atomic<SWindow*> TargetWindow = nullptr;
	FDelegateHandle WindowBeingDestroyedHandle;
	// Game-thread only: the widget whose paint geometry PublishViewportRect reads.
	TWeakPtr<SViewport> TargetViewportWidget;

	// Render-thread-owned: set and cleared inside render commands (Start, Stop).
	FDelegateHandle BackBufferDelegateHandle;
	// Written on the game thread, read by the render-thread hook.
	std::atomic<bool> bRecording = false;

	// The encoder is created on the game thread (Start) but opened lazily on the render
	// thread at the FIRST present, at the capture rect resolved against the true backbuffer Extent
	// (which differs from the viewport's reported size). Frames whose capture rect later differs in
	// size from the opened one skip encoding (PNG sampling still happens), so a resize never crashes NVENC.
	// Any skipped frame makes the mp4 "failed", with Mp4Error counting the footage it lost.
	// AVCodecs' hardware H.264 encoder.
	TUniquePtr<FPlayCheckVideoEncoder> Encoder;
	bool bEncoderOpenAttempted = false;
	bool bEncoderOpen = false;
	// The render thread writes these; the game thread reads them only after Stop, whose FlushRenderingCommands
	// orders those reads after every write.
	bool bEncoderOpenFailed = false;
	double FirstEncodedFrameWallClock = -1.0;
	// Frames the encoder refused or never returned a packet for, and of those the ones still waiting when Stop drained the
	// encoder, which fall after the last frame the mp4 holds.
	int32 EncoderDroppedFrameCount = 0;
	int32 EncoderTailDroppedFrameCount = 0;
	// Taken from the encoder once Stop has flushed it.
	int32 EncoderFenceTimeoutCount = 0;
	int32 OpenedExtentX = 0;   // capture rect size NVENC was opened against (for the match gate)
	int32 OpenedExtentY = 0;
	int32 EncodeWidth = 0;     // even-floored encode/mp4 dims (H.264 4:2:0 needs even extents)
	int32 EncodeHeight = 0;
	// NVENC requires a DXGI_FORMAT_B8G8R8A8_UNORM input; the PIE backbuffer is sRGB-typed, so we
	// copy it into this non-sRGB PF_B8G8R8A8 intermediate each frame before encoding.
	FTextureRHIRef EncodeTexture;

	// Render-thread-only pacing state.
	double StartSeconds = 0.0;
	bool bStartSecondsSet = false;
	double LastEncodeSeconds = 0.0;
	int32 FedFrameCount = 0;
	// FedFrameCount for the game thread.
	std::atomic<int32> PublishedFedFrameCount = 0;
	// The engine frame and present wall clock of each frame the encoder took, by the millisecond timestamp it was sent with,
	// until its packet comes back: the encoder hands that timestamp back on the packet, and not the frame.
	TMap<uint32, FSentFrame> EngineFrameByEncodeTimestampMs;
	int32 EncodedFrameCount = 0;
	// When the encoder last took a forced keyframe (IsKeyframeDue).
	double LastForcedKeyframeSeconds = 0.0;
	// Frames not encoded because the capture rect no longer matched the size NVENC opened at.
	int32 SizeSkippedFrameCount = 0;
	// Presents discarded as drawn before Options.FirstFrameCounter.
	int32 BeforeFirstFrameSkippedCount = 0;
	bool bEncodeSkippedSinceLastFrame = false;
	// Presented frames still to discard before the clip starts (opts.warmup_frames). Counts down on
	// the render thread; the first kept frame becomes the PTS baseline so playback starts at t=0.
	int32 WarmupRemaining = 0;
	TArray<FPendingReadback> PendingReadbacks;
	bool bUnconvertedFormatLogged = false;

	// Cross-thread queues (render produces, game consumes).
	FCriticalSection QueueCS;
	TArray<FEncodedPacket> EncodedPacketQueue;
	TArray<FCpuFrame> CpuFrameQueue;
	// Under QueueCS: the game thread publishes it, the render thread reads it. Empty until the viewport
	// has been painted.
	FIntRect ViewportRectInWindow;
	bool bViewportWidgetGone = false;
	// Render-thread only: the last rect captured from, so a change is logged once.
	FIntRect LastCaptureRect;

	// bFilmRenderTarget. Game thread: the viewport filmed, compared by address and never dereferenced outside
	// OnViewportRendered, and its client, which must still own it; the binding; the viewport's last render size, floored
	// even.
	FViewport* TargetViewport = nullptr;
	TWeakObjectPtr<const UGameViewportClient> TargetViewportClient;
	FDelegateHandle ViewportRenderedHandle;
	FIntPoint NotedRegionSize = FIntPoint::ZeroValue;
	// Render thread only: what every kept frame is drawn into, encoded from and sampled from (PF_B8G8R8A8, the frame size),
	// created at the first kept frame; the region size last scaled onto it, so a change is warned of once.
	FTextureRHIRef CompositeTexture;
	FIntPoint LastScaledRegion = FIntPoint::ZeroValue;
	// The composite's size for the game thread: zero until it exists.
	std::atomic<int32> PublishedCompositeWidth = 0;
	std::atomic<int32> PublishedCompositeHeight = 0;
	// Render thread only: the Deck to blend over each frame, and its rect in the frame; null when none is shown. Set by
	// commands UpdateDeck enqueues after the draw they hand over.
	FTextureRHIRef DeckTextureRenderThread;
	FIntRect DeckRectRenderThread;
	// Game thread only: draws the Deck offscreen, and what was last handed to the render thread.
	TUniquePtr<FPlayCheckDeckTexture> DeckTexture;
	bool bDeckTextureCreateAttempted = false;
	FTextureRenderTargetResource* HandedDeckResource = nullptr;
	FIntRect HandedDeckRect;

	// Game-thread-only outputs.
	TUniquePtr<FPlayCheckMp4Muxer> Muxer;
	bool bMuxerInitFailed = false;
	int32 MuxedPacketCount = 0;
	int64 LastMp4EngineFrame = -1;
	TArray<FPlayCheckMuxedFrame> MuxedFrames;
	int32 FailedMuxedPacketCount = 0;
	// Packets left out before the first keyframe: a note, not a failure.
	int32 PreKeyframeMuxSkippedCount = 0;
	// The muxer's time for the first frame it took, 0 in the mp4 and MuxedFrames; -1 until then.
	int64 Mp4TimeOriginHns = -1;
	// Set by Stop from Mp4TimeOriginHns; -1 when no frame reached the mp4.
	double Mp4FirstSampleWallClock = -1.0;
	TArray<FPngWrite> PendingPngWrites;
	static constexpr int32 MaxPendingPngWritesBeforeWarning = 16;
	// The most writes queued at once, and the most surface bytes they may hold; a still sampled beyond
	// either is dropped and counted. The byte cap binds above about 1440p, where 64 frames would hold
	// gigabytes.
	static constexpr int32 MaxPendingPngWrites = 64;
	static constexpr int64 MaxPendingPngBytes = 1024ll * 1024 * 1024;
	int64 PendingPngBytes = 0;
	int32 DroppedStillCount = 0;
	bool bPngBacklogLogged = false;
	int32 NamedFrameCount = 0;
	int32 FailedPngWriteCount = 0;
	TArray<FString> DeliveredFrameFilenames;
	// The first delivered still's size, and whether a later one had another.
	FIntPoint DeliveredFrameSize = FIntPoint::ZeroValue;
	bool bDeliveredFrameSizeChanged = false;
	TMap<FString, double> FrameWallClockByFilename;
	TMap<FString, uint64> FrameEngineFrameByFilename;
	FString Mp4Status = TEXT("skipped:no_encoder");
	FString Mp4Error;
	FString Mp4Note;
};
