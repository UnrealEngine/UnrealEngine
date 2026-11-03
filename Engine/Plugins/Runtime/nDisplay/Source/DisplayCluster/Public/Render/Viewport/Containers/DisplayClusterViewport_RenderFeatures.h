// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Rendering features that can be disabled for a viewport configuration.
 * All features are enabled by default.
 */
struct FDisplayClusterViewport_RenderFeatures
{
	// Apply OpenColorIO to the viewports and the display device preview.
	uint8 bEnableOCIO : 1 = 1;

	// Apply warp blend to the viewports.
	uint8 bEnableWarpBlend : 1 = 1;

public: // ICVFX features

	// Enable any ICVFX viewports in general.
	inline bool IsICVFXEnabled() const
	{
		return bEnableICVFXInnerFrustum
			|| bEnableICVFXChromakey
			|| bEnableICVFXLightCards
			|| bEnableICVFXUVLightCards;
	}

	// Composite ICVFX viewports into the outer viewports (requires WarpBlend and ICVFX to be enabled).
	// When cleared, ICVFX viewports are still rendered, but not composited.
	inline bool IsICVFXComposingEnabled() const
	{
		return bEnableWarpBlend && IsICVFXEnabled();
	}

	inline void DisableICVFX()
	{
		bEnableICVFXInnerFrustum = false;
		bEnableICVFXChromakey = false;
		bEnableICVFXLightCards = false;
		bEnableICVFXUVLightCards = false;
	}

	// Create ICVFX InnerFrustum viewports.
	uint8 bEnableICVFXInnerFrustum : 1 = 1;

	// Apply chromakey for ICVFX cameras and create chromakey viewports.
	uint8 bEnableICVFXChromakey : 1 = 1;

	// Create light card viewports.
	uint8 bEnableICVFXLightCards : 1 = 1;

	// Create UV light card viewports.
	uint8 bEnableICVFXUVLightCards : 1 = 1;
};
