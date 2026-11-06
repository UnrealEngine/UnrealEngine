// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckWindowFrameReader.h"
#include "PlayCheckModule.h"

#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SlateViewportProvider.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHIResources.h"

void UE::PlayCheck::ConvertSurfaceToBGRA(const void* const Src, const int32 SrcRowPitchInPixels, const int32 Width, const int32 Height,
	const EPixelFormat Format, TArray<FColor>& OutPixels)
{
	OutPixels.SetNumUninitialized(Width * Height);

	switch (Format)
	{
	case PF_B8G8R8A8:
	{
		const FColor* SrcRows = reinterpret_cast<const FColor*>(Src);
		for (int32 Y = 0; Y < Height; ++Y)
		{
			FMemory::Memcpy(&OutPixels[Y * Width], &SrcRows[Y * SrcRowPitchInPixels], Width * sizeof(FColor));
		}
		break;
	}
	case PF_R8G8B8A8:
	{
		for (int32 Y = 0; Y < Height; ++Y)
		{
			const uint8* SrcRow = reinterpret_cast<const uint8*>(Src) + (int64)Y * SrcRowPitchInPixels * 4;
			for (int32 X = 0; X < Width; ++X)
			{
				const uint8* P = SrcRow + X * 4;
				OutPixels[Y * Width + X] = FColor(P[0], P[1], P[2], P[3]); // R,G,B,A -> FColor(R,G,B,A) stores BGRA
			}
		}
		break;
	}
	case PF_A2B10G10R10:
	{
		for (int32 Y = 0; Y < Height; ++Y)
		{
			const uint32* SrcRow = reinterpret_cast<const uint32*>(Src) + (int64)Y * SrcRowPitchInPixels;
			for (int32 X = 0; X < Width; ++X)
			{
				const uint32 V = SrcRow[X];
				const uint8 R = static_cast<uint8>(((V >> 0) & 0x3FF) >> 2);
				const uint8 G = static_cast<uint8>(((V >> 10) & 0x3FF) >> 2);
				const uint8 B = static_cast<uint8>(((V >> 20) & 0x3FF) >> 2);
				OutPixels[Y * Width + X] = FColor(R, G, B, 255);
			}
		}
		break;
	}
	case PF_FloatRGBA:
	{
		for (int32 Y = 0; Y < Height; ++Y)
		{
			const FFloat16Color* SrcRow = reinterpret_cast<const FFloat16Color*>(Src) + (int64)Y * SrcRowPitchInPixels;
			for (int32 X = 0; X < Width; ++X)
			{
				const FLinearColor Linear(SrcRow[X].R.GetFloat(), SrcRow[X].G.GetFloat(), SrcRow[X].B.GetFloat(), 1.0f);
				OutPixels[Y * Width + X] = Linear.ToFColor(/*bSRGB=*/true);
			}
		}
		break;
	}
	default:
	{
		// Best-effort: assume a 4-byte BGRA layout. The caller logs this once (IsConvertedSurfaceFormat).
		const FColor* SrcRows = reinterpret_cast<const FColor*>(Src);
		for (int32 Y = 0; Y < Height; ++Y)
		{
			FMemory::Memcpy(&OutPixels[Y * Width], &SrcRows[Y * SrcRowPitchInPixels], Width * sizeof(FColor));
		}
		break;
	}
	}
}

bool UE::PlayCheck::IsConvertedSurfaceFormat(const EPixelFormat Format)
{
	return Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8 || Format == PF_A2B10G10R10 || Format == PF_FloatRGBA;
}

int32 UE::PlayCheck::GetSurfaceBytesPerPixel(const EPixelFormat Format)
{
	return Format == PF_FloatRGBA ? 8 : 4;
}

FPlayCheckWindowFrameReader::~FPlayCheckWindowFrameReader()
{
	if (bStarted)
	{
		TArray<FPlayCheckWindowFrame> Dropped;
		Stop(/*bWaitForInFlight=*/false, Dropped);
	}
}

