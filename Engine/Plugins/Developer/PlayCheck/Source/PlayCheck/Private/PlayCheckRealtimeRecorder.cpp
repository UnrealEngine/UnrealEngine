// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckRealtimeRecorder.h"
#include "PlayCheckDeckTexture.h"
#include "PlayCheckInputDisplay.h"
#include "PlayCheckMp4Encoder.h"
#include "PlayCheckMp4Muxer.h"
#include "PlayCheckModule.h"
#include "PlayCheckVideoEncoder.h"
#include "PlayCheckWindowFrameReader.h"

#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SlateViewportProvider.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Slate/SceneViewport.h"
#include "TextureResource.h"
#include "UnrealClient.h"

#include "RHICommandList.h"
#include "RHIResources.h"
#include "RHIGPUReadback.h"
#include "RHIUtilities.h"
#include "RHIStaticStates.h"
#include "RenderingThread.h"
#include "RendererInterface.h"
#include "ScreenRendering.h"
#include "CommonRenderResources.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "ShaderParameterUtils.h"

#include "Modules/ModuleManager.h"
#include "IImageWrapperModule.h"
#include "IImageWrapper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "UObject/Package.h"

FPlayCheckRealtimeRecorder::FPlayCheckRealtimeRecorder() = default;

FPlayCheckRealtimeRecorder::~FPlayCheckRealtimeRecorder()
{
	if (bRecording)
	{
		Stop();
	}
}

bool FPlayCheckRealtimeRecorder::Start(const UGameViewportClient* const GameViewport,
	const FString& OutputDirectory, const FString& Tag, const FString& RunTimestamp,
	const FPlayCheckRealtimeRecordOptions& InOptions)
{
	check(IsInGameThread());
	check(!bRecording);

	OutputDir = OutputDirectory;
	ActiveTag = Tag;
	ActiveRunTimestamp = RunTimestamp;
	Options = InOptions;
	WarmupRemaining = FMath::Max(0, Options.WarmupFrames);
	Mp4AbsolutePath = FPaths::ConvertRelativePathToFull(OutputDir / FString::Printf(TEXT("%s.mp4"), *Tag));

	if (GameViewport == nullptr)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder::Start: the filmed world has no GameViewport -- realtime capture unavailable");
		return false;
	}

	if (Options.bFilmRenderTarget)
	{
		FViewport* const Viewport = GameViewport->Viewport;
		if (Viewport == nullptr)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckRealtimeRecorder::Start: GameViewport has no viewport to record -- realtime capture unavailable");
			return false;
		}
		TargetViewport = Viewport;
		TargetViewportClient = GameViewport;
		const FIntPoint ViewportSize = Viewport->GetSizeXY();
		NotedRegionSize = FIntPoint(ViewportSize.X & ~1, ViewportSize.Y & ~1);
		// Opened lazily on the render thread at the first kept frame, at the composite's size.
		Encoder = MakeUnique<FPlayCheckVideoEncoder>();
		bRecording = true;
		// Broadcast on the game thread, so bound and removed here.
		ViewportRenderedHandle = UGameViewportClient::OnViewportRendered().AddRaw(this, &FPlayCheckRealtimeRecorder::OnViewportRendered);
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckRealtimeRecorder::Start: tag=%ls recording the render target of viewport=%p (%dx%d) fps=%d bitrate=%dkbps sample_every=%d warmup=%d first_frame=%llu (now %llu) mp4=%ls",
			*ActiveTag, Viewport, ViewportSize.X, ViewportSize.Y, Options.RecordFps, Options.BitrateKbps, Options.SampleEveryEncodedFrames,
			Options.WarmupFrames, Options.FirstFrameCounter, GFrameCounter, *Mp4AbsolutePath);
		return true;
	}

	const TSharedPtr<SWindow> Window = GameViewport->GetWindow();
	if (!Window.IsValid())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder::Start: GameViewport has no window -- realtime capture unavailable");
		return false;
	}
	TargetWindow = Window.Get();

	// Under PIE in a level editor viewport the window is the whole editor, so only the viewport's own
	// region of its backbuffer is the game.
	TargetViewportWidget = GameViewport->GetGameViewportWidget();
	if (!TargetViewportWidget.IsValid())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder::Start: GameViewport has no viewport widget -- realtime capture unavailable");
		return false;
	}
	PublishViewportRect();

	if (!FSlateApplication::IsInitialized())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder::Start: Slate not initialized -- realtime capture unavailable");
		return false;
	}

	// Created on the game thread; the encoder is opened lazily at the first present once
	// the true backbuffer dimensions are known (see EncodeAndDrain_RenderThread).
	Encoder = MakeUnique<FPlayCheckVideoEncoder>();

	WindowBeingDestroyedHandle = FSlateApplication::Get().OnWindowBeingDestroyed().AddRaw(
		this, &FPlayCheckRealtimeRecorder::OnWindowBeingDestroyed);

	FSlateRenderer* const Renderer = FSlateApplication::Get().GetRenderer();
	check(Renderer);
	// Added on the render thread, where the delegate is broadcast, for the same reason Stop removes it there.
	bRecording = true;
	ENQUEUE_RENDER_COMMAND(PlayCheckRecorderAddHook)(
		[this, Renderer](FRHICommandListImmediate& /*RHICmdList*/)
		{
			BackBufferDelegateHandle = Renderer->OnBackBufferReadyToPresent().AddRaw(this, &FPlayCheckRealtimeRecorder::OnBackBufferReady);
		});
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckRealtimeRecorder::Start: tag=%ls recording window=%p (%ls, %dx%d) viewport_rect=%ls fps=%d bitrate=%dkbps sample_every=%d first_frame=%llu (now %llu) mp4=%ls",
		*ActiveTag, TargetWindow.load(), *Window->GetTitle().ToString(), FMath::RoundToInt(Window->GetSizeInScreen().X),
		FMath::RoundToInt(Window->GetSizeInScreen().Y), *ViewportRectInWindow.ToString(), Options.RecordFps,
		Options.BitrateKbps, Options.SampleEveryEncodedFrames, Options.FirstFrameCounter, GFrameCounter, *Mp4AbsolutePath);
	return true;
}

void FPlayCheckRealtimeRecorder::OnWindowBeingDestroyed(const SWindow& Window)
{
	check(IsInGameThread());
	if (&Window == TargetWindow.load())
	{
		TargetWindow = nullptr;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckRealtimeRecorder: tag=%ls the filmed window was destroyed -- no further frames are captured", *ActiveTag);
	}
}

void FPlayCheckRealtimeRecorder::PublishViewportRect()
{
	check(IsInGameThread());
	// Gone once its PIE session closes, before Stop runs: the last published rect stands, or the whole
	// backbuffer when the viewport was never painted.
	const TSharedPtr<SViewport> ViewportWidget = TargetViewportWidget.Pin();
	if (!ViewportWidget.IsValid())
	{
		FScopeLock Lock(&QueueCS);
		bViewportWidgetGone = true;
		return;
	}
	// Paint space is the window's own pixel space, which is the space its backbuffer is drawn in. The
	// size is rounded on its own, so a sub-pixel move of the panel cannot change it by a pixel and stop
	// the encode at the size gate.
	const FGeometry& Geometry = ViewportWidget->GetPaintSpaceGeometry();
	const FVector2f Position = Geometry.GetAbsolutePosition();
	const FVector2f Size = Geometry.GetAbsoluteSize();
	const FIntPoint Min(FMath::RoundToInt(Position.X), FMath::RoundToInt(Position.Y));
	const FIntRect Rect(Min, Min + FIntPoint(FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y)));
	FScopeLock Lock(&QueueCS);
	ViewportRectInWindow = Rect;
}

bool FPlayCheckRealtimeRecorder::ResolveCaptureRect_RenderThread(const FIntPoint& Extent, FIntRect& OutCaptureRect)
{
	check(IsInRenderingThread());
	FIntRect CaptureRect;
	bool bWidgetGone = false;
	{
		FScopeLock Lock(&QueueCS);
		CaptureRect = ViewportRectInWindow;
		bWidgetGone = bViewportWidgetGone;
	}
	const FIntRect WholeBackBuffer(FIntPoint::ZeroValue, Extent);
	CaptureRect.Clip(WholeBackBuffer);
	// Two pixels at least on each axis, for the even size H.264 4:2:0 needs. Until the viewport is
	// painted there is no rect yet, and the frame is skipped rather than film the whole window: the
	// encoder opens at the first rect it sees and could not take the real one afterwards.
	if (CaptureRect.Width() < 2 || CaptureRect.Height() < 2)
	{
		if (!bWidgetGone)
		{
			return false;
		}
		CaptureRect = WholeBackBuffer;
	}
	if (CaptureRect != LastCaptureRect)
	{
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckRealtimeRecorder: capturing backbuffer region %ls (%dx%d) of %dx%d",
			*CaptureRect.ToString(), CaptureRect.Width(), CaptureRect.Height(), Extent.X, Extent.Y);
		LastCaptureRect = CaptureRect;
	}
	OutCaptureRect = CaptureRect;
	return true;
}

