// Copyright Epic Games, Inc. All Rights Reserved.

#include "LumenWorldCache.h"
#include "BlueNoise.h"
#include "ComponentRecreateRenderStateContext.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DeferredShadingRenderer.h"
#include "Lumen.h"
#include "LumenDefinitions.h"
#include "LumenHardwareRayTracingCommon.h"
#include "LumenReflections.h"
#include "LumenSceneData.h"
#include "LumenSceneExtension.h"
#include "LumenTracingUtils.h"
#include "LumenViewState.h"
#include "Nanite/NaniteRayTracing.h"
#include "Quantization.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "SceneRenderTargetParameters.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "SceneViewState.h"
#include "ShaderPrintParameters.h"
#include "StochasticLighting/StochasticLighting.h"
#include "Substrate/Substrate.h"

static TAutoConsoleVariable<bool> CVarLumenWorldCacheSupported(
	TEXT("r.Lumen.WorldCache.Supported"),
	false,
	TEXT("Whether the Lumen World Cache is supported at all for the project, regardless of platform. This can be used to avoid compiling world cache shaders.\n")
	TEXT("Lumen World Cache replaced Lumen Surface Cache using automatic cache filled using hit-lighting."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheAllowed(
	TEXT("r.Lumen.WorldCache.Allowed"),
	true,
	TEXT("Whether the Lumen world cache is allowed by scalability and device profiles. When enabled Lumen hardware ray tracing samples the world cache instead of the surface cache."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheMaxEntriesLog2(
	TEXT("r.Lumen.WorldCache.MaxEntriesLog2"),
	20,
	TEXT("Log2 of the max number of entries. 20 means 2^20 = 1M entries."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheFirstClipmapRadius(
	TEXT("r.Lumen.WorldCache.FirstClipmapRadius"),
	512.0f,
	TEXT("World space radius of the first clipmap. Every next clipmap doubles the radius and the cell size, so this is the distance from the camera within which cells stop getting smaller.\n")
	TEXT("Lower values add finer cells near the camera, reducing artifacts like leaking there, but require more memory."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheClipmapResolution(
	TEXT("r.Lumen.WorldCache.ClipmapResolution"),
	80,
	TEXT("Number of cells across the diameter of every clipmap. Cell size is 2 * ClipmapRadius / ClipmapResolution.\n")
	TEXT("Higher values increase cache resolution at every distance, but the number of entries grows with the square of it."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCachePathDownsampleFactor(
	TEXT("r.Lumen.WorldCache.PathDownsampleFactor"),
	8,
	TEXT("Downsample factor for the screen tiles which seed world cache paths. One random pixel per NxN tile traces a path every frame in order to discover and fill world cache entries.\n")
	TEXT("Lower values improve cache quality, but also make it more expensive to update."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheMaxBounces(
	TEXT("r.Lumen.WorldCache.MaxBounces"),
	3,
	TEXT("Max number of bounces for the paths which fill the world cache. Higher values add more bounce lighting, but also make cache more expensive."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheRussianRoulette(
	TEXT("r.Lumen.WorldCache.RussianRoulette"),
	true,
	TEXT("Whether to stochastically terminate paths based on their throughput."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheGBufferRayBias(
	TEXT("r.Lumen.WorldCache.GBufferRayBias"),
	0.5f,
	TEXT("Constant bias for world cache path rays traced from the GBuffer (rasterized geometry). Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheGBufferRayNormalBias(
	TEXT("r.Lumen.WorldCache.GBufferRayNormalBias"),
	0.25f,
	TEXT("Normal bias for world cache path rays traced from the GBuffer (rasterized geometry). Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheRayHitRayBias(
	TEXT("r.Lumen.WorldCache.RayHitRayBias"),
	0.1f,
	TEXT("Constant bias for world cache path rays traced from the RT geometry hit. Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheRayHitRayNormalBias(
	TEXT("r.Lumen.WorldCache.RayHitRayNormalBias"),
	0.05f,
	TEXT("Normal bias for world cache path rays traced from the RT geometry hit. Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheMaxRayIntensity(
	TEXT("r.Lumen.WorldCache.MaxRayIntensity"),
	40.0f,
	TEXT("Clamps the maximum ray intensity (with PreExposure) accumulated into the world cache to reduce fireflies."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheMaxFramesAccumulated(
	TEXT("r.Lumen.WorldCache.MaxFramesAccumulated"),
	16.0f,
	TEXT("Max history length when accumulating world cache lighting. Lower values have less temporal lag, but exhibit more noise."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheNumFramesToKeepUnusedEntries(
	TEXT("r.Lumen.WorldCache.NumFramesToKeepUnusedEntries"),
	64,
	TEXT("Number of frames an entry can stay unused (without receiving any path samples) before it gets evicted."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheFilterLookup(
	TEXT("r.Lumen.WorldCache.FilterLookup"),
	true,
	TEXT("Whether to filter world cache lookups."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheMaxLocalLightCandidateSamples(
	TEXT("r.Lumen.WorldCache.MaxLocalLightCandidateSamples"),
	16,
	TEXT("Maximum number of local lights from the light grid cell evaluated per entry when selecting a light to sample. Higher values increase quality, but reduce performance."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheAsyncCompute(
	TEXT("r.Lumen.WorldCache.AsyncCompute"),
	true,
	TEXT("Whether to run world cache passes on async compute. Requires async ray trace dispatch support."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheFreeze(
	TEXT("r.Lumen.WorldCache.Freeze"),
	false,
	TEXT("Whether to freeze the world cache. Frozen cache keeps being sampled, but its entries and their lighting aren't updated anymore. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheDebug(
	TEXT("r.Lumen.WorldCache.Debug"),
	false,
	TEXT("Whether to use world cache debug permutations, which draw the paths traced from the screen tile under the mouse cursor (screen center when there is no cursor) and print cache utilization statistics."),
	ECVF_RenderThreadSafe
);

int32 GLumenWorldCacheReset = 0;
static FAutoConsoleVariableRef CVarLumenWorldCacheReset(
	TEXT("r.Lumen.WorldCache.Reset"),
	GLumenWorldCacheReset,
	TEXT("Whether to reset the world cache. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheResetEveryNthFrame(
	TEXT("r.Lumen.WorldCache.ResetEveryNthFrame"),
	0,
	TEXT("Continuously reset the world cache every N-th frame. Useful for debugging."),
	ECVF_RenderThreadSafe
);

namespace LumenWorldCache
{
	static_assert(LUMEN_WORLD_CACHE_KEY_MAX_CLIPMAP <= 23, "Snapping to finest grid coordinates requires enough int32 precision to work");

	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform)
	{
		return CVarLumenWorldCacheSupported.GetValueOnAnyThread()
			&& DoesPlatformSupportLumenGI(ShaderPlatform)
			&& RHISupportsWaveOperations(ShaderPlatform)
			&& ShouldCompileRayTracingShadersForProject(ShaderPlatform, /*bSupportsSimplifiedMaterial*/ true)
			&& RHISupportsInlineRayTracing(ShaderPlatform);
	}

	static bool ShouldCompileIndirectLightingShaders(EShaderPlatform ShaderPlatform)
	{
		return ShouldCompileRayTracingShadersForProject(ShaderPlatform, /*bSupportsSimplifiedMaterial*/ false);
	}

	static bool ShouldPrecacheIndirectLightingShaders(EShaderPlatform ShaderPlatform)
	{
		return Lumen::IsHardwareRayTracedHitLightingSupported(ShaderPlatform);
	}

	bool IsEnabled(const FSceneViewFamily& ViewFamily)
	{
		return ShouldCompileShaders(ViewFamily.GetShaderPlatform())
			&& CVarLumenWorldCacheAllowed.GetValueOnRenderThread()
			&& Lumen::UseHardwareRayTracing(ViewFamily)
			&& LumenHardwareRayTracing::IsRayGenSupported(ViewFamily.GetShaderPlatform(), /*bSupportsSimplifiedMaterialMode*/ true)
			&& LumenHardwareRayTracing::IsInlineSupported(ViewFamily.GetShaderPlatform());
	}

	static bool IsDebugEnabled()
	{
		return CVarLumenWorldCacheDebug.GetValueOnRenderThread();
	}

	static bool UseAsyncCompute(const FViewFamilyInfo& ViewFamily)
	{
		return Lumen::UseAsyncCompute(ViewFamily)
			&& GRHIGlobals.RayTracing.SupportsAsyncRayTraceDispatch
			&& CVarLumenWorldCacheAsyncCompute.GetValueOnRenderThread();
	}

	static bool ShouldStoreIndirectLighting(const FViewInfo& View, EDiffuseIndirectMethod DiffuseIndirectMethod)
	{
		// Stored indirect lighting is only read by hit lighting
		return Lumen::UseHardwareRayTracedHitLighting(View, DiffuseIndirectMethod)
			&& ShouldCompileIndirectLightingShaders(View.GetShaderPlatform());
	}

	static EPixelFormat GetEntryStateFormat()
	{
		return PF_R16_UINT;
	}

	static void SetCommonParameters(const FLumenWorldCacheViewContext* ViewContext, FLumenWorldCacheCommonParameters& OutParameters)
	{
		OutParameters.LumenWorldCacheMaxEntries = ViewContext ? ViewContext->MaxEntries : 0;
		OutParameters.LumenWorldCacheHashToIndexShift = ViewContext ? 32 - ViewContext->MaxEntriesLog2 : 0;
		OutParameters.LumenWorldCacheFilterLookup = CVarLumenWorldCacheFilterLookup.GetValueOnRenderThread() ? 1 : 0;
		OutParameters.LumenWorldCacheFirstClipmapCellSize = ViewContext ? ViewContext->GetFirstClipmapCellSize() : 1.0f;
		OutParameters.LumenWorldCacheClipmapDistanceScaleSq = ViewContext ? FMath::Square(2.0f / ViewContext->FirstClipmapRadius) : 1.0f;
		OutParameters.LumenWorldCachePreExposure = Lumen::GetCachedLightingPreExposure();
		OutParameters.LumenWorldCacheOneOverPreExposure = 1.0f / Lumen::GetCachedLightingPreExposure();
		OutParameters.LumenWorldCacheQuantizationError = Lumen::GetLightingQuantizationError();
		OutParameters.LumenWorldCacheTranslatedWorldToCacheOffset = ViewContext ? FVector3f(-ViewContext->View->ViewMatrices.GetPreViewTranslation() - ViewContext->CacheOrigin) : FVector3f::ZeroVector;
		OutParameters.LumenWorldCacheSnappedCameraCellCoord = ViewContext ? ViewContext->SnappedCameraCellCoord : FIntVector::ZeroValue;
		OutParameters.LumenWorldCacheSnappedCameraTranslatedWorldPosition = ViewContext ? FVector3f(ViewContext->SnappedCameraPosition + ViewContext->View->ViewMatrices.GetPreViewTranslation()) : FVector3f::ZeroVector;
	}

	void SetSamplingParameters(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		int32 ViewIndex,
		const FLumenSceneFrameTemporaries& FrameTemporaries,
		FLumenWorldCacheSamplingParameters& OutParameters)
	{
		const FLumenWorldCacheViewContext* ViewContext = nullptr;
		if (FrameTemporaries.WorldCacheViewContexts.IsValidIndex(ViewIndex) && FrameTemporaries.WorldCacheViewContexts[ViewIndex].View)
		{
			ViewContext = &FrameTemporaries.WorldCacheViewContexts[ViewIndex];
		}

		SetCommonParameters(ViewContext, OutParameters.CommonParameters);

		const EPixelFormat LightingFormat = Lumen::GetLightingDataFormat();
		FRDGBufferRef DummyLighting = GSystemTextures.GetDefaultBuffer(GraphBuilder, GPixelFormats[LightingFormat].BlockBytes);

		if (ViewContext)
		{
			OutParameters.LumenWorldCacheHashKeys = GraphBuilder.CreateSRV(ViewContext->HashKeys);
			OutParameters.LumenWorldCacheLighting = GraphBuilder.CreateSRV(ViewContext->Lighting, LightingFormat);
		}
		else
		{
			OutParameters.LumenWorldCacheHashKeys = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(uint32)));
			OutParameters.LumenWorldCacheLighting = GraphBuilder.CreateSRV(DummyLighting, LightingFormat);
		}

		OutParameters.LumenWorldCacheIndirectLighting = GraphBuilder.CreateSRV(ViewContext && ViewContext->IndirectLighting ? ViewContext->IndirectLighting : DummyLighting, LightingFormat);
	}

	// Keys store cell coordinates mod 256 so we have to evict entries which moved too far
	// OriginMovementMarginCells here reduces aliasing probability when sampling history entries before the update pass
	constexpr int32 OriginMovementMarginCells = 8;

	static uint32 GetMaxEntryCellOffset(uint32 ClipmapResolution)
	{
		return ClipmapResolution / 2 + 1 + OriginMovementMarginCells;
	}

	static int32 GetMaxClipmapResolution()
	{
		return 2 * ((255 - OriginMovementMarginCells) / 2 - 1 - OriginMovementMarginCells);
	}

	static FVector GetFinestCellCoord(const FVector& Position, double FinestCellSize)
	{
		return FVector(
			FMath::FloorToDouble(Position.X / FinestCellSize),
			FMath::FloorToDouble(Position.Y / FinestCellSize),
			FMath::FloorToDouble(Position.Z / FinestCellSize));
	}

	static FIntVector WrapCellCoord(const FVector& CellCoord)
	{
		return FIntVector(
			static_cast<int32>(static_cast<uint32>(static_cast<int64>(CellCoord.X))),
			static_cast<int32>(static_cast<uint32>(static_cast<int64>(CellCoord.Y))),
			static_cast<int32>(static_cast<uint32>(static_cast<int64>(CellCoord.Z))));
	}
}

void FLumenWorldCacheState::SafeRelease()
{
	HashKeys.SafeRelease();
	EntryState.SafeRelease();
	Lighting.SafeRelease();
	Accumulation.SafeRelease();
	IndirectLighting.SafeRelease();
	IndirectAccumulation.SafeRelease();

	MaxEntries = 0;
	LightingFormat = PF_Unknown;
	FirstClipmapRadius = 0.0f;
	ClipmapResolution = 0;
}

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheUpdateParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheHashKeys)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWLumenWorldCacheEntryState)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWLumenWorldCacheLighting)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, RWLumenWorldCacheAccumulation)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWLumenWorldCacheIndirectLighting)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint3>, RWLumenWorldCacheIndirectAccumulation)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint4>, RWPathStateRay)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathStateVertex)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWPathStateThroughput)
	SHADER_PARAMETER(uint32, LumenWorldCacheFrameIndex)
	SHADER_PARAMETER(float, LumenWorldCacheMaxRayIntensity)
	SHADER_PARAMETER(uint32, PathDownsampleFactor)
	SHADER_PARAMETER(FIntPoint, NumPathTiles)
	SHADER_PARAMETER(float, MaxTraceDistance)
	SHADER_PARAMETER(FVector2f, GBufferRayBias)
	SHADER_PARAMETER(FVector2f, RayHitRayBias)
	SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
END_SHADER_PARAMETER_STRUCT()

class FLumenWorldCacheUpdateCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheUpdateCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheUpdateCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, CommonParameters)
		SHADER_PARAMETER(uint32, NumFramesToKeepUnusedEntries)
		SHADER_PARAMETER(float, MaxFramesAccumulated)
		SHADER_PARAMETER(FVector3f, SnappedCameraRelativeHistoryCacheOrigin)
		SHADER_PARAMETER(uint32, MaxEntryCellOffset)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWDebugStats)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	class FStoreIndirectLighting : SHADER_PERMUTATION_BOOL("LUMEN_WORLD_CACHE_STORE_INDIRECT_LIGHTING");
	using FPermutationDomain = TShaderPermutationDomain<FDebugMode, FStoreIndirectLighting>;

	static constexpr uint32 ThreadGroupSize = 64;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FStoreIndirectLighting>() && !LumenWorldCache::ShouldCompileIndirectLightingShaders(Parameters.Platform))
		{
			return false;
		}

		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FDebugMode>())
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		if (PermutationVector.Get<FStoreIndirectLighting>() && !LumenWorldCache::ShouldPrecacheIndirectLightingShaders(Parameters.Platform))
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		return FGlobalShader::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheUpdateCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheUpdateCS", SF_Compute);

class FLumenWorldCacheDebugStatsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheDebugStatsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheDebugStatsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, CommonParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, DebugStats)
		SHADER_PARAMETER(uint32, NumPaths)
		SHADER_PARAMETER(uint32, MaxBounces)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheDebugStatsCS, "/Engine/Private/Lumen/LumenWorldCacheDebug.usf", "LumenWorldCacheDebugStatsCS", SF_Compute);

#if RHI_RAYTRACING

// Material bounces are RayGen only and need Nanite ray tracing permutations in order to extract geometry normals from inline shadow ray hits
#define IMPLEMENT_LUMEN_WORLD_CACHE_RAYGEN_RAYTRACING_SHADER(ShaderClass) \
	class ShaderClass##RGS : public ShaderClass \
	{ \
		DECLARE_STOCHASTIC_LIGHTING_RAYGEN_RAYTRACING_SHADER(ShaderClass, /*bNaniteRayTracing*/ true) \
		static void AddLumenWorldCacheRayTracingDispatch(FRDGBuilder& GraphBuilder, FRDGEventName&& EventName, const FViewInfo& View, ShaderClass::FPermutationDomain PermutationVector, \
			ShaderClass::FParameters* PassParameters, FIntPoint DispatchResolution, ERDGPassFlags ComputePassFlags) \
		{ \
			TShaderRef<ShaderClass##RGS> RayGenerationShader = View.ShaderMap->GetShader<ShaderClass##RGS>(MakePermutationVector(PermutationVector, View)); \
			AddStochasticLightingRayTraceDispatchPass(GraphBuilder, std::move(EventName), RayGenerationShader, PassParameters, PassParameters->SharedParameters.TracingParameters.Scene, PassParameters->SharedParameters.NaniteRayTracing, DispatchResolution, View, ComputePassFlags); \
		} \
	};

class FLumenWorldCacheTracePaths : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenWorldCacheTracePaths)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenHardwareRayTracingShaderBase::FSharedParameters, SharedParameters)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTexturesStruct)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(LumenReflections::FCompositeParameters, ReflectionsCompositeParameters)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
		SHADER_PARAMETER(uint32, BounceIndex)
		SHADER_PARAMETER(uint32, MaxBounces)
		SHADER_PARAMETER(uint32, RussianRoulette)
		SHADER_PARAMETER(uint32, TraceReflectionRays)
		SHADER_PARAMETER(uint32, MaxLocalLightCandidateSamples)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	class FStoreIndirectLighting : SHADER_PERMUTATION_BOOL("LUMEN_WORLD_CACHE_STORE_INDIRECT_LIGHTING");
	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain, FDebugMode, FStoreIndirectLighting>;

	static Lumen::EThreadGroupShape GetThreadGroupShape()
	{
		return Lumen::EThreadGroupShape::Tile2D;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FStoreIndirectLighting>() && !LumenWorldCache::ShouldCompileIndirectLightingShaders(Parameters.Platform))
		{
			return false;
		}

		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType, /*bSupportsSimplifiedMaterialMode*/ true);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FDebugMode>())
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		if (PermutationVector.Get<FStoreIndirectLighting>() && !LumenWorldCache::ShouldPrecacheIndirectLightingShaders(Parameters.Platform))
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		return FLumenHardwareRayTracingShaderBase::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);

		// Shadow rays and the last path segment are traced inline from the RayGen shader
		OutEnvironment.SetDefine(TEXT("LUMEN_HARDWARE_INLINE_RAYTRACING"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);

		FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FDebugMode>())
		{
			ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		}
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::RayTracingMaterial;
	}
};

IMPLEMENT_LUMEN_WORLD_CACHE_RAYGEN_RAYTRACING_SHADER(FLumenWorldCacheTracePaths)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheTracePathsRGS, "/Engine/Private/Lumen/LumenWorldCacheTracePaths.usf", "LumenWorldCacheTracePathsRGS", SF_RayGen);

class FLumenWorldCacheTraceLastBounce : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenWorldCacheTraceLastBounce)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenHardwareRayTracingShaderBase::FSharedParameters, SharedParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	class FStoreIndirectLighting : SHADER_PERMUTATION_BOOL("LUMEN_WORLD_CACHE_STORE_INDIRECT_LIGHTING");
	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain, FDebugMode, FStoreIndirectLighting>;

	static Lumen::EThreadGroupShape GetThreadGroupShape()
	{
		return Lumen::EThreadGroupShape::Tile2D;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FStoreIndirectLighting>() && !LumenWorldCache::ShouldCompileIndirectLightingShaders(Parameters.Platform))
		{
			return false;
		}

		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FDebugMode>())
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		if (PermutationVector.Get<FStoreIndirectLighting>() && !LumenWorldCache::ShouldPrecacheIndirectLightingShaders(Parameters.Platform))
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		return FLumenHardwareRayTracingShaderBase::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);

		FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FDebugMode>())
		{
			ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		}
	}
};

IMPLEMENT_LUMEN_COMPUTE_RAYTRACING_SHADER(FLumenWorldCacheTraceLastBounce)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheTraceLastBounceCS, "/Engine/Private/Lumen/LumenWorldCacheTracePaths.usf", "LumenWorldCacheTraceLastBounceCS", SF_Compute);

