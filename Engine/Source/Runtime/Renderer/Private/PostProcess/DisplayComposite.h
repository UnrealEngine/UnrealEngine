// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PostProcess/PostProcessEndpoints.h"
#include "PostProcess/PostProcessTonemap.h"
#include "ScreenPass.h"

class FViewInfo;

/**
 * Parameters to decode and encode display-referred color, and to bring linear Rec.709 color into the same space, see
 * DisplayEncoding.ush.
 */
BEGIN_SHADER_PARAMETER_STRUCT(FDisplayEncodingParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FTonemapperOutputDeviceParameters, OutputDevice)
	SHADER_PARAMETER(uint32, TonemappingSDRInvEOTF)
	SHADER_PARAMETER(uint32, bDisplayGammaAdjusted)
	SHADER_PARAMETER(uint32, DisplayColorEncoding)
	SHADER_PARAMETER(float, UILuminance)
END_SHADER_PARAMETER_STRUCT()

FDisplayEncodingParameters GetDisplayEncodingParameters(const FViewInfo& View, EDisplayColorEncoding Encoding);

/** How AddDisplayCompositePass reads the foreground. */
enum class EDisplayCompositeFlags : uint8
{
	/** Linear premultiplied color (Rec.709 primaries, 1.0 = SDR reference white), coverage in alpha, like the authoring overlay. */
	None = 0,

	/** Color isn't premultiplied by alpha. */
	StraightAlpha = 1 << 0,

	/** Alpha is ignored: the foreground replaces the output. */
	Opaque = 1 << 1,

	/** Color holds sRGB encoded values, e.g. false colors meant to be shown as is on an SDR display. */
	SRGB = 1 << 2,

	/** The foreground's red channel is shown as grey, e.g. for single channel textures or depth. */
	Monochrome = 1 << 3,
};
ENUM_CLASS_FLAGS(EDisplayCompositeFlags);

/**
 * Composites Foreground over the display-referred color in Output, blending in linear space and applying the view's display
 * transform to the foreground, so it shows the same on any output device. Foreground.ViewRect is stretched over ForegroundDestRect, in texels
 * of Output's texture, or over Output.ViewRect when it's empty. Only Output.ViewRect is drawn.
 */
void AddDisplayCompositePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& Foreground,
	const FScreenPassRenderTarget& Output,
	EDisplayColorEncoding OutputEncoding,
	EDisplayCompositeFlags Flags = EDisplayCompositeFlags::None,
	const FIntRect& ForegroundDestRect = FIntRect());