bool FPlayCheckWindowFrameReader::Start()
{
	check(IsInGameThread());
	check(!bStarted);
	if (!FSlateApplication::IsInitialized())
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckWindowFrameReader::Start: Slate is not initialized -- no window's presents can be read");
		return false;
	}
	FSlateRenderer* const Renderer = FSlateApplication::Get().GetRenderer();
	check(Renderer);
	WindowBeingDestroyedHandle = FSlateApplication::Get().OnWindowBeingDestroyed().AddRaw(this, &FPlayCheckWindowFrameReader::OnWindowBeingDestroyed);
	bStarted = true;
	// Added on the render thread, where the delegate is broadcast, for the same reason Stop removes it there.
	ENQUEUE_RENDER_COMMAND(PlayCheckWindowFrameReaderAddHook)(
		[this, Renderer](FRHICommandListImmediate& /*RHICmdList*/)
		{
			BackBufferReadyHandle = Renderer->OnBackBufferReadyToPresent().AddRaw(this, &FPlayCheckWindowFrameReader::OnBackBufferReady);
		});
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckWindowFrameReader: reading frames from presented backbuffers");
	return true;
}

void FPlayCheckWindowFrameReader::Request(const SWindow& Window, const SViewport& ViewportWidget, const uint64 EngineFrame, const FString& Key)
{
	check(IsInGameThread());
	check(bStarted);
	// Paint space is the window's own pixel space, which is the space its backbuffer is drawn in.
	const FGeometry& Geometry = ViewportWidget.GetPaintSpaceGeometry();
	const FVector2f Position = Geometry.GetAbsolutePosition();
	const FVector2f Size = Geometry.GetAbsoluteSize();
	const FIntPoint Min(FMath::RoundToInt(Position.X), FMath::RoundToInt(Position.Y));
	FRequest NewRequest;
	NewRequest.Window = &Window;
	NewRequest.Rect = FIntRect(Min, Min + FIntPoint(FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y)));
	NewRequest.EngineFrame = EngineFrame;
	NewRequest.RequestSeconds = FPlatformTime::Seconds();
	NewRequest.Key = Key;
	UE_LOGF(LogPlayCheck, Verbose, "FPlayCheckWindowFrameReader: %ls asks for window %p's region %ls on engine frame %llu",
		*Key, &Window, *NewRequest.Rect.ToString(), EngineFrame);
	FScopeLock ScopeLock(&Lock);
	Requests.Add(MoveTemp(NewRequest));
}

void FPlayCheckWindowFrameReader::OnBackBufferReady(SWindow& Window, ISlateViewportProvider& ViewportProvider)
{
	check(IsInRenderingThread());
	FRHITexture* const BackBuffer = ViewportProvider.GetBackBufferResource();
	if (BackBuffer != nullptr)
	{
		const uint64 PresentedFrame = GFrameCounterRenderThread;
		const FIntPoint Extent = BackBuffer->GetSizeXY();
		const EPixelFormat Format = BackBuffer->GetFormat();
		FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
		bool bBackBufferMoved = false;
		// Held across the copies, so a request taken from Requests is in InFlightReads or Finished before GetOutstandingCount
		// can look: a flush must never see it counted nowhere.
		FScopeLock ScopeLock(&Lock);
		for (int32 RequestIndex = 0; RequestIndex < Requests.Num();)
		{
			FRequest& DueRequest = Requests[RequestIndex];
			if (DueRequest.Window != &Window || PresentedFrame < DueRequest.EngineFrame)
			{
				++RequestIndex;
				continue;
			}
			FIntRect Rect = DueRequest.Rect;
			Rect.Clip(FIntRect(FIntPoint::ZeroValue, Extent));
			if (PresentedFrame != DueRequest.EngineFrame)
			{
				// Its own frame's paint never presented. A later one shows other pixels than the frame's readings describe,
				// and PlayCheck's overlays are back in it.
				AddFailure(DueRequest.Key, FString::Printf(TEXT("its window did not present engine frame %llu (the next present was frame %llu)"),
					DueRequest.EngineFrame, PresentedFrame));
			}
			else if (DueRequest.Rect.Width() - Rect.Width() > MaxClippedPixels || DueRequest.Rect.Height() - Rect.Height() > MaxClippedPixels)
			{
				// A frame cut short would differ in size from the run's others; a pixel or two lost to rounding is not.
				AddFailure(DueRequest.Key, FString::Printf(TEXT("its viewport's region %s is not inside the window's %dx%d backbuffer"),
					*DueRequest.Rect.ToString(), Extent.X, Extent.Y));
			}
			else if (Rect.Width() <= 0 || Rect.Height() <= 0)
			{
				// EnqueueCopy reads an empty size as the whole backbuffer.
				AddFailure(DueRequest.Key, FString::Printf(TEXT("its viewport's region %s is empty"), *DueRequest.Rect.ToString()));
			}
			else
			{
				// EnqueueCopy transitions only its staging texture; the backbuffer arrives in Present, which a copy may not read.
				if (!bBackBufferMoved)
				{
					RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::CopySrc));
					bBackBufferMoved = true;
				}
				FInFlightRead& Read = InFlightReads.AddDefaulted_GetRef();
				Read.Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("PlayCheckWindowFrame"));
				Read.Readback->EnqueueCopy(RHICmdList, BackBuffer, FIntVector(Rect.Min.X, Rect.Min.Y, 0), 0, FIntVector(Rect.Width(), Rect.Height(), 1));
				Read.Key = MoveTemp(DueRequest.Key);
				Read.Size = Rect.Size();
				Read.Format = Format;
				InFlightCount.store(InFlightReads.Num());
			}
			Requests.RemoveAt(RequestIndex);
		}
		// Handed back in Present before Slate presents it.
		if (bBackBufferMoved)
		{
			RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::Present));
		}
	}
	HarvestReadbacks_RenderThread();
}

