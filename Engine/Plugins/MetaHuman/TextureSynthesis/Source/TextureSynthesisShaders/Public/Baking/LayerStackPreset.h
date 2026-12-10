// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/LayerStackGPU.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Templates/SharedPointer.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

namespace UE::TextureSynthesis::Baking
{
/**
 * Reads a ts-lighting-preset file of a resource source (preset.json in a folder under LightingPresets; PresetFile is
 * relative to the source) into layer stack settings, loading the kernels, bitmap masks and stroke maps from the
 * preset's folder. Masks are 16-bit PNGs, value / 65535; kernels are raw float32 of the recorded size. The resources
 * must match TextureSize. A visible layer that uses the curvature generator takes CurvatureKernels, the kernels of the
 * caller for a preset of another atlas size such as FNv2 at 1024 x 1024 (LoadCurvatureGeneratorKernels); a null
 * CurvatureKernels loads the default kernels (GetDefaultCurvatureGeneratorKernels). On failure OutError names the
 * problem; the function does not log.
 */
UE_API bool ReadLayerStackPreset(const IResourceSource& Source, const FString& PresetFile, FIntPoint TextureSize, const TSharedPtr<const FCurvatureGeneratorKernels>& CurvatureKernels,
	FLayerStackSettings& OutSettings, FString& OutError);
}

#undef UE_API
