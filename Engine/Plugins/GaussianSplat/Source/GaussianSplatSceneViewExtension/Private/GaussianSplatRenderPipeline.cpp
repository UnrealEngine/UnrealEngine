// Copyright Epic Games, Inc. All Rights Reserved.

#include "GaussianSplatRenderPipeline.h"

#include "SceneView.h"
#include "ScreenPass.h"
#include "GPUSort.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "ShaderCompilerCore.h"
#include "RenderGraphUtils.h"
#include "RenderGraphResources.h"
#include "PixelShaderUtils.h"
#include "RHIStaticStates.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "BlueNoise.h"

DECLARE_GPU_STAT(GaussianSplat);

static TAutoConsoleVariable<int32> CVarGaussianSplatDebug(
	TEXT("r.GaussianSplat.Debug"),
	0,
	TEXT("Enables debugging environment (default = 0)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatTileSize(
	TEXT("r.GaussianSplat.TileSize"),
	8,
	TEXT("The dimension for tiled rasterization (default = 8)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatMaxSplatOverlap(
	TEXT("r.GaussianSplat.MaxSplatOverlap"),
	16,
	TEXT("The maximum number of splat overlap to support (default = 16)\n")
	TEXT("Presented as the high-water mark for splat budget allocation: NumSplats * MaxSplatOverlap"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatHardwareRasterization(
	TEXT("r.GaussianSplat.HardwareRasterization"),
	1,
	TEXT("Use hardware rasterization (VS+PS) instead of tiled compute (default = 1)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatGPUDrivenPipeline(
	TEXT("r.GaussianSplat.GPUDrivenPipeline"),
	1,
	TEXT("Enables GPU-Driven Pipeline (default = 1)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatBlueNoise(
	TEXT("r.GaussianSplat.BlueNoise"),
	1,
	TEXT("Determines if Blue Noise is used (default = 1)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatDepth(
	TEXT("r.GaussianSplat.Depth"),
	0,
	TEXT("Determines if Gaussian Splats write to the depth buffer:\n")
	TEXT("0 = off (default)\n")
	TEXT("1 = hardware depth\n")
	TEXT("2 = stochastic depth\n")
	TEXT("3 = expected depth"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatStochasticDepthFormat(
	TEXT("r.GaussianSplat.StochasticDepthFormat"),
	1,
	TEXT("Backing format for depth:\n")
	TEXT("0 = 8-bit unorm\n")
	TEXT("1 = 16-bit unorm (default)\n")
	TEXT("2 = 16-bit floating point\n")
	TEXT("3 = 32-bit floating point\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatVelocity(
	TEXT("r.GaussianSplat.Velocity"),
	0,
	TEXT("Write into the scene velocity buffer (default = 0)\n")
	TEXT("Velocity writes require depth writes to also be enabled"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGaussianSplatHardwareRasterizationOpacityThreshold(
	TEXT("r.GaussianSplat.HardwareRasterization.OpacityThreshold"),
	0.001f,
	TEXT("Minimum alpha for a fragment to be accepted (default = 0.001)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGaussianSplatShadingOpacityThreshold(
	TEXT("r.GaussianSplat.Shading.OpacityThreshold"),
	0.0f,
	TEXT("Minimum alpha for a Gaussian to be shaded (default = 0)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGaussianSplatShadingFrustumCull(
	TEXT("r.GaussianSplat.Shading.FrustumCull"),
	1,
	TEXT("Apply frustum culling during shading (default = 1)"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGaussianSplatExpectedDepthScale(
	TEXT("r.GaussianSplat.ExpectedDepthScale"),
	100.0f,
	TEXT("The scaling divisor when computing expected depth (default = 100)"),
	ECVF_RenderThreadSafe);

namespace
{
	int32 GetTileSize()
	{
		return FMath::Max(CVarGaussianSplatTileSize.GetValueOnRenderThread(), 1);
	}

	int32 GetMaxSplatOverlap()
	{
		return FMath::Max(CVarGaussianSplatMaxSplatOverlap.GetValueOnRenderThread(), 1);
	}

	bool IsDebug()
	{
		return CVarGaussianSplatDebug.GetValueOnRenderThread() != 0;
	}

	enum class EGaussianSplatDepthMode : uint8
	{
		Off = 0,
		Hardware = 1,
		Stochastic = 2,
		Expected = 3
	};

	EGaussianSplatDepthMode GetDepthMode()
	{
		return static_cast<EGaussianSplatDepthMode>(FMath::Clamp(CVarGaussianSplatDepth.GetValueOnRenderThread(), 0, 3));
	}

	bool IsBlueNoiseEnabled()
	{
		return CVarGaussianSplatBlueNoise.GetValueOnRenderThread() != 0;
	}

	EPixelFormat GetStochasticDepthFormat()
	{
		switch (CVarGaussianSplatStochasticDepthFormat.GetValueOnRenderThread())
		{
		case 0:  return PF_G8;
		case 1:  return PF_G16;
		case 2:  return PF_R16F;
		default: return PF_R32_FLOAT;
		}
	}

	bool IsVelocityEnabled()
	{
		return CVarGaussianSplatVelocity.GetValueOnRenderThread() != 0;
	}

	float GetHardwareRasterizationOpacityThreshold()
	{
		return FMath::Max(CVarGaussianSplatHardwareRasterizationOpacityThreshold.GetValueOnRenderThread(), 0.0f);
	}

	float GetShadingOpacityThreshold()
	{
		return FMath::Max(CVarGaussianSplatShadingOpacityThreshold.GetValueOnRenderThread(), 0.0f);
	}

	bool IsFrustumCullingEnabledForShading()
	{
		return CVarGaussianSplatShadingFrustumCull.GetValueOnRenderThread() != 0;
	}

	float GetExpectedDepthScale()
	{
		return FMath::Max(CVarGaussianSplatExpectedDepthScale.GetValueOnRenderThread(), 0.001f);
	}
}

bool GaussianSplat::IsHardwareRasterization()
{
	return CVarGaussianSplatHardwareRasterization.GetValueOnRenderThread() != 0;
}

bool GaussianSplat::IsGPUDrivenPipeline()
{
	return CVarGaussianSplatHardwareRasterization.GetValueOnRenderThread() != 0 &&
		CVarGaussianSplatGPUDrivenPipeline.GetValueOnRenderThread() != 0;
}

struct FShadedGaussianSplatData
{
	FVector4f Position;
	FVector4f Axes;
	FVector4f Color;
};

class FShadeGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FShadeGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FShadeGaussianSplatCS, FGlobalShader);

	// Permutations
	class FCoordinateSpace : SHADER_PERMUTATION_INT ("COORDINATE_SPACE", 3);
	class FGpuDrivenPipeline : SHADER_PERMUTATION_BOOL("GAUSSIAN_SPLAT_GPU_DRIVEN_PIPELINE");
	class FFrustumCull : SHADER_PERMUTATION_BOOL("FRUSTUM_CULL");
	class FSHDegree : SHADER_PERMUTATION_INT ("SH_DEGREE", 4);
	using FPermutationDomain = TShaderPermutationDomain<FCoordinateSpace, FGpuDrivenPipeline, FFrustumCull, FSHDegree>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Scene data
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		// Need private dependency on the Renderer module in your Build.cs:
		// PrivateDependencyModuleNames.Add("Renderer");
		// SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)

		// Transform data
		SHADER_PARAMETER(FMatrix44f, LocalToWorld)
		SHADER_PARAMETER(FMatrix44f, WorldToLocal)

		// Buffer data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, GaussianSplatBuffer)

		// Compression
		SHADER_PARAMETER(uint32, BufferFormat)
		SHADER_PARAMETER(uint32, BufferStride)
		SHADER_PARAMETER(FVector3f, PositionScale)
		SHADER_PARAMETER(FVector3f, PositionBias)
		SHADER_PARAMETER(FVector3f, ScaleScale)
		SHADER_PARAMETER(FVector3f, ScaleBias)
		SHADER_PARAMETER(FVector3f, SHScale)
		SHADER_PARAMETER(FVector3f, SHBias)
		SHADER_PARAMETER(FVector4f, ColorScale)
		SHADER_PARAMETER(FVector4f, ColorBias)

		// Per-component overrides
		SHADER_PARAMETER(float, PointScaleFactor)
		SHADER_PARAMETER(float, OpacityScale)

		SHADER_PARAMETER(float, OpacityThreshold)

		// Output
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FShadedGaussianSplatData>, RWShadedGaussianSplatBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSplatCount)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());

		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FGpuDrivenPipeline>())
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
		}
	}
};

IMPLEMENT_GLOBAL_SHADER(FShadeGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatShading.usf", "MainCS", SF_Compute);

// Applies the inverse tone curve to the splat scratch, then composites onto SceneColor
// via ROP premultiplied alpha-over with transmittance carried in .a to match UE
// SceneColor convention.
class FInverseToneCurvePostBlendPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FInverseToneCurvePostBlendPS);
	SHADER_USE_PARAMETER_STRUCT(FInverseToneCurvePostBlendPS, FGlobalShader);

	class FApplyInverseToneCurve : SHADER_PERMUTATION_BOOL("APPLY_INVERSE_TONE_CURVE");
	using FPermutationDomain = TShaderPermutationDomain<FApplyInverseToneCurve>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureInput, SplatColor)
		SHADER_PARAMETER_TEXTURE(Texture3D, InverseToneCurveLUT)
		SHADER_PARAMETER_SAMPLER(SamplerState, InverseToneCurveLUTSampler)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(float, Strength)
		SHADER_PARAMETER(float, InverseToneCurveLUTEdge)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FInverseToneCurvePostBlendPS, "/Plugin/GaussianSplat/Private/GaussianSplatInverseToneCurvePostBlend.usf", "MainPS", SF_Pixel);

struct FTileCountDebugData
{
	FIntPoint Tile0;
	FIntPoint Tile1;
};

class FTileCountGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FTileCountGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FTileCountGaussianSplatCS, FGlobalShader);

	// Permutations
	class FShaderDebug : SHADER_PERMUTATION_BOOL("SHADER_DEBUG");
	using FPermutationDomain = TShaderPermutationDomain<FShaderDebug>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		SHADER_PARAMETER(FIntPoint, TileSize)
		SHADER_PARAMETER(FIntPoint, TileDimension)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWTileCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWMinDepthPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWMaxDepthPerTileBuffer)

		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FTileCountDebugData>, RWTileDebugBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FTileCountGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatTileCount.usf", "MainCS", SF_Compute);

class FPrefixSumGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPrefixSumGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FPrefixSumGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, NumItems)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, ItemBuffer)

		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWPrefixSumBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 1024; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
		OutEnvironment.SetDefine(TEXT("NUM_THREADS_PER_GROUP"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FPrefixSumGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatPrefixSum.usf", "MainCS", SF_Compute);

class FFillSplatIndexListGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FFillSplatIndexListGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FFillSplatIndexListGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		SHADER_PARAMETER(FIntPoint, TileSize)
		SHADER_PARAMETER(FIntPoint, TileDimension)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatOffsetPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, MinDepthPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, MaxDepthPerTileBuffer)

		// Output
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWNumSplatsPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSortKeyBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSplatIndexBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FFillSplatIndexListGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatFillSplatIndexBuffer.usf", "MainCS", SF_Compute);

class FPresortGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPresortGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FPresortGaussianSplatCS, FGlobalShader);

	// Permutations
	class FFrontToBack : SHADER_PERMUTATION_BOOL("FRONT_TO_BACK");
	using FPermutationDomain = TShaderPermutationDomain<FFrontToBack>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		// Output
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSortKeys)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSortValues)

		// Optional GPU-Driven Pipeline binding
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize1D() { return 64; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FPresortGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatPresorting.usf", "MainCS", SF_Compute);

class FGaussianSplatPresortIndirectArgsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FGaussianSplatPresortIndirectArgsCS);
	SHADER_USE_PARAMETER_STRUCT(FGaussianSplatPresortIndirectArgsCS, FGlobalShader);

	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWPresortIndirectArgs)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWDrawIndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_1D"), FPresortGaussianSplatCS::GetThreadGroupSize1D());
	}
};

