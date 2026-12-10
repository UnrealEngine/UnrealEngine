// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** One dab of a dab batch pass. Must match FMeshPaintDabData in MeshPaintDabData.ush. */
	struct FMeshPaintDabData
	{
		FVector4f AxisX;
		FVector4f AxisY;
		FVector4f Normal;
		/** Relative to the origin of the pass. */
		FVector4f Location;
		FVector4f Color;
	};

	/** One target of a dab batch pass. Must match FMeshPaintTargetData in MeshPaintDabData.ush. */
	struct FMeshPaintTargetData
	{
		/** Rows of the matrix from atlas local space to the pass relative world space. */
		FVector4f LocalToWorld[3];
		/** Rows of the inverse transpose. */
		FVector4f NormalToWorld[3];
		/** X: the most a local length can grow in world space, for the sphere of a tile. */
		FVector4f CullScale;
	};

	/** The passes of MeshPaintDabBatch.usf. Must match the MESHPAINT_PASS values there. */
	enum class EMeshPaintDabPass : uint8
	{
		/** Dabs on tiles of the texture, through a position atlas. */
		Atlas,
		/** Dabs on blocks of a sample list, which raise a scratch texture. */
		Samples,
		/** The scratch into the stroke layer and the working texture, on tiles, after the sample passes of a run of dabs. */
		Compose,
	};

	/** Applies a batch of dabs to a list of tiles of a paint texture, or to blocks of a sample list. */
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
		/** A value of EMeshPaintDabPass. */
		class FPassDim : SHADER_PERMUTATION_INT("MESHPAINT_PASS", 3);
		using FPermutationDomain = TShaderPermutationDomain<FPassDim, FLayerColorDim, FUnormDim>;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, AtlasPositionTexture)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, StartTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWWorkingTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWLayerColorTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWLayerMaskTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMeshPaintSurfaceSample>, SampleBuffer)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LayerMaskTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWScratchTexture)
			SHADER_PARAMETER(FVector4f, RunColor)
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
			/** The dispatch arguments the tile cull pass wrote. Null when the pass is dispatched over a known number of tiles. */
			RDG_BUFFER_ACCESS(DispatchArgs, ERHIAccess::IndirectArgs)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(FGlobalShaderPermutationParameters const& InParameters)
		{
			// A sample pass only reads the mask of the stroke layer, so it has no version for a layer color.
			const FPermutationDomain Permutation(InParameters.PermutationId);
			if (Permutation.Get<FPassDim>() == (int32)EMeshPaintDabPass::Samples && Permutation.Get<FLayerColorDim>())
			{
				return false;
			}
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

	/** Keeps the tiles of a list that a dab can reach, or the blocks of a sample list, and writes the dispatch arguments of the dab pass that runs on them. */
	class FMeshPaintTileCullCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FMeshPaintTileCullCS);
		SHADER_USE_PARAMETER_STRUCT(FMeshPaintTileCullCS, FGlobalShader);

		/** Tiles per thread group, one thread per tile. */
		static constexpr int32 ThreadGroupSize = 64;

		/** Set when the list holds blocks of a sample list, whose spheres are in a buffer, and not tiles of the texture. */
		class FBlocksDim : SHADER_PERMUTATION_BOOL("MESHPAINT_CULL_BLOCKS");
		using FPermutationDomain = TShaderPermutationDomain<FBlocksDim>;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CandidateTileBuffer)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWReachedTileBuffer)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWDispatchArgs)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, TileBoundsTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BlockBoundsBuffer)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMeshPaintDabData>, DabBuffer)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FMeshPaintTargetData>, TargetBuffer)
			SHADER_PARAMETER(float, CullRadius)
			SHADER_PARAMETER(uint32, NumCandidateTiles)
			SHADER_PARAMETER(uint32, NumTilesPerRow)
			SHADER_PARAMETER(uint32, NumDabs)
			SHADER_PARAMETER(uint32, NumTargets)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(FGlobalShaderPermutationParameters const& InParameters)
		{
			return ShouldCompilePaintShader(InParameters.Platform);
		}

		static void ModifyCompilationEnvironment(FGlobalShaderPermutationParameters const& InParameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(InParameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
			// The dab pass is a row of tiles, so a reached tile adds its thread groups to the row.
			OutEnvironment.SetDefine(TEXT("GROUPS_PER_TILE"), GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize);
		}
	};
}
