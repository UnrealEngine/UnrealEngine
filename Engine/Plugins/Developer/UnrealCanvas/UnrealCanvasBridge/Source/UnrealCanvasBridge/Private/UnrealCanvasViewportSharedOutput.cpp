// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasViewportSharedOutput.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"

#if WITH_UNREALCANVAS_SHARED_MEMORY_MEDIA
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MediaCapture.h"
#include "UnrealCanvasBridgeModule.h"
#include "UnrealCanvasGBufferCapture.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneCaptureService.h"
#include "SharedMemoryMediaOutput.h"
#include "UObject/Package.h"
#endif

FUnrealCanvasViewportSharedOutput::FUnrealCanvasViewportSharedOutput() = default;

FUnrealCanvasViewportSharedOutput::~FUnrealCanvasViewportSharedOutput() = default;

FString FUnrealCanvasViewportSharedOutput::GetDefaultUniqueName()
{
	// A process id alone can name a stream an exited editor published, once a new process is given that id.
	static const FString Salt = FGuid::NewGuid().ToString(EGuidFormats::Base36Encoded);
	return FString::Printf(TEXT("UnrealCanvasViewport.%u.%s"), FPlatformProcess::GetCurrentProcessId(), *Salt);
}

#if WITH_UNREALCANVAS_SHARED_MEMORY_MEDIA

namespace UE::UnrealCanvasViewportSharedOutput::Private
{
	static constexpr EPixelFormat SharedPixelFormat = PF_B8G8R8A8;

	/** How long a capture that failed waits before it starts again at the same size. */
	static constexpr double CaptureRetrySeconds = 2.0;

	static TAutoConsoleVariable<bool> CVarCrossGpu(
		TEXT("UnrealCanvas.Viewport.SharedMemoryCrossGpu"), false,
		TEXT("Share the viewport frames in cross-adapter textures, for a receiver on another GPU. Off keeps the GPU's ")
		TEXT("own texture layout, which is faster but needs both processes on the same GPU. Read when the stream starts."));
}

bool FUnrealCanvasViewportSharedOutput::IsSupported()
{
	if (!GDynamicRHI)
	{
		return false;
	}
	const ERHIInterfaceType Type = RHIGetInterfaceType();
	return Type == ERHIInterfaceType::D3D12 || Type == ERHIInterfaceType::Vulkan || Type == ERHIInterfaceType::Metal;
}

void FUnrealCanvasViewportSharedOutput::Start(const FString& InUniqueName)
{
	using namespace UE::UnrealCanvasViewportSharedOutput::Private;

	const bool bCrossGpu = CVarCrossGpu.GetValueOnGameThread();
	// A stream restart that shares again under the same name keeps the capture, so receivers keep their textures.
	if (bStarted && InUniqueName == UniqueName && Output->bCrossGpu == bCrossGpu)
	{
		return;
	}

	Stop();

	// One output and capture serve every stream: a capture that is let go keeps its GPU resources until garbage
	// collection, and streams restart on every resolution or pass change.
	if (!Output.IsValid())
	{
		Output.Reset(NewObject<USharedMemoryMediaOutput>(GetTransientPackage(), NAME_None, RF_Transient));
		// The capture is opaque and receivers draw it blended: inverted, it would draw nothing.
		Output->bInvertAlpha = false;
		// A viewer that is throttled, hidden or closed must never slow this editor down.
		Output->bWaitForReceivers = false;
		Capture.Reset(Output->CreateMediaCapture());
	}

	// Both are read when the capture starts, at the first frame.
	UniqueName = InUniqueName;
	Output->UniqueName = UniqueName;
	Output->bCrossGpu = bCrossGpu;

	bStarted = true;
	CaptureSize.store(FIntPoint::ZeroValue);
	FrameSize.store(FIntPoint::ZeroValue);
	FailedSize = FIntPoint::ZeroValue;

	FSceneCaptureService::Get().SetColorSink(MakeShared<FUnrealCanvasGBufferCapture::FColorSink, ESPMode::ThreadSafe>(
		[WeakThis = AsWeak()](FRDGBuilder& GraphBuilder, FRDGTextureRef ColorTexture)
		{
			if (const TSharedPtr<FUnrealCanvasViewportSharedOutput, ESPMode::ThreadSafe> This = WeakThis.Pin())
			{
				This->Capture_RenderThread(GraphBuilder, ColorTexture);
			}
		}));

	UE_LOGF(LogUnrealCanvasBridge, Log, "[UnrealCanvasViewportSharedOutput] Sharing viewport frames as '%ls' (cross-GPU %ls)",
		*UniqueName, Output->bCrossGpu ? TEXT("on") : TEXT("off"));
}