void FPlayCheckRealtimeRecorder::OnBackBufferReady(SWindow& SlateWindow, ISlateViewportProvider& ViewportProvider)
{
	check(IsInRenderingThread());
	if (!bRecording || &SlateWindow != TargetWindow.load())
	{
		return;
	}

	FRHITexture* BackBuffer = ViewportProvider.GetBackBufferResource();
	if (BackBuffer == nullptr)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	HarvestReadyReadbacks_RenderThread();
	EncodeAndDrain_RenderThread(BackBuffer, Now);
}

void FPlayCheckRealtimeRecorder::HarvestReadyReadbacks_RenderThread()
{
	// GPU completes copies in submission order, so the head is always the oldest -- drain the
	// ready prefix and stop at the first not-yet-ready entry.
	while (PendingReadbacks.Num() > 0 && PendingReadbacks[0].Readback->IsReady())
	{
		FPendingReadback& Pending = PendingReadbacks[0];

		int32 RowPitchInPixels = 0;
		const void* Data = Pending.Readback->Lock(RowPitchInPixels);
		if (Data != nullptr && RowPitchInPixels > 0)
		{
			if (!UE::PlayCheck::IsConvertedSurfaceFormat(Pending.Format) && !bUnconvertedFormatLogged)
			{
				bUnconvertedFormatLogged = true;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckRealtimeRecorder: backbuffer format %ls has no conversion -- sampled PNGs read it as 4-byte BGRA and may be garbage",
					GPixelFormats[Pending.Format].Name);
			}
			FCpuFrame Frame;
			Frame.Width = Pending.Width;
			Frame.Height = Pending.Height;
			Frame.Format = Pending.Format;
			Frame.GrabFrameCounterRenderThread = Pending.GrabFrameCounterRenderThread;
			Frame.GrabWallClockSeconds = Pending.GrabWallClockSeconds;
			Frame.bOpaque = Pending.bOpaque;
			// Rows copied as they are, packed tight; ConvertSurfaceToBGRA runs on the PNG worker. The pixel
			// size is the one that conversion reads each format at.
			const int64 BytesPerPixel = UE::PlayCheck::GetSurfaceBytesPerPixel(Pending.Format);
			const int64 RowBytes = static_cast<int64>(Pending.Width) * BytesPerPixel;
			const int64 PitchBytes = static_cast<int64>(RowPitchInPixels) * BytesPerPixel;
			check(RowPitchInPixels >= Pending.Width && RowBytes * Pending.Height <= MAX_int32);
			Frame.SurfaceBytes.SetNumUninitialized(static_cast<int32>(RowBytes * Pending.Height));
			const uint8* const SourceBytes = static_cast<const uint8*>(Data);
			for (int32 Row = 0; Row < Pending.Height; ++Row)
			{
				FMemory::Memcpy(Frame.SurfaceBytes.GetData() + Row * RowBytes, SourceBytes + Row * PitchBytes, RowBytes);
			}
			Pending.Readback->Unlock();

			FScopeLock Lock(&QueueCS);
			CpuFrameQueue.Add(MoveTemp(Frame));
		}
		else if (Data != nullptr)
		{
			Pending.Readback->Unlock();
		}

		PendingReadbacks.RemoveAt(0);
	}
}

bool FPlayCheckRealtimeRecorder::IsKeyframeDue(const int32 FramesEncodedBefore, const double NowSeconds, const double PreviousKeyframeSeconds,
	const double FrameInterval)
{
	// By wall clock, so a slow editor's fragments (what a crash loses) stay about a second long. Half a frame early, so
	// on-time frames keep a keyframe every RecordFps frames.
	return FramesEncodedBefore == 0 || NowSeconds - PreviousKeyframeSeconds >= KeyframeIntervalSeconds - 0.5 * FrameInterval;
}

void FPlayCheckRealtimeRecorder::EncodeAndDrain_RenderThread(FRHITexture* BackBuffer, double NowSeconds)
{
	// Wall-clock throttle so we feed the encoder at ~RecordFps regardless of the present rate.
	const double FrameInterval = 1.0 / FMath::Max(1, Options.RecordFps);
	if (bStartSecondsSet && (NowSeconds - LastEncodeSeconds) < FrameInterval * 0.98)
	{
		return;
	}

	const FIntPoint Extent = BackBuffer->GetDesc().Extent;
	const EPixelFormat Format = BackBuffer->GetDesc().Format;
	FIntRect CaptureRect;
	if (!ResolveCaptureRect_RenderThread(Extent, CaptureRect))
	{
		return;
	}
	const FIntPoint CaptureSize = CaptureRect.Size();

	// Lazy-open NVENC at the capture rect on the first present, resolved against the true backbuffer
	// (the viewport's reported size does not match the backbuffer Extent, so we cannot open earlier
	// on the game thread).
	if (!bEncoderOpenAttempted)
	{
		bEncoderOpenAttempted = true;

		OpenedExtentX = CaptureSize.X;
		OpenedExtentY = CaptureSize.Y;
		// H.264 4:2:0 requires even width/height; floor each axis to even (loses at most 1px).
		const FIntPoint EvenSize(CaptureSize.X & ~1, CaptureSize.Y & ~1);
		if (OpenEncoder_RenderThread(EvenSize, FString::Printf(TEXT("src_fmt=%s, region %s of a %dx%d backbuffer"),
			GPixelFormats[Format].Name, *CaptureRect.ToString(), Extent.X, Extent.Y)))
		{
			// NVENC rejects the sRGB-typed backbuffer; allocate a non-sRGB B8G8R8A8_UNORM
			// intermediate to copy into each frame.
			// Shared = committed shared D3D12 resource so NVENC can register it as an input frame.
			const FRHITextureCreateDesc EncodeDesc =
				FRHITextureCreateDesc::Create2D(TEXT("PlayCheckEncodeTarget"), EncodeWidth, EncodeHeight, PF_B8G8R8A8)
				.SetFlags(ETextureCreateFlags::Shared | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
				.SetInitialState(ERHIAccess::SRVMask);
			EncodeTexture = FRHICommandListExecutor::GetImmediateCommandList().CreateTexture(EncodeDesc);
		}
	}

	// A present of an engine frame before FirstFrameCounter was drawn before the input display the capture showed as it
	// began, so the clip, like a warm-up, starts on the first present that has it.
	if (GFrameCounterRenderThread < Options.FirstFrameCounter)
	{
		++BeforeFirstFrameSkippedCount;
		return;
	}

	// Warm-up: discard the first WarmupRemaining presented frames (the encoder is already opened
	// above so it is ready), letting TSR/Lumen temporal history converge. We return BEFORE setting
	// StartSeconds so the first kept frame anchors the timeline at t=0.
	if (WarmupRemaining > 0)
	{
		--WarmupRemaining;
		LastEncodeSeconds = NowSeconds;
		return;
	}

	// Only encode when the capture rect matches the size NVENC was opened against.
	const bool bCanEncode = bEncoderOpen && CaptureSize.X == OpenedExtentX && CaptureSize.Y == OpenedExtentY;

	if (!bStartSecondsSet)
	{
		StartSeconds = NowSeconds;
		LastEncodeSeconds = NowSeconds;
		bStartSecondsSet = true;
	}

	// Set by each copy that takes the backbuffer out of Present.
	bool bBackBufferMoved = false;
	if (bCanEncode && EncodeTexture.IsValid())
	{
		// Forced after any skip too: the first frame back from a resize would
		// otherwise be predicted from a reference up to a second older than the last frame encoded.
		const bool bForceKeyframe = IsKeyframeDue(EncodedFrameCount, NowSeconds, LastForcedKeyframeSeconds, FrameInterval) || bEncodeSkippedSinceLastFrame;
		++EncodedFrameCount;
		bEncodeSkippedSinceLastFrame = false;

		// Copy/convert the backbuffer into the B8G8R8A8_UNORM intermediate, then encode that.
		CopyToEncodeTexture_RenderThread(BackBuffer, CaptureRect.Min);
		bBackBufferMoved = true;
		if (FirstEncodedFrameWallClock < 0.0)
		{
			FirstEncodedFrameWallClock = NowSeconds;
		}

		// The encoder takes the timestamp in seconds, sends the frame on at the whole milliseconds of it and hands those back
		// on the frame's packet, which is how the packet learns the engine frame it shows and when that frame was presented.
		const double EncodeTimestampSeconds = NowSeconds - StartSeconds;
		if (Encoder->SendFrame(EncodeTexture, EncodeTimestampSeconds, bForceKeyframe))
		{
			// Only once taken: a refused forced keyframe is forced again on the next frame.
			if (bForceKeyframe)
			{
				LastForcedKeyframeSeconds = NowSeconds;
			}
			EngineFrameByEncodeTimestampMs.Add(static_cast<uint32>(EncodeTimestampSeconds * 1000),
				FSentFrame{ static_cast<int64>(GFrameCounterRenderThread), NowSeconds });
		}
		else
		{
			// The encoder refuses a frame here when it is closed or already has MaxFramesInFlight frames waiting (it may
			// also drop a frame it took, later); the frame never reaches the mp4, so it is a drop like any other.
			++EncoderDroppedFrameCount;
		}

		TArray<FPlayCheckVideoPacket> Packets;
		Encoder->ReceivePackets(Packets);
		QueueEncodedPackets_RenderThread(Packets);
	}
	else if (bEncoderOpen)
	{
		if (!bEncodeSkippedSinceLastFrame)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckRealtimeRecorder: the capture region is %dx%d, not the %dx%d NVENC opened at -- the mp4 gets no frames until it returns to that size (tag %ls)",
				CaptureSize.X, CaptureSize.Y, OpenedExtentX, OpenedExtentY, *ActiveTag);
		}
		bEncodeSkippedSinceLastFrame = true;
		++SizeSkippedFrameCount;
	}

	// Sample a PNG every Nth fed frame (async readback; harvested a few frames later).
	if (FedFrameCount % FMath::Max(1, Options.SampleEveryEncodedFrames) == 0)
	{
		FPendingReadback Pending;
		Pending.Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("PlayCheckReadback"));
		Pending.Width = CaptureSize.X;
		Pending.Height = CaptureSize.Y;
		Pending.Format = Format;
		Pending.GrabFrameCounterRenderThread = GFrameCounterRenderThread;
		Pending.GrabWallClockSeconds = NowSeconds;

		FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
		// EnqueueCopy transitions only its staging texture. The backbuffer is in SRVMask after an encode
		// copy, or in Present when the encode was skipped; copying from either is a state violation on
		// D3D12 and Vulkan.
		RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::CopySrc));
		Pending.Readback->EnqueueCopy(RHICmdList, BackBuffer, FIntVector(CaptureRect.Min.X, CaptureRect.Min.Y, 0), 0,
			FIntVector(CaptureSize.X, CaptureSize.Y, 1));
		bBackBufferMoved = true;
		PendingReadbacks.Add(MoveTemp(Pending));
	}

	// Handed back in Present, whichever copy moved it, rather than left to Slate: its fixup after this
	// hook transitions its own output texture, which under stereo or several native layers is not the
	// backbuffer this hook was given.
	if (bBackBufferMoved)
	{
		FRHICommandListExecutor::GetImmediateCommandList().Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::Present));
	}

	++FedFrameCount;
	PublishedFedFrameCount.store(FedFrameCount, std::memory_order_relaxed);
	LastEncodeSeconds = NowSeconds;
}

