// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "PixelFormat.h"
#include "Templates/SharedPointer.h"

class FPlayCheckReadbackRing;
struct FPlayCheckReadbackFrame;
class ISlateViewportProvider;
class SViewport;
class SWindow;

namespace UE::PlayCheck
{
	// Converts one read-back surface, its rows SrcRowPitchInPixels apart in its native pixel format, into tightly packed
	// BGRA FColors that ImageWrapper and the contact-sheet composer read. 10-bit channels are truncated to 8 bits and
	// half-float linear colour is encoded as sRGB; any other 4-byte format is read as BGRA, and any other size is black,
	// so a caller checks IsConvertedSurfaceFormat first.
	void ConvertSurfaceToBGRA(const void* Src, int32 SrcRowPitchInPixels, int32 Width, int32 Height, EPixelFormat Format, TArray<FColor>& OutPixels);

	// ConvertSurfaceToBGRA into Width * Height pixels the caller holds.
	void ConvertSurfaceToBGRA(const void* Src, int32 SrcRowPitchInPixels, int32 Width, int32 Height, EPixelFormat Format, FColor* OutPixels);

	// Whether ConvertSurfaceToBGRA converts Format rather than reading it as 4-byte BGRA.
	bool IsConvertedSurfaceFormat(EPixelFormat Format);

	// The bytes a pixel of Format takes in a readback: its block size for a one-pixel block, else 4.
	int32 GetSurfaceBytesPerPixel(EPixelFormat Format);
}

// One frame read back from a window's presented backbuffer by FPlayCheckWindowFrameReader, or from a render target.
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

	static FPlayCheckWindowFrame FromReadback(FPlayCheckReadbackFrame&& Readback);
};

// Reads single frames from the backbuffers Slate presents, cropped to a viewport widget's region, without drawing anything
// itself: the pixels are what the window showed, so no widget is painted or ticked for them, as a Slate screenshot's
// synchronous redraw would. A request names the engine frame whose present it wants; the window's present of that engine
// frame is copied into the request's FPlayCheckReadbackRing on the render thread, and the ring hands it back once its copy
// lands. Requests that failed are collected on the game thread by Harvest. Used for show-UI Fixed and Dilation frames and for
// on-screen screenshots.
//
// Requests are answered in the order the windows present them. A request whose window next presents a later frame fails,
// since those pixels are not its frame's; a window that presents nothing (minimized, or not drawn) fails its requests once
// MaxFramesWithoutPresent engine frames and MaxSecondsWithoutPresent have passed, or MaxSecondsWithoutPresent alone while
// their ring is full; a window that closes fails them at once. Game thread only, but for the render-thread hook.
class FPlayCheckWindowFrameReader
{
public:
	FPlayCheckWindowFrameReader() = default;
	~FPlayCheckWindowFrameReader();

	FPlayCheckWindowFrameReader(const FPlayCheckWindowFrameReader&) = delete;
	FPlayCheckWindowFrameReader& operator=(const FPlayCheckWindowFrameReader&) = delete;

	// Hooks Slate's presents. False, hooking nothing, when Slate is not up.
	bool Start();

	enum class EReserve : uint8
	{
		// The caller has reserved the ring slot the request fills; a request that fails hands the slot back.
		ByCaller,
		// The slot is taken as the window presents, so a window that presents nothing holds none; a present that finds every
		// slot taken fails the request.
		AtPresent,
	};

	// Asks for ViewportWidget's region of Window's present of EngineFrame, copied into Ring under Key. The region is the
	// widget's paint-space geometry as last painted, which is the window's own backbuffer space.
	void Request(const SWindow& Window, const SViewport& ViewportWidget, uint64 EngineFrame, const FString& Key,
		const TSharedRef<FPlayCheckReadbackRing, ESPMode::ThreadSafe>& Ring, EReserve Reserve = EReserve::ByCaller);

	// Withdraws the request filed under Key, handing back a slot its caller reserved. False when its present was already
	// copied into its ring or it already failed: its frame still comes back, from the ring or from Harvest.
	bool Cancel(const FString& Key);

	// Moves out every request that failed since the last call.
	void Harvest(TArray<FPlayCheckWindowFrame>& OutFrames);

	// Requests waiting for their present, and failures not yet handed out.
	int32 GetOutstandingCount() const;

	// Unhooks, fails the requests still waiting for their present and hands out every failure.
	void Stop(TArray<FPlayCheckWindowFrame>& OutFrames);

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
		TSharedPtr<FPlayCheckReadbackRing, ESPMode::ThreadSafe> Ring;
		EReserve Reserve = EReserve::ByCaller;
	};

	void OnBackBufferReady(SWindow& Window, ISlateViewportProvider& ViewportProvider);
	void OnWindowBeingDestroyed(const SWindow& Window);

	// Adds a failed request to Finished and hands back the slot its caller reserved; the caller holds Lock.
	void AddFailure(const FRequest& Failed, const FString& Error);

	bool bStarted = false;
	FDelegateHandle BackBufferReadyHandle;
	FDelegateHandle WindowBeingDestroyedHandle;

	// Guards Requests and Finished, which both threads use.
	mutable FCriticalSection Lock;
	TArray<FRequest> Requests;
	TArray<FPlayCheckWindowFrame> Finished;
};
