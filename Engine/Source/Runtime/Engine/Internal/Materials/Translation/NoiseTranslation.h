// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Translation of the procedural noises and the Sobol low-discrepancy sequences.

#pragma once

#if WITH_EDITOR

#include "Materials/Translation/MaterialEmitter.h"

#define UE_API ENGINE_API

namespace MaterialTranslation
{

// The noise at WorldPosition (absolute double3) (float). FilterWidth (float), null for 0, fades out the octaves finer
// than it.
MIR::FValueRef EmitNoise(FMaterialEmitter& Em, MIR::FValueRef WorldPosition, MIR::FValueRef FilterWidth, const FMaterialEmitter::FNoiseParams& Params);

// Overload taking a constant FNoiseOptions, the defaults if null.
UE_API MIR::FValueRef EmitNoise(FMaterialEmitter& Em, MIR::FValueRef WorldPosition, MIR::FValueRef FilterWidth, MIR::FValueRef Options);

// The vector noise Function at Position (float3): a float4 for the Perlin gradient (the gradient and the value) and
// Voronoi (the nearest point and its distance), a float3 for the others. Tiling repeats it every TileSize units.
UE_API MIR::FValueRef EmitVectorNoise(FMaterialEmitter& Em, MIR::FValueRef Position, EVectorNoiseFunction Function, int32 Quality, bool bTiling, float TileSize);

// The Sobol point Index (int) of the cell Cell (float2), scrambled by Seed (float2) (float2: the cell plus the point in
// it).
UE_API MIR::FValueRef EmitSobol(FMaterialEmitter& Em, MIR::FValueRef Cell, MIR::FValueRef Index, MIR::FValueRef Seed);

// The Sobol point Index (int) of the pixel for the current frame, scrambled by Seed (float2) (float2, from 0 to 1).
UE_API MIR::FValueRef EmitTemporalSobol(FMaterialEmitter& Em, MIR::FValueRef Index, MIR::FValueRef Seed);

} // namespace MaterialTranslation

#undef UE_API

#endif // WITH_EDITOR
