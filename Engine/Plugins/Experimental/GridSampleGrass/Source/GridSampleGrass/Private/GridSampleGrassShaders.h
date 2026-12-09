// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "GridSampleGrassExclusion.h"
#include "ShaderParameterStruct.h"

/** Regenerates the per-cell seed layer (type/density/height/color variation) for the current clipmap window. */
class FGridSampleGrassSeedCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassSeedCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassSeedCS, FGlobalShader);
	class FCoverage : SHADER_PERMUTATION_BOOL("GRIDSAMPLEGRASS_COVERAGE");
	/** Grass actor outlines decide where grass grows, and each cell stores which actor owns it. */
	class FInclusion : SHADER_PERMUTATION_BOOL("GRIDSAMPLEGRASS_INCLUSION");
	using FPermutationDomain = TShaderPermutationDomain<FCoverage, FInclusion>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, SeedTexture)
		SHADER_PARAMETER(FIntVector4, SeedUpdateRect)
		SHADER_PARAMETER(FIntPoint, SeedOriginOffset)
		SHADER_PARAMETER(FIntPoint, GridOriginCell)
		SHADER_PARAMETER(int32, GridResolution)
		SHADER_PARAMETER(uint32, PlacementSeed)
		SHADER_PARAMETER(uint32, NumGrassTypes)
		SHADER_PARAMETER(FVector4f, TypeCumWeights0)
		SHADER_PARAMETER(FVector4f, TypeCumWeights1)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, CoverageTexture)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassExclusionShape>, ExclusionShapes)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, ExclusionVertices)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, ExclusionEdgeBounds)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, CoverageTiles)
		SHADER_PARAMETER(uint32, CoverageTilesPerRow)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, PrevCoverageTexture)
		SHADER_PARAMETER(FIntPoint, CoverageOriginDelta)
		SHADER_PARAMETER(uint32, bReusePrevCoverage)
		SHADER_PARAMETER(float, CoverageCellSizeCm)
		SHADER_PARAMETER(float, CoverageInvRangeCm)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassExclusionShape>, InclusionShapes)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, InclusionVertices)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, InclusionEdgeBounds)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassChunkPlane>, InclusionPlanes)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InclusionTiles)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("EXCLUSION_EDGES_PER_BLOCK"), ExclusionEdgesPerBlock);
		OutEnvironment.SetDefine(TEXT("GRIDSAMPLEGRASS_NO_CHUNK"), FGridSampleGrassChunkShapes::NoChunk);
	}

	// Check bounds for groups of edges so we can skip distant parts of a spline without changing its shape.
	static constexpr uint32 ExclusionEdgesPerBlock = 32;
	static constexpr uint32 ThreadGroupSize = 8;
};

/** Copies one Landscape component's heightmap into the normalized height window. */
class FGridSampleGrassHeightCopyCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassHeightCopyCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassHeightCopyCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LandscapeHeightmap)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LandscapeWeightmap)
		SHADER_PARAMETER(FVector4f, HoleChannelMask)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWHeightWindow)
		SHADER_PARAMETER(FIntPoint, HeightmapTexelBase)
		SHADER_PARAMETER(FIntPoint, WindowTexelMin)
		SHADER_PARAMETER(FIntPoint, WindowTexelCount)
		SHADER_PARAMETER(FIntPoint, VertexOffset)
		SHADER_PARAMETER(int32, SampleStride)
		SHADER_PARAMETER(int32, SubsectionSizeQuads)
		SHADER_PARAMETER(int32, NumSubsections)
		SHADER_PARAMETER(int32, HeightmapMip)
		SHADER_PARAMETER(int32, HeightmapMipBias)
		SHADER_PARAMETER(int32, WeightmapMip)
		SHADER_PARAMETER(int32, WeightmapMipBias)
		SHADER_PARAMETER(FVector2f, HeightEncode)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("GRIDSAMPLEGRASS_HEIGHT_COPY"), 1);
	}

	static constexpr uint32 ThreadGroupSize = 8;
};

