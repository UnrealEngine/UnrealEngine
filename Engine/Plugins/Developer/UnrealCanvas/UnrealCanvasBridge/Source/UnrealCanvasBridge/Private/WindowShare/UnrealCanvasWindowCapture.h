// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/Thread.h"
#include "Math/IntPoint.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "WindowShare/UnrealCanvasWindowShareProtocol.h"

#include <atomic>

class SWindow;
struct FUnrealCanvasWindowFrame;

/**
 * Captures shared windows from the pixels Slate already painted: under -RenderOffscreen every SWindow renders into
 * its own texture and FSlateRenderer::OnBackBufferReadyToPresent still fires for each one. A share's frame is its host
 * window's back buffer with the windows over it (menus, tooltips, drag decorators, modals) composited in by screen
 * position, since Slate makes each of those a window of its own. Copies are read back asynchronously (a ring per
 * window), converted and composited on a worker task; nothing waits on the GPU.
 */
class FUnrealCanvasWindowCapture
{
public:
	/** One window drawn into a share's frame. */
	struct FLayer
	{
		/** Identity only: compared with the window the renderer reports. */
		const SWindow* Window = nullptr;
		/** The window's top left relative to the host's, in pixels. */
		FIntPoint Offset = FIntPoint::ZeroValue;
		float Opacity = 1.0f;
	};

	/** What to capture for one share this frame. Layers run bottom to top; the first is the host. */
	struct FPlan
	{
		uint32 ShareId = 0;
		TArray<FLayer> Layers;
		uint32 AppliedSeq = 0;
		double AppliedTime = 0.0;
		/** The pointer shape over the share when the plan was made. */
		UE::UnrealCanvasBridge::WindowShare::ECursorShape Cursor = UE::UnrealCanvasBridge::WindowShare::ECursorShape::Default;
		/** False while nobody watches the share: nothing is copied, but its windows' last pixels are kept, since a
		 *  host is not drawn again while a modal is up and a client may reconnect then. */
		bool bActive = true;
	};

	using FOnFrame = TFunction<void(const TSharedRef<FUnrealCanvasWindowFrame, ESPMode::ThreadSafe>&)>;

	FUnrealCanvasWindowCapture();
	~FUnrealCanvasWindowCapture();

	/** Starts listening to the renderer; OnFrame runs on a worker task for every composited frame. Game thread. */
	void Start(FOnFrame OnFrame);

	/** Stops listening and waits for the render thread. Copies in flight finish and are dropped. Game thread. */
	void Stop();

	bool IsRunning() const
	{
		return BackBufferHandle.IsValid();
	}

	/** Replaces what is captured, from the frame Slate draws next. Game thread, every Slate tick. */
	void SetPlans(TArray<FPlan> Plans);

	/** Counters since Start: copies queued (and their render-thread time), conversions and composites (worker time),
	 *  frames skipped because every copy of the window was still in flight, and GPU submits forced for a copy that
	 *  waited (a modal loop ends no frame). */
	struct FStats
	{
		uint64 Copies = 0;
		double CopyMs = 0.0;
		uint64 Conversions = 0;
		double ConvertMs = 0.0;
		uint64 Composites = 0;
		double CompositeMs = 0.0;
		uint64 Skipped = 0;
		uint64 StallSubmits = 0;
	};
	FStats GetStats() const;

	/** What the last composite with popups did with each of them (found, size, place, opacity, mean alpha). */
	FString GetLastLayerReport() const;

	struct FShared;

private:
	TSharedRef<FShared, ESPMode::ThreadSafe> Shared;
	FDelegateHandle BackBufferHandle;
	/** Asks the render thread every millisecond or two whether a copy has come back, rather than at the next frame
	 *  (a whole editor frame later at 30 fps). */
	FThread PollThread;
	std::atomic<bool> bPollRun{false};
};