IMPLEMENT_GLOBAL_SHADER(FGaussianSplatPresortIndirectArgsCS, "/Plugin/GaussianSplat/Private/GaussianSplatPresortIndirectArgs.usf", "MainCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FGPUSortPassParameters, )
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteKeySRVs0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteKeySRVs1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteKeyUAVs0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteKeyUAVs1)

	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteValueSRVs0)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, RemoteValueSRVs1)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteValueUAVs0)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RemoteValueUAVs1)

	// Bound only on the indirect path (SortGPUBuffersIndirect); left null for the direct path.
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatCountSRV)
END_SHADER_PARAMETER_STRUCT()

class FRasterizeGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRasterizeGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FRasterizeGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Scene data
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		// Need private dependency on the Renderer module in your Build.cs:
		// PrivateDependencyModuleNames.Add("Renderer");
		// SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)

		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint32>, SortedIndexBuffer)

		// Output
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColorTexture)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize2D() { return 8; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_2D"), GetThreadGroupSize2D());
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
	}
};

IMPLEMENT_GLOBAL_SHADER(FRasterizeGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatRasterization.usf", "MainCS", SF_Compute);

class FTileRasterizeGaussianSplatCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FTileRasterizeGaussianSplatCS);
	SHADER_USE_PARAMETER_STRUCT(FTileRasterizeGaussianSplatCS, FGlobalShader);

	// Permutations
	using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		// Scene data
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		// Need private dependency on the Renderer module in your Build.cs:
		// PrivateDependencyModuleNames.Add("Renderer");
		// SHADER_PARAMETER_STRUCT_INCLUDE(FSceneTextureParameters, SceneTextures)

		// Splat data
		SHADER_PARAMETER(uint32, NumSplats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)

		SHADER_PARAMETER(FIntPoint, TileSize)
		SHADER_PARAMETER(FIntPoint, TileDimension)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, NumSplatsPerTileBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatOffsetPerTileBuffer)

		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SplatIndexBuffer)

		// Output
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColorTexture)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetThreadGroupSize2D() { return 8; }

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_2D"), GetThreadGroupSize2D());
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
	}
};