bool FPlayCheckRealtimeRecorder::OpenEncoder_RenderThread(const FIntPoint& Size, const FString& SourceDescription)
{
	check(IsInRenderingThread());
	FPlayCheckVideoEncoderConfig Config;
	Config.Width = Size.X;
	Config.Height = Size.Y;
	Config.Fps = Options.RecordFps;
	Config.TargetBitrate = Options.BitrateKbps * 1000;
	Config.MaxBitrate = Config.TargetBitrate * 3 / 2;

	// Asynchronous: SendFrame() copies into a pooled resource and enqueues, returning immediately
	// so the NVENC encode runs on the encoder's worker thread -- NOT synchronously on the present
	// hook. Encoding the live backbuffer synchronously inside OnBackBufferReadyToPresent hangs the
	// GPU (DXGI_ERROR_DEVICE_HUNG): the AVCodecs sync path provides no cross-queue fence (its input
	// fence waits on value 0) so the video-encode queue reads the texture before the copy settles.
	// The async path mirrors the GameplayMediaEncoder/PixelStreaming reference and lets the copy
	// complete first. FPlayCheckVideoEncoder is always asynchronous, as USimpleVideoEncoder is when asked, and also
	// bounds the frames waiting for the encoder and counts frames encoded before their copy was seen complete.
	bEncoderOpen = Encoder->Open(Config);
	if (bEncoderOpen)
	{
		EncodeWidth = Size.X;
		EncodeHeight = Size.Y;
		UE_LOGF(LogPlayCheck, Log,
			"FPlayCheckRealtimeRecorder: NVENC H.264 encoder opened (%dx%d @ %d fps, %d kbps, %ls)",
			EncodeWidth, EncodeHeight, Options.RecordFps, Options.BitrateKbps, *SourceDescription);
	}
	else
	{
		bEncoderOpenFailed = true;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder: NVENC encoder failed to open -- mp4 skipped, PNG frames still captured (tag %ls)", *ActiveTag);
	}
	return bEncoderOpen;
}

void FPlayCheckRealtimeRecorder::OnViewportRendered(FViewport* const RenderedViewport)
{
	check(IsInGameThread());
	// Fires for every viewport FViewport::Draw renders. The address alone is not the identity -- a viewport destroyed
	// mid-run can leave its address to another one -- so the viewport must also still belong to the filmed client.
	const UGameViewportClient* const ViewportClient = TargetViewportClient.Get();
	if (RenderedViewport != TargetViewport || ViewportClient == nullptr || RenderedViewport->GetClient() != ViewportClient)
	{
		return;
	}
	const FIntPoint ViewportSize = RenderedViewport->GetSizeXY();
	const FIntPoint RegionSize(ViewportSize.X & ~1, ViewportSize.Y & ~1);
	NotedRegionSize = RegionSize;
	// After this frame's scene and canvas commands and before its EnqueueEndRenderFrame and Slate's window draw. The
	// viewport outlives the command: destroying it flushes rendering commands first.
	ENQUEUE_RENDER_COMMAND(PlayCheckRecorderCaptureViewport)(
		[this, RenderedViewport, RegionSize](FRHICommandListImmediate& /*RHICmdList*/)
		{
			CaptureViewport_RenderThread(*RenderedViewport, RegionSize);
		});
}

void FPlayCheckRealtimeRecorder::CaptureViewport_RenderThread(FViewport& Viewport, const FIntPoint& RegionSize)
{
	check(IsInRenderingThread());
	if (!bRecording)
	{
		return;
	}
	// The render-thread texture: the viewport's own target, or in -game the window's backbuffer, set for this frame by its
	// BeginRenderFrame and released by its EndRenderFrame.
	const FTextureRHIRef Source = Viewport.GetRenderTargetTexture();
	if (!Source.IsValid())
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	HarvestReadyReadbacks_RenderThread();
	EncodeRenderTarget_RenderThread(Source.GetReference(), RegionSize, Now);
}

