// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckScreenshots.h"
#include "PlayCheckFrameRows.h"
#include "PlayCheckModule.h"
#include "PlayCheckReadbackRing.h"
#include "PlayCheckRealtimeRecorder.h"
#include "PlayCheckWindowFrameReader.h"

#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Math/Float16Color.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "PixelFormat.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "RHIResources.h"
#include "Slate/SceneViewport.h"
#include "Tasks/Task.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace UE::PlayCheck::ScreenshotPrivate
{
	// The sRGB encoding of every 8-bit and 10-bit linear channel value.
	struct FSrgbTables
	{
		uint8 From8[256];
		uint8 From10[1024];

		FSrgbTables()
		{
			for (int32 Value = 0; Value < 256; ++Value)
			{
				From8[Value] = FLinearColor(Value / 255.0f, 0.0f, 0.0f).ToFColor(/*bSRGB=*/true).R;
			}
			for (int32 Value = 0; Value < 1024; ++Value)
			{
				From10[Value] = FLinearColor(Value / 1023.0f, 0.0f, 0.0f).ToFColor(/*bSRGB=*/true).R;
			}
		}
	};

	// Why pixels of Format and Size cannot be read back and converted; empty when they can.
	FString DescribeUnreadable(const EPixelFormat Format, const FIntPoint Size)
	{
		if (!UE::PlayCheck::IsConvertedSurfaceFormat(Format))
		{
			return FString::Printf(TEXT("its pixels are %s, which has no conversion to 8-bit BGRA"), GPixelFormats[Format].Name);
		}
		if (static_cast<int64>(Size.X) * Size.Y * UE::PlayCheck::GetSurfaceBytesPerPixel(Format) > MAX_int32)
		{
			return FString::Printf(TEXT("its %dx%d pixels are more than the 2 GB one readback holds"), Size.X, Size.Y);
		}
		return FString();
	}

	// Fills the reservation made for Tag with Rect of Texture, or with why it cannot be read: a texture the RHI's readback or
	// the ring's copy-out would assert on never reaches them.
	void CopyOrFail_RenderThread(FPlayCheckReadbackRing& Ring, FRHICommandListImmediate& RHICmdList, FRHITexture* const Texture, const FIntRect& Rect,
		FPlayCheckReadbackTag Tag)
	{
		FString Unreadable;
		if (Texture != nullptr)
		{
			Unreadable = Texture->IsMultisampled() ? FString(TEXT("its texture is multisampled and has no resolved copy"))
				: DescribeUnreadable(Texture->GetFormat(), Rect.Size());
		}
		if (Unreadable.IsEmpty())
		{
			// Left in SRVMask, as a capture leaves it. A null texture is the ring's to fail.
			Ring.EnqueueCopyWithTransitions_RenderThread(RHICmdList, Texture, Rect, ERHIAccess::SRVMask, MoveTemp(Tag));
		}
		else
		{
			Ring.FailReservation_RenderThread(MoveTemp(Tag), Unreadable);
		}
		Ring.Poll_RenderThread();
	}

	// Writes the surface as a PNG and returns why not, empty when it did. bLinear colour is sRGB-encoded, any other written as
	// stored. Frees the surface as soon as it is converted.
	FString WritePng(IImageWrapperModule& ImageWrapperModule, TArray<uint8>& SurfaceBytes, const EPixelFormat Format, const FIntPoint Size,
		const bool bLinear, const FString& PngPath)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckScreenshots_Encode);
		static const FSrgbTables Tables;
		const int32 NumPixels = Size.X * Size.Y;
		TArray<FColor> Converted;
		FColor* Pixels = nullptr;
		if (Format == PF_B8G8R8A8)
		{
			// Already the PNG's layout: converted where it lies.
			Pixels = reinterpret_cast<FColor*>(SurfaceBytes.GetData());
		}
		else
		{
			Converted.SetNumUninitialized(NumPixels);
			Pixels = Converted.GetData();
			if (Format == PF_FloatRGBA && !bLinear)
			{
				// The shared conversion always encodes half-float colour.
				const FFloat16Color* const Source = reinterpret_cast<const FFloat16Color*>(SurfaceBytes.GetData());
				for (int32 Index = 0; Index < NumPixels; ++Index)
				{
					Pixels[Index] = FLinearColor(Source[Index]).ToFColor(/*bSRGB=*/false);
				}
			}
			else if (Format == PF_A2B10G10R10 && bLinear)
			{
				// Encoded from all ten bits: truncated to eight first, the dark end bands.
				const uint32* const Source = reinterpret_cast<const uint32*>(SurfaceBytes.GetData());
				for (int32 Index = 0; Index < NumPixels; ++Index)
				{
					const uint32 Value = Source[Index];
					Pixels[Index] = FColor(Tables.From10[Value & 0x3FF], Tables.From10[(Value >> 10) & 0x3FF], Tables.From10[(Value >> 20) & 0x3FF], 255);
				}
			}
			else
			{
				UE::PlayCheck::ConvertSurfaceToBGRA(SurfaceBytes.GetData(), Size.X, Size.X, Size.Y, Format, Pixels);
			}
			SurfaceBytes.Empty();
		}
		const bool bEncode8 = bLinear && (Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8);
		for (int32 Index = 0; Index < NumPixels; ++Index)
		{
			FColor& Pixel = Pixels[Index];
			if (bEncode8)
			{
				Pixel.R = Tables.From8[Pixel.R];
				Pixel.G = Tables.From8[Pixel.G];
				Pixel.B = Tables.From8[Pixel.B];
			}
			// A viewport's or a scene capture's alpha is not opacity.
			Pixel.A = 255;
		}
		const TSharedPtr<IImageWrapper> Writer = ImageWrapperModule.CreateImageWrapper(EImageFormat::PNG);
		check(Writer.IsValid());
		const bool bSet = Writer->SetRaw(Pixels, static_cast<int64>(NumPixels) * sizeof(FColor), Size.X, Size.Y, ERGBFormat::BGRA, 8);
		// The writer holds its own copy.
		SurfaceBytes.Empty();
		Converted.Empty();
		if (!bSet)
		{
			return FString::Printf(TEXT("its %dx%d pixels could not be encoded as a PNG"), Size.X, Size.Y);
		}
		if (!FFileHelper::SaveArrayToFile(Writer->GetCompressed(/*Quality=*/0), *PngPath))
		{
			return FString::Printf(TEXT("%s could not be written"), *PngPath);
		}
		return FString();
	}
}