IMPLEMENT_GLOBAL_SHADER(FTileRasterizeGaussianSplatCS, "/Plugin/GaussianSplat/Private/GaussianSplatTileRasterize.usf", "MainCS", SF_Compute);

class FHardwareRasterizeGaussianSplatVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatVS);
	SHADER_USE_PARAMETER_STRUCT(FHardwareRasterizeGaussianSplatVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FShadedGaussianSplatData>, ShadedGaussianSplatBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SortedIndexBuffer)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

class FHardwareRasterizeGaussianSplatPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatPS);
	SHADER_USE_PARAMETER_STRUCT(FHardwareRasterizeGaussianSplatPS, FGlobalShader);

	class FWriteStochasticDepth : SHADER_PERMUTATION_BOOL("WRITE_STOCHASTIC_DEPTH");
	class FWriteVelocity : SHADER_PERMUTATION_BOOL("WRITE_VELOCITY");
	class FUseBlueNoise : SHADER_PERMUTATION_BOOL("USE_BLUE_NOISE");
	class FWriteExpectedDepth : SHADER_PERMUTATION_BOOL("WRITE_EXPECTED_DEPTH");
	using FPermutationDomain = TShaderPermutationDomain<FWriteStochasticDepth, FWriteVelocity, FUseBlueNoise, FWriteExpectedDepth>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
		SHADER_PARAMETER(float, OpacityThreshold)
		SHADER_PARAMETER(float, ExpectedDepthScale)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (IsMobilePlatform(Parameters.Platform))
		{
			return false;
		}
		// Blue Noise is only conditionally used when stochastic depth is also active
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (!PermutationVector.Get<FWriteStochasticDepth>() && PermutationVector.Get<FUseBlueNoise>())
		{
			return false;
		}
		if (PermutationVector.Get<FWriteStochasticDepth>() && PermutationVector.Get<FWriteVelocity>())
		{
			return false;
		}
		if (PermutationVector.Get<FWriteExpectedDepth>() &&
			(PermutationVector.Get<FWriteStochasticDepth>() || PermutationVector.Get<FWriteVelocity>() || PermutationVector.Get<FUseBlueNoise>()))
		{
			return false;
		}
		return true;
	}
};

BEGIN_SHADER_PARAMETER_STRUCT(FHardwareRasterizeGaussianSplatPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FHardwareRasterizeGaussianSplatVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FHardwareRasterizeGaussianSplatPS::FParameters, PS)
	RDG_BUFFER_ACCESS(DrawIndirectArgs, ERHIAccess::IndirectArgs)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatVS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FHardwareRasterizeGaussianSplatPS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainPS", SF_Pixel);

// Resolves the stochastic splat-depth target into scene depth (writes SV_Depth).
class FGaussianSplatResolveDepthPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FGaussianSplatResolveDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FGaussianSplatResolveDepthPS, FGlobalShader);

	class FWriteVelocity : SHADER_PERMUTATION_BOOL("WRITE_VELOCITY");
	using FPermutationDomain = TShaderPermutationDomain<FWriteVelocity>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, DepthTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FGaussianSplatResolveDepthPS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainPS_ResolveDepth", SF_Pixel);

class FGaussianSplatExpectedDepthPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FGaussianSplatExpectedDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FGaussianSplatExpectedDepthPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, DepthMomentsTexture)
		SHADER_PARAMETER(float, ExpectedDepthScale)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FGaussianSplatExpectedDepthPS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainPS_ExpectedDepth", SF_Pixel);

class FGaussianSplatResolveVelocityPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FGaussianSplatResolveVelocityPS);
	SHADER_USE_PARAMETER_STRUCT(FGaussianSplatResolveVelocityPS, FGlobalShader);

	class FUseBlueNoise : SHADER_PERMUTATION_BOOL("USE_BLUE_NOISE");
	using FPermutationDomain = TShaderPermutationDomain<FUseBlueNoise>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, DepthMomentsTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FGaussianSplatResolveVelocityPS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainPS_ResolveVelocity", SF_Pixel);

class FHardwareRasterizeStochasticDepthPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FHardwareRasterizeStochasticDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FHardwareRasterizeStochasticDepthPS, FGlobalShader);

	class FUseBlueNoise : SHADER_PERMUTATION_BOOL("USE_BLUE_NOISE");
	class FWriteVelocity : SHADER_PERMUTATION_BOOL("WRITE_VELOCITY");
	using FPermutationDomain = TShaderPermutationDomain<FUseBlueNoise, FWriteVelocity>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform);
	}
};

BEGIN_SHADER_PARAMETER_STRUCT(FHardwareRasterizeStochasticDepthPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FHardwareRasterizeGaussianSplatVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FHardwareRasterizeStochasticDepthPS::FParameters, PS)
	RDG_BUFFER_ACCESS(DrawIndirectArgs, ERHIAccess::IndirectArgs)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FHardwareRasterizeStochasticDepthPS, "/Plugin/GaussianSplat/Private/GaussianSplatHardwareRasterize.usf", "MainPS_StochasticDepth", SF_Pixel);

FIntPoint CalcTileDimension(const FSceneView& View)
{
	FIntRect ViewRect = View.UnscaledViewRect;
	FIntPoint TileDimension = FIntPoint(
		FMath::DivideAndRoundUp(ViewRect.Width(), GetTileSize()),
		FMath::DivideAndRoundUp(ViewRect.Height(), GetTileSize())
	);
	return TileDimension;
}

uint32 CalcTiles(const FSceneView& View)
{
	FIntRect ViewRect = View.UnscaledViewRect;
	const int32 TilesX = FMath::DivideAndRoundUp(ViewRect.Width(), GetTileSize());
	const int32 TilesY = FMath::DivideAndRoundUp(ViewRect.Height(), GetTileSize());
	const uint32 NumTiles = TilesX * TilesY;
	return NumTiles;
}