/** Copies one Landscape component's coarse heightmap mips into its tiles of the packed LOD texture. */
class FGridSampleGrassLodPackCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassLodPackCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassLodPackCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LandscapeHeightmap)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWLodPacked)
		SHADER_PARAMETER(FIntPoint, HeightmapTexelBase)
		SHADER_PARAMETER(FIntPoint, LodTile)
		SHADER_PARAMETER(int32, HeightmapMip)
		SHADER_PARAMETER(int32, HeightmapMipBias)
		SHADER_PARAMETER(FIntVector4, LandscapeLodGrid)		// xy: tiles, zw: height window texel of the first tile's vertex 0
		SHADER_PARAMETER(FIntVector4, LandscapeLodShape)	// x: component quads, y: subsection quads, z: subsections, w: coarse LODs stored
		SHADER_PARAMETER(FVector2f, HeightEncode)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("GRIDSAMPLEGRASS_LANDSCAPE_LOD"), 1);
	}

	static constexpr uint32 ThreadGroupSize = 8;
};

/** Writes the height the Landscape draws at each height window vertex this frame, from its section LODs and packed coarse mips. */
class FGridSampleGrassDrawnHeightCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassDrawnHeightCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassDrawnHeightCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FullDetailHeights)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LandscapeLodPacked)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, LandscapeLodTable)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWDrawnHeights)
		SHADER_PARAMETER(FIntPoint, DrawnHeightsSize)
		SHADER_PARAMETER(FIntVector4, LandscapeLodGrid)		// xy: tiles, zw: height window texel of the first tile's vertex 0
		SHADER_PARAMETER(FIntVector4, LandscapeLodShape)	// x: component quads, y: subsection quads, z: subsections, w: coarse LODs stored
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("GRIDSAMPLEGRASS_LANDSCAPE_LOD"), 1);
	}

	static constexpr uint32 ThreadGroupSize = 8;
};

/** Initializes bin counts, instance records and indirect arguments. */
class FGridSampleGrassInitCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassInitCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassInitCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassBinInfo>, BinTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, InstanceData)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, BinCounts)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, IndirectArgs)
		SHADER_PARAMETER(uint32, NumBins)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}

	static constexpr uint32 ThreadGroupSize = 64;
};