void FPlayCheckRealtimeRecorder::EncodeRenderTarget_RenderThread(FRHITexture* const Source, const FIntPoint& RegionSize, const double NowSeconds)
{
	check(IsInRenderingThread());
	const double FrameInterval = 1.0 / FMath::Max(1, Options.RecordFps);
	if (bStartSecondsSet && (NowSeconds - LastEncodeSeconds) < FrameInterval * 0.98)
	{
		return;
	}

	const FIntPoint Extent = Source->GetDesc().Extent;
	const FIntPoint Region(FMath::Min(RegionSize.X, Extent.X) & ~1, FMath::Min(RegionSize.Y, Extent.Y) & ~1);
	// A minimized -game window renders at no size.
	if (Region.X < 2 || Region.Y < 2)
	{
		return;
	}
	if (Region != LastCaptureRect.Size())
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRealtimeRecorder: capturing the viewport's render target region %dx%d of %dx%d (%ls, tag %ls)",
			Region.X, Region.Y, Extent.X, Extent.Y, GPixelFormats[Source->GetFormat()].Name, *ActiveTag);
		LastCaptureRect = FIntRect(FIntPoint::ZeroValue, Region);
	}

	// The encoder opens at the first frame seen, as on the present path, so the session it warms up as it opens is ready
	// before the first kept frame rather than holding that frame and the ones after it up. The first kept frame reopens
	// it if the size settled differently.
	if (!bEncoderOpenAttempted)
	{
		bEncoderOpenAttempted = true;
		OpenEncoder_RenderThread(Region, FString::Printf(TEXT("src_fmt=%s, the viewport's %dx%d render target"),
			GPixelFormats[Source->GetFormat()].Name, Extent.X, Extent.Y));
	}

	// As on the present path: frames drawn before the input display the capture showed, then the warm-up, are discarded.
	if (GFrameCounterRenderThread < Options.FirstFrameCounter)
	{
		++BeforeFirstFrameSkippedCount;
		return;
	}
	if (WarmupRemaining > 0)
	{
		--WarmupRemaining;
		LastEncodeSeconds = NowSeconds;
		return;
	}

	// Made at the first kept frame, after the warm-up that lets an applied size settle, so it has the size the run films
	// at; stills come from it whether or not NVENC opens.
	if (!CompositeTexture.IsValid())
	{
		OpenedExtentX = Region.X;
		OpenedExtentY = Region.Y;
		const FRHITextureCreateDesc CompositeDesc =
			FRHITextureCreateDesc::Create2D(TEXT("PlayCheckCompositeTarget"), Region.X, Region.Y, PF_B8G8R8A8)
			.SetFlags(ETextureCreateFlags::Shared | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
			.SetInitialState(ERHIAccess::SRVMask);
		CompositeTexture = FRHICommandListExecutor::GetImmediateCommandList().CreateTexture(CompositeDesc);
		PublishedCompositeWidth.store(Region.X, std::memory_order_relaxed);
		PublishedCompositeHeight.store(Region.Y, std::memory_order_relaxed);
		if (bEncoderOpen && !Encoder->IsOpen())
		{
			// Its warm-up closed it (AMF does when its first frame fails to initialize it); Open closes what is left.
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckRealtimeRecorder: the encoder closed itself while it warmed up -- opening it again (tag %ls)",
				*ActiveTag);
			bEncoderOpen = false;
		}
		if (bEncoderOpen && (EncodeWidth != Region.X || EncodeHeight != Region.Y))
		{
			// No frame has reached it yet. Closed here, before the reopen, so its session is free again when the reopen
			// asks for one and nothing is left closing after Stop. Closing joins its worker, which has normally finished
			// warming up long before the first kept frame; this happens at most once, only when the size moved meanwhile.
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckRealtimeRecorder: the render target settled at %dx%d after the encoder opened at %dx%d -- reopening it at %dx%d (tag %ls)",
				Region.X, Region.Y, EncodeWidth, EncodeHeight, Region.X, Region.Y, *ActiveTag);
			Encoder->Close();
			bEncoderOpen = false;
		}
		// Opened again at the settled size, or once more after the early attempt failed: the first kept frame is where
		// the only attempt used to be, and a session may have come free since. A failure here is final and the mp4 is
		// skipped, so no frame goes missing from one reported ok.
		if (!bEncoderOpen)
		{
			bEncoderOpenFailed = false;
			OpenEncoder_RenderThread(Region, FString::Printf(TEXT("src_fmt=%s, the viewport's %dx%d render target"),
				GPixelFormats[Source->GetFormat()].Name, Extent.X, Extent.Y));
		}
	}
	const FIntPoint CompositeSize(OpenedExtentX, OpenedExtentY);
	// Only without a fixed size (Resolution 0,0, or a resized -game window): the frame is scaled onto the composite rather
	// than lost.
	if (Region != CompositeSize && Region != LastScaledRegion)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder: the viewport now renders at %dx%d, not the %dx%d this recording opened at -- its frames are scaled to %dx%d (tag %ls)",
			Region.X, Region.Y, CompositeSize.X, CompositeSize.Y, CompositeSize.X, CompositeSize.Y, *ActiveTag);
		LastScaledRegion = Region;
	}

	if (!bStartSecondsSet)
	{
		StartSeconds = NowSeconds;
		LastEncodeSeconds = NowSeconds;
		bStartSecondsSet = true;
	}

	DrawComposite_RenderThread(Source, Region);

	if (bEncoderOpen)
	{
		const bool bForceKeyframe = IsKeyframeDue(EncodedFrameCount, NowSeconds, LastForcedKeyframeSeconds, FrameInterval);
		++EncodedFrameCount;
		if (FirstEncodedFrameWallClock < 0.0)
		{
			FirstEncodedFrameWallClock = NowSeconds;
		}
		const double EncodeTimestampSeconds = NowSeconds - StartSeconds;
		if (Encoder->SendFrame(CompositeTexture, EncodeTimestampSeconds, bForceKeyframe))
		{
			// Only once taken: a refused forced keyframe is forced again on the next frame.
			if (bForceKeyframe)
			{
				LastForcedKeyframeSeconds = NowSeconds;
			}
			EngineFrameByEncodeTimestampMs.Add(static_cast<uint32>(EncodeTimestampSeconds * 1000),
				FSentFrame{ static_cast<int64>(GFrameCounterRenderThread), NowSeconds });
		}
		else
		{
			++EncoderDroppedFrameCount;
		}
		TArray<FPlayCheckVideoPacket> Packets;
		Encoder->ReceivePackets(Packets);
		QueueEncodedPackets_RenderThread(Packets);
	}

	if (FedFrameCount % FMath::Max(1, Options.SampleEveryEncodedFrames) == 0)
	{
		FPendingReadback Pending;
		Pending.Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("PlayCheckReadback"));
		Pending.Width = CompositeSize.X;
		Pending.Height = CompositeSize.Y;
		Pending.Format = PF_B8G8R8A8;
		Pending.GrabFrameCounterRenderThread = GFrameCounterRenderThread;
		Pending.GrabWallClockSeconds = NowSeconds;
		Pending.bOpaque = true;
		FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
		// EnqueueCopy transitions only its staging texture, and the encoder's own copy of the composite may have moved it.
		RHICmdList.Transition(FRHITransitionInfo(CompositeTexture, ERHIAccess::Unknown, ERHIAccess::CopySrc));
		Pending.Readback->EnqueueCopy(RHICmdList, CompositeTexture, FIntVector::ZeroValue, 0, FIntVector(CompositeSize.X, CompositeSize.Y, 1));
		RHICmdList.Transition(FRHITransitionInfo(CompositeTexture, ERHIAccess::CopySrc, ERHIAccess::SRVMask));
		PendingReadbacks.Add(MoveTemp(Pending));
	}

	++FedFrameCount;
	PublishedFedFrameCount.store(FedFrameCount, std::memory_order_relaxed);
	LastEncodeSeconds = NowSeconds;
}