void RasterizeHardware(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	FRDGTextureRef SceneDepthTexture,
	FRDGTextureRef SceneVelocityTexture,
	uint32 NumSplats,
	FRDGBufferRef ShadedGaussianSplatBuffer,
	const FScreenPassRenderTarget& Output,
	FRDGBufferRef SplatCountBuffer,
	ERenderTargetLoadAction ColorLoadAction = ERenderTargetLoadAction::ELoad
)
{
	const bool bGpuDrivenPipeline = GaussianSplat::IsGPUDrivenPipeline();
	checkf(!bGpuDrivenPipeline || SplatCountBuffer, TEXT("GaussianSplat GPU-driven pipeline requires SplatCountBuffer"));

	const EGaussianSplatDepthMode DepthMode = GetDepthMode();
	const bool bFrontToBack = (DepthMode == EGaussianSplatDepthMode::Expected);

	// Build sort key-value structures
	FRDGBufferRef SortKeyBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats),
		TEXT("GaussianSplat.SortKeyBuffer")
	);
	FRDGBufferRef SplatIndexBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats),
		TEXT("GaussianSplat.SplatIndexBuffer")
	);
	const uint32 SortElementCount = NumSplats;
	FRDGBufferRef DrawIndirectArgs = nullptr;

	{
		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());

		FRDGBufferRef PresortIndirectArgs = nullptr;
		if (bGpuDrivenPipeline)
		{
			PresortIndirectArgs = GraphBuilder.CreateBuffer(
				FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(1),
				TEXT("GaussianSplat.PresortIndirectArgs")
			);
			DrawIndirectArgs = GraphBuilder.CreateBuffer(
				FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(1),
				TEXT("GaussianSplat.DrawIndirectArgs")
			);

			FGaussianSplatPresortIndirectArgsCS::FParameters* Parameters =
				GraphBuilder.AllocParameters<FGaussianSplatPresortIndirectArgsCS::FParameters>();
			Parameters->SplatCountBuffer = GraphBuilder.CreateSRV(SplatCountBuffer, PF_R32_UINT);
			Parameters->RWPresortIndirectArgs = GraphBuilder.CreateUAV(PresortIndirectArgs, PF_R32_UINT);
			Parameters->RWDrawIndirectArgs = GraphBuilder.CreateUAV(DrawIndirectArgs, PF_R32_UINT);

			TShaderMapRef<FGaussianSplatPresortIndirectArgsCS> SetupCS(ShaderMap);
			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("GaussianSplat.IndirectArgsSetup"),
				SetupCS,
				Parameters,
				FIntVector(1, 1, 1));
		}

		FPresortGaussianSplatCS::FPermutationDomain PresortPermutationVector;
		PresortPermutationVector.Set<FPresortGaussianSplatCS::FFrontToBack>(bFrontToBack);
		TShaderMapRef<FPresortGaussianSplatCS> ComputeShader(ShaderMap, PresortPermutationVector);
		FPresortGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPresortGaussianSplatCS::FParameters>();
		{
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->RWSortKeys = GraphBuilder.CreateUAV(SortKeyBuffer, PF_R32_UINT);
			PassParameters->RWSortValues = GraphBuilder.CreateUAV(SplatIndexBuffer, PF_R32_UINT);
			PassParameters->IndirectArgs = PresortIndirectArgs;
		}

		if (PresortIndirectArgs != nullptr)
		{
			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("GaussianSplat.Presort (Indirect)"),
				ComputeShader,
				PassParameters,
				PresortIndirectArgs,
				0);
		}
		else
		{
			FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParameters->NumSplats, FPresortGaussianSplatCS::GetThreadGroupSize1D());
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.Presort"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
		}
	}

	// Back-to-front sort
	FRDGBufferRef GPUSortKeysBuffer[] = {
		SortKeyBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortKeys1")),
	};
	FRDGBufferRef GPUSortValuesBuffer[] = {
		SplatIndexBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortValues1")),
	};
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT), 0);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT), 0);

	const uint32 KeyMask = 0xFFFFFFFF;
	const int32 SortedBufferIndex = GetGPUSortPassCount(KeyMask) % 2;

	{
		FGPUSortPassParameters* PassParameters = GraphBuilder.AllocParameters<FGPUSortPassParameters>();
		PassParameters->RemoteKeySRVs0 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[0], PF_R32_UINT);
		PassParameters->RemoteKeySRVs1 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[1], PF_R32_UINT);
		PassParameters->RemoteKeyUAVs0 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[0], PF_R32_UINT);
		PassParameters->RemoteKeyUAVs1 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT);
		PassParameters->RemoteValueSRVs0 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[0], PF_R32_UINT);
		PassParameters->RemoteValueSRVs1 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[1], PF_R32_UINT);
		PassParameters->RemoteValueUAVs0 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[0], PF_R32_UINT);
		PassParameters->RemoteValueUAVs1 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT);
		PassParameters->SplatCountSRV = SplatCountBuffer ? GraphBuilder.CreateSRV(SplatCountBuffer, PF_R32_UINT) : nullptr;

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.SortGPU%s", SplatCountBuffer ? TEXT(".Indirect") : TEXT("")),
			PassParameters,
			ERDGPassFlags::Compute,
			[PassParameters, bGpuDrivenPipeline, SortElementCount, KeyMask, SortedBufferIndex, ShaderPlatform = View.GetShaderPlatform()]
			(FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGPUSortBuffers SortBuffers;
				SortBuffers.RemoteKeySRVs[0] = PassParameters->RemoteKeySRVs0->GetRHI();
				SortBuffers.RemoteKeySRVs[1] = PassParameters->RemoteKeySRVs1->GetRHI();
				SortBuffers.RemoteKeyUAVs[0] = PassParameters->RemoteKeyUAVs0->GetRHI();
				SortBuffers.RemoteKeyUAVs[1] = PassParameters->RemoteKeyUAVs1->GetRHI();
				SortBuffers.RemoteValueSRVs[0] = PassParameters->RemoteValueSRVs0->GetRHI();
				SortBuffers.RemoteValueSRVs[1] = PassParameters->RemoteValueSRVs1->GetRHI();
				SortBuffers.RemoteValueUAVs[0] = PassParameters->RemoteValueUAVs0->GetRHI();
				SortBuffers.RemoteValueUAVs[1] = PassParameters->RemoteValueUAVs1->GetRHI();

				const int32 ResultIndex = bGpuDrivenPipeline
					? SortGPUBuffersIndirect(RHICmdList, SortBuffers, 0, KeyMask, PassParameters->SplatCountSRV->GetRHI(), ShaderPlatform)
					: SortGPUBuffers(RHICmdList, SortBuffers, 0, KeyMask, SortElementCount, ShaderPlatform);
				check(ResultIndex == SortedBufferIndex);
			});
	}

	const bool bVelocity = IsVelocityEnabled()
		&& DepthMode != EGaussianSplatDepthMode::Off
		&& SceneVelocityTexture != nullptr
		&& EnumHasAnyFlags(SceneVelocityTexture->Desc.Flags, TexCreate_RenderTargetable);

	const bool bHardwareDepth = (DepthMode == EGaussianSplatDepthMode::Hardware);
	const bool bStochasticDepth = (DepthMode == EGaussianSplatDepthMode::Stochastic);
	const bool bExpectedDepth = (DepthMode == EGaussianSplatDepthMode::Expected);

	FRDGTextureRef DepthTexture = nullptr;
	if (DepthMode == EGaussianSplatDepthMode::Stochastic)
	{
		const FRDGTextureDesc SplatDepthDesc = FRDGTextureDesc::Create2D(
			Output.Texture->Desc.Extent,
			GetStochasticDepthFormat(),
			FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_RenderTargetable);
		DepthTexture = GraphBuilder.CreateTexture(SplatDepthDesc, TEXT("GaussianSplat.StochasticDepth"));
	}

	FRDGTextureRef DepthMomentsTexture = nullptr;
	if (bExpectedDepth)
	{
		const FRDGTextureDesc MomentsDesc = FRDGTextureDesc::Create2D(
			Output.Texture->Desc.Extent,
			PF_FloatRGBA,
			FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_RenderTargetable);
		DepthMomentsTexture = GraphBuilder.CreateTexture(MomentsDesc, TEXT("GaussianSplat.DepthMoments"));
	}

	// Rasterization
	{
		TShaderMapRef<FHardwareRasterizeGaussianSplatVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));

		FHardwareRasterizeGaussianSplatPS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FHardwareRasterizeGaussianSplatPS::FWriteStochasticDepth>(bStochasticDepth);
		PermutationVector.Set<FHardwareRasterizeGaussianSplatPS::FWriteVelocity>(bVelocity && bHardwareDepth);
		PermutationVector.Set<FHardwareRasterizeGaussianSplatPS::FUseBlueNoise>(bStochasticDepth && IsBlueNoiseEnabled());
		PermutationVector.Set<FHardwareRasterizeGaussianSplatPS::FWriteExpectedDepth>(bExpectedDepth);
		TShaderMapRef<FHardwareRasterizeGaussianSplatPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);

		FHardwareRasterizeGaussianSplatPassParameters* PassParameters = GraphBuilder.AllocParameters<FHardwareRasterizeGaussianSplatPassParameters>();
		{
			PassParameters->VS.View = View.ViewUniformBuffer;
			PassParameters->VS.ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->VS.SortedIndexBuffer = GraphBuilder.CreateSRV(GPUSortValuesBuffer[SortedBufferIndex], PF_R32_UINT);
			PassParameters->PS.View = View.ViewUniformBuffer;
			PassParameters->PS.BlueNoise = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), EUniformBufferUsage::UniformBuffer_SingleDraw);
			PassParameters->PS.OpacityThreshold = GetHardwareRasterizationOpacityThreshold();
			PassParameters->PS.ExpectedDepthScale = GetExpectedDepthScale();
			PassParameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ColorLoadAction);
			if (bStochasticDepth)
			{
				PassParameters->RenderTargets[1] = FRenderTargetBinding(DepthTexture, ERenderTargetLoadAction::EClear);
			}
			if (bVelocity && bHardwareDepth)
			{
				PassParameters->RenderTargets[1] = FRenderTargetBinding(SceneVelocityTexture, ERenderTargetLoadAction::ELoad);
			}
			if (bExpectedDepth)
			{
				PassParameters->RenderTargets[1] = FRenderTargetBinding(DepthMomentsTexture, ERenderTargetLoadAction::EClear);
			}
			const FExclusiveDepthStencil::Type DepthStencilAccess = bHardwareDepth
				? FExclusiveDepthStencil::DepthWrite_StencilNop
				: FExclusiveDepthStencil::DepthRead_StencilNop;
			PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction, DepthStencilAccess);

			// Optional GPU-Driven Pipeline binding
			PassParameters->DrawIndirectArgs = DrawIndirectArgs;
		}

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.HardwareRasterize"),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, bGpuDrivenPipeline, bStochasticDepth, bHardwareDepth, bExpectedDepth, NumSplats, VertexShader, PixelShader, ViewRect = Output.ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);

				// RT0: premultiplied alpha OVER
				// RT1: stochastic depth
				if (bStochasticDepth)
				{
					GraphicsPSOInit.BlendState = TStaticBlendState<
						CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_Zero, BF_InverseSourceAlpha,
						CW_RED,  BO_Max, BF_One, BF_One, BO_Max, BF_One, BF_One
					>::GetRHI();
				}
				else if (bExpectedDepth)
				{
					// UNDER operator:
					// rgb += src * DestAlpha
					// a = (1 - srcAlpha) * DestAlpha
					GraphicsPSOInit.BlendState = TStaticBlendState<
						CW_RGBA, BO_Add, BF_DestAlpha, BF_One, BO_Add, BF_Zero, BF_InverseSourceAlpha,
						CW_RGBA, BO_Add, BF_DestAlpha, BF_One, BO_Add, BF_Zero, BF_InverseSourceAlpha
					>::GetRHI();
				}
				else
				{
					GraphicsPSOInit.BlendState = TStaticBlendState<
						CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_Zero, BF_InverseSourceAlpha
					>::GetRHI();
				}
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				GraphicsPSOInit.DepthStencilState = bHardwareDepth
					? TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI()
					: TStaticDepthStencilState<false, CF_GreaterEqual>::GetRHI();
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

				RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

				if (PassParameters->DrawIndirectArgs != nullptr)
				{
					PassParameters->DrawIndirectArgs->MarkResourceAsUsed();
					RHICmdList.DrawPrimitiveIndirect(PassParameters->DrawIndirectArgs->GetIndirectRHICallBuffer(), 0);
				}
				else
				{
					// 2 triangles (triangle strip, 4 vertices) per splat instance
					RHICmdList.DrawPrimitive(0, 2, NumSplats);
				}
			}
		);
	}

	if (bStochasticDepth)
	{
		FGaussianSplatResolveDepthPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FGaussianSplatResolveDepthPS::FParameters>();
		PassParameters->DepthTexture = DepthTexture;
		if (bVelocity)
		{
			PassParameters->RenderTargets[0] = FRenderTargetBinding(SceneVelocityTexture, ERenderTargetLoadAction::ELoad);
		}
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);

		FGaussianSplatResolveDepthPS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FGaussianSplatResolveDepthPS::FWriteVelocity>(bVelocity);
		TShaderMapRef<FGaussianSplatResolveDepthPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);
		FRHIBlendState* BlendState = nullptr;
		FRHIRasterizerState* RasterizerState = nullptr;
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GetGlobalShaderMap(View.GetShaderPlatform()),
			RDG_EVENT_NAME("GaussianSplat.ResolveDepth"),
			PixelShader,
			PassParameters,
			Output.ViewRect,
			BlendState,
			RasterizerState,
			TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI());
	}
	else if (bExpectedDepth)
	{
		FGaussianSplatExpectedDepthPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FGaussianSplatExpectedDepthPS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->DepthMomentsTexture = DepthMomentsTexture;
		PassParameters->ExpectedDepthScale = GetExpectedDepthScale();
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);

		TShaderMapRef<FGaussianSplatExpectedDepthPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GetGlobalShaderMap(View.GetShaderPlatform()),
			RDG_EVENT_NAME("GaussianSplat.ExpectedDepth"),
			PixelShader,
			PassParameters,
			Output.ViewRect,
			nullptr,
			nullptr,
			TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI());

		if (bVelocity)
		{
			FGaussianSplatResolveVelocityPS::FParameters* VelocityParams = GraphBuilder.AllocParameters<FGaussianSplatResolveVelocityPS::FParameters>();
			VelocityParams->View = View.ViewUniformBuffer;
			VelocityParams->BlueNoise = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), EUniformBufferUsage::UniformBuffer_SingleDraw);
			VelocityParams->DepthMomentsTexture = DepthMomentsTexture;
			VelocityParams->RenderTargets[0] = FRenderTargetBinding(SceneVelocityTexture, ERenderTargetLoadAction::ELoad);

			FGaussianSplatResolveVelocityPS::FPermutationDomain VelocityPermutationVector;
			VelocityPermutationVector.Set<FGaussianSplatResolveVelocityPS::FUseBlueNoise>(IsBlueNoiseEnabled());
			TShaderMapRef<FGaussianSplatResolveVelocityPS> VelocityShader(GetGlobalShaderMap(View.GetShaderPlatform()), VelocityPermutationVector);
			FPixelShaderUtils::AddFullscreenPass(
				GraphBuilder,
				GetGlobalShaderMap(View.GetShaderPlatform()),
				RDG_EVENT_NAME("GaussianSplat.ResolveVelocity"),
				VelocityShader,
				VelocityParams,
				Output.ViewRect);
		}
	}
