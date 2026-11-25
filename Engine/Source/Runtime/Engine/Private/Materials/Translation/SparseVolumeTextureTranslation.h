// Copyright Epic Games, Inc. All Rights Reserved.

// Translation of the samples of sparse volume textures.

#pragma once

#if WITH_EDITOR

#include "Materials/Translation/MaterialEmitter.h"

namespace MaterialTranslation
{

// The attribute set AttributeSet of the sparse volume texture Texture at UVW, at the mip Mip selects (float4).
MIR::FValueRef EmitSparseVolumeTextureSample(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef UVW, const FMaterialEmitter::FTextureSampleMip& Mip, int32 AttributeSet, ESamplerSourceMode SamplerSourceMode);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
