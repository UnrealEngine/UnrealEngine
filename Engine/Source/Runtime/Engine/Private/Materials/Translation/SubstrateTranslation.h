// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

struct FMaterialModuleParams;
namespace MIR { class FModule; }
namespace Substrate { struct FSubstrateTranslatorData; }

// Records the Substrate tree metadata of an analyzed material module so the shader compiler knows what BSDFs and
// features are in play: the Substrate tree and pixel members HLSL, and the Substrate environment defines, including
// the Substrate data the base pass exports for material baking, Lightmass and node previews.
void GenerateSubstrateMaterialCompilationOutputAndDefines(MIR::FModule& Module, Substrate::FSubstrateTranslatorData& SubstrateTranslatorData, const FMaterialModuleParams& Params);

#endif // WITH_EDITOR
