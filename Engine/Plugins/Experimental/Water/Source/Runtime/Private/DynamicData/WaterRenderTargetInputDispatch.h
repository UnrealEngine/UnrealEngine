// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class FRDGBuilder;

/** Borrowed post-update output. Bind OutputUAV in RDG pass parameters without SkipBarrier so overlapping inputs retain compositing order.
 *  Read/modify/write inputs must require UAV reads for the target format or copy existing values to scratch before blending. */
struct FWaterRenderTargetInputDispatchData
{
	FRDGTextureUAVRef OutputUAV = nullptr;
	uint32 SliceIndex = 0;
	uint32 Resolution = 0;

	// Compact tile indices and wrapped indirect args, shared by all simulation steps in this invocation.
	FRDGBufferRef TileIndices = nullptr;
	FRDGBufferRef GenerateArgs = nullptr;
	uint32 TileCapacity = 0;

	// Max is exclusive; boundary tiles must reject texels outside this rectangle.
	FIntRect TexelRect = FIntRect(0, 0, 0, 0);
	FVector PreViewTranslation = FVector::ZeroVector;
	FVector2f CenterTranslated = FVector2f::ZeroVector;
	float WorldExtent = 0.0f;

	// Viewer-distance factor only; CreateWaterInputBoundsUniformBuffer also applies the authored weight.
	float InputWeight = 1.0f;
};

BEGIN_SHADER_PARAMETER_STRUCT(FWaterRenderTargetTileParameters, )
	RDG_BUFFER_ACCESS(GenerateArgs, ERHIAccess::IndirectArgs)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, TileDispatchArgs)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, TileIndices)
	SHADER_PARAMETER(FIntPoint, TexelMin)
	SHADER_PARAMETER(FIntPoint, TexelMax)
	SHADER_PARAMETER(uint32, SliceIndex)
	SHADER_PARAMETER(uint32, Resolution)
END_SHADER_PARAMETER_STRUCT()

/** Bind the same tile addressing for scratch copies and input evaluation. */
WATER_API FWaterRenderTargetTileParameters MakeWaterRenderTargetTileParameters(FRDGBuilder& GraphBuilder, const FWaterRenderTargetInputDispatchData& Input);

/** Copy selected scalar float/UNORM texels to scratch before blending. Vector and integer formats require a different copy shader.
 *  Index with compact tile slot * 64 + thread index; read scratch while writing the original target. */
WATER_API FRDGBufferSRVRef AddWaterRenderTargetCopyToScratchPass(FRDGBuilder& GraphBuilder, const FWaterRenderTargetInputDispatchData& Input);