struct FPlayCheckScreenshots::FPending
{
	enum class EStage : uint8
	{
		// Holds no slot: waiting for its viewport to draw, or a render target for the tick.
		WaitingForDraw,
		// Holds no slot: with the window reader, which takes one as the window presents the frame asked for.
		WaitingForPresent,
		// Its copy is in the ring.
		ReadingBack,
		Encoding,
	};

	FString DescribeTimeout() const;

	bool HoldsPixels() const { return Stage == EStage::ReadingBack || Stage == EStage::Encoding; }

	void BeginReadback(const double NowSeconds)
	{
		Stage = EStage::ReadingBack;
		CopySeconds = NowSeconds;
		ReadbackTicks = 0;
	}

	FPlayCheckScreenshotRequest Request;
	TPromise<FPlayCheckScreenshot> Promise;
	FPlayCheckScreenshot Shot;
	// What its copy is filed under in the ring and the window reader.
	FString Key;
	EStage Stage = EStage::WaitingForDraw;
	double RequestSeconds = 0.0;
	// Draws of its source since it was asked for, and why the last one gave nothing.
	int32 Draws = 0;
	FString LastCause;
	// ReadingBack: when its copy was enqueued, or first known to be, and the ticks since.
	double CopySeconds = 0.0;
	int32 ReadbackTicks = 0;
	// RenderTarget: its colour is stored linear.
	bool bLinearTarget = false;
	// Returns why no PNG was written; empty when one was.
	UE::Tasks::TTask<FString> Encode;
};

