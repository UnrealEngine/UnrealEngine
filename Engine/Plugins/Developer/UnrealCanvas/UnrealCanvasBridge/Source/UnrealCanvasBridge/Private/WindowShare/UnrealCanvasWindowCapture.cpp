// Copyright Epic Games, Inc. All Rights Reserved.

#include "WindowShare/UnrealCanvasWindowCapture.h"

#include "Containers/Map.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Hash/xxhash.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RHISurfaceDataConversion.h"
#include "Rendering/SlateRenderer.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Slate/SlateViewportProvider.h"
#include "Tasks/Task.h"
#include "Templates/UniquePtr.h"
#include "WindowShare/UnrealCanvasWindowStreamer.h"

#include <atomic>

namespace UE::UnrealCanvasBridge::WindowShare
{
	/** Copies of one window in flight at once: enough for the readback to lag the GPU by two frames. */
	static constexpr int32 SlotsPerWindow = 3;

	/** What ConvertRAWSurfaceDataToFColor reads; a back buffer is 8-bit BGRA, or 10-bit when HDR asks for it. */
	static bool IsConvertible(const EPixelFormat Format)
	{
		switch (Format)
		{
		case PF_B8G8R8A8:
		case PF_R8G8B8A8:
		case PF_A2B10G10R10:
		case PF_A2R10G10B10:
		case PF_FloatRGBA:
			return true;
		default:
			return false;
		}
	}

	struct FPixels
	{
		TArray<FColor> Pixels;
		FIntPoint Size = FIntPoint::ZeroValue;
	};
}

struct FUnrealCanvasWindowCapture::FShared : public TSharedFromThis<FUnrealCanvasWindowCapture::FShared, ESPMode::ThreadSafe>
{
	struct FSlot
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		EPixelFormat Format = PF_Unknown;
		FIntPoint Size = FIntPoint::ZeroValue;
		/** From the copy until the worker is done with the mapped copy. */
		bool bInUse = false;
		/** Copied and not yet mapped. */
		bool bCopyPending = false;
		double CopyTime = 0.0;
		/** The share frame this copy is composited into once converted: every host copy, and a popup's while its host
		 *  is not being drawn. */
		TOptional<FPlan> CompositePlan;
	};

	struct FRing
	{
		FSlot Slots[UE::UnrealCanvasBridge::WindowShare::SlotsPerWindow];

		bool IsInUse() const
		{
			for (const FSlot& Slot : Slots)
			{
				if (Slot.bInUse)
				{
					return true;
				}
			}
			return false;
		}
	};

	// Render thread only.
	TArray<FPlan> Plans;
	TMap<const SWindow*, TUniquePtr<FRing>> Rings;
	/** When each share's host was last copied. Slate draws only the modal (and tooltips, notifications) while one is
	 *  up, so a host can stop being drawn while the windows over it still change. */
	TMap<uint32, double> LastHostCopyTime;

	// Every planned window's latest pixels, written and read by worker tasks.
	FCriticalSection PixelsLock;
	TMap<const SWindow*, TSharedPtr<UE::UnrealCanvasBridge::WindowShare::FPixels, ESPMode::ThreadSafe>> LatestPixels;
	/** What the last composite with more than the host did with each layer, for the log. Under PixelsLock. */
	FString LastLayerReport;

	// Set on the game thread before the renderer is listened to, read by worker tasks.
	FOnFrame OnFrame;

	// Render thread: after Stop, a slot's readback is released as soon as nothing reads it.
	bool bStopped = false;

	/** Copies queued and not yet mapped, and whether a poll is queued on the render thread. */
	std::atomic<int32> PendingCopies{0};
	std::atomic<bool> bPollQueued{false};

	std::atomic<uint64> Copies{0};
	std::atomic<uint64> CopyMicros{0};
	std::atomic<uint64> Conversions{0};
	std::atomic<uint64> ConvertMicros{0};
	std::atomic<uint64> Composites{0};
	std::atomic<uint64> CompositeMicros{0};
	std::atomic<uint64> Skipped{0};

	static uint64 MicrosSince(double Start)
	{
		return static_cast<uint64>((FPlatformTime::Seconds() - Start) * 1.0e6);
	}

	void OnBackBufferReady(SWindow& Window, ISlateViewportProvider& ViewportProvider);
	void PollReadbacks();

	/** Submits queued GPU work when a copy has waited longer than a frame takes to finish. A Slate modal loop draws
	 *  windows but never ends an engine frame, and offscreen nothing presents, so the copies would wait until the
	 *  modal closes. */
	void SubmitIfStalled();
	std::atomic<uint64> StallSubmits{0};
	void SetPlans_RenderThread(TArray<FPlan>&& InPlans);
	/** Composites the plan's windows from their latest pixels; nothing until the host has some. */
	void Composite(const FPlan& Plan, double CopyTime);
};

