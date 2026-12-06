// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIDefinitions.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"

#define UE_API RENDERASSETS_API

class FMaterial;
struct FMaterialShaderParameters;

// Helper functions for hair strands shaders
UE_API bool IsHairStrandsGeometrySupported(const EShaderPlatform Platform);
UE_API bool IsCompatibleWithHairStrands(const FMaterial* Material, const ERHIFeatureLevel::Type FeatureLevel);
UE_API bool IsCompatibleWithHairStrands(EShaderPlatform Platform, const FMaterialShaderParameters& Parameters);

#undef UE_API