FString FPlayCheckScreenshots::FPending::DescribeTimeout() const
{
	const bool bRenderTarget = Request.Source == EPlayCheckScreenshotSource::RenderTarget;
	FString Cause;
	if (Stage == EStage::WaitingForPresent)
	{
		Cause = TEXT("its window did not present the frame asked of it");
		if (!LastCause.IsEmpty())
		{
			Cause += FString::Printf(TEXT(" (before that: %s)"), *LastCause);
		}
	}
	else if (Draws == 0)
	{
		Cause = bRenderTarget ? TEXT("it was never tried") : TEXT("its viewport never drew");
	}
	else
	{
		Cause = FString::Printf(TEXT("%s %d time(s), none of which could be read: %s"), bRenderTarget ? TEXT("it was tried") : TEXT("its viewport drew"),
			Draws, *LastCause);
	}
	// A window that is minimized, hidden or off every display explains a present that never comes, or a viewport that never draws.
	const UGameViewportClient* const ViewportClient = Request.ViewportClient.Get();
	const bool bWindowExplains = Request.Source == EPlayCheckScreenshotSource::Window || (!bRenderTarget && Draws == 0);
	const TSharedPtr<SWindow> Window = bWindowExplains && ViewportClient != nullptr ? ViewportClient->GetWindow() : nullptr;
	const FString WindowState = Window.IsValid() ? FPlayCheckRealtimeRecorder::DescribeWindow(*Window) : FString();
	return FString::Printf(TEXT("timed out after %.1f s: %s%s%s"), Request.TimeoutSeconds, *Cause, WindowState.IsEmpty() ? TEXT("") : TEXT("; "),
		*WindowState);
}

FPlayCheckScreenshots::FPlayCheckScreenshots(TSharedPtr<FPlayCheckReadbackRing, ESPMode::ThreadSafe> InRing)
	: Ring(MoveTemp(InRing))
	, bOwnsRing(!Ring.IsValid())
{
	ViewportRenderedHandle = UGameViewportClient::OnViewportRendered().AddRaw(this, &FPlayCheckScreenshots::HandleViewportRendered);
}

FPlayCheckScreenshots::~FPlayCheckScreenshots()
{
	Shutdown();
}

void FPlayCheckScreenshots::Shutdown()
{
	check(IsInGameThread());
	if (bShuttingDown)
	{
		return;
	}
	bShuttingDown = true;
	UGameViewportClient::OnViewportRendered().Remove(ViewportRenderedHandle);
	ViewportRenderedHandle.Reset();
	// Copy commands still queued hold the ring, and the viewport or resource one names is released behind it.
	if (WindowReader.IsValid())
	{
		TArray<FPlayCheckWindowFrame> Dropped;
		WindowReader->Stop(Dropped);
		WindowReader.Reset();
	}
	while (!Pending.IsEmpty())
	{
		FPending& Waiting = *Pending[0];
		// GetResult waits for a PNG still being written, so no file is left half written.
		Finish(0, Waiting.Stage == FPending::EStage::Encoding ? FString(Waiting.Encode.GetResult()) : FString(TEXT("PlayCheck shut down before it was read")));
	}
	// A continuation that requests again is refused: bShuttingDown is set.
	CompleteFinished();
	if (bOwnsRing)
	{
		Ring.Reset();
	}
}

TFuture<FPlayCheckScreenshot> FPlayCheckScreenshots::Request(const FPlayCheckScreenshotRequest& InRequest)
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckScreenshots_Request);
	TUniquePtr<FPending> Waiting = MakeUnique<FPending>();
	Waiting->Request = InRequest;
	Waiting->Shot.Source = InRequest.Source;
	Waiting->Shot.PngPath = InRequest.PngPath;
	TFuture<FPlayCheckScreenshot> Future = Waiting->Promise.GetFuture();

	FString Refusal;
	if (bShuttingDown)
	{
		Refusal = TEXT("PlayCheck is shutting down");
	}
	else if (InRequest.PngPath.IsEmpty())
	{
		Refusal = TEXT("no PNG path was given");
	}
	else if (InRequest.Source == EPlayCheckScreenshotSource::RenderTarget)
	{
		const UTextureRenderTarget2D* const RenderTarget = InRequest.RenderTarget.Get();
		Refusal = RenderTarget == nullptr ? FString(TEXT("no render target was given"))
			: UE::PlayCheck::ScreenshotPrivate::DescribeUnreadable(RenderTarget->GetFormat(), FIntPoint(RenderTarget->SizeX, RenderTarget->SizeY));
	}
	else
	{
		const UGameViewportClient* const ViewportClient = InRequest.ViewportClient.Get();
		if (ViewportClient == nullptr || ViewportClient->Viewport == nullptr)
		{
			Refusal = TEXT("the player has no viewport to read");
		}
	}
	if (!Refusal.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckScreenshots: refused %ls -- %ls", *InRequest.PngPath, *Refusal);
		Waiting->Shot.Error = MoveTemp(Refusal);
		Waiting->Promise.SetValue(MoveTemp(Waiting->Shot));
		return Future;
	}
	Waiting->Key = FString::Printf(TEXT("screenshot_%llu"), NextId++);
	Waiting->RequestSeconds = FPlatformTime::Seconds();
	Pending.Add(MoveTemp(Waiting));
	return Future;
}