void LumenWorldCache::PrepareHardwareRayTracing(const FViewInfo& View, EDiffuseIndirectMethod DiffuseIndirectMethod, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenWorldCache::IsEnabled(*View.Family))
	{
		FLumenWorldCacheTracePathsRGS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenWorldCacheTracePathsRGS::FDebugMode>(LumenWorldCache::IsDebugEnabled());
		PermutationVector.Set<FLumenWorldCacheTracePathsRGS::FStoreIndirectLighting>(LumenWorldCache::ShouldStoreIndirectLighting(View, DiffuseIndirectMethod));
		TShaderRef<FLumenWorldCacheTracePathsRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenWorldCacheTracePathsRGS>(FLumenWorldCacheTracePathsRGS::MakePermutationVector(PermutationVector, View));
		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

#endif // RHI_RAYTRACING

static void InitLumenWorldCacheViewContext(FRDGBuilder& GraphBuilder, FViewInfo& View, EDiffuseIndirectMethod DiffuseIndirectMethod, ERDGPassFlags ComputePassFlags, FLumenWorldCacheViewContext& ViewContext)
{
	// Has to be pow2 as shader replaces modulo with a shift
	const uint32 MaxEntriesLog2 = FMath::Clamp(CVarLumenWorldCacheMaxEntriesLog2.GetValueOnRenderThread(), 1, 28);
	const uint32 MaxEntries = 1u << MaxEntriesLog2;
	const EPixelFormat EntryStateFormat = LumenWorldCache::GetEntryStateFormat();
	const EPixelFormat LightingFormat = Lumen::GetLightingDataFormat();
	const bool bStoreIndirectLighting = LumenWorldCache::ShouldStoreIndirectLighting(View, DiffuseIndirectMethod);

	ViewContext.View = &View;
	ViewContext.MaxEntries = MaxEntries;
	ViewContext.MaxEntriesLog2 = MaxEntriesLog2;
	ViewContext.FirstClipmapRadius = FMath::Clamp(CVarLumenWorldCacheFirstClipmapRadius.GetValueOnRenderThread(), 32.0f, 8192.0f);
	ViewContext.ClipmapResolution = FMath::Clamp(CVarLumenWorldCacheClipmapResolution.GetValueOnRenderThread(), 2, LumenWorldCache::GetMaxClipmapResolution());
	ViewContext.CacheOrigin = -View.ViewMatrices.GetPreViewTranslation();
	ViewContext.HistoryCacheOrigin = ViewContext.CacheOrigin;

	// Snap camera position to the finest clipmap grid coordinates
	{
		const double FinestCellSize = ViewContext.GetFirstClipmapCellSize();
		const FVector CameraPosition = -View.ViewMatrices.GetPreViewTranslation();
		const FVector CameraCellCoord = LumenWorldCache::GetFinestCellCoord(CameraPosition, FinestCellSize);

		ViewContext.SnappedCameraPosition = CameraCellCoord * FinestCellSize;
		ViewContext.SnappedCameraCellCoord = LumenWorldCache::WrapCellCoord(CameraCellCoord);
	}

	if (View.ViewState
		&& !View.bCameraCut
		&& !View.bPrevTransformsReset)
	{
		const FLumenWorldCacheState& WorldCacheState = View.ViewState->Lumen.WorldCache;

		if (WorldCacheState.MaxEntries == MaxEntries
			&& WorldCacheState.LightingFormat == LightingFormat
			&& WorldCacheState.FirstClipmapRadius == ViewContext.FirstClipmapRadius
			&& WorldCacheState.ClipmapResolution == ViewContext.ClipmapResolution
			&& WorldCacheState.HashKeys
			&& WorldCacheState.EntryState
			&& WorldCacheState.Lighting
			&& WorldCacheState.Accumulation
			&& WorldCacheState.IndirectLighting.IsValid() == bStoreIndirectLighting
			&& WorldCacheState.IndirectAccumulation.IsValid() == bStoreIndirectLighting)
		{
			ViewContext.HashKeys = GraphBuilder.RegisterExternalBuffer(WorldCacheState.HashKeys);
			ViewContext.EntryState = GraphBuilder.RegisterExternalBuffer(WorldCacheState.EntryState);
			ViewContext.Lighting = GraphBuilder.RegisterExternalBuffer(WorldCacheState.Lighting);
			ViewContext.Accumulation = GraphBuilder.RegisterExternalBuffer(WorldCacheState.Accumulation);

			if (bStoreIndirectLighting)
			{
				ViewContext.IndirectLighting = GraphBuilder.RegisterExternalBuffer(WorldCacheState.IndirectLighting);
				ViewContext.IndirectAccumulation = GraphBuilder.RegisterExternalBuffer(WorldCacheState.IndirectAccumulation);
			}

			ViewContext.HistoryCacheOrigin = WorldCacheState.CacheOrigin;
			ViewContext.bFrozen = CVarLumenWorldCacheFreeze.GetValueOnRenderThread();
		}
	}

	bool bClear = false;

	// #lumen_todo: make it work with multiple views. Now only the first view will get a reset
	const int32 ResetEveryNthFrame = CVarLumenWorldCacheResetEveryNthFrame.GetValueOnRenderThread();
	if (GLumenWorldCacheReset != 0
		|| (ResetEveryNthFrame > 0 && (View.Family->FrameNumber % (uint32)ResetEveryNthFrame == 0)))
	{
		bClear = true;
		GLumenWorldCacheReset = 0;
	}

	if (!ViewContext.HashKeys)
	{
		ViewContext.HashKeys = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MaxEntries), TEXT("Lumen.WorldCache.HashKeys"));
		ViewContext.EntryState = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[EntryStateFormat].BlockBytes, MaxEntries), TEXT("Lumen.WorldCache.EntryState"));
		ViewContext.Lighting = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[LightingFormat].BlockBytes, MaxEntries), TEXT("Lumen.WorldCache.Lighting"));
		ViewContext.Accumulation = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector4), MaxEntries), TEXT("Lumen.WorldCache.Accumulation"));

		if (bStoreIndirectLighting)
		{
			ViewContext.IndirectLighting = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[LightingFormat].BlockBytes, MaxEntries), TEXT("Lumen.WorldCache.IndirectLighting"));
			ViewContext.IndirectAccumulation = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector3), MaxEntries), TEXT("Lumen.WorldCache.IndirectAccumulation"));
		}

		bClear = true;
	}

	if (bClear)
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.HashKeys), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.EntryState, EntryStateFormat), 0, ComputePassFlags);
		AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.Lighting, LightingFormat), 0.0f, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.Accumulation), 0, ComputePassFlags);

		if (bStoreIndirectLighting)
		{
			AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.IndirectLighting, LightingFormat), 0.0f, ComputePassFlags);
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.IndirectAccumulation), 0, ComputePassFlags);
		}

		// Empty cache gets refilled for one frame before freezing again
		ViewContext.bFrozen = false;
	}

	if (ViewContext.bFrozen)
	{
		// Keep clipmaps centered around the position where the cache was frozen, so that the camera can move around without changing entry keys
		ViewContext.CacheOrigin = ViewContext.HistoryCacheOrigin;
	}

	if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
	{
		FLumenWorldCacheState& WorldCacheState = View.ViewState->Lumen.WorldCache;

		GraphBuilder.QueueBufferExtraction(ViewContext.HashKeys, &WorldCacheState.HashKeys);
		GraphBuilder.QueueBufferExtraction(ViewContext.EntryState, &WorldCacheState.EntryState);
		GraphBuilder.QueueBufferExtraction(ViewContext.Lighting, &WorldCacheState.Lighting);
		GraphBuilder.QueueBufferExtraction(ViewContext.Accumulation, &WorldCacheState.Accumulation);

		if (bStoreIndirectLighting)
		{
			GraphBuilder.QueueBufferExtraction(ViewContext.IndirectLighting, &WorldCacheState.IndirectLighting);
			GraphBuilder.QueueBufferExtraction(ViewContext.IndirectAccumulation, &WorldCacheState.IndirectAccumulation);
		}
		else
		{
			WorldCacheState.IndirectLighting.SafeRelease();
			WorldCacheState.IndirectAccumulation.SafeRelease();
		}

		WorldCacheState.MaxEntries = MaxEntries;
		WorldCacheState.LightingFormat = LightingFormat;
		WorldCacheState.FirstClipmapRadius = ViewContext.FirstClipmapRadius;
		WorldCacheState.ClipmapResolution = ViewContext.ClipmapResolution;
		WorldCacheState.CacheOrigin = ViewContext.CacheOrigin;
	}
}