void FPlayCheckRealtimeRecorder::DrawComposite_RenderThread(FRHITexture* const Source, const FIntPoint& Region)
{
	check(IsInRenderingThread());
	FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
	FRHITexture* const Composite = CompositeTexture.GetReference();
	const FIntPoint CompositeSize = Composite->GetDesc().Extent;
	const bool bOneToOne = Region == CompositeSize;
	FRHITexture* const Deck = DeckTextureRenderThread.GetReference();

	// The same 8-bit format 1:1 is copied as it is (an sRGB-typed target keeps its bytes); anything else is drawn.
	const bool bCopySource = bOneToOne && Source->GetFormat() == PF_B8G8R8A8;
	if (bCopySource)
	{
		FRHICopyTextureInfo CopyInfo;
		CopyInfo.Size = FIntVector(CompositeSize.X, CompositeSize.Y, 1);
		TransitionAndCopyTexture(RHICmdList, Source, Composite, CopyInfo);
		if (Deck == nullptr)
		{
			return;
		}
	}

	TArray<FRHITransitionInfo, TInlineAllocator<3>> Transitions;
	Transitions.Add(FRHITransitionInfo(Composite, ERHIAccess::Unknown, ERHIAccess::RTV));
	if (!bCopySource)
	{
		// The scene renderer leaves the target as a render target, and -game's backbuffer may arrive in any state; sampling
		// either there is invalid on D3D12 and Vulkan. Left in SRVMask.
		Transitions.Add(FRHITransitionInfo(Source, ERHIAccess::Unknown, ERHIAccess::SRVMask));
	}
	if (Deck != nullptr)
	{
		Transitions.Add(FRHITransitionInfo(Deck, ERHIAccess::Unknown, ERHIAccess::SRVMask));
	}
	RHICmdList.Transition(Transitions);

	IRendererModule* const RendererModule = &FModuleManager::GetModuleChecked<IRendererModule>("Renderer");
	FGlobalShaderMap* const ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	TShaderMapRef<FScreenVS> VertexShader(ShaderMap);

	FRHIRenderPassInfo RPInfo(Composite, ERenderTargetActions::Load_Store);
	RHICmdList.BeginRenderPass(RPInfo, TEXT("PlayCheckCompositeRenderTarget"));
	{
		RHICmdList.SetViewport(0, 0, 0.0f, static_cast<float>(CompositeSize.X), static_cast<float>(CompositeSize.Y), 1.0f);

		FGraphicsPipelineStateInitializer GraphicsPSOInit;
		RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
		GraphicsPSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
		GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
		GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
		GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
		GraphicsPSOInit.PrimitiveType = PT_TriangleList;

		if (!bCopySource)
		{
			GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
			FRHISamplerState* const Sampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
			// A float target holds linear values and an sRGB-typed one is read back as linear, while the composite is plain
			// 8-bit: the sRGB-source variant gamma-encodes on the way, as the present path's copy does.
			const bool bLinearSource = Source->GetFormat() == PF_FloatRGBA || EnumHasAnyFlags(Source->GetFlags(), ETextureCreateFlags::SRGB);
			if (bLinearSource)
			{
				TShaderMapRef<FScreenPSsRGBSource> PixelShader(ShaderMap);
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParametersLegacyPS(RHICmdList, PixelShader, Sampler, Source);
			}
			else
			{
				TShaderMapRef<FScreenPS> PixelShader(ShaderMap);
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParametersLegacyPS(RHICmdList, PixelShader, Sampler, Source);
			}
			// The region at the target's origin, in UVs of the whole target: 1:1, or scaled onto the composite.
			const FIntPoint SourceExtent = Source->GetDesc().Extent;
			RendererModule->DrawRectangle(
				RHICmdList, 0, 0, static_cast<float>(CompositeSize.X), static_cast<float>(CompositeSize.Y),
				0.0f, 0.0f, static_cast<float>(Region.X) / static_cast<float>(SourceExtent.X), static_cast<float>(Region.Y) / static_cast<float>(SourceExtent.Y),
				CompositeSize, FIntPoint(1, 1), VertexShader, EDRF_Default);
		}

		if (Deck != nullptr)
		{
			// Premultiplied over, as Slate blends the live overlay into the window: source + destination * (1 - source alpha).
			GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
			TShaderMapRef<FScreenPS> PixelShader(ShaderMap);
			GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
			SetShaderParametersLegacyPS(RHICmdList, PixelShader, TStaticSamplerState<SF_Point>::GetRHI(), Deck);
			const FIntRect& DeckRect = DeckRectRenderThread;
			RendererModule->DrawRectangle(
				RHICmdList, static_cast<float>(DeckRect.Min.X), static_cast<float>(DeckRect.Min.Y),
				static_cast<float>(DeckRect.Width()), static_cast<float>(DeckRect.Height()),
				0.0f, 0.0f, 1.0f, 1.0f, CompositeSize, FIntPoint(1, 1), VertexShader, EDRF_Default);
		}
	}
	RHICmdList.EndRenderPass();
	RHICmdList.Transition(FRHITransitionInfo(Composite, ERHIAccess::RTV, ERHIAccess::SRVMask));
}

FIntPoint FPlayCheckRealtimeRecorder::GetDeckFrameSize() const
{
	const FIntPoint CompositeSize(PublishedCompositeWidth.load(std::memory_order_relaxed), PublishedCompositeHeight.load(std::memory_order_relaxed));
	return CompositeSize.X > 0 ? CompositeSize : NotedRegionSize;
}

void FPlayCheckRealtimeRecorder::UpdateDeck(const TOptional<FPlayCheckShownDeck>& Shown)
{
	check(IsInGameThread());
	if (!Options.bFilmRenderTarget || !bRecording)
	{
		return;
	}
	if (!Shown.IsSet())
	{
		if (HandedDeckResource != nullptr)
		{
			ENQUEUE_RENDER_COMMAND(PlayCheckRecorderClearDeck)(
				[this](FRHICommandListImmediate& /*RHICmdList*/)
				{
					DeckTextureRenderThread.SafeRelease();
				});
			HandedDeckResource = nullptr;
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckRealtimeRecorder: the input display is gone, so later frames hold no Deck (tag %ls)", *ActiveTag);
		}
		return;
	}
	const FIntPoint FrameSize = GetDeckFrameSize();
	if (FrameSize.X < 2 || FrameSize.Y < 2)
	{
		return;
	}
	if (!bDeckTextureCreateAttempted)
	{
		bDeckTextureCreateAttempted = true;
		DeckTexture = FPlayCheckDeckTexture::Create();
	}
	if (!DeckTexture.IsValid())
	{
		return;
	}
	DeckTexture->Update(Shown->Controls, Shown->Settings, Shown->ViewState, FrameSize);
	FTextureRenderTargetResource* const Resource = DeckTexture->GetResource();
	check(Resource);
	const FIntRect Rect(DeckTexture->GetOrigin(), DeckTexture->GetOrigin() + DeckTexture->GetSize());
	// A redraw into the same target needs no hand-over: its draw is already ordered before every later frame's command.
	if (Resource != HandedDeckResource || Rect != HandedDeckRect)
	{
		// Enqueued after the draw, so the render thread takes the texture and its rect together and only once it is drawn.
		ENQUEUE_RENDER_COMMAND(PlayCheckRecorderSetDeck)(
			[this, Resource, Rect](FRHICommandListImmediate& /*RHICmdList*/)
			{
				DeckTextureRenderThread = Resource->GetRenderTargetTexture();
				DeckRectRenderThread = Rect;
			});
		HandedDeckResource = Resource;
		HandedDeckRect = Rect;
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckRealtimeRecorder: blending the input display's %dx%d Deck at %ls into %dx%d frames (tag %ls)",
			Rect.Width(), Rect.Height(), *Rect.Min.ToString(), FrameSize.X, FrameSize.Y, *ActiveTag);
	}
}

void FPlayCheckRealtimeRecorder::QueueEncodedPackets_RenderThread(const TArray<FPlayCheckVideoPacket>& Packets)
{
	FScopeLock Lock(&QueueCS);
	for (const FPlayCheckVideoPacket& Packet : Packets)
	{
		if (Packet.Data.Num() <= 0)
		{
			continue;
		}
		// The encoder returns the millisecond timestamp its frame was sent with, so a packet keeps its
		// frame's time however late it is drained. Its duration is set once the next packet is known.
		const int64 TimestampHns = static_cast<int64>(Packet.TimestampMs) * 10000;
		FEncodedPacket Encoded;
		Encoded.Data = Packet.Data;
		Encoded.TimestampHns = TimestampHns;
		const uint32 PacketTimestampMs = Packet.TimestampMs;
		FSentFrame SentFrame;
		EngineFrameByEncodeTimestampMs.RemoveAndCopyValue(PacketTimestampMs, SentFrame);
		Encoded.EngineFrame = SentFrame.EngineFrame;
		Encoded.PresentWallClockSeconds = SentFrame.PresentWallClockSeconds;
		// NVENC emits no B-frames, so packets come back in the order their frames went in: a frame sent before this one
		// with no packet yet was dropped by the encoder and never gets one. Such a frame never reaches the mp4, so the
		// frame before it, if any, lasts longer there and in its index.
		for (TMap<uint32, FSentFrame>::TIterator EntryIterator = EngineFrameByEncodeTimestampMs.CreateIterator(); EntryIterator; ++EntryIterator)
		{
			if (EntryIterator.Key() < PacketTimestampMs)
			{
				EntryIterator.RemoveCurrent();
				++EncoderDroppedFrameCount;
			}
		}
		Encoded.Width = EncodeWidth;
		Encoded.Height = EncodeHeight;
		Encoded.bKeyframe = Packet.bKeyframe;
		UE_LOGF(LogPlayCheck, VeryVerbose, "Realtime packet: pts=%lld hns bytes=%d keyframe=%d",
			TimestampHns, Packet.Data.Num(), Encoded.bKeyframe ? 1 : 0);
		EncodedPacketQueue.Add(MoveTemp(Encoded));
	}
}