void FPlayCheckScreenshots::EnsureRing()
{
	if (!Ring.IsValid())
	{
		FPlayCheckReadbackRingConfig Config;
		Config.Name = TEXT("PlayCheckScreenshot");
		Config.Depth = RingDepth;
		Ring = FPlayCheckReadbackRing::Create(Config);
	}
}

bool FPlayCheckScreenshots::HasRoomToRead(FPending& Waiting) const
{
	int32 Reading = 0;
	for (const TUniquePtr<FPending>& Other : Pending)
	{
		Reading += Other->HoldsPixels() ? 1 : 0;
	}
	if (Reading < MaxReading)
	{
		return true;
	}
	Waiting.LastCause = FString::Printf(TEXT("%d screenshots were already being read back or encoded"), Reading);
	return false;
}

bool FPlayCheckScreenshots::ReserveSlot(FPending& Waiting)
{
	if (!HasRoomToRead(Waiting))
	{
		return false;
	}
	EnsureRing();
	if (Ring->TryReserve() == FPlayCheckReadbackRing::EReserveResult::Reserved)
	{
		return true;
	}
	Waiting.LastCause = FString::Printf(TEXT("all %d screenshot readbacks were in flight"), Ring->GetDepth());
	return false;
}

void FPlayCheckScreenshots::StampClocks(FPending& Waiting, UWorld* const World) const
{
	APlayerController* ViewingController = nullptr;
	const FPlayCheckFrameReadings Readings = UE::PlayCheck::ReadFrameReadings(World, ViewingController);
	Waiting.Shot.EngineFrame = Readings.EngineClock.EngineFrame;
	Waiting.Shot.WallClockSeconds = FPlatformTime::Seconds();
	Waiting.Shot.WorldElapsedTime = Readings.WorldElapsedTime;
	Waiting.Shot.WorldTickCounter = Readings.WorldTickCounter;
	Waiting.Shot.WorldTimeSeconds = Readings.EngineClock.WorldTimeSeconds;
}

bool FPlayCheckScreenshots::EnsureWindowReader()
{
	if (WindowReader.IsValid())
	{
		return true;
	}
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	WindowReader = MakeUnique<FPlayCheckWindowFrameReader>();
	verify(WindowReader->Start());
	return true;
}