void FUnrealCanvasWindowCapture::FShared::SetPlans_RenderThread(TArray<FPlan>&& InPlans)
{
	Plans = MoveTemp(InPlans);

	TSet<const SWindow*> Planned;
	for (const FPlan& Plan : Plans)
	{
		for (const FLayer& Layer : Plan.Layers)
		{
			Planned.Add(Layer.Window);
		}
	}
	for (auto It = Rings.CreateIterator(); It; ++It)
	{
		if (!Planned.Contains(It.Key()) && !It.Value()->IsInUse())
		{
			It.RemoveCurrent();
		}
	}
	FScopeLock Lock(&PixelsLock);
	for (auto It = LastHostCopyTime.CreateIterator(); It; ++It)
	{
		if (!Plans.ContainsByPredicate([ShareId = It.Key()](const FPlan& Plan) { return Plan.ShareId == ShareId; }))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = LatestPixels.CreateIterator(); It; ++It)
	{
		if (!Planned.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
}

void FUnrealCanvasWindowCapture::FShared::OnBackBufferReady(SWindow& Window, ISlateViewportProvider& ViewportProvider)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UnrealCanvas::WindowShareCopy);
	using namespace UE::UnrealCanvasBridge::WindowShare;
	check(IsInRenderingThread());
	const double Start = FPlatformTime::Seconds();

	PollReadbacks();

	const FPlan* OwningPlan = nullptr;
	bool bIsHost = false;
	for (const FPlan& Plan : Plans)
	{
		if (!Plan.bActive)
		{
			continue;
		}
		for (int32 Index = 0; Index < Plan.Layers.Num(); ++Index)
		{
			if (Plan.Layers[Index].Window == &Window)
			{
				OwningPlan = &Plan;
				bIsHost = Index == 0;
			}
		}
	}
	if (!OwningPlan)
	{
		return;
	}
	static constexpr double HostStaleSeconds = 0.1;
	const double* LastHostCopy = LastHostCopyTime.Find(OwningPlan->ShareId);
	const bool bComposites = bIsHost || !LastHostCopy || Start - *LastHostCopy > HostStaleSeconds;

	// Fetched every frame, never kept: the renderer makes a new texture whenever the window is resized.
	FRHITexture* BackBuffer = ViewportProvider.GetBackBufferResource();
	if (!BackBuffer || !IsConvertible(BackBuffer->GetFormat()))
	{
		return;
	}
	const FIntPoint Size = BackBuffer->GetSizeXY();
	if (Size.X <= 0 || Size.Y <= 0)
	{
		return;
	}

	TUniquePtr<FRing>& Ring = Rings.FindOrAdd(&Window);
	if (!Ring.IsValid())
	{
		Ring = MakeUnique<FRing>();
	}
	FSlot* Free = nullptr;
	for (FSlot& Slot : Ring->Slots)
	{
		if (!Slot.bInUse)
		{
			Free = &Slot;
			break;
		}
	}
	if (!Free)
	{
		// Every copy of this window is still on its way back: this frame is skipped.
		Skipped.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	if (!Free->Readback.IsValid() || Free->Format != BackBuffer->GetFormat() || Free->Size != Size)
	{
		Free->Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("UnrealCanvasWindowShare"));
		Free->Format = BackBuffer->GetFormat();
		Free->Size = Size;
	}

	{
		// Slate's own graph leaves the back buffer in Present; it goes back to that after the copy.
		FRDGBuilder GraphBuilder(FRHICommandListImmediate::Get(), RDG_EVENT_NAME("UnrealCanvasWindowShareCopy"));
		FRDGTextureRef Source = RegisterExternalTexture(GraphBuilder, BackBuffer, TEXT("UnrealCanvasWindowShareSource"));
		AddEnqueueCopyPass(GraphBuilder, Free->Readback.Get(), Source);
		GraphBuilder.SetTextureAccessFinal(Source, ERHIAccess::Present);
		GraphBuilder.Execute();
	}

	Free->bInUse = true;
	Free->bCopyPending = true;
	PendingCopies.fetch_add(1, std::memory_order_relaxed);
	Free->CopyTime = FPlatformTime::Seconds();
	if (bIsHost)
	{
		LastHostCopyTime.Add(OwningPlan->ShareId, Free->CopyTime);
	}
	if (bComposites)
	{
		Free->CompositePlan = *OwningPlan;
	}
	else
	{
		Free->CompositePlan.Reset();
	}
	Copies.fetch_add(1, std::memory_order_relaxed);
	CopyMicros.fetch_add(MicrosSince(Start), std::memory_order_relaxed);
}

