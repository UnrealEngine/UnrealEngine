// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stylization/BaseStylizationSettings.h"
#include "Stylization/StylizationTypes.h"

/**
 * Base stylization of the Stylization App: multiscale detail suppression, color preservation and 8-bit rounding. Ports
 * the app's apply_multiscale (multiscale.py), preserve_source_colors with no alpha (color_preservation.py) and
 * rgb_pixels (compute.py). Shader: Shaders/Private/Stylization/BaseStylization.usf.
 */
namespace UE::TextureSynthesis::Stylization
{
/** pixels / 255 as float32, the app's float input of the filters. */
FRDGImage AddBytesToUnitPass(FRDGBuilder& GraphBuilder, const FRDGImage& Bytes, const TCHAR* Name);

/**
 * The raw multiscale candidate: guide = GaussianBlur(source, guide sigma); fine and coarse = guided filters at the two
 * resolved radii; candidate = source - remove_fine (source - fine) - remove_medium (fine - coarse), unclipped. With
 * both removals at 0 the source is returned, as the app does.
 */
FRDGImage AddMultiscaleDetailSuppressionPasses(FRDGBuilder& GraphBuilder, const FRDGImage& SourceUnit, const FMultiscaleSettings& Settings);

/** linear_to_srgb(clip(C_lin + GaussianBlur(S_lin - C_lin, sigma), 0, 1)) with the app's transfer functions. Sigma 0 returns the source. */
FRDGImage AddColorPreservationPasses(FRDGBuilder& GraphBuilder, const FRDGImage& SourceUnit, const FRDGImage& CandidateUnit, double Sigma);

/** floor(clip(x, 0, 1) * 255 + 0.5) as byte values, the "Base stylization" view of the app. */
FRDGImage AddRoundTo8BitPass(FRDGBuilder& GraphBuilder, const FRDGImage& Unit, const TCHAR* Name);

/**
 * The whole base stylization from a byte image to a byte image, the one sequence of the request path: the app's
 * zero-strength bypass (is_zero_strength, the "Base stylization" view shows the input itself), else the multiscale
 * candidate, the color preservation and the rounding to 8 bit.
 */
FRDGImage AddBaseStylizationStages(FRDGBuilder& GraphBuilder, const FBaseStylizationSettings& Settings, const FRDGImage& SourceBytes);
}
