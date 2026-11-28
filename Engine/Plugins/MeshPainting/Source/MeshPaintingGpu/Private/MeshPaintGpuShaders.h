// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GlobalShader.h"
#include "MeshPaintPositionSource.h"
#include "RenderGraphResources.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"

namespace UE::MeshPaintingGpu
{
	/** The paint shaders only ever run in the editor, so they are not compiled for the platforms a cook targets. */
	bool ShouldCompilePaintShader(const EShaderPlatform InPlatform);

	/** One dab of a dab batch pass. Must match FMeshPaintDabData in MeshPaintDabBatch.usf. */
	struct FMeshPaintDabData
	{
		FVector4f AxisX;
		FVector4f AxisY;
		FVector4f Normal;
		/** Relative to the origin of the pass. */
		FVector4f Location;
		FVector4f Color;
	};

	/** One target of a dab batch pass. Must match FMeshPaintTargetData in MeshPaintDabBatch.usf. */
	struct FMeshPaintTargetData
	{
		/** Rows of the matrix from atlas local space to the pass relative world space. */
		FVector4f LocalToWorld[3];
		/** Rows of the inverse transpose. */
		FVector4f NormalToWorld[3];
	};

	/** Applies a batch of dabs to a list of tiles of a paint texture. */
	class FMeshPaintDabBatchCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FMeshPaintDabBatchCS);
		SHADER_USE_PARAMETER_STRUCT(FMeshPaintDabBatchCS, FGlobalShader);

		/** Threads per group along X and Y. A tile is a whole number of groups. */
		static constexpr int32 ThreadGroupSize = 8;
		static_assert(GAtlasTileSize % ThreadGroupSize == 0, "A tile must be a whole number of thread groups.");

		/** Set when the stroke stores a color per texel of its layer. Without it the whole layer has the stroke color. */
		class FLayerColorDim : SHADER_PERMUTATION_BOOL("MESHPAINT_LAYER_COLOR");
		/** Set when the working texture, the layer color and the stroke mask are 16 bit unorm textures and not float ones. */
		class FUnormDim : SHADER_PERMUTATION_BOOL("MESHPAINT_UNORM");
		using FPermutationDomain = TShaderPermutationDomain<FLayerColorDim, FUnormDim>;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, AtlasPositionTexture)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, AtlasNormalTexture)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, StartTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWWorkingTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWLayerColorTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWLayerMaskTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TileBuffer)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMeshPaintDabData>, DabBuffer)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMeshPaintTargetData>, TargetBuffer)
			SHADER_PARAMETER(FVector4f, FalloffParams)
			SHADER_PARAMETER(float, FalloffStrength)
			SHADER_PARAMETER(float, BrushFlow)
			SHADER_PARAMETER(FVector3f, AtlasBoundsMin)
			SHADER_PARAMETER(FVector3f, AtlasBoundsExtent)
			SHADER_PARAMETER(FVector4f, WriteMask)
			SHADER_PARAMETER(FVector4f, StrokeColor)
			SHADER_PARAMETER(FIntPoint, TextureSize)
			SHADER_PARAMETER(uint32, NumTilesPerRow)
			SHADER_PARAMETER(uint32, NumDabs)
			SHADER_PARAMETER(uint32, NumTargets)
			SHADER_PARAMETER(float, BackfaceCosine)
			SHADER_PARAMETER(uint32, bFill)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, BrushAlphaTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, BrushAlphaSampler)
			SHADER_PARAMETER(float, BrushAlphaMip)
			SHADER_PARAMETER(uint32, bHasBrushAlpha)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(FGlobalShaderPermutationParameters const& InParameters)
		{
			return ShouldCompilePaintShader(InParameters.Platform);
		}

		static void ModifyCompilationEnvironment(FGlobalShaderPermutationParameters const& InParameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(InParameters, OutEnvironment);
			// The shader takes its tile layout from the code that builds the dispatch, so the two can't drift apart.
			OutEnvironment.SetDefine(TEXT("MESHPAINT_TILE_SIZE"), GAtlasTileSize);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
			OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
		}
	};
}
