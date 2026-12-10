// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "PostProcessEndpoints.generated.h"

/** How display-referred color in a texture is encoded, so that linear color can be composited onto it. */
UENUM()
enum class EDisplayColorEncoding : uint8
{
	/** Encoded for the view family's output device by the tonemapper (sRGB, Rec.709, PQ, scRGB, linear, ...). */
	OutputDevice,

	/**
	 * Display-referred with the display gamma only: gamma-only tonemapper, or scene color that bypassed the tonemapper
	 * (debug view modes, mobile LDR, ...).
	 */
	DisplayGamma,

	/**
	 * Linear when sampled: sRGB texture that bypassed the tonemapper (mobile LDR with sRGB scene color). Hardware decodes on
	 * read and encodes on write, so color is blended as is.
	 */
	Linear,
};

/** FResponse::Data of PostProcess.SceneColor. */
USTRUCT()
struct FSceneColorResponseData
{
	GENERATED_BODY()

	UPROPERTY()
	EDisplayColorEncoding Encoding = EDisplayColorEncoding::OutputDevice;
};

/** FResponse::Data of PostProcess.SceneColorBeforeTonemap. */
USTRUCT()
struct FSceneColorBeforeTonemapResponseData
{
	GENERATED_BODY()

	/** The scale applied to the color: divide by it for luminance. */
	UPROPERTY()
	float PreExposure = 1.0f;
};

namespace UE::Renderer::PostProcess::Endpoints
{
	/**
	 * Display-referred scene color right before the authoring overlay is composited, at the resolution of the post processing
	 * chain at that point. Output: Color. Data: FSceneColorResponseData.
	 */
	inline const FLazyName SceneColor(TEXT("PostProcess.SceneColor"));

	/** Output: Color. Data: FSceneColorBeforeTonemapResponseData. */
	inline const FLazyName SceneColorBeforeTonemap(TEXT("PostProcess.SceneColorBeforeTonemap"));

	/**
	 * Selection outlines, editor and debug primitives, before they're composited onto scene color: linear premultiplied color
	 * (Rec.709 primaries, 1.0 = SDR reference white), coverage in alpha. Only offered when an overlay is drawn. Output: Color.
	 */
	inline const FLazyName AuthoringOverlay(TEXT("PostProcess.AuthoringOverlay"));
}
