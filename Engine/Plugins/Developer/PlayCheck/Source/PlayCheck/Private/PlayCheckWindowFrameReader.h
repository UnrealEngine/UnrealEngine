// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "PixelFormat.h"

#include <atomic>

class FRHIGPUTextureReadback;
class ISlateViewportProvider;
class SViewport;
class SWindow;

namespace UE::PlayCheck
{
	// Converts one read-back surface, its rows SrcRowPitchInPixels apart in its native pixel format, into tightly packed
	// BGRA FColors that ImageWrapper and the contact-sheet composer read. 10-bit channels are truncated to 8 bits and
	// half-float linear colour is encoded as sRGB; any other format is read as 4-byte BGRA.
	void ConvertSurfaceToBGRA(const void* Src, int32 SrcRowPitchInPixels, int32 Width, int32 Height, EPixelFormat Format, TArray<FColor>& OutPixels);

	// Whether ConvertSurfaceToBGRA converts Format rather than reading it as 4-byte BGRA.
	bool IsConvertedSurfaceFormat(EPixelFormat Format);

	// The bytes ConvertSurfaceToBGRA reads per pixel of Format.
	int32 GetSurfaceBytesPerPixel(EPixelFormat Format);
}

// One frame read back from a window's presented backbuffer by FPlayCheckWindowFrameReader.
struct FPlayCheckWindowFrame
{
	FString Key;
	// The region's rows packed tight in Format, for UE::PlayCheck::ConvertSurfaceToBGRA off the game thread; empty when the
	// read failed.
	TArray<uint8> SurfaceBytes;
	EPixelFormat Format = PF_Unknown;
	FIntPoint Size = FIntPoint::ZeroValue;
	// Why the read failed; empty when it did not.
	FString Error;
};

// Reads single frames from the backbuffers Slate presents, cropped to a viewport widget's region, without drawing anything
// itself: the pixels are what the window showed, so no widget is painted or ticked for them, as a Slate screenshot's
// synchronous redraw would. A request names the engine frame whose present it wants; the window's present of that engine
// frame is copied to a staging texture on the render thread and read back a few frames later. Finished reads, and requests
// that failed, are collected on the game thread by Harvest. Used for show-UI Fixed and Dilation frames.
//
// Requests are answered in the order the windows present them. A request whose window next presents a later frame fails,
// since those pixels are not its frame's; a window that presents nothing (minimized, or not drawn) fails its requests once
// MaxFramesWithoutPresent engine frames and MaxSecondsWithoutPresent have passed; a window that closes fails them at once.
// Game thread only, but for the render-thread hook.
class FPlayCheckWindowFrameReader
{
public:
	FPlayCheckWindowFrameReader() = default;
	~FPlayCheckWindowFrameReader();

	FPlayCheckWindowFrameReader(const FPlayCheckWindowFrameReader&) = delete;
	FPlayCheckWindowFrameReader& operator=(const FPlayCheckWindowFrameReader&) = delete;

	// Hooks Slate's presents. False, hooking nothing, when Slate is not up.
	bool Start();

	// Asks for ViewportWidget's region of Window's present of EngineFrame, answered under Key. The region is the widget's
	// paint-space geometry as last painted, which is the window's own backbuffer space.
	void Request(const SWindow& Window, const SViewport& ViewportWidget, uint64 EngineFrame, const FString& Key);

	// Moves out every read finished since the last call, and every request that failed meanwhile.
	void Harvest(TArray<FPlayCheckWindowFrame>& OutFrames);

	// Requests not yet handed out by Harvest or Stop: waiting for their present, being read back, or finished.
	int32 GetOutstandingCount() const;

	// Unhooks, and hands out what is left: with bWaitForInFlight the reads already copied are waited for on the GPU and handed
	// out, otherwise they fail; requests still waiting for their present fail.
	void Stop(bool bWaitForInFlight, TArray<FPlayCheckWindowFrame>& OutFrames);

	bool IsStarted() const { return bStarted; }

	static constexpr uint64 MaxFramesWithoutPresent = 30;
	static constexpr double MaxSecondsWithoutPresent = 5.0;

	// The pixels a viewport's region may lose on each axis to the window's edge (paint-space rounding) before its read fails.
	static constexpr int32 MaxClippedPixels = 2;

private:
	struct FRequest
	{
		const SWindow* Window = nullptr;
		FIntRect Rect;
		uint64 EngineFrame = 0;
		double RequestSeconds = 0.0;
		FString Key;
	};

	struct FInFlightRead
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		FString Key;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
	};

	void OnBackBufferReady(SWindow& Window, ISlateViewportProvider& ViewportProvider);
	void OnWindowBeingDestroyed(const SWindow& Window);

	// Moves the copies the GPU has finished, oldest first, to Finished.
	void HarvestReadbacks_RenderThread();

	// Adds a failed read to Finished; the caller holds Lock.
	void AddFailure(const FString& Key, const FString& Error);

	bool bStarted = false;
	FDelegateHandle BackBufferReadyHandle;
	FDelegateHandle WindowBeingDestroyedHandle;

	// Guards Requests and Finished, which both threads use.
	mutable FCriticalSection Lock;
	TArray<FRequest> Requests;
	TArray<FPlayCheckWindowFrame> Finished;

	// Render thread only, but for the count GetOutstandingCount reads.
	TArray<FInFlightRead> InFlightReads;
	std::atomic<int32> InFlightCount = 0;
	bool bUnconvertedFormatLogged = false;
};
