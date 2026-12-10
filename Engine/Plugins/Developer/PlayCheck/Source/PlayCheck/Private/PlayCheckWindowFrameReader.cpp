// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckWindowFrameReader.h"
#include "PlayCheckModule.h"
#include "PlayCheckReadbackRing.h"

#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SlateViewportProvider.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

#include "HAL/PlatformTime.h"
#include "Math/Float16Color.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResources.h"

void UE::PlayCheck::ConvertSurfaceToBGRA(const void* const Src, const int32 SrcRowPitchInPixels, const int32 Width, const int32 Height,
	const EPixelFormat Format, TArray<FColor>& OutPixels)
{
	OutPixels.SetNumUninitialized(Width * Height);
	ConvertSurfaceToBGRA(Src, SrcRowPitchInPixels, Width, Height, Format, OutPixels.GetData());
}

void UE::PlayCheck::ConvertSurfaceToBGRA(const void* const Src, const int32 SrcRowPitchInPixels, const int32 Width, const int32 Height,
	const EPixelFormat Format, FColor* const OutPixels)
{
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
		// Best-effort: assume a 4-byte BGRA layout.
		if (GetSurfaceBytesPerPixel(Format) != sizeof(FColor))
		{
			FMemory::Memzero(OutPixels, static_cast<SIZE_T>(Width) * Height * sizeof(FColor));
			break;
		}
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
	const FPixelFormatInfo& Info = GPixelFormats[Format];
	return Info.BlockSizeX == 1 && Info.BlockSizeY == 1 && Info.BlockBytes > 0 ? Info.BlockBytes : 4;
}

FPlayCheckWindowFrame FPlayCheckWindowFrame::FromReadback(FPlayCheckReadbackFrame&& Readback)
{
	FPlayCheckWindowFrame Frame;
	Frame.Key = MoveTemp(Readback.Tag.Key);
	Frame.SurfaceBytes = MoveTemp(Readback.SurfaceBytes);
	Frame.Format = Readback.Format;
	Frame.Size = Readback.Size;
	Frame.Error = MoveTemp(Readback.Error);
	return Frame;
}

FPlayCheckWindowFrameReader::~FPlayCheckWindowFrameReader()
{
	if (bStarted)
	{
		TArray<FPlayCheckWindowFrame> Dropped;
		Stop(Dropped);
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

void FPlayCheckWindowFrameReader::Request(const SWindow& Window, const SViewport& ViewportWidget, const uint64 EngineFrame, const FString& Key,
	const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe>& Ring, const EReserve Reserve)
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
	NewRequest.Ring = Ring;
	NewRequest.Reserve = Reserve;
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
		FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
		bool bBackBufferMoved = false;
		// Polled once the lock is released: a poll copies frames out, which the game thread must not wait behind.
		TArray<TSharedPtr<FPlayCheckReadbackRing, ESPMode::ThreadSafe>, TInlineAllocator<4>> RingsCopiedInto;
		// Held across the copies, so a request taken from Requests is in its ring or Finished before GetOutstandingCount can
		// look: a flush must never see it counted nowhere.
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
				AddFailure(DueRequest, FString::Printf(TEXT("its window did not present engine frame %llu (the next present was frame %llu)"),
					DueRequest.EngineFrame, PresentedFrame));
			}
			else if (DueRequest.Rect.Width() - Rect.Width() > MaxClippedPixels || DueRequest.Rect.Height() - Rect.Height() > MaxClippedPixels)
			{
				// A frame cut short would differ in size from the run's others; a pixel or two lost to rounding is not.
				AddFailure(DueRequest, FString::Printf(TEXT("its viewport's region %s is not inside the window's %dx%d backbuffer"),
					*DueRequest.Rect.ToString(), Extent.X, Extent.Y));
			}
			else if (Rect.Width() <= 0 || Rect.Height() <= 0)
			{
				// EnqueueCopy reads an empty size as the whole backbuffer.
				AddFailure(DueRequest, FString::Printf(TEXT("its viewport's region %s is empty"), *DueRequest.Rect.ToString()));
			}
			else if (DueRequest.Reserve == EReserve::AtPresent && DueRequest.Ring->TryReserve() != FPlayCheckReadbackRing::EReserveResult::Reserved)
			{
				AddFailure(DueRequest, TEXT("every readback of its ring was taken when its window presented"));
			}
			else
			{
				// The ring transitions only its staging texture; the backbuffer arrives in Present, which a copy may not read.
				if (!bBackBufferMoved)
				{
					RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::CopySrc));
					bBackBufferMoved = true;
				}
				FPlayCheckReadbackTag Tag;
				Tag.Key = MoveTemp(DueRequest.Key);
				Tag.Cookie = static_cast<int64>(PresentedFrame);
				DueRequest.Ring->EnqueueCopy_RenderThread(RHICmdList, BackBuffer, Rect, MoveTemp(Tag));
				RingsCopiedInto.AddUnique(DueRequest.Ring);
			}
			Requests.RemoveAt(RequestIndex);
		}
		ScopeLock.Unlock();
		// Handed back in Present before Slate presents it.
		if (bBackBufferMoved)
		{
			RHICmdList.Transition(FRHITransitionInfo(BackBuffer, ERHIAccess::Unknown, ERHIAccess::Present));
		}
		for (const TSharedPtr<FPlayCheckReadbackRing, ESPMode::ThreadSafe>& Ring : RingsCopiedInto)
		{
			Ring->Poll_RenderThread();
		}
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
			AddFailure(Requests[RequestIndex], TEXT("its window closed before presenting it"));
			Requests.RemoveAt(RequestIndex);
		}
	}
}

