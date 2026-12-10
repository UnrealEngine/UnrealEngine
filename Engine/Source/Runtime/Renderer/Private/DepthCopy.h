// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DepthCopy.h: Depth copy utilities.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphUtils.h"
#include "GlobalShader.h"

class FViewInfo;

namespace DepthCopy
{

// This is a temporary workaround while we get AddCopyTexturePass to do a proper copy of depth texture (with source texture HTile maintained).
// On some platforms this is not the case: depth is decompressed so that the depth format can be read through SRV and HTile optimizations are thus lost on the source texture.
// While we wait for such support, we do a simple copy from SRV to UAV.
void AddViewDepthCopyCSPass(FRDGBuilder& GraphBuilder, FViewInfo& View, FRDGTextureRef SourceSceneDepthTexture, FRDGTextureRef DestinationDepthTexture);

class FCopyDepthPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FCopyDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FCopyDepthPS, FGlobalShader);

	class FMSAASampleCount : SHADER_PERMUTATION_SPARSE_INT("MSAA_SAMPLE_COUNT", 1, 2, 4, 8);
	/** Whether the source is a texture array, e.g. with mobile multiview. Not an SRV dimension override, which not all RHIs honor. */
	class FTextureArray : SHADER_PERMUTATION_BOOL("TEXTURE_ARRAY");
	using FPermutationDomain = TShaderPermutationDomain<FMSAASampleCount, FTextureArray>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return !PermutationVector.Get<FTextureArray>() || PermutationVector.Get<FMSAASampleCount>() == 1;
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, DepthTextureMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, DepthTextureArray)
		SHADER_PARAMETER(FIntPoint, SourceOffset)
		SHADER_PARAMETER(uint32, SourceSlice)
		RENDER_TARGET_BINDING_SLOTS()
		END_SHADER_PARAMETER_STRUCT()
};

enum class EDepthCopyStencilMode : uint8
{
	Clear,  // Zero stencil - PS path
	Keep,   // Preserve destination stencil - allows fast CS+HTILE path when available
};

/**
 * Copies depth with a pixel shader into DestinationRect of DestinationDepthTexture. Each destination pixel reads the source texel at the pixel plus SourceOffset,
 * from SourceSlice when the source is a texture array. Unlike AddCopyTexturePass, it can copy part of a depth subresource, and between offsets.
 */
void AddDepthCopyPSPass(
	FRDGBuilder& GraphBuilder,
	FGlobalShaderMap* ShaderMap,
	FRDGTextureRef SourceDepthTexture,
	FRDGTextureRef DestinationDepthTexture,
	const FIntRect& DestinationRect,
	FIntPoint SourceOffset = FIntPoint::ZeroValue,
	uint32 SourceSlice = 0,
	EDepthCopyStencilMode StencilMode = EDepthCopyStencilMode::Clear);

// This is a temporary workaround while we get AddCopyTexturePass to do a proper copy of depth texture (with source texture HTile maintained).
// This one does a depth buffer copy via pixel shader depth output. This is valid on some platform having moore complex HTile management.
void AddViewDepthCopyPSPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef SourceSceneDepthTexture, FRDGTextureRef DestinationDepthTexture, bool bKeepDestStencil = false);

void AddViewDepthCopyPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef SourceDepthTexture, FRDGTextureRef DestinationDepthTexture, EDepthCopyStencilMode StencilMode = EDepthCopyStencilMode::Clear);

};

