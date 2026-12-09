// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FEOSOverlayHDRDisplayInfo
{
	/** HDR reference white as specified by BT.2408, in nits. */
	float PaperWhiteNits = 203.f;
	/** Peak luminance the display can present, in nits. */
	float MaxLuminanceNits = 1000.f;

	/** Reads the metadata of the display currently showing the game. Must be called on the game thread. */
	static FEOSOverlayHDRDisplayInfo Snapshot_GameThread();
};

#if WITH_ENGINE

#include "RHIFwd.h"

class FRHICommandListImmediate;

/**
 * Re-composites the EOS social overlay into an HDR backbuffer with the correct color-space encoding.
 *
 * The EOS SDK draws the overlay as SDR (sRGB, Rec.709) content directly into whatever texture it is
 * handed via EOS_UI_PrePresent. Its per-platform present structs carry no color-space information, so
 * when the backbuffer is an HDR format (PQ/ST2084 or scRGB) the overlay's SDR values are misinterpreted
 * by the display and the colors come out wrong. HDR-off looks correct only because the SDR backbuffer
 * matches the SDK's assumptions.
 *
 * This helper lets a platform hand the SDK an SDR intermediate render target instead of the real HDR
 * backbuffer, then re-composites that overlay into the backbuffer using the same sRGB->HDR encoding
 * Slate applies to its own UI (matching the r.HDR.UI.* cvars and display paper white), so the EOS
 * overlay matches engine UI in HDR.
 *
 * Usage, from a platform FEOSSDKManager::OnBackBufferReady_RenderThread override:
 *   if (FEOSOverlayHDRCompositor::ShouldComposite(BackBuffer))
 *   {
 *       FRHITexture* Intermediate = Compositor.AcquireOverlayRenderTarget_RenderThread(RHICmdList, BackBuffer);
 *       // ...hand the platform-native texture of Intermediate to EOS_UI_PrePresent instead of BackBuffer...
 *       Compositor.CompositeToBackBuffer_RenderThread(RHICmdList, BackBuffer, DisplayInfo);
 *   }
 *
 * All members must be called on the render thread.
 */
class FEOSOverlayHDRCompositor
{
public:
	FEOSOverlayHDRCompositor() = default;
	~FEOSOverlayHDRCompositor();

	/** True when the HDR composite path is enabled (see eos.Overlay.HDRComposite) and BackBuffer is an HDR format. */
	static bool ShouldComposite(const FRHITexture* BackBuffer);

	/**
	 * Returns an SDR intermediate render target matching BackBuffer's dimensions, (re)creating it on size
	 * change, and clears it to transparent black ready for the EOS SDK to draw the overlay into. The texture
	 * is owned by this compositor and reused across frames; callers must not retain it.
	 */
	FRHITexture* AcquireOverlayRenderTarget_RenderThread(FRHICommandListImmediate& RHICmdList, const FRHITexture* BackBuffer);

	/**
	 * Composites the overlay previously drawn into the intermediate onto BackBuffer, applying the SDR->HDR
	 * encoding for the current display. Call after the EOS SDK has submitted its overlay draw commands and
	 * before the backbuffer is presented. DisplayInfo describes the display the encoding is tuned for.
	 */
	void CompositeToBackBuffer_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* BackBuffer, const FEOSOverlayHDRDisplayInfo& DisplayInfo);

private:
	/** SDR intermediate the EOS overlay is drawn into. Recreated when the backbuffer size changes. */
	TRefCountPtr<FRHITexture> OverlayRenderTarget;
};

#endif // WITH_ENGINE