void FPlayCheckWindowFrameReader::HarvestReadbacks_RenderThread()
{
	check(IsInRenderingThread());
	// The GPU finishes copies in submission order, so the ready ones are a prefix.
	int32 Harvested = 0;
	while (Harvested < InFlightReads.Num() && InFlightReads[Harvested].Readback->IsReady())
	{
		FInFlightRead& Read = InFlightReads[Harvested];
		++Harvested;
		FPlayCheckWindowFrame Frame;
		Frame.Key = MoveTemp(Read.Key);
		Frame.Size = Read.Size;
		Frame.Format = Read.Format;
		int32 RowPitchInPixels = 0;
		const void* const Data = Read.Readback->Lock(RowPitchInPixels);
		if (Data == nullptr || RowPitchInPixels < Read.Size.X)
		{
			if (Data != nullptr)
			{
				Read.Readback->Unlock();
			}
			Frame.Error = FString::Printf(TEXT("its staging copy could not be read (row pitch %d for %d pixels)"), RowPitchInPixels, Read.Size.X);
		}
		else
		{
			if (!UE::PlayCheck::IsConvertedSurfaceFormat(Read.Format) && !bUnconvertedFormatLogged)
			{
				bUnconvertedFormatLogged = true;
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckWindowFrameReader: backbuffer format %ls has no conversion -- frames read it as 4-byte BGRA and may be garbage",
					GPixelFormats[Read.Format].Name);
			}
			// Rows packed tight; the conversion runs off the render thread.
			const int64 BytesPerPixel = UE::PlayCheck::GetSurfaceBytesPerPixel(Read.Format);
			const int64 RowBytes = static_cast<int64>(Read.Size.X) * BytesPerPixel;
			const int64 PitchBytes = static_cast<int64>(RowPitchInPixels) * BytesPerPixel;
			check(RowBytes * Read.Size.Y <= MAX_int32);
			Frame.SurfaceBytes.SetNumUninitialized(static_cast<int32>(RowBytes * Read.Size.Y));
			const uint8* const SourceBytes = static_cast<const uint8*>(Data);
			for (int32 Row = 0; Row < Read.Size.Y; ++Row)
			{
				FMemory::Memcpy(Frame.SurfaceBytes.GetData() + Row * RowBytes, SourceBytes + Row * PitchBytes, RowBytes);
			}
			Read.Readback->Unlock();
		}
		FScopeLock ScopeLock(&Lock);
		Finished.Add(MoveTemp(Frame));
	}
	if (Harvested > 0)
	{
		InFlightReads.RemoveAt(0, Harvested);
		InFlightCount.store(InFlightReads.Num());
	}
}

void FPlayCheckWindowFrameReader::OnWindowBeingDestroyed(const SWindow& Window)
{
	check(IsInGameThread());
	FScopeLock ScopeLock(&Lock);
	for (int32 RequestIndex = Requests.Num() - 1; RequestIndex >= 0; --RequestIndex)
	{
		if (Requests[RequestIndex].Window == &Window)
		{
			AddFailure(Requests[RequestIndex].Key, TEXT("its window closed before presenting it"));
			Requests.RemoveAt(RequestIndex);
		}
	}
}