bool FPlayCheckWindowFrameReader::Cancel(const FString& Key)
{
	check(IsInGameThread());
	FScopeLock ScopeLock(&Lock);
	const int32 RequestIndex = Requests.IndexOfByPredicate([&Key](const FRequest& Waiting) { return Waiting.Key == Key; });
	if (RequestIndex == INDEX_NONE)
	{
		return false;
	}
	if (Requests[RequestIndex].Reserve == EReserve::ByCaller)
	{
		Requests[RequestIndex].Ring->CancelReservation();
	}
	Requests.RemoveAt(RequestIndex);
	return true;
}

void FPlayCheckWindowFrameReader::AddFailure(const FRequest& Failed, const FString& Error)
{
	FPlayCheckWindowFrame& Failure = Finished.AddDefaulted_GetRef();
	Failure.Key = Failed.Key;
	Failure.Error = Error;
	// A request that reserves at its present holds no slot until the copy that fills it.
	if (Failed.Reserve == EReserve::ByCaller)
	{
		Failed.Ring->CancelReservation();
	}
}

void FPlayCheckWindowFrameReader::Harvest(TArray<FPlayCheckWindowFrame>& OutFrames)
{
	check(IsInGameThread());
	const double NowSeconds = FPlatformTime::Seconds();
	FScopeLock ScopeLock(&Lock);
	// As the harvest began: expiring one request frees a slot, and the requests behind it are just as stale.
	TArray<const FPlayCheckReadbackRing*, TInlineAllocator<8>> FullRings;
	for (const FRequest& Request : Requests)
	{
		if (Request.Ring->IsFull())
		{
			FullRings.AddUnique(Request.Ring.Get());
		}
	}
	for (int32 RequestIndex = Requests.Num() - 1; RequestIndex >= 0; --RequestIndex)
	{
		const FRequest& WaitingRequest = Requests[RequestIndex];
		const uint64 FramesWaited = GFrameCounter > WaitingRequest.EngineFrame ? GFrameCounter - WaitingRequest.EngineFrame : 0;
		const double SecondsWaited = NowSeconds - WaitingRequest.RequestSeconds;
		// While the ring is full each later frame of its client is dropped, so the frame count is not waited for as well.
		if (SecondsWaited > MaxSecondsWithoutPresent && (FramesWaited > MaxFramesWithoutPresent || FullRings.Contains(WaitingRequest.Ring.Get())))
		{
			AddFailure(WaitingRequest, FString::Printf(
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
	return Requests.Num() + Finished.Num();
}

void FPlayCheckWindowFrameReader::Stop(TArray<FPlayCheckWindowFrame>& OutFrames)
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
		[this, Renderer](FRHICommandListImmediate& /*RHICmdList*/)
		{
			if (Renderer != nullptr)
			{
				Renderer->OnBackBufferReadyToPresent().Remove(BackBufferReadyHandle);
			}
			BackBufferReadyHandle.Reset();
		});
	FlushRenderingCommands();
	FScopeLock ScopeLock(&Lock);
	for (const FRequest& WaitingRequest : Requests)
	{
		AddFailure(WaitingRequest, TEXT("the capture ended before its window presented it"));
	}
	Requests.Reset();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckWindowFrameReader: stopped, handing out %d failure(s)", Finished.Num());
	OutFrames.Append(MoveTemp(Finished));
	Finished.Reset();
}