/** Expands gridmap cells into culled, binned, packed grass instance records. */
class FGridSampleGrassExpandCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassExpandCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassExpandCS, FGlobalShader);
	/** 0: grass plane, 1: height texture, 2: plane of the grass actor that owns the cell. */
	class FHeightSource : SHADER_PERMUTATION_INT("GRIDSAMPLEGRASS_HEIGHT", 3);
	class FCoverage : SHADER_PERMUTATION_BOOL("GRIDSAMPLEGRASS_COVERAGE");
	/** Preset fields fade grass in from their grass actor outlines. */
	class FOutlineFade : SHADER_PERMUTATION_BOOL("GRIDSAMPLEGRASS_OUTLINE_FADE");
	using FPermutationDomain = TShaderPermutationDomain<FHeightSource, FCoverage, FOutlineFade>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, SeedTexture)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, DeformationTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, HeightTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, HeightSampler)
		SHADER_PARAMETER(FVector4f, HeightTransform)
		SHADER_PARAMETER(FVector3f, HeightDecode)	// x: min Z, y: Z range, z: 1 when the window holds terrain
		SHADER_PARAMETER(FVector4f, HeightTextureSize)	// xy: texels, zw: 1/texels
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, CoverageTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, CoverageSampler)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassChunkPlane>, ChunkPlanes)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassBinInfo>, BinTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, InstanceData)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, BinCounts)
		SHADER_PARAMETER(FIntPoint, GridOriginCell)
		SHADER_PARAMETER(FIntPoint, SeedOriginOffset)
		SHADER_PARAMETER(FIntVector4, DispatchRect)		// xy: first texel, zw: texels dispatched
		SHADER_PARAMETER(FUintVector4, GridParams)		// x: grid resolution, y: slots per cell axis, z: placement seed, w: num types
		SHADER_PARAMETER(FUintVector4, BinParams)		// x: rings in use, y: azimuths, z: forced ring low 16 + forced type high 16 (0xffff = off each), w: flag bits
		SHADER_PARAMETER(FVector4f, ViewParams)			// xy: view position cm, z: height above plane (world Z with heightmap), w: plane Z cm
		SHADER_PARAMETER(FVector4f, PlaneRect)			// xy: plane centre cm, zw: plane half extent cm
		SHADER_PARAMETER(FVector4f, DistanceParams)		// x: cell size cm, y: cull margin cm, z: card band start cm, w: far card ramp start cm
		SHADER_PARAMETER(float, MaxDrawDistanceCm)
		SHADER_PARAMETER(FVector4f, RingEndsCm)
		SHADER_PARAMETER(FVector4f, RingJitterSpansCm)
		SHADER_PARAMETER(FVector4f, RingCardWidthScales)
		/** Ring density and footprint thinning. Non-card rings also include global and dynamic density. */
		SHADER_PARAMETER(FVector4f, RingPassRateScales)
		/** Per-ring content code (EGridSampleGrassRingContent) and the first bin index each ring owns. */
		SHADER_PARAMETER(FUintVector4, RingContents)
		SHADER_PARAMETER(FUintVector4, RingBinBases)
		/** Always four. Planes the view does not use are set so the test can never reject. */
		SHADER_PARAMETER_ARRAY(FVector4f, FrustumPlanes, [4])
		// Coverage boundary baked from the spline; the branch is uniform so it costs nothing when unset.
		SHADER_PARAMETER_TEXTURE(Texture2D, SplineMask)
		SHADER_PARAMETER_SAMPLER(SamplerState, SplineMaskSampler)
		SHADER_PARAMETER(FVector4f, SplineMaskTransform)	// xy: mask centre cm, zw: 0.5 / mask half extent
		SHADER_PARAMETER(FVector3f, SplineEdgeParams)		// x: feather decode, y: falloff decode, z: target clump size. 0 decode disables the effect.
		// Artist knobs arrive pre-combined
		SHADER_PARAMETER(FVector4f, RingParams)			// x: last boundary jitter span cm, y: last ring end cm, z: coarse reject distance cm, w: cell density -> scale
		SHADER_PARAMETER(FVector4f, GeoParams)			// x: handoff start cm, y: 1/handoff range, z: handoff min pass rate, w: 1/geometry shrink fade
		SHADER_PARAMETER(FVector4f, CardDensityParams)	// x: density at handoff, y: base density, z: far ring factor, w: 1/outer fade
		SHADER_PARAMETER(FVector4f, CardRampParams)		// x: 1/near ramp, y: 1/far ramp, z: near scale boost, w: far scale boost
		SHADER_PARAMETER(FVector3f, CardShapeParams)		// x: 1/card shrink fade, y: azimuth dither step, z: yaw jitter
		SHADER_PARAMETER(FVector3f, OrthographicToView)	// xy: ground direction toward an orthographic camera, never zero, z: pitch sine
		SHADER_PARAMETER(FVector4f, CardSizeParams)		// x: growth start cm, y: inverse growth range, z: half maximum growth, w: near-density ramp start cm
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		// Heights and fade distances come from the coverage cells. Only preset fields fade, and they always have a height source.
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FOutlineFade>())
		{
			return PermutationVector.Get<FCoverage>() && PermutationVector.Get<FHeightSource>() != 0;
		}
		return PermutationVector.Get<FHeightSource>() != 2 || PermutationVector.Get<FCoverage>();
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("GRIDSAMPLEGRASS_NO_CHUNK"), FGridSampleGrassChunkShapes::NoChunk);
	}

	static constexpr uint32 ThreadGroupSize = 64;
};

/** Updates indirect arguments for occupied bins. */
class FGridSampleGrassArgsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassArgsCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassArgsCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGridSampleGrassBinInfo>, BinTable)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, ArgsBinCounts)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, IndirectArgs)
		SHADER_PARAMETER(uint32, NumBins)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}

	static constexpr uint32 ThreadGroupSize = 64;
};

/** Corner-overlay blit for gridmap/atlas debug views. */
class FGridSampleGrassDebugBlitVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassDebugBlitVS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassDebugBlitVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
	END_SHADER_PARAMETER_STRUCT()
};

class FGridSampleGrassDebugBlitPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassDebugBlitPS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassDebugBlitPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DebugTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, DebugSampler)
		SHADER_PARAMETER(FVector2f, DebugUVOffset)
		SHADER_PARAMETER(uint32, DebugChannelMode)
	END_SHADER_PARAMETER_STRUCT()
};

