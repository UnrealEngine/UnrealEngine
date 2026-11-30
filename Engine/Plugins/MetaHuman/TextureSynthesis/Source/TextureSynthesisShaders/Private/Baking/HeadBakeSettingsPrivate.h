// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Baking/HeadBakeSettings.h"

/**
 * Module-internal helpers of the head bake settings; not exported.
 */
namespace UE::TextureSynthesis::Baking
{
/** Measures the mesh and evaluates the size guard. Reads only the positions. */
FHeadSizeMeasures MeasureHeadSize(const FAOBakeMesh& Mesh, const FHeadBakeSettings& Settings);

/**
 * The settings of the AO and the curvature bake passes for an atlas of AtlasSize texels. Lengths are float(value * HeadScale),
 * the ray length is float((offset + depth) * HeadScale) and the bounds are float(bound / HeadScale), each converted once
 * from double. At HeadScale 1 every value equals the float32 value of the FHeadSizeReference value and the diagonal-based lengths
 * on the archetype.
 */
bool ResolveHeadBakeSettings(const FHeadBakeSettings& Settings, FIntPoint AtlasSize, FAOBakeSettings& OutAO, FCurvatureBakeSettings& OutCurvature,
	FString& OutError);

/** Lowercase name of a guard result: pass, warn or fail. */
const TCHAR* LexToString(ESizeGuardResult Result);
}