#if 0
	// TODO: Consider re-enabling two-pass approach for animated splats
	if VelocityMode == 2
	{
		TShaderMapRef<FHardwareRasterizeGaussianSplatVS> VertexShader(GetGlobalShaderMap(View.GetShaderPlatform()));

		FHardwareRasterizeStochasticDepthPS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FHardwareRasterizeStochasticDepthPS::FUseBlueNoise>(IsBlueNoiseEnabled());
		PermutationVector.Set<FHardwareRasterizeStochasticDepthPS::FWriteVelocity>(bVelocity);
		TShaderMapRef<FHardwareRasterizeStochasticDepthPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);

		FHardwareRasterizeStochasticDepthPassParameters* PassParameters = GraphBuilder.AllocParameters<FHardwareRasterizeStochasticDepthPassParameters>();
		{
			PassParameters->VS.View = View.ViewUniformBuffer;
			PassParameters->VS.ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->VS.SortedIndexBuffer = GraphBuilder.CreateSRV(GPUSortValuesBuffer[SortedBufferIndex], PF_R32_UINT);
			PassParameters->PS.View = View.ViewUniformBuffer;
			PassParameters->PS.BlueNoise = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), EUniformBufferUsage::UniformBuffer_SingleDraw);
			if (bVelocity)
			{
				PassParameters->RenderTargets[0] = FRenderTargetBinding(SceneVelocityTexture, ERenderTargetLoadAction::ELoad);
			}
			PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);
			PassParameters->DrawIndirectArgs = DrawIndirectArgs;
		}

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.StochasticDepth"),
			PassParameters,
			ERDGPassFlags::Raster,
			[PassParameters, NumSplats, VertexShader, PixelShader, ViewRect = Output.ViewRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);

				GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI();
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
				GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

				RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

				if (PassParameters->DrawIndirectArgs != nullptr)
				{
					PassParameters->DrawIndirectArgs->MarkResourceAsUsed();
					RHICmdList.DrawPrimitiveIndirect(PassParameters->DrawIndirectArgs->GetIndirectRHICallBuffer(), 0);
				}
				else
				{
					RHICmdList.DrawPrimitive(0, 2, NumSplats);
				}
			}
		);
	}