/** Clump capture into the impostor atlas. */
class FGridSampleGrassCaptureVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassCaptureVS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassCaptureVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FMatrix44f, CaptureLocalToClip)
	END_SHADER_PARAMETER_STRUCT()
};

class FGridSampleGrassCapturePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassCapturePS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassCapturePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
	END_SHADER_PARAMETER_STRUCT()
};

/** Bleeds opaque atlas colors into transparent texels. */
class FGridSampleGrassDilateCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassDilateCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassDilateCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, DilateSource)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, DilateTarget)
		SHADER_PARAMETER(FIntPoint, DilateSize)
		SHADER_PARAMETER(FIntVector, DilateTile)
	END_SHADER_PARAMETER_STRUCT()

	/** Mirrored by the numthreads literal in DilateMainCS: the shared .usf cannot take a per-shader define. */
	static constexpr uint32 ThreadGroupSize = 8;
};

/** Filters each padded tile independently, retaining unscaled alpha for the next mip. */
class FGridSampleGrassMipCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassMipCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassMipCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, MipSource)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, MipTarget)
		SHADER_PARAMETER(FIntPoint, MipExtent)
		SHADER_PARAMETER(FIntVector, MipTile)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 ThreadGroupSize = 8;
};

/** Counts the full-resolution opacity coverage once per tile for all mip correction passes. */
class FGridSampleGrassBaseCoverageCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassBaseCoverageCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassBaseCoverageCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, CoverageBase)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, CoverageBaseCountTarget)
		SHADER_PARAMETER(FIntVector, CoverageBaseTile)
		SHADER_PARAMETER(FIntPoint, CoverageTileCount)
		SHADER_PARAMETER(float, CoverageClipValue)
	END_SHADER_PARAMETER_STRUCT()
};

/** Matches each tile's mip alpha coverage to its original capture at the material's clip value. */
class FGridSampleGrassMipCoverageCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassMipCoverageCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassMipCoverageCS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, CoverageSource)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, CoverageBaseCounts)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, CoverageTarget)
		SHADER_PARAMETER(FIntVector, CoverageBaseTile)
		SHADER_PARAMETER(FIntVector, CoverageMipTile)
		SHADER_PARAMETER(FIntPoint, CoverageTileCount)
		SHADER_PARAMETER(float, CoverageClipValue)
	END_SHADER_PARAMETER_STRUCT()
};

/** Fits an inset octagon hull to one atlas tile's silhouette. */
class FGridSampleGrassHullFitCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassHullFitCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassHullFitCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, HullAtlas)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, HullPositions)
		/** One packed half2 per hull vertex, so cards share the clump UV vertex layout. */
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, HullUVs)
		SHADER_PARAMETER(FIntPoint, HullTileOrigin)
		SHADER_PARAMETER(FIntPoint, HullTileSize)
		SHADER_PARAMETER(FVector2f, HullLocalHalfSizeCm)
		SHADER_PARAMETER(uint32, HullVertexBase)
		SHADER_PARAMETER(uint32, HullUseQuad)
	END_SHADER_PARAMETER_STRUCT()
};

/** Decays and scroll-shifts the deformation layer, then stamps this frame's interactors. */
class FGridSampleGrassDeformationCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FGridSampleGrassDeformationCS);
	SHADER_USE_PARAMETER_STRUCT(FGridSampleGrassDeformationCS, FGlobalShader);

	static constexpr int32 MaxInteractors = 16;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, PrevDeformationTexture)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, DeformationTexture)
		SHADER_PARAMETER(FIntPoint, OriginDeltaTexels)
		SHADER_PARAMETER(FVector2f, GridOriginWorldCm)
		SHADER_PARAMETER(float, CellSizeCm)
		SHADER_PARAMETER(int32, GridResolution)
		SHADER_PARAMETER(float, DecayAmount)
		SHADER_PARAMETER(uint32, NumInteractors)
		SHADER_PARAMETER_ARRAY(FVector4f, Interactors, [MaxInteractors])
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}

	static constexpr uint32 ThreadGroupSize = 8;
};