void FUnrealCanvasWindowCapture::FShared::SubmitIfStalled()
{
	static constexpr double StalledSeconds = 0.01;
	const double Now = FPlatformTime::Seconds();
	for (const TPair<const SWindow*, TUniquePtr<FRing>>& Entry : Rings)
	{
		for (const FSlot& Slot : Entry.Value->Slots)
		{
			if (Slot.bCopyPending && Now - Slot.CopyTime > StalledSeconds)
			{
				FRHICommandListImmediate::Get().ImmediateFlush(EImmediateFlushType::DispatchToRHIThread, ERHISubmitFlags::SubmitToGPU);
				StallSubmits.fetch_add(1, std::memory_order_relaxed);
				return;
			}
		}
	}
}

void FUnrealCanvasWindowCapture::FShared::PollReadbacks()
{
	using namespace UE::UnrealCanvasBridge::WindowShare;

	for (TPair<const SWindow*, TUniquePtr<FRing>>& Entry : Rings)
	{
		const SWindow* Window = Entry.Key;
		for (FSlot& Slot : Entry.Value->Slots)
		{
			if (!Slot.bCopyPending || !Slot.Readback->IsReady())
			{
				continue;
			}
			Slot.bCopyPending = false;
			PendingCopies.fetch_sub(1, std::memory_order_relaxed);
			int32 RowPitchPixels = 0;
			const uint8* Mapped = static_cast<const uint8*>(Slot.Readback->Lock(RowPitchPixels));
			if (!Mapped || RowPitchPixels < Slot.Size.X)
			{
				Slot.Readback->Unlock();
				Slot.bInUse = false;
				continue;
			}

			// The worker reads the mapped copy in place; it is unlocked on the render thread once the worker is done,
			// before the slot is free for the next copy.
			const uint32 PitchBytes = static_cast<uint32>(RowPitchPixels) * GPixelFormats[Slot.Format].BlockBytes;
			FSlot* SlotPtr = &Slot;
			UE::Tasks::Launch(TEXT("UnrealCanvasWindowShareConvert"),
				[Shared = AsShared(), SlotPtr, Window, Mapped, PitchBytes, Format = Slot.Format, Size = Slot.Size,
					CopyTime = Slot.CopyTime, CompositePlan = Slot.CompositePlan]()
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(UnrealCanvas::WindowShareConvert);
					const double ConvertStart = FPlatformTime::Seconds();
					TSharedRef<FPixels, ESPMode::ThreadSafe> Pixels = MakeShared<FPixels, ESPMode::ThreadSafe>();
					Pixels->Size = Size;
					Pixels->Pixels.SetNumUninitialized(Size.X * Size.Y);
					const bool bConverted = ConvertRAWSurfaceDataToFColor(Format, Size.X, Size.Y, const_cast<uint8*>(Mapped), PitchBytes,
						Pixels->Pixels.GetData(), FReadSurfaceDataFlags());

					Shared->Conversions.fetch_add(1, std::memory_order_relaxed);
					Shared->ConvertMicros.fetch_add(MicrosSince(ConvertStart), std::memory_order_relaxed);

					ENQUEUE_RENDER_COMMAND(UnrealCanvasWindowShareUnlock)([Shared, SlotPtr](FRHICommandListImmediate&)
					{
						SlotPtr->Readback->Unlock();
						SlotPtr->bInUse = false;
						if (Shared->bStopped)
						{
							SlotPtr->Readback.Reset();
						}
					});

					if (!bConverted)
					{
						return;
					}
					{
						FScopeLock Lock(&Shared->PixelsLock);
						Shared->LatestPixels.Add(Window, Pixels);
					}
					if (CompositePlan.IsSet())
					{
						Shared->Composite(CompositePlan.GetValue(), CopyTime);
					}
				});
		}
	}
}

