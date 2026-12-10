// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FRHICommandListImmediate;
class FRHITexture;
class FRHIViewport;

namespace UE::RenderCore
{
	/** A frame drawn into BackBuffer, ready to be shown. Viewport is null for an offscreen target. */
	struct FPresentViewportRequest
	{
		FRHIViewport* Viewport = nullptr;
		FRHITexture* BackBuffer = nullptr;
		bool bPresent = true;
		bool bLockToVsync = false;
	};

	/**
	 * Presents a request: present transitions, present latency markers, EndDrawingViewport and the render thread frame
	 * stats. An offscreen target gets the transitions and stats only. Render thread only.
	 */
	RENDERCORE_API void PresentViewport_RenderThread(FRHICommandListImmediate& RHICmdList, const FPresentViewportRequest& Request);

	/** Forwards the present latency markers to every registered ILatencyMarkerModule. */
	RENDERCORE_API void SetPresentLatencyMarkerStart(uint64 FrameNumber);
	RENDERCORE_API void SetPresentLatencyMarkerEnd(uint64 FrameNumber);

	/** Forwards the render submit latency markers to every registered ILatencyMarkerModule. */
	RENDERCORE_API void SetRenderSubmitLatencyMarkerStart(uint64 FrameNumber);
	RENDERCORE_API void SetRenderSubmitLatencyMarkerEnd(uint64 FrameNumber);
}