void FPlayCheckRealtimeRecorder::WritePacket(const FEncodedPacket& Packet)
{
	check(IsInGameThread());
	check(Muxer.IsValid());
	// The muxer times each frame by the next one's timestamp, so this is only the last frame's duration.
	const int64 DurationHns = static_cast<int64>(1.0e7 / FMath::Max(1, Options.RecordFps));
	++MuxedPacketCount;
	int64 WrittenTimestampHns = Packet.TimestampHns;
	switch (Muxer->WriteFrame(Packet.Data.GetData(), Packet.Data.Num(), Packet.TimestampHns, DurationHns, Packet.bKeyframe, &WrittenTimestampHns))
	{
	case EPlayCheckMp4MuxWrite::Written:
	{
		if (Mp4TimeOriginHns < 0)
		{
			Mp4TimeOriginHns = WrittenTimestampHns;
		}
		const int64 TimeHns = WrittenTimestampHns - Mp4TimeOriginHns;
		if (!MuxedFrames.IsEmpty())
		{
			MuxedFrames.Last().DurationHns = TimeHns - MuxedFrames.Last().TimeHns;
		}
		MuxedFrames.Add(FPlayCheckMuxedFrame{ TimeHns, DurationHns, Packet.bKeyframe, Packet.EngineFrame, Packet.PresentWallClockSeconds });
		break;
	}
	case EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe:
		++PreKeyframeMuxSkippedCount;
		break;
	case EPlayCheckMp4MuxWrite::Failed:
		++FailedMuxedPacketCount;
		break;
	}
}

void FPlayCheckRealtimeRecorder::CopyToEncodeTexture_RenderThread(FRHITexture* Source, const FIntPoint& CaptureMin)
{
	check(IsInRenderingThread());
	FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
	FRHITexture* Dest = EncodeTexture.GetReference();

	// Fast path: identical pixel format -> straight RHI copy of the even-sized region at CaptureMin.
	if (Source->GetFormat() == Dest->GetFormat())
	{
		FRHICopyTextureInfo CopyInfo;
		CopyInfo.SourcePosition = FIntVector(CaptureMin.X, CaptureMin.Y, 0);
		CopyInfo.Size = FIntVector(EncodeWidth, EncodeHeight, 1);
		TransitionAndCopyTexture(RHICmdList, Source, Dest, CopyInfo);
		return;
	}

	// Format mismatch (e.g. a 10-bit A2B10G10R10 HDR backbuffer): convert with a fullscreen
	// shader draw. Mirrors FGameplayMediaEncoder::CopyTexture's shader path.
	IRendererModule* RendererModule = &FModuleManager::GetModuleChecked<IRendererModule>("Renderer");

	FRHIRenderPassInfo RPInfo(Dest, ERenderTargetActions::Load_Store);
	// The backbuffer arrives as a render target or present surface; sampling it there is invalid on
	// D3D12 and Vulkan. Left in SRVMask afterwards, as the fast path's TransitionAndCopyTexture leaves it.
	RHICmdList.Transition({
		FRHITransitionInfo(Source, ERHIAccess::Unknown, ERHIAccess::SRVMask),
		FRHITransitionInfo(Dest, ERHIAccess::Unknown, ERHIAccess::RTV)
	});
	RHICmdList.BeginRenderPass(RPInfo, TEXT("PlayCheckCopyBackbuffer"));
	{
		RHICmdList.SetViewport(0, 0, 0.0f, (float)EncodeWidth, (float)EncodeHeight, 1.0f);

		FGraphicsPipelineStateInitializer GraphicsPSOInit;
		RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
		GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
		GraphicsPSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
		GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		TShaderMapRef<FScreenVS> VertexShader(ShaderMap);

		GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
		GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
		GraphicsPSOInit.PrimitiveType = PT_TriangleList;
		FRHISamplerState* PixelSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();

		// A float backbuffer (r.DefaultBackBufferPixelFormat=3) holds LINEAR values, and the encode target
		// is plain 8-bit, so a straight copy made the video far darker than the screen and the stills
		// (linear 0.18 encoded as 46/255, not 118). The sRGB-source variant gamma-encodes on the way, as
		// the stills' ToFColor(true) does to within a few code values in the deepest shadows.
		if (Source->GetFormat() == PF_FloatRGBA)
		{
			TShaderMapRef<FScreenPSsRGBSource> PixelShader(ShaderMap);
			GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
			SetShaderParametersLegacyPS(RHICmdList, PixelShader, PixelSampler, Source);
		}
		else
		{
			TShaderMapRef<FScreenPS> PixelShader(ShaderMap);
			GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
			SetShaderParametersLegacyPS(RHICmdList, PixelShader, PixelSampler, Source);
		}

		// The region at CaptureMin, in UVs of the whole backbuffer, as FFrameGrabber crops its capture rect.
		const FIntPoint SourceExtent = Source->GetDesc().Extent;
		const float U = static_cast<float>(CaptureMin.X) / static_cast<float>(SourceExtent.X);
		const float V = static_cast<float>(CaptureMin.Y) / static_cast<float>(SourceExtent.Y);
		const float SizeU = static_cast<float>(EncodeWidth) / static_cast<float>(SourceExtent.X);
		const float SizeV = static_cast<float>(EncodeHeight) / static_cast<float>(SourceExtent.Y);
		RendererModule->DrawRectangle(
			RHICmdList, 0, 0, (float)EncodeWidth, (float)EncodeHeight,
			U, V, SizeU, SizeV, FIntPoint(EncodeWidth, EncodeHeight), FIntPoint(1, 1), VertexShader, EDRF_Default);
	}
	RHICmdList.EndRenderPass();
	RHICmdList.Transition(FRHITransitionInfo(Dest, ERHIAccess::RTV, ERHIAccess::SRVMask));
}

void FPlayCheckRealtimeRecorder::WritePendingPngs()
{
	check(IsInGameThread());

	TArray<FCpuFrame> Frames;
	{
		FScopeLock Lock(&QueueCS);
		Frames = MoveTemp(CpuFrameQueue);
		CpuFrameQueue.Reset();
	}

	// First, so writes that finished since the last pump no longer count against the cap below.
	HarvestPngWrites(/*bWait=*/false);
	if (!Frames.IsEmpty())
	{
		IImageWrapperModule& ImageWrapperModule =
			FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));

		for (FCpuFrame& Frame : Frames)
		{
			// Each pending write holds a full frame of pixels, so past either cap a still is dropped before
			// it is named (the frame sequence stays contiguous) rather than queued behind the backlog.
			const int64 FrameBytes = Frame.SurfaceBytes.Num();
			if (PendingPngWrites.Num() >= MaxPendingPngWrites || PendingPngBytes + FrameBytes > MaxPendingPngBytes)
			{
				++DroppedStillCount;
				continue;
			}
			const FString Filename = FString::Printf(
				TEXT("%s_%s_frame_%04d.png"), *ActiveTag, *ActiveRunTimestamp, NamedFrameCount++);

			// The realtime half of the request-to-pixels join (cvar capture.JoinDiagnostics). The
			// filename is minted HERE, on the game thread, an unbounded number of engine frames after
			// the backbuffer it names was presented -- this line is what turns that sentence from an
			// assertion into a measured lag, and it is why no clock or camera is READ here. The still
			// is keyed to the engine frame its pixels came from instead, and the burst manager attaches
			// the readings it took on the game thread for that frame.
			if (IsPlayCheckJoinDiagnosticsEnabled())
			{
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckRealtimeRecorder: join named file=%ls grab_render_gframe=%llu mint_game_gframe=%llu lag_frames=%lld",
					*Filename, Frame.GrabFrameCounterRenderThread, GFrameCounter,
					static_cast<int64>(GFrameCounter) - static_cast<int64>(Frame.GrabFrameCounterRenderThread));
			}

			// Compressing a full-resolution PNG takes tens of milliseconds, which on the game thread
			// hitched the very play this path exists to film at its own timing.
			FrameWallClockByFilename.Add(Filename, Frame.GrabWallClockSeconds);
			FrameEngineFrameByFilename.Add(Filename, Frame.GrabFrameCounterRenderThread);
			FPngWrite& Write = PendingPngWrites.AddDefaulted_GetRef();
			Write.Filename = Filename;
			Write.Bytes = FrameBytes;
			Write.Size = FIntPoint(Frame.Width, Frame.Height);
			PendingPngBytes += FrameBytes;
			Write.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
				[&ImageWrapperModule, SurfaceBytes = MoveTemp(Frame.SurfaceBytes), Format = Frame.Format, Width = Frame.Width,
					Height = Frame.Height, bOpaque = Frame.bOpaque, FullPath = OutputDir / Filename]()
				{
					TArray<FColor> Pixels;
					UE::PlayCheck::ConvertSurfaceToBGRA(SurfaceBytes.GetData(), Width, Width, Height, Format, Pixels);
					if (bOpaque)
					{
						for (FColor& Pixel : Pixels)
						{
							Pixel.A = 255;
						}
					}
					const TSharedPtr<IImageWrapper> Writer = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
					check(Writer.IsValid());
					if (!Writer->SetRaw(Pixels.GetData(), static_cast<int64>(Pixels.Num()) * 4, Width, Height, ERGBFormat::BGRA, 8))
					{
						UE_LOGF(LogPlayCheck, Warning, "FPlayCheckRealtimeRecorder: SetRaw failed for %ls -- dropping frame", *FullPath);
						return false;
					}
					if (!FFileHelper::SaveArrayToFile(Writer->GetCompressed(/*Quality=*/0), *FullPath))
					{
						UE_LOGF(LogPlayCheck, Warning, "FPlayCheckRealtimeRecorder: failed to write %ls -- dropping frame", *FullPath);
						return false;
					}
					return true;
				},
				UE::Tasks::ETaskPriority::BackgroundNormal);
		}
		// A backlog means compression cannot keep up with the sample rate: say so once a run.
		if (PendingPngWrites.Num() > MaxPendingPngWritesBeforeWarning && !bPngBacklogLogged)
		{
			bPngBacklogLogged = true;
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckRealtimeRecorder: %d PNG writes (%lld MB) are pending -- compression is falling behind the sample rate, and past %d stills or %lld MB they are dropped; raise SampleEvery or lower the resolution",
				PendingPngWrites.Num(), PendingPngBytes / (1024 * 1024), MaxPendingPngWrites, MaxPendingPngBytes / (1024 * 1024));
		}
	}
	HarvestPngWrites(/*bWait=*/false);
}

