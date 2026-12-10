// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"
#include "DebugViewModeHelpers.h"
#include "OverridePassSequence.h"
#include "UObject/NameTypes.h"

class FSceneRenderer;
enum class EDisplayColorEncoding : uint8;

namespace UE::Renderer::DebugViewModes::Private
{
	struct FEndpointMode;
	struct FDebugViewPassOutputs;
}

/**
* The number of shader complexity colors from the engine ini that will be passed to the shader. 
* Changing this requires a recompile of the FShaderComplexityApplyPS.
*/
const uint32 MaxNumShaderComplexityColors = 11;
const float NormalizedQuadComplexityValue = 1.f / 16.f;

// Gets the maximum shader complexity count from the ini settings.
float GetMaxShaderComplexityCount(ERHIFeatureLevel::Type InFeatureType);

struct FColorizeComplexityInputs
{
	enum class EColorSamplingMethod : uint32
	{
		Ramp,
		Linear,
		Stair
	};

	// [Optional] Render to the specified output. If invalid, a new texture is created and returned.
	FScreenPassRenderTarget OverrideOutput;

	// [Required] The input scene color and view rect.
	FScreenPassTexture SceneColor;

	// The debug view mode that drew SceneColor. Picks the legend.
	EDebugViewShaderMode DebugViewShaderMode = DVSM_ShaderComplexity;

	// [Optional] The quad overdraw buffer the debug view mode drew with, added to the pixel shader cost. Only read for
	// DVSM_QuadComplexity and DVSM_ShaderComplexityContainedQuadOverhead.
	FRDGTextureRef QuadOverdrawTexture = nullptr;

	// [Required] The table of colors used for visualization, ordered by least to most complex.
	TArrayView<const FLinearColor> Colors;

	// The method used to derive a color from the sampled complexity value.
	EColorSamplingMethod ColorSamplingMethod = EColorSamplingMethod::Ramp;

	// A scale applied to the sampled scene complexity value prior to colorizing.
	float ComplexityScale = 1.0f;

	// Renders the complexity legend overlay.
	bool bDrawLegend = false;
};

FScreenPassTexture AddColorizeComplexityPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FColorizeComplexityInputs& Inputs);

/** Sets up the colors, scale and legend that colorize the complexity drawn by a complexity debug view mode. */
void SetupDebugViewModeComplexityInputs(FColorizeComplexityInputs& Inputs, EDebugViewShaderMode DebugViewShaderMode, FRDGTextureRef QuadOverdrawTexture);

namespace UE::Renderer::DebugViewModes::Complexity
{
	inline const FLazyName ShaderComplexityEndpoint(TEXT("MetaPass.ShaderComplexity"));
	inline const FLazyName ShaderComplexityContainedQuadOverheadEndpoint(TEXT("MetaPass.ShaderComplexityContainedQuadOverhead"));
	inline const FLazyName ShaderComplexityBleedingQuadOverheadEndpoint(TEXT("MetaPass.ShaderComplexityBleedingQuadOverhead"));
	inline const FLazyName QuadComplexityEndpoint(TEXT("MetaPass.QuadComplexity"));
	inline const FLazyName LWCComplexityEndpoint(TEXT("MetaPass.LWCComplexity"));

	/** The output of the complexity endpoints. */
	inline const FLazyName ComplexityEndpointOutput(TEXT("Complexity"));

	TConstArrayView<Private::FEndpointMode> GetEndpointModes();

	/** Adds the quad overdraw texture, for the modes with quad overhead. */
	void AddPassOutputs(FRDGBuilder& GraphBuilder, FIntPoint Extent, EDebugViewShaderMode Mode, Private::FDebugViewPassOutputs& Outputs);

	/** Draws the mode the view mode compositor requested, DebugView being its endpoint's primary output, into the output. */
	void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const Private::FEndpointMode& EndpointMode,
		const FScreenPassTexture& DebugView, const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding);
}