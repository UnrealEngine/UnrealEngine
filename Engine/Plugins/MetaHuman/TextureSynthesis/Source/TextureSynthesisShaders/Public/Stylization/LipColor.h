// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Stylization/LipCoverage.h"
#include "Stylization/StylizationTypes.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * The lip color stage of the Stylization App: a feathered blend of one color over the lip coverage, applied to the
 * 1024 x 1024 prepared image after the cubic enlargement and before the FNv1 reprojection. Ports lip_colour.py
 * LipCoverage.feather and LipCoverage.compose and the validation of source_state.py validate_lip_settings. The stage
 * receives the color as bytes and applies it as given; the app's measurement of the original lip color of a source is
 * not ported. Shader: Shaders/Private/Stylization/LipColor.usf.
 */
namespace UE::TextureSynthesis::Stylization
{
struct FLipColorSettings
{
	/** The lip color as encoded sRGB bytes, 0 to 255 each. */
	FIntVector RGB = FIntVector(0);
	/** Feather radius in DHI reference texels at 1024 x 1024, 0 to 16 and at most the coverage's maximum core radius. */
	float Feather = 2.0f;
	/** 0 to 1. */
	float Opacity = 1.0f;

	UE_API bool Validate(const FLipCoverage& Coverage, FString& OutError) const;
};

/** The coverage and signed distance uploaded for one render graph. */
struct FLipCoverageRDG
{
	FRDGScalarImage Coverage;
	FRDGScalarImage SignedDistance;
	FIntPoint Size = FIntPoint::ZeroValue;
};
}

#undef UE_API