#endif
}

void RasterizeTiledCompute(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	uint32 NumSplats,
	FRDGBufferRef ShadedGaussianSplatBuffer,
	const FScreenPassRenderTarget& Output
)
{
	FIntPoint TileDimension = CalcTileDimension(View);
	uint32 NumTiles = TileDimension.X * TileDimension.Y;

	FRDGBufferRef TileCountBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.TileCount")
	);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(TileCountBuffer, PF_R32_UINT), 0);

	FRDGBufferRef MinDepthPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.MinDepthPerTile")
	);
	const uint32 asuint_FLOAT_MAX = 0x7F7FFFFF;
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(MinDepthPerTileBuffer, PF_R32_UINT), asuint_FLOAT_MAX);

	FRDGBufferRef MaxDepthPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.MaxDepthPerTile")
	);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(MaxDepthPerTileBuffer, PF_R32_UINT), 0);

	FRDGBufferRef TileDebugBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(FShadedGaussianSplatData), NumSplats),
		TEXT("GaussianSplat.TileDebugBuffer")
	);

	{
		FTileCountGaussianSplatCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FTileCountGaussianSplatCS::FShaderDebug>(IsDebug());
		TShaderMapRef<FTileCountGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);

		FTileCountGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTileCountGaussianSplatCS::FParameters>();
		{
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->TileSize = GetTileSize();
			PassParameters->TileDimension = TileDimension;
			PassParameters->RWTileCountBuffer = GraphBuilder.CreateUAV(TileCountBuffer, PF_R32_UINT);
			PassParameters->RWMinDepthPerTileBuffer = GraphBuilder.CreateUAV(MinDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->RWMaxDepthPerTileBuffer = GraphBuilder.CreateUAV(MaxDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->RWTileDebugBuffer = GraphBuilder.CreateUAV(TileDebugBuffer);
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParameters->NumSplats, FTileCountGaussianSplatCS::GetThreadGroupSize1D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.TileCount"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}

	// Prefix sum
	FRDGBufferRef SplatOffsetPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.SplatOffsetPerTileBuffer")
	);

	{
		TShaderMapRef<FPrefixSumGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FPrefixSumGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPrefixSumGaussianSplatCS::FParameters>();
		{
			PassParameters->NumItems = NumTiles;
			PassParameters->ItemBuffer = GraphBuilder.CreateSRV(TileCountBuffer, PF_R32_UINT);
			PassParameters->RWPrefixSumBuffer = GraphBuilder.CreateUAV(SplatOffsetPerTileBuffer, PF_R32_UINT);
		}

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.PrefixSum"), ERDGPassFlags::Compute, ComputeShader, PassParameters, FIntVector(1, 1, 1));
	}

	// Allocate and fill sort buffers
	int32 MaxSplatOverlap = GetMaxSplatOverlap();
	FRDGBufferRef SortKeyBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats * MaxSplatOverlap),
		TEXT("GaussianSplat.SortKeyBuffer")
	);
	FRDGBufferRef SplatIndexBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumSplats * MaxSplatOverlap),
		TEXT("GaussianSplat.SplatIndexBuffer")
	);
	FRDGBufferRef NumSplatsPerTileBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumTiles),
		TEXT("GaussianSplat.SplatIndexAllocBuffer")
	);
	const uint32 SortElementCount = NumSplats * MaxSplatOverlap;

	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SortKeyBuffer, PF_R32_UINT), 0xffffffff);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(NumSplatsPerTileBuffer, PF_R32_UINT), 0);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SplatIndexBuffer, PF_R32_UINT), 0xffffffff);

		TShaderMapRef<FFillSplatIndexListGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FFillSplatIndexListGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FFillSplatIndexListGaussianSplatCS::FParameters>();
		{
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->TileSize = GetTileSize();
			PassParameters->TileDimension = TileDimension;
			PassParameters->SplatOffsetPerTileBuffer = GraphBuilder.CreateSRV(SplatOffsetPerTileBuffer, PF_R32_UINT);
			PassParameters->MinDepthPerTileBuffer = GraphBuilder.CreateSRV(MinDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->MaxDepthPerTileBuffer = GraphBuilder.CreateSRV(MaxDepthPerTileBuffer, PF_R32_UINT);
			PassParameters->RWNumSplatsPerTileBuffer = GraphBuilder.CreateUAV(NumSplatsPerTileBuffer, PF_R32_UINT);
			PassParameters->RWSortKeyBuffer = GraphBuilder.CreateUAV(SortKeyBuffer, PF_R32_UINT);
			PassParameters->RWSplatIndexBuffer = GraphBuilder.CreateUAV(SplatIndexBuffer, PF_R32_UINT);
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(NumSplats, FFillSplatIndexListGaussianSplatCS::GetThreadGroupSize1D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.FillSplatIndexList"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}

	// GPU Radix sort
	FRDGBufferRef GPUSortKeysBuffer[] = {
		SortKeyBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortKeys1")),
	};
	FRDGBufferRef GPUSortValuesBuffer[] = {
		SplatIndexBuffer,
		GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), SortElementCount), TEXT("GaussianSplat.SortValues1")),
	};
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT), 0);
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT), 0);

	const uint32 KeyMask = 0xFFFFFFFF;
	const int32 SortedBufferIndex = GetGPUSortPassCount(KeyMask) % 2;
	{
		FGPUSortPassParameters* PassParameters = GraphBuilder.AllocParameters<FGPUSortPassParameters>();
		{
			PassParameters->RemoteKeySRVs0 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[0], PF_R32_UINT);
			PassParameters->RemoteKeySRVs1 = GraphBuilder.CreateSRV(GPUSortKeysBuffer[1], PF_R32_UINT);
			PassParameters->RemoteKeyUAVs0 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[0], PF_R32_UINT);
			PassParameters->RemoteKeyUAVs1 = GraphBuilder.CreateUAV(GPUSortKeysBuffer[1], PF_R32_UINT);
			PassParameters->RemoteValueSRVs0 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[0], PF_R32_UINT);
			PassParameters->RemoteValueSRVs1 = GraphBuilder.CreateSRV(GPUSortValuesBuffer[1], PF_R32_UINT);
			PassParameters->RemoteValueUAVs0 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[0], PF_R32_UINT);
			PassParameters->RemoteValueUAVs1 = GraphBuilder.CreateUAV(GPUSortValuesBuffer[1], PF_R32_UINT);
		}

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("GaussianSplat.SortGPU"),
			PassParameters,
			ERDGPassFlags::Compute,
			[PassParameters, SortElementCount, KeyMask, SortedBufferIndex, ShaderPlatform = View.GetShaderPlatform()](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGPUSortBuffers SortBuffers;
				SortBuffers.RemoteKeySRVs[0] = PassParameters->RemoteKeySRVs0->GetRHI();
				SortBuffers.RemoteKeySRVs[1] = PassParameters->RemoteKeySRVs1->GetRHI();
				SortBuffers.RemoteKeyUAVs[0] = PassParameters->RemoteKeyUAVs0->GetRHI();
				SortBuffers.RemoteKeyUAVs[1] = PassParameters->RemoteKeyUAVs1->GetRHI();
				SortBuffers.RemoteValueSRVs[0] = PassParameters->RemoteValueSRVs0->GetRHI();
				SortBuffers.RemoteValueSRVs[1] = PassParameters->RemoteValueSRVs1->GetRHI();
				SortBuffers.RemoteValueUAVs[0] = PassParameters->RemoteValueUAVs0->GetRHI();
				SortBuffers.RemoteValueUAVs[1] = PassParameters->RemoteValueUAVs1->GetRHI();

				int RetVal = SortGPUBuffers(RHICmdList, SortBuffers, 0, KeyMask, SortElementCount, ShaderPlatform);
				check(RetVal == SortedBufferIndex);
			}
		);
	}

	// Tile rasterize
	{
		TShaderMapRef<FTileRasterizeGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()));
		FTileRasterizeGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FTileRasterizeGaussianSplatCS::FParameters>();
		{
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->NumSplats = NumSplats;
			PassParameters->ShadedGaussianSplatBuffer = GraphBuilder.CreateSRV(ShadedGaussianSplatBuffer);
			PassParameters->TileSize = GetTileSize();
			PassParameters->TileDimension = TileDimension;
			PassParameters->NumSplatsPerTileBuffer = GraphBuilder.CreateSRV(NumSplatsPerTileBuffer, PF_R32_UINT);
			PassParameters->SplatOffsetPerTileBuffer = GraphBuilder.CreateSRV(SplatOffsetPerTileBuffer, PF_R32_UINT);
			PassParameters->SplatIndexBuffer = GraphBuilder.CreateSRV(GPUSortValuesBuffer[SortedBufferIndex], PF_R32_UINT);
			PassParameters->RWColorTexture = GraphBuilder.CreateUAV(Output.Texture);
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(Output.ViewRect.Size(), FTileRasterizeGaussianSplatCS::GetThreadGroupSize2D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.TileRasterize"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}
}

static void RenderProxyInternal(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FGaussianSplatRenderProxy& RenderProxy,
	FRHITexture* ProxyLUTRHI,
	const FScreenPassRenderTarget& Output,
	FRDGTextureRef SceneDepthTexture,
	FRDGTextureRef SceneVelocityTexture)
{
	const bool bHWRaster = GaussianSplat::IsHardwareRasterization();
	const bool bProxyUsesInverseTC = ProxyLUTRHI != nullptr;
	const bool bExpectedDepth = (GetDepthMode() == EGaussianSplatDepthMode::Expected);
	const bool bUsesScratch = bProxyUsesInverseTC || bExpectedDepth;

	FScreenPassRenderTarget ProxyScratchRT;
	if (bUsesScratch)
	{
		// TODO: scissor the scratch + post-blend to the proxy's screen-space bounds
		// rather than the full SceneColor extent. Currently this is one full-screen RT
		// and one full-screen pass per inverse-TC proxy.
		const FRDGTextureDesc ScratchDesc = FRDGTextureDesc::Create2D(
			Output.Texture->Desc.Extent,
			Output.Texture->Desc.Format,
			FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_RenderTargetable | TexCreate_UAV);
		FRDGTextureRef ScratchTexture = GraphBuilder.CreateTexture(ScratchDesc, TEXT("GaussianSplat.SplatScratch"));

		// HW raster consumes the desc's clear binding on first bind below (EClear).
		// Tiled-compute writes via UAV so we clear up-front via the binding here.
		if (!bHWRaster)
		{
			AddClearRenderTargetPass(GraphBuilder, ScratchTexture);
		}
		ProxyScratchRT = FScreenPassRenderTarget(ScratchTexture, Output.ViewRect, ERenderTargetLoadAction::ELoad);
	}

	const FScreenPassRenderTarget& RasterTarget = bUsesScratch ? ProxyScratchRT : Output;

	FRDGBufferRef GaussianSplatBuffer = GraphBuilder.RegisterExternalBuffer(RenderProxy.GpuBuffer);
	uint32 NumSplats = RenderProxy.NumSplats;

	FRDGBufferRef ShadedGaussianSplatBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(FShadedGaussianSplatData), NumSplats),
		TEXT("GaussianSplat.ShadedBuffer")
	);

	const bool bGpuDrivenPipeline = GaussianSplat::IsGPUDrivenPipeline();
	FRDGBufferRef SplatCountBuffer = nullptr;

	// Shade splats
	{
		if (bGpuDrivenPipeline)
		{
			SplatCountBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("GaussianSplat.SplatCount"));
			const uint32 SplatCount = 0u;
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SplatCountBuffer, PF_R32_UINT), SplatCount);
		}

		FShadeGaussianSplatCS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FShadeGaussianSplatCS::FCoordinateSpace>(static_cast<int>(RenderProxy.SHCoordinateSpace));
		PermutationVector.Set<FShadeGaussianSplatCS::FGpuDrivenPipeline>(bGpuDrivenPipeline);
		PermutationVector.Set<FShadeGaussianSplatCS::FFrustumCull>(IsFrustumCullingEnabledForShading());
		PermutationVector.Set<FShadeGaussianSplatCS::FSHDegree>(FMath::Clamp(RenderProxy.SHDegree, 0, 3));
		TShaderMapRef<FShadeGaussianSplatCS> ComputeShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);
		FShadeGaussianSplatCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FShadeGaussianSplatCS::FParameters>();
		{
			// Scene
			PassParameters->View = View.ViewUniformBuffer;

			// Transform
			PassParameters->LocalToWorld = RenderProxy.LocalToWorld;
			PassParameters->WorldToLocal = RenderProxy.WorldToLocal;

			// Splats
			PassParameters->NumSplats = NumSplats;
			PassParameters->GaussianSplatBuffer = GraphBuilder.CreateSRV(GaussianSplatBuffer);

			// Compression
			PassParameters->BufferFormat = RenderProxy.BufferFormat;
			PassParameters->BufferStride = RenderProxy.GpuDataStride;
			PassParameters->PositionScale = RenderProxy.PositionScale;
			PassParameters->PositionBias = RenderProxy.PositionBias;
			PassParameters->ScaleScale = RenderProxy.ScaleScale;
			PassParameters->ScaleBias = RenderProxy.ScaleBias;
			PassParameters->ColorScale = RenderProxy.ColorScale;
			PassParameters->ColorBias = RenderProxy.ColorBias;
			PassParameters->SHScale = RenderProxy.SHScale;
			PassParameters->SHBias = RenderProxy.SHBias;

			// Per-component overrides
			PassParameters->PointScaleFactor = RenderProxy.PointScaleFactor;
			PassParameters->OpacityScale     = RenderProxy.OpacityScale;

			PassParameters->OpacityThreshold = GetShadingOpacityThreshold();

			// Output
			PassParameters->RWShadedGaussianSplatBuffer = GraphBuilder.CreateUAV(ShadedGaussianSplatBuffer);
			PassParameters->RWSplatCount = SplatCountBuffer ? GraphBuilder.CreateUAV(SplatCountBuffer, PF_R32_UINT) : nullptr;
		}

		FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(PassParameters->NumSplats, FShadeGaussianSplatCS::GetThreadGroupSize1D());
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("GaussianSplat.Shade"), ERDGPassFlags::Compute, ComputeShader, PassParameters, GroupCount);
	}

	// Rasterization
	if (bHWRaster)
	{
		const ERenderTargetLoadAction ColorLoadAction = bUsesScratch ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ELoad;
		RasterizeHardware(GraphBuilder, View, SceneDepthTexture, SceneVelocityTexture, NumSplats, ShadedGaussianSplatBuffer, RasterTarget, SplatCountBuffer, ColorLoadAction);
	}
	else
	{
		// TODO: Missing indirect dispatch and depth + velocity support
		RasterizeTiledCompute(GraphBuilder, View, NumSplats, ShadedGaussianSplatBuffer, RasterTarget);
	}

	// Post-processing
	if (bUsesScratch)
	{
		FInverseToneCurvePostBlendPS::FParameters* Params = GraphBuilder.AllocParameters<FInverseToneCurvePostBlendPS::FParameters>();
		Params->RenderTargets[0]           = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ELoad);
		Params->View                       = View.ViewUniformBuffer;
		Params->SplatColor                 = GetScreenPassTextureInput(
			FScreenPassTexture(ProxyScratchRT.Texture, ProxyScratchRT.ViewRect),
			TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());
		Params->SvPositionToInputTextureUV =
			FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Output), FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
			FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(ProxyScratchRT.Texture, ProxyScratchRT.ViewRect), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		if (bProxyUsesInverseTC)
		{
			Params->InverseToneCurveLUT        = ProxyLUTRHI;
			Params->InverseToneCurveLUTSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			Params->Strength                   = RenderProxy.InverseToneCurveStrength;
			Params->InverseToneCurveLUTEdge    = static_cast<float>(ProxyLUTRHI->GetSizeX());
		}

		FInverseToneCurvePostBlendPS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FInverseToneCurvePostBlendPS::FApplyInverseToneCurve>(bProxyUsesInverseTC);
		TShaderMapRef<FInverseToneCurvePostBlendPS> PixelShader(GetGlobalShaderMap(View.GetShaderPlatform()), PermutationVector);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GetGlobalShaderMap(View.GetShaderPlatform()),
			RDG_EVENT_NAME("GaussianSplat.InverseToneCurvePostBlend.%s",
				bProxyUsesInverseTC ? (RenderProxy.bInvertExpandGamutLUT ? TEXT(".FilmicTC_Full") : TEXT(".FilmicTC")) : TEXT("")),
			PixelShader,
			Params,
			Output.ViewRect,
			// PS outputs (Color, Transmittance): color uses premult alpha-over via
			// SrcAlpha (= transmittance); alpha multiplies transmittances to match UE
			// SceneColor convention.
			TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha>::GetRHI());
	}
}

void GaussianSplat::Render(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	TConstArrayView<FGaussianSplatRenderItem> RenderItems,
	const FScreenPassRenderTarget& Output,
	FRDGTextureRef SceneDepthTexture,
	FRDGTextureRef SceneVelocityTexture)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, GaussianSplat, "GaussianSplat");

	if (View.Family == nullptr || View.Family->Scene == nullptr)
	{
		return;
	}

	for (const FGaussianSplatRenderItem& Item : RenderItems)
	{
		RenderProxyInternal(GraphBuilder, View, *Item.Proxy, Item.InverseToneCurveLUTRHI, Output, SceneDepthTexture, SceneVelocityTexture);
	}
}