void FUnrealCanvasWindowCapture::FShared::Composite(const FPlan& Plan, double CopyTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UnrealCanvas::WindowShareComposite);
	using namespace UE::UnrealCanvasBridge::WindowShare;
	const double Start = FPlatformTime::Seconds();

	TSharedPtr<FPixels, ESPMode::ThreadSafe> HostPixels;
	{
		FScopeLock Lock(&PixelsLock);
		HostPixels = LatestPixels.FindRef(Plan.Layers[0].Window);
	}
	if (!HostPixels.IsValid())
	{
		return;
	}
	const FPixels& Host = *HostPixels;

	TSharedRef<FUnrealCanvasWindowFrame, ESPMode::ThreadSafe> Frame = MakeShared<FUnrealCanvasWindowFrame, ESPMode::ThreadSafe>();
	Frame->ShareId = Plan.ShareId;
	Frame->Width = Host.Size.X;
	Frame->Height = Host.Size.Y;
	Frame->AppliedSeq = Plan.AppliedSeq;
	Frame->AppliedTime = Plan.AppliedTime;
	Frame->CopyTime = CopyTime;
	Frame->Cursor = Plan.Cursor;
	Frame->Layers = 1;

	const int32 PixelCount = Host.Size.X * Host.Size.Y;
	Frame->Rgba.SetNumUninitialized(PixelCount * 4);
	uint8* Out = Frame->Rgba.GetData();
	for (int32 Index = 0; Index < PixelCount; ++Index)
	{
		const FColor& Color = Host.Pixels[Index];
		Out[Index * 4 + 0] = Color.R;
		Out[Index * 4 + 1] = Color.G;
		Out[Index * 4 + 2] = Color.B;
		Out[Index * 4 + 3] = 255;
	}

	FString LayerReport;
	for (int32 LayerIndex = 1; LayerIndex < Plan.Layers.Num(); ++LayerIndex)
	{
		const FLayer& Layer = Plan.Layers[LayerIndex];
		if (Layer.Opacity <= 0.0f)
		{
			LayerReport += FString::Printf(TEXT(" [%d: opacity 0]"), LayerIndex);
			continue;
		}
		TSharedPtr<FPixels, ESPMode::ThreadSafe> Popup;
		{
			FScopeLock Lock(&PixelsLock);
			Popup = LatestPixels.FindRef(Layer.Window);
		}
		if (!Popup.IsValid())
		{
			LayerReport += FString::Printf(TEXT(" [%d: no pixels]"), LayerIndex);
			continue;
		}
		{
			uint64 AlphaSum = 0;
			for (const FColor& Pixel : Popup->Pixels)
			{
				AlphaSum += Pixel.A;
			}
			LayerReport += FString::Printf(TEXT(" [%d: %dx%d at (%d,%d) opacity %.2f mean alpha %.1f]"), LayerIndex, Popup->Size.X, Popup->Size.Y,
				Layer.Offset.X, Layer.Offset.Y, Layer.Opacity, Popup->Pixels.Num() > 0 ? double(AlphaSum) / Popup->Pixels.Num() : 0.0);
		}
		++Frame->Layers;
		const int32 X0 = FMath::Max(0, Layer.Offset.X);
		const int32 Y0 = FMath::Max(0, Layer.Offset.Y);
		const int32 X1 = FMath::Min(Host.Size.X, Layer.Offset.X + Popup->Size.X);
		const int32 Y1 = FMath::Min(Host.Size.Y, Layer.Offset.Y + Popup->Size.Y);
		const float Opacity = FMath::Min(Layer.Opacity, 1.0f);
		for (int32 Y = Y0; Y < Y1; ++Y)
		{
			const FColor* SourceRow = Popup->Pixels.GetData() + (Y - Layer.Offset.Y) * Popup->Size.X - Layer.Offset.X;
			uint8* DestRow = Out + Y * Host.Size.X * 4;
			for (int32 X = X0; X < X1; ++X)
			{
				const FColor& Source = SourceRow[X];
				const float Alpha = (Source.A / 255.0f) * Opacity;
				uint8* Dest = DestRow + X * 4;
				if (Alpha >= 0.999f)
				{
					Dest[0] = Source.R;
					Dest[1] = Source.G;
					Dest[2] = Source.B;
				}
				else if (Alpha > 0.001f)
				{
					Dest[0] = static_cast<uint8>(Source.R * Alpha + Dest[0] * (1.0f - Alpha) + 0.5f);
					Dest[1] = static_cast<uint8>(Source.G * Alpha + Dest[1] * (1.0f - Alpha) + 0.5f);
					Dest[2] = static_cast<uint8>(Source.B * Alpha + Dest[2] * (1.0f - Alpha) + 0.5f);
				}
			}
		}
	}

	if (!LayerReport.IsEmpty())
	{
		FScopeLock Lock(&PixelsLock);
		LastLayerReport = FString::Printf(TEXT("share %u, %d layers:"), Plan.ShareId, Plan.Layers.Num()) + LayerReport;
	}
	Frame->Hash = FXxHash64::HashBuffer(Frame->Rgba.GetData(), Frame->Rgba.Num()).Hash;
	Frame->PublishTime = FPlatformTime::Seconds();
	Composites.fetch_add(1, std::memory_order_relaxed);
	CompositeMicros.fetch_add(MicrosSince(Start), std::memory_order_relaxed);
	if (OnFrame)
	{
		OnFrame(Frame);
	}
}