void FUnrealCanvasViewportSharedOutput::Stop()
{
	if (!IsStarted())
	{
		return;
	}

	FSceneCaptureService::Get().SetColorSink(nullptr);
	// A frame already on the render thread can still reach the capture.
	FlushRenderingCommands();

	Capture->StopCapture(false);
	bStarted = false;
	CaptureSize.store(FIntPoint::ZeroValue);
	FrameSize.store(FIntPoint::ZeroValue);

	UE_LOGF(LogUnrealCanvasBridge, Log, "[UnrealCanvasViewportSharedOutput] Stopped sharing '%ls'", *UniqueName);
}

void FUnrealCanvasViewportSharedOutput::Tick()
{
	using namespace UE::UnrealCanvasViewportSharedOutput::Private;

	if (!bStarted)
	{
		return;
	}

	const FIntPoint Size = FrameSize.load(std::memory_order_relaxed);
	const double Now = FPlatformTime::Seconds();
	// A capture that went into error (a shared texture it could not make) takes no more frames: it is started
	// again, as one that failed to start is, after a pause.
	if (Size == CaptureSize.load(std::memory_order_relaxed) && Capture->GetState() == EMediaCaptureState::Error)
	{
		UE_LOGF(LogUnrealCanvasBridge, Warning, "[UnrealCanvasViewportSharedOutput] '%ls' capture failed at %dx%d", *UniqueName, Size.X, Size.Y);
		CaptureSize.store(FIntPoint::ZeroValue, std::memory_order_release);
		FailedSize = Size;
		FailedAt = Now;
	}
	if (Size.X <= 0 || Size.Y <= 0 || Size == CaptureSize.load(std::memory_order_relaxed)
		|| (Size == FailedSize && Now - FailedAt < CaptureRetrySeconds))
	{
		return;
	}
	const bool bRetry = Size == FailedSize;

	FRHICaptureResourceDescription Description;
	Description.ResourceSize = Size;
	Description.PixelFormat = SharedPixelFormat;

	FMediaCaptureOptions Options;
	// Frames come only when the viewport draws, so the capture's own frame skipping has nothing to protect.
	Options.bSkipFrameWhenRunningExpensiveTasks = false;
	Options.OverrunAction = EMediaCaptureOverrunAction::Skip;

	// The shared textures have the frame's size, so a new size is a new capture, under new texture names that
	// receivers pick up on their own. Frames of the new size are skipped until it runs.
	if (Capture->CaptureRHITexture(Description, Options))
	{
		CaptureSize.store(Size, std::memory_order_release);
		FailedSize = FIntPoint::ZeroValue;
		UE_LOGF(LogUnrealCanvasBridge, Log, "[UnrealCanvasViewportSharedOutput] '%ls' frames are %dx%d", *UniqueName, Size.X, Size.Y);
	}
	else
	{
		CaptureSize.store(FIntPoint::ZeroValue, std::memory_order_release);
		FailedSize = Size;
		FailedAt = Now;
		UE_CLOGF(!bRetry, LogUnrealCanvasBridge, Warning, "[UnrealCanvasViewportSharedOutput] Could not share %dx%d frames as '%ls'",
			Size.X, Size.Y, *UniqueName);
	}
}

void FUnrealCanvasViewportSharedOutput::Capture_RenderThread(FRDGBuilder& GraphBuilder, FRDGTexture* ColorTexture)
{
	using namespace UE::UnrealCanvasViewportSharedOutput::Private;

	const FIntPoint Size = ColorTexture->Desc.Extent;
	FrameSize.store(Size, std::memory_order_relaxed);
	if (!Capture.IsValid() || Size != CaptureSize.load(std::memory_order_acquire))
	{
		return;
	}

	// The capture holds display-encoded color in a texture not marked sRGB, which receivers would read as linear and
	// show paler. A bitwise copy into a texture marked sRGB, then a draw that decodes and encodes again, shares the
	// same values marked sRGB.
	FRDGTextureRef SrgbColor = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Size, ColorTexture->Desc.Format, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_SRGB),
		TEXT("UnrealCanvasViewportSrgbColor"));
	AddCopyTexturePass(GraphBuilder, ColorTexture, SrgbColor);

	// The capture is RGBA8, which older SharedMemoryMedia players read as 10-bit. BGRA8 reads right in all of them.
	FRDGTextureRef SharedColor = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Size, SharedPixelFormat, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_SRGB),
		TEXT("UnrealCanvasViewportSharedColor"));
	AddDrawTexturePass(GraphBuilder, GetGlobalShaderMap(GMaxRHIShaderPlatform), SrgbColor, SharedColor, FRDGDrawTextureInfo());
	Capture->TryCaptureImmediate_RenderThread(GraphBuilder, SharedColor);
}

#else // WITH_UNREALCANVAS_SHARED_MEMORY_MEDIA

bool FUnrealCanvasViewportSharedOutput::IsSupported()
{
	return false;
}

void FUnrealCanvasViewportSharedOutput::Start(const FString& InUniqueName)
{
}

void FUnrealCanvasViewportSharedOutput::Stop()
{
}

void FUnrealCanvasViewportSharedOutput::Tick()
{
}

#endif // WITH_UNREALCANVAS_SHARED_MEMORY_MEDIA