void FPlayCheckWindowFrameReader::AddFailure(const FString& Key, const FString& Error)
{
	FPlayCheckWindowFrame& Failure = Finished.AddDefaulted_GetRef();
	Failure.Key = Key;
	Failure.Error = Error;
}

void FPlayCheckWindowFrameReader::Harvest(TArray<FPlayCheckWindowFrame>& OutFrames)
{
	check(IsInGameThread());
	if (bStarted && InFlightCount.load() > 0)
	{
		// A window that stops presenting would otherwise leave its copies unread until another present.
		ENQUEUE_RENDER_COMMAND(PlayCheckWindowFrameReaderHarvest)(
			[this](FRHICommandListImmediate& /*RHICmdList*/)
			{
				HarvestReadbacks_RenderThread();
			});
	}
	const double NowSeconds = FPlatformTime::Seconds();
	FScopeLock ScopeLock(&Lock);
	for (int32 RequestIndex = Requests.Num() - 1; RequestIndex >= 0; --RequestIndex)
	{
		const FRequest& WaitingRequest = Requests[RequestIndex];
		const uint64 FramesWaited = GFrameCounter > WaitingRequest.EngineFrame ? GFrameCounter - WaitingRequest.EngineFrame : 0;
		const double SecondsWaited = NowSeconds - WaitingRequest.RequestSeconds;
		if (FramesWaited > MaxFramesWithoutPresent && SecondsWaited > MaxSecondsWithoutPresent)
		{
			AddFailure(WaitingRequest.Key, FString::Printf(
				TEXT("its window presented nothing for %llu engine frames and %.1f s (minimized, hidden or not drawn)"), FramesWaited, SecondsWaited));
			Requests.RemoveAt(RequestIndex);
		}
	}
	OutFrames.Append(MoveTemp(Finished));
	Finished.Reset();
}

int32 FPlayCheckWindowFrameReader::GetOutstandingCount() const
{
	FScopeLock ScopeLock(&Lock);
	return Requests.Num() + Finished.Num() + InFlightCount.load();
}

void FPlayCheckWindowFrameReader::Stop(const bool bWaitForInFlight, TArray<FPlayCheckWindowFrame>& OutFrames)
{
	check(IsInGameThread());
	if (!bStarted)
	{
		return;
	}
	bStarted = false;
	FSlateRenderer* Renderer = nullptr;
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnWindowBeingDestroyed().Remove(WindowBeingDestroyedHandle);
		Renderer = FSlateApplication::Get().GetRenderer();
	}
	WindowBeingDestroyedHandle.Reset();
	// Removed on the render thread, where the delegate is broadcast: an edit from this thread could change its invocation list
	// mid-broadcast.
	ENQUEUE_RENDER_COMMAND(PlayCheckWindowFrameReaderStop)(
		[this, Renderer, bWaitForInFlight](FRHICommandListImmediate& RHICmdList)
		{
			if (Renderer != nullptr)
			{
				Renderer->OnBackBufferReadyToPresent().Remove(BackBufferReadyHandle);
			}
			BackBufferReadyHandle.Reset();
			if (bWaitForInFlight && !InFlightReads.IsEmpty())
			{
				// The render thread being flushed does not mean the GPU has run the copies.
				RHICmdList.SubmitAndBlockUntilGPUIdle();
				HarvestReadbacks_RenderThread();
			}
			FScopeLock ScopeLock(&Lock);
			for (FInFlightRead& Read : InFlightReads)
			{
				AddFailure(Read.Key, bWaitForInFlight
					? TEXT("its copy was still not read back once the GPU was idle")
					: TEXT("the capture ended before it was read back"));
			}
			InFlightReads.Reset();
			InFlightCount.store(0);
		});
	FlushRenderingCommands();
	FScopeLock ScopeLock(&Lock);
	for (const FRequest& WaitingRequest : Requests)
	{
		AddFailure(WaitingRequest.Key, TEXT("the capture ended before its window presented it"));
	}
	Requests.Reset();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckWindowFrameReader: stopped, handing out %d frame(s) and failure(s)", Finished.Num());
	OutFrames.Append(MoveTemp(Finished));
	Finished.Reset();
}