void FPlayCheckRealtimeRecorder::HarvestPngWrites(const bool bWait)
{
	check(IsInGameThread());
	int32 Harvested = 0;
	while (Harvested < PendingPngWrites.Num() && (bWait || PendingPngWrites[Harvested].Task.IsCompleted()))
	{
		FPngWrite& Write = PendingPngWrites[Harvested];
		PendingPngBytes -= Write.Bytes;
		if (Write.Task.GetResult())
		{
			DeliveredFrameFilenames.Add(Write.Filename);
			if (DeliveredFrameSize == FIntPoint::ZeroValue)
			{
				DeliveredFrameSize = Write.Size;
			}
			else if (Write.Size != DeliveredFrameSize && !bDeliveredFrameSizeChanged)
			{
				bDeliveredFrameSizeChanged = true;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckRealtimeRecorder: still %ls is %dx%d, not the %dx%d of the stills before it -- the filmed window was resized, and frame_size names the first size (tag %ls)",
					*Write.Filename, Write.Size.X, Write.Size.Y, DeliveredFrameSize.X, DeliveredFrameSize.Y, *ActiveTag);
			}
		}
		else
		{
			++FailedPngWriteCount;
		}
		++Harvested;
	}
	PendingPngWrites.RemoveAt(0, Harvested);
}

void FPlayCheckRealtimeRecorder::WritePendingPackets()
{
	check(IsInGameThread());

	TArray<FEncodedPacket> Packets;
	{
		FScopeLock Lock(&QueueCS);
		Packets = MoveTemp(EncodedPacketQueue);
		EncodedPacketQueue.Reset();
	}
	if (Packets.Num() == 0)
	{
		return;
	}

	for (FEncodedPacket& Packet : Packets)
	{
		if (Muxer == nullptr && !bMuxerInitFailed)
		{
			if (Packet.Width <= 0 || Packet.Height <= 0)
			{
				// Can't size the container yet; skip until a dimensioned packet arrives.
				continue;
			}
			Muxer = MakeUnique<FPlayCheckMp4Muxer>();
			const bool bOk = Muxer->Initialize(
				Mp4AbsolutePath, Packet.Width, Packet.Height, Options.RecordFps, Options.BitrateKbps * 1000);
			if (!bOk)
			{
				bMuxerInitFailed = true;
				Muxer.Reset();
				Mp4Error = IsPlayCheckMediaFoundationAvailable()
					? TEXT("the realtime mp4 muxer failed to initialize; FPlayCheckMp4Muxer's error is in LogPlayCheck")
					: TEXT("Media Foundation is not installed on this machine, so the realtime mp4 could not be written");
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckRealtimeRecorder: mp4 muxer init failed -- mp4 will be skipped");
			}
		}

		if (Muxer.IsValid())
		{
			WritePacket(Packet);
		}
	}
}

void FPlayCheckRealtimeRecorder::Pump()
{
	check(IsInGameThread());
	if (!Options.bFilmRenderTarget)
	{
		PublishViewportRect();
	}
	WritePendingPngs();
	WritePendingPackets();
}

void FPlayCheckRealtimeRecorder::Stop()
{
	check(IsInGameThread());
	// Once, after a Start that returned true: a failed Start creates no encoder and its owner drops it.
	check(Encoder);

	bRecording = false;
	if (Options.bFilmRenderTarget)
	{
		// Before the flush below: every capture command already queued holds this recorder, and none is queued after it.
		UGameViewportClient::OnViewportRendered().Remove(ViewportRenderedHandle);
		ViewportRenderedHandle.Reset();
		TargetViewport = nullptr;
	}
	// Removed on the render thread, which is where the delegate is broadcast: an edit from this thread
	// could change its invocation list mid-broadcast.
	else if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnWindowBeingDestroyed().Remove(WindowBeingDestroyedHandle);
		WindowBeingDestroyedHandle.Reset();
		FSlateRenderer* const Renderer = FSlateApplication::Get().GetRenderer();
		ENQUEUE_RENDER_COMMAND(PlayCheckRecorderRemoveHook)(
			[this, Renderer](FRHICommandListImmediate& /*RHICmdList*/)
			{
				Renderer->OnBackBufferReadyToPresent().Remove(BackBufferDelegateHandle);
				BackBufferDelegateHandle.Reset();
			});
	}

	// Ensure the hook is gone, any in-flight hook has finished, and queued GPU copies (including the
	// async SendFrame->CopyFrom into the encoder's pool) have been submitted before joining the worker.
	FlushRenderingCommands();

	// Join the async encode worker: it drains its queued frames (encoding the tail into the NVENC
	// packet queue; at most FPlayCheckVideoEncoder::MaxFramesInFlight) and exits, leaving the encoder
	// open so the drain below can collect every packet.
	Encoder->Flush();
	EncoderFenceTimeoutCount = Encoder->GetCopyTimeoutCount();

	// Final harvest + packet drain must run on the render thread (the only ReceivePackets consumer,
	// keeping the encoder's single-producer/single-consumer packet queue safe). The worker is now
	// stopped, so this collects all encoded packets including the tail.
	ENQUEUE_RENDER_COMMAND(PlayCheckRecorderFlush)(
		[this](FRHICommandListImmediate& RHICmdList)
		{
			// FlushRenderingCommands only waits for the render thread. The last sampled frames'
			// readback copies can still be on the GPU, where IsReady() is false and they were dropped.
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			HarvestReadyReadbacks_RenderThread();
			if (!PendingReadbacks.IsEmpty())
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckRealtimeRecorder: %d sampled frames were still not read back once the GPU was idle -- they are dropped",
					PendingReadbacks.Num());
			}
			if (bEncoderOpen)
			{
				TArray<FPlayCheckVideoPacket> Packets;
				Encoder->ReceivePackets(Packets);
				QueueEncodedPackets_RenderThread(Packets);
			}
			// The encoder's tail is in, so a frame still waiting for its packet never gets one. Every such frame was sent
			// after the last packet that came back, so it falls after the last frame the mp4 holds.
			EncoderTailDroppedFrameCount = EngineFrameByEncodeTimestampMs.Num();
			EncoderDroppedFrameCount += EncoderTailDroppedFrameCount;
			EngineFrameByEncodeTimestampMs.Reset();
			// The GPU is idle and every readback is in, so nothing reads them any more.
			CompositeTexture.SafeRelease();
			DeckTextureRenderThread.SafeRelease();
		});
	FlushRenderingCommands();
	// After the flush: the render thread no longer holds its target, and its draws have run.
	DeckTexture.Reset();
	HandedDeckResource = nullptr;

	// Kept for the status below: an encoder that opened and muxed nothing is a failure, not a missing encoder.
	const bool bEncoderWasOpen = bEncoderOpen;
	if (bEncoderOpen)
	{
		Encoder->Close();
		bEncoderOpen = false;
	}

	// Drain everything remaining to disk / mp4 on the game thread.
	Pump();
	HarvestPngWrites(/*bWait=*/true);
	FinishMp4(bEncoderWasOpen);

	EncodeTexture.SafeRelease();
	Encoder.Reset();

	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckRealtimeRecorder::Stop: tag=%ls source=%ls frame_size=%dx%d delivered_frames=%d failed_png_writes=%d dropped_stills=%d fed_frames=%d encoded_frames=%d size_skipped=%d before_input_display=%d muxed_packets=%d before_keyframe=%d failed=%d encoder_dropped=%d encoder_dropped_at_end=%d encoder_fence_timeouts=%d mp4_status=%ls%ls%ls",
		*ActiveTag, Options.bFilmRenderTarget ? TEXT("render_target") : TEXT("backbuffer"), DeliveredFrameSize.X, DeliveredFrameSize.Y, DeliveredFrameFilenames.Num(), FailedPngWriteCount, DroppedStillCount, FedFrameCount, EncodedFrameCount, SizeSkippedFrameCount,
		BeforeFirstFrameSkippedCount, MuxedPacketCount, PreKeyframeMuxSkippedCount, FailedMuxedPacketCount, EncoderDroppedFrameCount, EncoderTailDroppedFrameCount, EncoderFenceTimeoutCount, *Mp4Status,
		Mp4Error.IsEmpty() ? TEXT("") : TEXT(" -- "), *Mp4Error);
	if (EncoderDroppedFrameCount > 0)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckRealtimeRecorder: the encoder refused or returned no packet for %d of the %d frames sent to it, %d of them after the last frame the mp4 holds (tag %ls) -- the mp4 lacks them all. In its mp4_frames.jsonl, when one is written, a drop between two frames shows as a gap in mp4_time_seconds and one before the first as a later first wall_clock_time; one after the last leaves no trace there, only a clip that ends sooner",
			EncoderDroppedFrameCount, EncodedFrameCount, EncoderTailDroppedFrameCount, *ActiveTag);
	}
}