FUnrealCanvasWindowCapture::FUnrealCanvasWindowCapture()
	: Shared(MakeShared<FShared, ESPMode::ThreadSafe>())
{
}

FUnrealCanvasWindowCapture::~FUnrealCanvasWindowCapture()
{
	Stop();
}

void FUnrealCanvasWindowCapture::Start(FOnFrame OnFrame)
{
	if (IsRunning() || !FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
	{
		return;
	}
	Shared->OnFrame = MoveTemp(OnFrame);
	ENQUEUE_RENDER_COMMAND(UnrealCanvasWindowShareStart)([Shared = Shared](FRHICommandListImmediate&)
	{
		Shared->bStopped = false;
	});
	bPollRun.store(true, std::memory_order_relaxed);
	PollThread = FThread(TEXT("UnrealCanvasWindowSharePoll"), [this]()
	{
		while (bPollRun.load(std::memory_order_relaxed))
		{
			if (Shared->PendingCopies.load(std::memory_order_relaxed) > 0 && !Shared->bPollQueued.exchange(true))
			{
				ENQUEUE_RENDER_COMMAND(UnrealCanvasWindowSharePoll)([Shared = Shared](FRHICommandListImmediate&)
				{
					Shared->bPollQueued.store(false);
					Shared->PollReadbacks();
					Shared->SubmitIfStalled();
				});
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
	});
	BackBufferHandle = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddLambda(
		[WeakShared = TWeakPtr<FShared, ESPMode::ThreadSafe>(Shared)](SWindow& Window, ISlateViewportProvider& ViewportProvider)
		{
			if (const TSharedPtr<FShared, ESPMode::ThreadSafe> Pinned = WeakShared.Pin())
			{
				Pinned->OnBackBufferReady(Window, ViewportProvider);
			}
		});
}

void FUnrealCanvasWindowCapture::Stop()
{
	if (!IsRunning())
	{
		return;
	}
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
	{
		FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(BackBufferHandle);
	}
	BackBufferHandle.Reset();
	bPollRun.store(false, std::memory_order_relaxed);
	if (PollThread.IsJoinable())
	{
		PollThread.Join();
	}
	// Readbacks are render resources: they go now, on the render thread, while the RHI is up. One a worker still reads
	// goes when its unlock runs.
	ENQUEUE_RENDER_COMMAND(UnrealCanvasWindowShareStop)([Shared = Shared](FRHICommandListImmediate&)
	{
		Shared->bStopped = true;
		Shared->Plans.Reset();
		Shared->PendingCopies.store(0, std::memory_order_relaxed);
		for (TPair<const SWindow*, TUniquePtr<FShared::FRing>>& Entry : Shared->Rings)
		{
			for (FShared::FSlot& Slot : Entry.Value->Slots)
			{
				const bool bMappedByWorker = Slot.bInUse && !Slot.bCopyPending;
				if (!bMappedByWorker)
				{
					Slot.Readback.Reset();
					Slot.bInUse = false;
					Slot.bCopyPending = false;
				}
			}
		}
	});
	FlushRenderingCommands();
}

FString FUnrealCanvasWindowCapture::GetLastLayerReport() const
{
	FScopeLock Lock(&Shared->PixelsLock);
	return Shared->LastLayerReport;
}

FUnrealCanvasWindowCapture::FStats FUnrealCanvasWindowCapture::GetStats() const
{
	FStats Stats;
	Stats.Copies = Shared->Copies.load(std::memory_order_relaxed);
	Stats.CopyMs = Shared->CopyMicros.load(std::memory_order_relaxed) / 1000.0;
	Stats.Conversions = Shared->Conversions.load(std::memory_order_relaxed);
	Stats.ConvertMs = Shared->ConvertMicros.load(std::memory_order_relaxed) / 1000.0;
	Stats.Composites = Shared->Composites.load(std::memory_order_relaxed);
	Stats.CompositeMs = Shared->CompositeMicros.load(std::memory_order_relaxed) / 1000.0;
	Stats.Skipped = Shared->Skipped.load(std::memory_order_relaxed);
	Stats.StallSubmits = Shared->StallSubmits.load(std::memory_order_relaxed);
	return Stats;
}

void FUnrealCanvasWindowCapture::SetPlans(TArray<FPlan> Plans)
{
	ENQUEUE_RENDER_COMMAND(UnrealCanvasWindowSharePlans)([Shared = Shared, Plans = MoveTemp(Plans)](FRHICommandListImmediate&) mutable
	{
		Shared->SetPlans_RenderThread(MoveTemp(Plans));
	});
}
