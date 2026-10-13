// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"

struct FPostProcessSettings;

BEGIN_SHADER_PARAMETER_STRUCT(FColorRemapParameters, )
	SHADER_PARAMETER(FVector3f, MappingPolynomial)
END_SHADER_PARAMETER_STRUCT()

FColorRemapParameters GetColorRemapParameters();

FRDGTextureRef AddCombineLUTPass(FRDGBuilder& GraphBuilder, const FViewInfo& View);

// Inverse EOTF used by the tonemapper for SDR output devices (TONEMAPPING_SDR_INVEOTF_* in TonemapCommon.ush).
uint32 GetTonemappingSDRInvEOTF(const FPostProcessSettings& Settings);

// Whether the tonemapper applies the display gamma adjustment (InverseGamma.y) on SDR output devices.
bool DoesTonemapperApplyDisplayGammaAdjustment(const FPostProcessSettings& Settings);