void FPlayCheckRealtimeRecorder::FinishMp4(const bool bEncoderWasOpen)
{
	check(IsInGameThread());
	if (Muxer.IsValid() && Muxer->IsInitialized())
	{
		const bool bFinalized = Muxer->Finalize();
		// The file holds exactly the first GetFramesWritten() frames MuxedFrames lists; every other packet failed.
		const int32 FramesInMp4 = FMath::Min(Muxer->GetFramesWritten(), MuxedFrames.Num());
		MuxedFrames.SetNum(FramesInMp4);
		FailedMuxedPacketCount = MuxedPacketCount - PreKeyframeMuxSkippedCount - FramesInMp4;
		for (const FPlayCheckMuxedFrame& MuxedFrame : MuxedFrames)
		{
			LastMp4EngineFrame = FMath::Max(LastMp4EngineFrame, MuxedFrame.EngineFrame);
		}
		if (!bFinalized)
		{
			const FString PartialFilename = FPaths::GetCleanFilename(Muxer->GetPartialPath());
			if (Muxer->IsContainerComplete())
			{
				Mp4Error = FString::Printf(TEXT("the realtime mp4 is complete but could not be moved over %s; the whole recording is kept at %s"),
					*FPaths::GetCleanFilename(Mp4AbsolutePath), *PartialFilename);
			}
			else if (MuxedFrames.IsEmpty())
			{
				Mp4Error = FString::Printf(TEXT("no encoded packet reached the realtime mp4 (%d of %d came before the first keyframe and %d failed to write)"),
					PreKeyframeMuxSkippedCount, MuxedPacketCount, FailedMuxedPacketCount);
			}
			else if (FailedMuxedPacketCount > 0)
			{
				Mp4Error = FString::Printf(TEXT("%d of %d encoded packets failed to write to the realtime mp4, so it was not published; %s is kept, and is %s"),
					FailedMuxedPacketCount, MuxedPacketCount, *PartialFilename, DescribePlayCheckMp4Contents(ReadPlayCheckMp4Contents(Muxer->GetPartialPath())));
			}
			else
			{
				Mp4Error = FString::Printf(TEXT("the realtime mp4 muxer failed to finalize the container (FPlayCheckMp4Muxer's error is in LogPlayCheck); %s is kept, and is %s"),
					*PartialFilename, DescribePlayCheckMp4Contents(ReadPlayCheckMp4Contents(Muxer->GetPartialPath())));
			}
			if (!Muxer->GetPartialNote().IsEmpty())
			{
				Mp4Error += TEXT("; ") + Muxer->GetPartialNote();
			}
		}
		else
		{
			if (FailedMuxedPacketCount > 0)
			{
				Mp4Error = FString::Printf(TEXT("%d of %d encoded packets failed to write to the mp4, so it is missing frames"),
					FailedMuxedPacketCount, MuxedPacketCount);
			}
			// Notes, not failures: none costs the frames around it.
			TArray<FString> Notes;
			if (SizeSkippedFrameCount > 0)
			{
				// The file plays, holding the last frame before the resize over the gap or ending there.
				Notes.Add(FString::Printf(
					TEXT("%d of %d frames were not encoded because the capture region changed size from the %dx%d NVENC opened at, so the mp4 is missing that footage; the stills cover it"),
					SizeSkippedFrameCount, EncodedFrameCount + SizeSkippedFrameCount, EncodeWidth, EncodeHeight));
			}
			if (PreKeyframeMuxSkippedCount > 0)
			{
				Notes.Add(FString::Printf(
					TEXT("the first %d encoded packets came before any keyframe, which they need to be decoded, so the mp4 starts at the first keyframe after them"),
					PreKeyframeMuxSkippedCount));
			}
			if (Muxer->GetFramesRetimed() > 0)
			{
				Notes.Add(FString::Printf(
					TEXT("%d frames came no later than the frame before them and were moved 1 ms after it, as mp4_frames.jsonl lists them"),
					Muxer->GetFramesRetimed()));
			}
			if (!Muxer->GetPartialNote().IsEmpty())
			{
				Notes.Add(Muxer->GetPartialNote());
			}
			if (!Notes.IsEmpty())
			{
				const FString JoinedNotes = FString::Join(Notes, TEXT("; "));
				if (Mp4Error.IsEmpty())
				{
					Mp4Note = JoinedNotes;
				}
				else
				{
					Mp4Error += TEXT("; ") + JoinedNotes;
				}
			}
		}
		Mp4Status = Mp4Error.IsEmpty() ? TEXT("ok") : TEXT("failed");
	}
	else if (bMuxerInitFailed)
	{
		Mp4Status = TEXT("failed");
	}
	else if (bEncoderWasOpen && EncodedFrameCount == 0 && SizeSkippedFrameCount == 0)
	{
		// Stopped before the first frame was sent, e.g. during warm-up.
		Mp4Status = TEXT("skipped:no_frames");
	}
	else if (bEncoderWasOpen)
	{
		Mp4Status = TEXT("failed");
		Mp4Error = FString::Printf(
			TEXT("NVENC opened at %dx%d but no encoded packet reached the mp4 (%d frames sent to it, %d skipped because the capture region changed size)"),
			EncodeWidth, EncodeHeight, EncodedFrameCount, SizeSkippedFrameCount);
	}
	else
	{
		Mp4Status = TEXT("skipped:no_encoder");
	}
	Muxer.Reset();

	// StartSeconds was written on the render thread; Stop's flushes order this read after that write.
	if (!MuxedFrames.IsEmpty())
	{
		Mp4FirstSampleWallClock = StartSeconds + static_cast<double>(Mp4TimeOriginHns) / 1.0e7;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void FPlayCheckRealtimeRecorder::MuxPacketsForTest(const FString& Mp4Path, const int32 Width, const int32 Height, const double InStartSeconds,
	const TArray<FTestPacket>& Packets)
{
	check(IsInGameThread() && !bRecording && !Encoder.IsValid() && !Muxer.IsValid());
	Mp4AbsolutePath = Mp4Path;
	StartSeconds = InStartSeconds;
	{
		FScopeLock Lock(&QueueCS);
		for (const FTestPacket& TestPacket : Packets)
		{
			FEncodedPacket& Packet = EncodedPacketQueue.AddDefaulted_GetRef();
			Packet.Data = TestPacket.Data;
			Packet.TimestampHns = TestPacket.TimestampHns;
			Packet.EngineFrame = TestPacket.EngineFrame;
			Packet.PresentWallClockSeconds = InStartSeconds + static_cast<double>(TestPacket.TimestampHns) / 1.0e7;
			Packet.Width = Width;
			Packet.Height = Height;
			Packet.bKeyframe = TestPacket.bKeyframe;
		}
	}
	EncodedFrameCount = Packets.Num();
	WritePendingPackets();
	FinishMp4(/*bEncoderWasOpen=*/true);
}
#endif

FString FPlayCheckRealtimeRecorder::GetMp4Path() const
{
	return (Mp4Status == TEXT("ok")) ? Mp4AbsolutePath : FString();
}