void FPlayCheckScreenshots::HandleViewportRendered(FViewport* const RenderedViewport)
{
	check(IsInGameThread());
	if (Pending.IsEmpty())
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckScreenshots_ViewportRendered);
	// Fires for every viewport FViewport::Draw renders. The address alone is not the identity -- a viewport destroyed since
	// the request can leave its address to another -- so the viewport must also still be its client's.
	for (const TUniquePtr<FPending>& WaitingPtr : Pending)
	{
		FPending& Waiting = *WaitingPtr;
		UGameViewportClient* const ViewportClient = Waiting.Request.ViewportClient.Get();
		if (Waiting.Stage != FPending::EStage::WaitingForDraw || Waiting.Request.Source == EPlayCheckScreenshotSource::RenderTarget
			|| ViewportClient == nullptr || ViewportClient->Viewport != RenderedViewport || RenderedViewport->GetClient() != ViewportClient)
		{
			continue;
		}
		++Waiting.Draws;
		if (Waiting.Request.Source == EPlayCheckScreenshotSource::Window)
		{
			const TSharedPtr<SWindow> Window = ViewportClient->GetWindow();
			const TSharedPtr<SViewport> ViewportWidget = ViewportClient->GetGameViewportWidget();
			if (!Window.IsValid() || !ViewportWidget.IsValid() || !EnsureWindowReader())
			{
				Waiting.LastCause = TEXT("the viewport is in no window whose present can be read");
				continue;
			}
			if (!HasRoomToRead(Waiting))
			{
				continue;
			}
			EnsureRing();
			// The reader copies only this engine frame's present, so the clocks read here are the pixels' own.
			StampClocks(Waiting, ViewportClient->GetWorld());
			// Its slot is taken at the present: a window that presents nothing must hold none.
			WindowReader->Request(*Window, *ViewportWidget, GFrameCounter, Waiting.Key, Ring.ToSharedRef(),
				FPlayCheckWindowFrameReader::EReserve::AtPresent);
			Waiting.Stage = FPending::EStage::WaitingForPresent;
			continue;
		}
		const FIntPoint Size = RenderedViewport->GetRenderTargetTextureSizeXY();
		if (Size.X <= 0 || Size.Y <= 0)
		{
			Waiting.LastCause = FString::Printf(TEXT("its render target was %dx%d"), Size.X, Size.Y);
			continue;
		}
		if (!ReserveSlot(Waiting))
		{
			continue;
		}
		StampClocks(Waiting, ViewportClient->GetWorld());
		FPlayCheckReadbackTag Tag;
		Tag.Key = Waiting.Key;
		// Behind this draw's scene and canvas commands and before its EndRenderFrame, so the pixels are this draw's. The viewport
		// outlives the command: destroying it flushes rendering commands first.
		ENQUEUE_RENDER_COMMAND(PlayCheckScreenshotViewport)(
			[CopyRing = Ring.ToSharedRef(), RenderedViewport, Size, Tag = MoveTemp(Tag)](FRHICommandListImmediate& RHICmdList) mutable
			{
				// The viewport's own target, or in -game the window's backbuffer.
				const FTextureRHIRef Source = RenderedViewport->GetRenderTargetTexture();
				UE::PlayCheck::ScreenshotPrivate::CopyOrFail_RenderThread(*CopyRing, RHICmdList, Source.GetReference(), FIntRect(FIntPoint::ZeroValue, Size),
					MoveTemp(Tag));
			});
		Waiting.BeginReadback(FPlatformTime::Seconds());
	}
}

