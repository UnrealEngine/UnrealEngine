// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

class FRDGBuilder;
class FRDGTexture;
class UMediaCapture;
class USharedMemoryMediaOutput;

/**
 * Publishes the viewport stream's color frames as SharedMemoryMedia textures, so another Unreal process on the
 * same machine (UnrealCanvasApp, a second editor) draws them with a GPU copy instead of the stream's readback. The
 * frames are the ones the TCP stream reads back, taken from the scene capture's color sink.
 */
class FUnrealCanvasViewportSharedOutput : public TSharedFromThis<FUnrealCanvasViewportSharedOutput, ESPMode::ThreadSafe>
{
public:
	/** Out of line: the capture types are only declared here. */
	FUnrealCanvasViewportSharedOutput();
	~FUnrealCanvasViewportSharedOutput();

	/**
	 * Whether SharedMemoryMedia shares textures under this process's RHI. Its platforms are D3D12, Vulkan and Metal, and
	 * it keeps their registry private, so the list is mirrored here. Elsewhere its capture never starts: the stream
	 * shares nothing, the punch offers no live kind, and the page keeps its own frames. Always false where
	 * UnrealCanvasBridge builds without SharedMemoryMedia (WITH_UNREALCANVAS_SHARED_MEMORY_MEDIA, UnrealCanvasBridge.Build.cs).
	 */
	static bool IsSupported();

	/** The SharedMemoryMedia unique name this editor publishes under: the same for every stream it runs, and no other
	 *  process's, even one given this process's id later. */
	static FString GetDefaultUniqueName();

	/** Starts publishing under InUniqueName. The capture itself starts with the first frame, at its size. Already
	 *  publishing under that name, it carries on. */
	void Start(const FString& InUniqueName);

	/** Stops publishing. Receivers see the sender close and keep waiting for it. */
	void Stop();

	/** Game thread, every tick: starts the capture again when the frame size changed. */
	void Tick();

	bool IsStarted() const
	{
		return bStarted;
	}

	const FString& GetUniqueName() const
	{
		return UniqueName;
	}

private:
	FString UniqueName;
	bool bStarted = false;

#if WITH_UNREALCANVAS_SHARED_MEMORY_MEDIA
	void Capture_RenderThread(FRDGBuilder& GraphBuilder, FRDGTexture* ColorTexture);

	/** Created at the first Start and kept for the process, so the render thread can use the capture without a
	 *  lock and a restart leaves no capture behind for garbage collection. Stop clears the sink and flushes
	 *  rendering before it stops the capture. */
	TStrongObjectPtr<USharedMemoryMediaOutput> Output;
	TStrongObjectPtr<UMediaCapture> Capture;

	/** Size the capture was started for. Set on the game thread once the capture is running. */
	std::atomic<FIntPoint> CaptureSize{FIntPoint::ZeroValue};

	/** Size of the latest frame from the sink. */
	std::atomic<FIntPoint> FrameSize{FIntPoint::ZeroValue};

	/** A capture that failed, to start or later, is retried at the same size only after a pause. */
	FIntPoint FailedSize = FIntPoint::ZeroValue;
	double FailedAt = 0.0;
#endif
};