DECLARE_GPU_STAT(LumenWorldCache);

void FDeferredShadingSceneRenderer::RenderLumenWorldCache(
	FRDGBuilder& GraphBuilder,
	const FSceneTextures& SceneTextures,
	FLumenSceneFrameTemporaries& FrameTemporaries)
{
#if RHI_RAYTRACING
	if (!LumenWorldCache::IsEnabled(ViewFamily))
	{
		return;
	}

	const ERDGPassFlags ComputePassFlags = LumenWorldCache::UseAsyncCompute(ViewFamily) ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;

	const bool bDebug = LumenWorldCache::IsDebugEnabled();
	if (bDebug)
	{
		ShaderPrint::SetEnabled(true);
		ShaderPrint::RequestSpaceForLines(1024u);
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, LumenWorldCache, "LumenWorldCache");

	check(FrameTemporaries.WorldCacheViewContexts.IsEmpty());
	FrameTemporaries.WorldCacheViewContexts.SetNum(Views.Num());

	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		FViewInfo& View = Views[ViewIndex];
		if (GetViewPipelineState(View).DiffuseIndirectMethod != EDiffuseIndirectMethod::Lumen)
		{
			continue;
		}

		RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
		RDG_EVENT_SCOPE_CONDITIONAL(GraphBuilder, Views.Num() > 1, "View%d", ViewIndex);

		FLumenWorldCacheViewContext& ViewContext = FrameTemporaries.WorldCacheViewContexts[ViewIndex];
		InitLumenWorldCacheViewContext(GraphBuilder, View, GetViewPipelineState(View).DiffuseIndirectMethod, ComputePassFlags, ViewContext);

		if (ViewContext.bFrozen)
		{
			continue;
		}

		FLumenCardTracingParameters TracingParameters;
		GetLumenCardTracingParameters(GraphBuilder, View, ViewIndex, Lumen::GetLumenSceneData(*Scene, View), FrameTemporaries, /*bSurfaceCacheFeedback*/ false, TracingParameters);
		TracingParameters.WorldCache.LumenWorldCacheHashKeys = nullptr;
		TracingParameters.WorldCache.LumenWorldCacheLighting = nullptr;
		TracingParameters.WorldCache.LumenWorldCacheIndirectLighting = nullptr;

		const int32 PathDownsampleFactor = FMath::Clamp(CVarLumenWorldCachePathDownsampleFactor.GetValueOnRenderThread(), 1, 1024);
		const FIntPoint NumPathTiles = FIntPoint::DivideAndRoundUp(View.ViewRect.Size(), PathDownsampleFactor);
		const int32 MaxBounces = FMath::Clamp(CVarLumenWorldCacheMaxBounces.GetValueOnRenderThread(), 1, 32);

		// Path state between per bounce dispatches
		const FIntPoint PathStateBufferSize = FIntPoint::DivideAndRoundUp(SceneTextures.Config.Extent, PathDownsampleFactor);
		FRDGTextureRef PathStateRay = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathStateBufferSize, PF_R32G32B32A32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathStateRay"));
		FRDGTextureRef PathStateVertex = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathStateBufferSize, PF_R32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathStateVertex"));
		FRDGTextureRef PathStateThroughput = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathStateBufferSize, PF_FloatRGBA, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathStateThroughput"));

		const bool bStoreIndirectLighting = ViewContext.IndirectLighting != nullptr;

		FLumenWorldCacheUpdateParameters UpdateParameters;
		UpdateParameters.RWLumenWorldCacheHashKeys = GraphBuilder.CreateUAV(ViewContext.HashKeys);
		UpdateParameters.RWLumenWorldCacheEntryState = GraphBuilder.CreateUAV(ViewContext.EntryState, LumenWorldCache::GetEntryStateFormat());
		UpdateParameters.RWLumenWorldCacheLighting = GraphBuilder.CreateUAV(ViewContext.Lighting, Lumen::GetLightingDataFormat());
		UpdateParameters.RWLumenWorldCacheAccumulation = GraphBuilder.CreateUAV(ViewContext.Accumulation);
		UpdateParameters.RWLumenWorldCacheIndirectLighting = bStoreIndirectLighting ? GraphBuilder.CreateUAV(ViewContext.IndirectLighting, Lumen::GetLightingDataFormat()) : nullptr;
		UpdateParameters.RWLumenWorldCacheIndirectAccumulation = bStoreIndirectLighting ? GraphBuilder.CreateUAV(ViewContext.IndirectAccumulation) : nullptr;
		UpdateParameters.RWPathStateRay = GraphBuilder.CreateUAV(PathStateRay);
		UpdateParameters.RWPathStateVertex = GraphBuilder.CreateUAV(PathStateVertex);
		UpdateParameters.RWPathStateThroughput = GraphBuilder.CreateUAV(PathStateThroughput);
		UpdateParameters.LumenWorldCacheFrameIndex = StochasticLighting::GetStateFrameIndex(View.ViewState);
		UpdateParameters.LumenWorldCacheMaxRayIntensity = FMath::Max(CVarLumenWorldCacheMaxRayIntensity.GetValueOnRenderThread(), 0.0f);
		UpdateParameters.PathDownsampleFactor = PathDownsampleFactor;
		UpdateParameters.NumPathTiles = NumPathTiles;
		UpdateParameters.MaxTraceDistance = Lumen::GetMaxTraceDistance(View);
		UpdateParameters.GBufferRayBias.X = CVarLumenWorldCacheGBufferRayBias.GetValueOnRenderThread();
		UpdateParameters.GBufferRayBias.Y = CVarLumenWorldCacheGBufferRayNormalBias.GetValueOnRenderThread();
		UpdateParameters.RayHitRayBias.X = CVarLumenWorldCacheRayHitRayBias.GetValueOnRenderThread();
		UpdateParameters.RayHitRayBias.Y = CVarLumenWorldCacheRayHitRayNormalBias.GetValueOnRenderThread();

		if (bDebug)
		{
			ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, UpdateParameters.ShaderPrintUniformBuffer);
		}

		// Trace path in order to update cache
		const EReflectionsMethod ReflectionsMethod = GetViewPipelineState(View).ReflectionsMethod;
		LumenReflections::FCompositeParameters ReflectionsCompositeParameters;
		LumenReflections::SetupCompositeParameters(View, ReflectionsMethod, ReflectionsCompositeParameters);

		TUniformBufferRef<FBlueNoise> BlueNoiseUniformBuffer = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), EUniformBufferUsage::UniformBuffer_SingleFrame);

		const int32 NumMaterialBounces = FMath::Max(MaxBounces - 1, 1);
		for (int32 BounceIndex = 0; BounceIndex < NumMaterialBounces; ++BounceIndex)
		{
			FLumenWorldCacheTracePaths::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTracePaths::FParameters>();
			SetLumenHardwareRayTracingSharedParameters(GraphBuilder, View, TracingParameters, &PassParameters->SharedParameters);
			PassParameters->SceneTexturesStruct = SceneTextures.UniformBuffer;
			PassParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
			PassParameters->UpdateParameters = UpdateParameters;
			PassParameters->BounceIndex = BounceIndex;
			PassParameters->MaxBounces = MaxBounces;
			PassParameters->ReflectionsCompositeParameters = ReflectionsCompositeParameters;
			PassParameters->BlueNoise = BlueNoiseUniformBuffer;
			PassParameters->RussianRoulette = CVarLumenWorldCacheRussianRoulette.GetValueOnRenderThread() ? 1 : 0;
			PassParameters->TraceReflectionRays = ReflectionsMethod == EReflectionsMethod::Lumen ? 1 : 0;
			PassParameters->MaxLocalLightCandidateSamples = FMath::Max(CVarLumenWorldCacheMaxLocalLightCandidateSamples.GetValueOnRenderThread(), 0);

			FLumenWorldCacheTracePaths::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenWorldCacheTracePaths::FDebugMode>(bDebug);
			PermutationVector.Set<FLumenWorldCacheTracePaths::FStoreIndirectLighting>(bStoreIndirectLighting);

			FLumenWorldCacheTracePathsRGS::AddLumenWorldCacheRayTracingDispatch(
				GraphBuilder,
				RDG_EVENT_NAME("TracePaths Bounce%d %dx%d", BounceIndex, NumPathTiles.X, NumPathTiles.Y),
				View,
				PermutationVector,
				PassParameters,
				NumPathTiles,
				ComputePassFlags);
		}

		// Last bounce only traces indirect ray and samples last frame's World Cache at the hit point
		if (MaxBounces > 1)
		{
			FLumenWorldCacheTraceLastBounce::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTraceLastBounce::FParameters>();
			SetLumenHardwareRayTracingSharedParameters(GraphBuilder, View, TracingParameters, &PassParameters->SharedParameters);
			PassParameters->UpdateParameters = UpdateParameters;

			FLumenWorldCacheTraceLastBounce::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenWorldCacheTraceLastBounce::FDebugMode>(bDebug);
			PermutationVector.Set<FLumenWorldCacheTraceLastBounce::FStoreIndirectLighting>(bStoreIndirectLighting);

			FLumenWorldCacheTraceLastBounceCS::AddLumenRayTracingDispatch(
				GraphBuilder,
				RDG_EVENT_NAME("TracePaths LastBounce %dx%d", NumPathTiles.X, NumPathTiles.Y),
				View,
				PermutationVector,
				PassParameters,
				FComputeShaderUtils::GetGroupCount(NumPathTiles, FLumenWorldCacheTraceLastBounceCS::GetThreadGroupSize(View.GetShaderPlatform())),
				ComputePassFlags);
		}

		FRDGBufferRef DebugStats = nullptr;

		if (bDebug)
		{
			DebugStats = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 16), TEXT("Lumen.WorldCache.DebugStats"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(DebugStats), 0, ComputePassFlags);
		}

		// Evicts old entries and updates new lighting based on the accumulated data
		{
			FLumenWorldCacheUpdateCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheUpdateCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->UpdateParameters = UpdateParameters;
			LumenWorldCache::SetCommonParameters(&ViewContext, PassParameters->CommonParameters);
			PassParameters->NumFramesToKeepUnusedEntries = FMath::Clamp(CVarLumenWorldCacheNumFramesToKeepUnusedEntries.GetValueOnRenderThread(), 1, 255);
			PassParameters->MaxFramesAccumulated = FMath::Clamp(CVarLumenWorldCacheMaxFramesAccumulated.GetValueOnRenderThread(), 1.0f, 255.0f);
			PassParameters->SnappedCameraRelativeHistoryCacheOrigin = FVector3f(ViewContext.HistoryCacheOrigin - ViewContext.SnappedCameraPosition);
			PassParameters->MaxEntryCellOffset = LumenWorldCache::GetMaxEntryCellOffset(ViewContext.ClipmapResolution);
			PassParameters->RWDebugStats = DebugStats ? GraphBuilder.CreateUAV(DebugStats) : nullptr;

			FLumenWorldCacheUpdateCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenWorldCacheUpdateCS::FDebugMode>(bDebug);
			PermutationVector.Set<FLumenWorldCacheUpdateCS::FStoreIndirectLighting>(bStoreIndirectLighting);
			TShaderMapRef<FLumenWorldCacheUpdateCS> ComputeShader(View.ShaderMap, PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("Update"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FComputeShaderUtils::GetGroupCountWrapped(ViewContext.MaxEntries, FLumenWorldCacheUpdateCS::ThreadGroupSize));
		}

		if (bDebug)
		{
			FLumenWorldCacheDebugStatsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheDebugStatsCS::FParameters>();
			ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, PassParameters->ShaderPrintUniformBuffer);
			LumenWorldCache::SetCommonParameters(&ViewContext, PassParameters->CommonParameters);
			PassParameters->DebugStats = GraphBuilder.CreateSRV(DebugStats);
			PassParameters->NumPaths = NumPathTiles.X * NumPathTiles.Y;
			PassParameters->MaxBounces = MaxBounces;

			TShaderMapRef<FLumenWorldCacheDebugStatsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("DebugStats"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}
	}
#endif // RHI_RAYTRACING
}