void FPlayCheckScreenshots::Tick()
{
	check(IsInGameThread());
	const double NowSeconds = FPlatformTime::Seconds();
	if (Pending.IsEmpty())
	{
		// Nothing is in flight, so no render command holds the ring; its staging textures go with it.
		if (bOwnsRing && Ring.IsValid() && NowSeconds - LastBusySeconds > IdleRingSeconds && Ring->GetOutstandingCount() == 0)
		{
			Ring.Reset();
		}
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(PlayCheckScreenshots_Tick);
	LastBusySeconds = NowSeconds;
	CopyRenderTargets();
	CollectWindowFailures();
	CollectReadbacks();
	CollectEncodes();
	ExpireWaiting(NowSeconds);
	ExpireReadbacks(NowSeconds);
	CompleteFinished();
}

void FPlayCheckScreenshots::CopyRenderTargets()
{
	using namespace UE::PlayCheck::ScreenshotPrivate;
	for (int32 Index = 0; Index < Pending.Num();)
	{
		FPending& Waiting = *Pending[Index];
		if (Waiting.Stage != FPending::EStage::WaitingForDraw || Waiting.Request.Source != EPlayCheckScreenshotSource::RenderTarget)
		{
			++Index;
			continue;
		}
		UTextureRenderTarget2D* const RenderTarget = Waiting.Request.RenderTarget.Get();
		if (RenderTarget == nullptr)
		{
			Finish(Index, TEXT("its render target was destroyed before it was read"));
			continue;
		}
		FTextureRenderTargetResource* const Resource = RenderTarget->GameThread_GetRenderTargetResource();
		if (Resource == nullptr && !FApp::CanEverRender())
		{
			// No later frame gives it one.
			Finish(Index, FString(GUsingNullRHI ? TEXT("the null RHI reads nothing back") : TEXT("this process never renders, so the render target has no pixels")));
			continue;
		}
		++Index;
		++Waiting.Draws;
		if (Resource == nullptr)
		{
			Waiting.LastCause = TEXT("the render target has no render resource");
			continue;
		}
		if (!ReserveSlot(Waiting))
		{
			continue;
		}
		StampClocks(Waiting, Waiting.Request.ClockWorld.Get());
		// What the engine writes into the target follows its display gamma: at 1 it is linear colour, which an sRGB texture
		// encodes as it is written; at any other it is already encoded for display.
		Waiting.bLinearTarget = FMath::IsNearlyEqual(RenderTarget->GetDisplayGamma(), 1.0f)
			&& (RenderTarget->GetFormat() == PF_FloatRGBA || !RenderTarget->IsSRGB());
		FPlayCheckReadbackTag Tag;
		Tag.Key = Waiting.Key;
		// Behind every draw this engine frame enqueued into the target. The resource outlives the command: its release is a
		// render command enqueued after this one.
		ENQUEUE_RENDER_COMMAND(PlayCheckScreenshotRenderTarget)(
			[CopyRing = Ring.ToSharedRef(), Resource, Tag = MoveTemp(Tag)](FRHICommandListImmediate& RHICmdList) mutable
			{
				FRHITexture* Texture = Resource->GetRenderTargetTexture().GetReference();
				// A readback cannot take a multisampled texture: its resolved copy, the one a material samples.
				if (Texture != nullptr && Texture->IsMultisampled())
				{
					Texture = Resource->TextureRHI.GetReference();
				}
				const FIntPoint Size = Texture != nullptr ? Texture->GetSizeXY() : FIntPoint::ZeroValue;
				CopyOrFail_RenderThread(*CopyRing, RHICmdList, Texture, FIntRect(FIntPoint::ZeroValue, Size), MoveTemp(Tag));
			});
		Waiting.BeginReadback(FPlatformTime::Seconds());
	}
}

void FPlayCheckScreenshots::CollectWindowFailures()
{
	if (!WindowReader.IsValid())
	{
		return;
	}
	TArray<FPlayCheckWindowFrame> Failures;
	WindowReader->Harvest(Failures);
	for (const FPlayCheckWindowFrame& Failure : Failures)
	{
		// Its viewport's next draw asks again.
		if (FPending* const Waiting = FindPending(Failure.Key))
		{
			Waiting->Stage = FPending::EStage::WaitingForDraw;
			Waiting->LastCause = Failure.Error;
		}
	}
}

void FPlayCheckScreenshots::CollectReadbacks()
{
	if (!Ring.IsValid())
	{
		return;
	}
	// Lands copies while no draw polls the ring.
	Ring->Poll();
	TArray<FPlayCheckReadbackFrame> Frames;
	Ring->Harvest(Frames);
	for (FPlayCheckReadbackFrame& Frame : Frames)
	{
		const int32 Index = Pending.IndexOfByPredicate([&Frame](const TUniquePtr<FPending>& Candidate) { return Candidate->Key == Frame.Tag.Key; });
		if (Index == INDEX_NONE)
		{
			// A request that already failed, or a test's own copy through the ring it lent.
			continue;
		}
		FPending& Waiting = *Pending[Index];
		if (!Frame.HasPixels())
		{
			Finish(Index, FString::Printf(TEXT("its readback failed: %s"), *Frame.Error));
			continue;
		}
		if (!UE::PlayCheck::IsConvertedSurfaceFormat(Frame.Format))
		{
			Finish(Index, FString::Printf(TEXT("its pixels are %s, which has no conversion to 8-bit BGRA"), GPixelFormats[Frame.Format].Name));
			continue;
		}
		Waiting.Shot.Size = Frame.Size;
		Waiting.Stage = FPending::EStage::Encoding;
		// A viewport or a window is written as a capture writes its frames: only half-float colour is linear.
		const bool bLinear = Waiting.Request.Source == EPlayCheckScreenshotSource::RenderTarget ? Waiting.bLinearTarget : Frame.Format == PF_FloatRGBA;
		// Converting and compressing a full frame takes tens of milliseconds.
		IImageWrapperModule* const ImageWrapperModule = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
		Waiting.Encode = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[ImageWrapperModule, SurfaceBytes = MoveTemp(Frame.SurfaceBytes), Format = Frame.Format, Size = Frame.Size, bLinear,
				PngPath = Waiting.Request.PngPath]() mutable -> FString
			{
				return UE::PlayCheck::ScreenshotPrivate::WritePng(*ImageWrapperModule, SurfaceBytes, Format, Size, bLinear, PngPath);
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
	}
}

void FPlayCheckScreenshots::CollectEncodes()
{
	for (int32 Index = 0; Index < Pending.Num();)
	{
		FPending& Waiting = *Pending[Index];
		if (Waiting.Stage != FPending::EStage::Encoding || !Waiting.Encode.IsCompleted())
		{
			++Index;
			continue;
		}
		Finish(Index, FString(Waiting.Encode.GetResult()));
	}
}

void FPlayCheckScreenshots::ExpireWaiting(const double NowSeconds)
{
	for (int32 Index = 0; Index < Pending.Num();)
	{
		FPending& Waiting = *Pending[Index];
		const UGameViewportClient* const ViewportClient = Waiting.Request.ViewportClient.Get();
		const bool bViewportGone = Waiting.Request.Source != EPlayCheckScreenshotSource::RenderTarget
			&& (ViewportClient == nullptr || ViewportClient->Viewport == nullptr);
		if (Waiting.HoldsPixels() || (!bViewportGone && NowSeconds - Waiting.RequestSeconds < Waiting.Request.TimeoutSeconds))
		{
			++Index;
			continue;
		}
		if (Waiting.Stage == FPending::EStage::WaitingForPresent && !WindowReader->Cancel(Waiting.Key))
		{
			// A present the reader no longer holds was copied, or failed, since this tick collected: its frame or its failure
			// comes back on a later one, and a copy that does not is bounded from here.
			Waiting.BeginReadback(NowSeconds);
			++Index;
			continue;
		}
		Finish(Index, bViewportGone ? FString(TEXT("its viewport closed before it was read")) : Waiting.DescribeTimeout());
	}
}

void FPlayCheckScreenshots::ExpireReadbacks(const double NowSeconds)
{
	for (int32 Index = 0; Index < Pending.Num();)
	{
		FPending& Waiting = *Pending[Index];
		// Ticks as well as seconds: after a long hitch the copy lands on one of the next ticks.
		if (Waiting.Stage == FPending::EStage::ReadingBack && ++Waiting.ReadbackTicks > MaxReadbackTicks
			&& NowSeconds - Waiting.CopySeconds > MaxReadbackSeconds)
		{
			// Its slot stays taken until the copy lands.
			Finish(Index, FString::Printf(TEXT("its copy did not come back from the GPU in %.1f s"), NowSeconds - Waiting.CopySeconds));
			continue;
		}
		++Index;
	}
}

FPlayCheckScreenshots::FPending* FPlayCheckScreenshots::FindPending(const FString& Key)
{
	const TUniquePtr<FPending>* const Found = Pending.FindByPredicate([&Key](const TUniquePtr<FPending>& Candidate) { return Candidate->Key == Key; });
	return Found != nullptr ? Found->Get() : nullptr;
}

void FPlayCheckScreenshots::Finish(const int32 Index, FString Error)
{
	TUniquePtr<FPending> Done = MoveTemp(Pending[Index]);
	Pending.RemoveAt(Index);
	if (!Error.IsEmpty())
	{
		// No pixels, so no draw to name: the clocks of an attempt that gave none are not the screenshot's.
		FPlayCheckScreenshot Failed;
		Failed.PngPath = MoveTemp(Done->Shot.PngPath);
		Failed.Source = Done->Shot.Source;
		Done->Shot = MoveTemp(Failed);
	}
	Done->Shot.Error = MoveTemp(Error);
	Finished.Add(MoveTemp(Done));
}

void FPlayCheckScreenshots::CompleteFinished()
{
	// Moved out first: a continuation may request again.
	TArray<TUniquePtr<FPending>> Completing = MoveTemp(Finished);
	Finished.Reset();
	for (const TUniquePtr<FPending>& Done : Completing)
	{
		const FPlayCheckScreenshot& Shot = Done->Shot;
		if (Shot.IsOk())
		{
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckScreenshots: wrote %ls -- %dx%d, engine frame %lld, %.0f ms after it was asked for",
				*Shot.PngPath, Shot.Size.X, Shot.Size.Y, Shot.EngineFrame, (FPlatformTime::Seconds() - Done->RequestSeconds) * 1000.0);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Log, "FPlayCheckScreenshots: no screenshot for %ls -- %ls", *Shot.PngPath, *Shot.Error);
		}
		Done->Promise.SetValue(MoveTemp(Done->Shot));
	}
}
