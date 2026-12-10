// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"
#include "RenderGraphFwd.h"

namespace UE::TextureSynthesis::Baking
{
/** One directional light of Painter's Baked Lighting Stylized filter. Angles are in turns, the color is a display value. */
struct FBakedLight
{
	float Intensity = 0.0f;
	float HorizontalAngle = 0.0f;
	float VerticalAngle = 0.125f;
	FVector3f Color = FVector3f(1.0f);
};

/**
 * Knobs of Painter's Baked Lighting Stylized filter, in Painter's units, and the filter layer's visibility and opacity.
 * Colors are display values in 0..1. The defaults are the filter's defaults. The layer stack (LayerStackGPU.h) reads
 * these values; the lighting preset sets them.
 */
struct FLightingBakeSettings
{
	FBakedLight Sun = {1.0f, 0.0f, 0.125f, FVector3f(1.0f, 0.892348f, 0.760784f)};
	float SkyIntensity = 1.0f;
	FVector3f SkyColor = FVector3f(0.592157f, 0.840055f, 1.0f);
	FVector3f HorizonColor = FVector3f(1.0f, 0.885298f, 0.745098f);
	FVector3f GroundColor = FVector3f(0.176471f);
	FBakedLight Lights[2] = {{0.0f, 0.25f, 0.125f, FVector3f(1.0f)}, {0.0f, 0.5f, 0.125f, FVector3f(1.0f)}};
	float DiffuseAO = 0.0f;

	/** The filter output replaces the albedo with this opacity, as Painter's Replace blend. */
	bool bFilterVisible = true;
	float FilterOpacity = 1.0f;
};

/** The filter's shader constants: light directions in Unreal axes, intensity times color^2.2, the four sky bands and the diffuse AO weight. */
struct FLightingFilterConstants
{
	FVector4f LightDirections[3];
	FVector4f LightColors[3];
	FVector4f SkyBands[4];
	float DiffuseAO = 0.0f;
};

/**
 * The per-texel inputs of the layer mask chains in a render graph: structured buffers with one float4 per texel for the
 * normals, xyz used, and one float per texel for the AO. Row-major, row 0 at V = 0.
 */
struct FLightingBakeRDGInputs
{
	FRDGBufferSRVRef Normals = nullptr;
	FRDGBufferSRVRef AmbientOcclusion = nullptr;
	/** One float per texel, Painter's stored curvature values; only the layer stack's curvature generator reads it. */
	FRDGBufferSRVRef Curvature = nullptr;
	FIntPoint Size = FIntPoint::ZeroValue;
};
}
