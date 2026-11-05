// Copyright Epic Games, Inc. All Rights Reserved.

#include "LumenWorldCache.h"
#include "BlueNoise.h"
#include "ComponentRecreateRenderStateContext.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DeferredShadingRenderer.h"
#include "Lumen.h"
#include "LumenDefinitions.h"
#include "LumenHardwareRayTracingCommon.h"
#include "LumenSceneData.h"
#include "LumenSceneExtension.h"
#include "LumenTracingUtils.h"
#include "LumenViewState.h"
#include "Nanite/NaniteRayTracing.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "SceneRendering.h"
#include "SceneViewState.h"
#include "ShaderPrintParameters.h"
#include "StochasticLighting/StochasticLighting.h"
#include "SystemTextures.h"


static TAutoConsoleVariable<bool> CVarLumenWorldCacheSupported(
	TEXT("r.Lumen.WorldCache.Supported"),
	false,
	TEXT("Whether the Lumen World Cache is supported at all for the project, regardless of platform. This can be used to avoid compiling world cache shaders.\n")
	TEXT("Lumen World Cache replaces the Lumen Surface Cache with a sparse cache of surface entries filled on demand by hit-lighting."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheAllowed(
	TEXT("r.Lumen.WorldCache.Allowed"),
	1,
	TEXT("Whether the world cache is allowed by scalability and device profiles. When enabled Lumen hardware ray tracing samples the world cache instead of the surface cache."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* InVariable)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheMaxEntriesLog2(
	TEXT("r.Lumen.WorldCache.MaxEntriesLog2"),
	20,
	TEXT("Log2 of the number of entry hash table slots. 20 means 2^20 = 1M entry slots. Keep entry occupancy below ~25%."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheMaxBricksLog2Bias(
	TEXT("r.Lumen.WorldCache.MaxBricksLog2Bias"),
	-3,
	TEXT("Log2 bias of the number of brick hash table slots relative to r.Lumen.WorldCache.MaxEntriesLog2. -3 means one brick slot per 8 entry slots.\n")
	TEXT("Each brick covers 4x4x4 cells with 6 faces each. Lower values save memory and speed up brick gathering,\n")
	TEXT("but once the brick hash table is full brick inserts start to fail and their entries won't be updated in that frame."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheCellDensity(
	TEXT("r.Lumen.WorldCache.CellDensity"),
	20.0f,
	TEXT("Number of cells per unit of distance from the camera.\n")
	TEXT("Cell size at camera distance D is 2^floor(log2(D)) / CellDensity. E.g. 20 means that cells at 10m are 25.6cm wide.\n")
	TEXT("Higher values reduce world cache artifacts like leaking, but take longer to update."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheMaxFramesUnused(
	TEXT("r.Lumen.WorldCache.MaxFramesUnused"),
	64,
	TEXT("Number of frames an entry can stay unmarked before it gets evicted."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheUpdateBudget(
	TEXT("r.Lumen.WorldCache.UpdateBudget"),
	32000,
	TEXT("Number of entries which get a material and lighting update per frame. 0 updates every active entry."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheMaxFramesAccumulated(
	TEXT("r.Lumen.WorldCache.MaxFramesAccumulated"),
	16.0f,
	TEXT("Max history length when accumulating entry lighting. Lower values have less temporal lag, but exhibit more noise."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheMaxRayIntensity(
	TEXT("r.Lumen.WorldCache.MaxRayIntensity"),
	40.0f,
	TEXT("Clamps the maximum lighting (with PreExposure) accumulated into an entry per frame to reduce fireflies."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheMaterialRayBias(
	TEXT("r.Lumen.WorldCache.MaterialRayBias"),
	5.0f,
	TEXT("Distance along the entry normal from which the short material ray is traced back through the surface."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheLightingRayBias(
	TEXT("r.Lumen.WorldCache.LightingRayBias"),
	0.1f,
	TEXT("Constant bias for lighting rays traced from an entry surface point. Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheLightingRayNormalBias(
	TEXT("r.Lumen.WorldCache.LightingRayNormalBias"),
	0.05f,
	TEXT("Normal bias for lighting rays traced from an entry surface point. Increasing it reduces self-shadowing artifacts but can increase leaking."),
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
	TEXT("Whether to run world cache passes on async compute. Requires async indirect ray trace dispatch support."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheMark(
	TEXT("r.Lumen.WorldCache.Mark"),
	true,
	TEXT("Whether Lumen traces mark and allocate the entries they sample. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheFilterLookup(
	TEXT("r.Lumen.WorldCache.FilterLookup"),
	true,
	TEXT("Whether to stochastically filter world cache lookups by jittering the lookup position over the cell footprint."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheFreeze(
	TEXT("r.Lumen.WorldCache.Freeze"),
	false,
	TEXT("Whether to freeze the world cache updates. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenWorldCacheDebug(
	TEXT("r.Lumen.WorldCache.Debug"),
	false,
	TEXT("Whether to print various debug informations."),
	ECVF_RenderThreadSafe
);

int32 GLumenWorldCacheReset = 0;
static FAutoConsoleVariableRef CVarLumenWorldCacheReset(
	TEXT("r.Lumen.WorldCache.Reset"),
	GLumenWorldCacheReset,
	TEXT("Whether to reset the world cache. Useful for debugging."),
	ECVF_RenderThreadSafe
);

namespace LumenWorldCache
{
	static_assert(LUMEN_WORLD_CACHE_KEY_MAX_CLIPMAP - LUMEN_WORLD_CACHE_KEY_MIN_CLIPMAP <= 24, "Snapping to finest grid coordinates requires enough int32 precision to work");

	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform)
	{
		return CVarLumenWorldCacheSupported.GetValueOnAnyThread()
			&& DoesPlatformSupportLumenGI(ShaderPlatform)
			&& RHISupportsWaveOperations(ShaderPlatform)
			&& ShouldCompileRayTracingShadersForProject(ShaderPlatform, /*bSupportsSimplifiedMaterial*/ true)
			&& RHISupportsInlineRayTracing(ShaderPlatform);
	}

	bool IsEnabled(const FSceneViewFamily& ViewFamily)
	{
		return CVarLumenWorldCacheAllowed.GetValueOnRenderThread() != 0
			&& ShouldCompileShaders(ViewFamily.GetShaderPlatform())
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
			&& GRHIGlobals.RayTracing.SupportsAsyncRayTraceDispatchIndirect
			&& CVarLumenWorldCacheAsyncCompute.GetValueOnRenderThread();
	}

	static EPixelFormat GetEntryStateFormat()
	{
		return PF_R32_UINT;
	}

	static void SetCommonParameters(const FLumenWorldCacheViewContext* ViewContext, FLumenWorldCacheCommonParameters& OutParameters)
	{
		OutParameters.LumenWorldCacheMaxEntries = ViewContext ? ViewContext->MaxEntries : 0;
		OutParameters.LumenWorldCacheHashToIndexShift = ViewContext ? 32 - ViewContext->MaxEntriesLog2 : 0;
		OutParameters.LumenWorldCacheMark = ViewContext && !ViewContext->bFrozen && CVarLumenWorldCacheMark.GetValueOnRenderThread() ? 1 : 0;
		OutParameters.LumenWorldCacheFilterLookup = CVarLumenWorldCacheFilterLookup.GetValueOnRenderThread() ? 1 : 0;
		OutParameters.LumenWorldCacheCellSize = ViewContext ? ViewContext->CellSize : 1.0f;
		OutParameters.LumenWorldCachePreExposure = Lumen::GetCachedLightingPreExposure();
		OutParameters.LumenWorldCacheOneOverPreExposure = 1.0f / Lumen::GetCachedLightingPreExposure();
		OutParameters.LumenWorldCacheQuantizationError = Lumen::GetLightingQuantizationError();
		OutParameters.LumenWorldCacheTranslatedWorldToCacheOffset = ViewContext ? FVector3f(-ViewContext->View->ViewMatrices.GetPreViewTranslation() - ViewContext->CacheOrigin) : FVector3f::ZeroVector;
		OutParameters.LumenWorldCacheSnappedCameraCellCoord = ViewContext ? ViewContext->SnappedCameraCellCoord : FIntVector::ZeroValue;
		OutParameters.LumenWorldCacheSnappedCameraTranslatedWorldPosition = ViewContext ? FVector3f(ViewContext->SnappedCameraPosition + ViewContext->View->ViewMatrices.GetPreViewTranslation()) : FVector3f::ZeroVector;
		OutParameters.LumenWorldCacheSnappedCameraRelativeCacheOrigin = ViewContext ? FVector3f(ViewContext->CacheOrigin - ViewContext->SnappedCameraPosition) : FVector3f::ZeroVector;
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

		SetCommonParameters(ViewContext, OutParameters.Common);

		const EPixelFormat EntryStateFormat = GetEntryStateFormat();
		const EPixelFormat LightingDataFormat = Lumen::GetLightingDataFormat();

		if (ViewContext)
		{
			OutParameters.RWLumenWorldCacheHashKeys = ViewContext->HashKeysSamplingUAV;
			OutParameters.RWLumenWorldCacheSurfacePoints = ViewContext->SurfacePointsSamplingUAV;
			OutParameters.RWLumenWorldCacheEntryStates = ViewContext->EntryStatesSamplingUAV;
			OutParameters.LumenWorldCacheLighting = GraphBuilder.CreateSRV(ViewContext->Lighting, LightingDataFormat);
		}
		else
		{
			FRDGBufferRef DummyUintBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("Lumen.WorldCache.DummyUint"));
			FRDGBufferRef DummyUint2Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), 1), TEXT("Lumen.WorldCache.DummyUint2"));
			FRDGBufferRef DummyEntryStates = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[EntryStateFormat].BlockBytes, 1), TEXT("Lumen.WorldCache.DummyEntryStates"));
			FRDGBufferRef DummyLighting = GSystemTextures.GetDefaultBuffer(GraphBuilder, GPixelFormats[LightingDataFormat].BlockBytes);

			OutParameters.RWLumenWorldCacheHashKeys = GraphBuilder.CreateUAV(DummyUintBuffer, ERDGUnorderedAccessViewFlags::SkipBarrier);
			OutParameters.RWLumenWorldCacheSurfacePoints = GraphBuilder.CreateUAV(DummyUint2Buffer, ERDGUnorderedAccessViewFlags::SkipBarrier);
			OutParameters.RWLumenWorldCacheEntryStates = GraphBuilder.CreateUAV(DummyEntryStates, EntryStateFormat, ERDGUnorderedAccessViewFlags::SkipBarrier);
			OutParameters.LumenWorldCacheLighting = GraphBuilder.CreateSRV(DummyLighting, LightingDataFormat);
		}
	}
}

void FLumenWorldCacheState::SafeRelease()
{
	HashKeys.SafeRelease();
	EntryStates.SafeRelease();
	SurfacePoints.SafeRelease();
	Lighting.SafeRelease();
	BrickHashKeys.SafeRelease();
	BrickMasks.SafeRelease();
	BrickPrioritySums.SafeRelease();

	MaxEntries = 0;
	MaxBricks = 0;
	LightingFormat = PF_Unknown;
	CellSize = 0.0f;
}

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheBrickHashParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWBrickHashKeys)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWBrickMasks)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWBrickPrioritySums)
	SHADER_PARAMETER(uint32, MaxBricks)
	SHADER_PARAMETER(uint32, BrickHashToIndexShift)
END_SHADER_PARAMETER_STRUCT()

class FLumenWorldCacheUpdateEntryStateCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheUpdateEntryStateCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheUpdateEntryStateCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, Common)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheBrickHashParameters, BrickHash)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheHashKeys)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWLumenWorldCacheEntryStates)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWLumenWorldCacheLighting)
		SHADER_PARAMETER(uint32, MaxFramesUnused)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWDebugStats)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	using FPermutationDomain = TShaderPermutationDomain<FDebugMode>;

	static constexpr uint32 GetThreadGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FDebugMode>())
		{
			return EShaderPermutationPrecacheRequest::NotPrecached;
		}

		return FGlobalShader::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetThreadGroupSize());
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheUpdateEntryStateCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheUpdateEntryStateCS", SF_Compute);

class FLumenWorldCacheGatherBricksCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheGatherBricksCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheGatherBricksCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheBrickHashParameters, BrickHash)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWActiveBrickList)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWActiveBrickCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWPriorityHistogram)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 GetThreadGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetThreadGroupSize());
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheGatherBricksCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheGatherBricksCS", SF_Compute);

class FLumenWorldCacheFindPriorityThresholdCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheFindPriorityThresholdCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheFindPriorityThresholdCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PriorityHistogram)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ActiveBrickCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWBrickSelectionState)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSelectBricksIndirectArgs)
		SHADER_PARAMETER(uint32, UpdateBudget)
		SHADER_PARAMETER(uint32, SelectBricksThreadGroupSize)
		SHADER_PARAMETER(FUintVector2, MaxDispatchThreadGroupsPerDimension)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheFindPriorityThresholdCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheFindPriorityThresholdCS", SF_Compute);

class FLumenWorldCacheSelectBricksCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheSelectBricksCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheSelectBricksCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheBrickHashParameters, BrickHash)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ActiveBrickList)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ActiveBrickCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWBrickSelectionState)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, RWSelectedBrickList)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWEntryUpdateCount)
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 GetThreadGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetThreadGroupSize());
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheSelectBricksCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheSelectBricksCS", SF_Compute);

class FLumenWorldCacheExpandBricksToEntriesCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheExpandBricksToEntriesCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheExpandBricksToEntriesCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, Common)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheBrickHashParameters, BrickHash)
		// Read-only here, but the file is compiled with the hash table as UAV for the update entry state pass
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheHashKeys)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, BrickSelectionState)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, SelectedBrickList)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWEntryUpdateList)
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 GetThreadGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetThreadGroupSize());
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheExpandBricksToEntriesCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheExpandBricksToEntriesCS", SF_Compute);

class FLumenWorldCacheInitIndirectArgsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheInitIndirectArgsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheInitIndirectArgsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, EntryUpdateCount)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, BrickSelectionState)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWExpandBricksToEntriesIndirectArgs)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWSampleMaterialIndirectArgs)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWTraceLightingIndirectArgs)
		SHADER_PARAMETER(uint32, TraceLightingThreadGroupSize)
		SHADER_PARAMETER(FUintVector2, MaxDispatchThreadGroupsPerDimension)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheInitIndirectArgsCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheInitIndirectArgsCS", SF_Compute);

class FLumenWorldCacheDebugStatsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheDebugStatsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheDebugStatsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, DebugStats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, EntryUpdateCount)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, BrickSelectionState)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ActiveBrickCount)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PriorityHistogram)
		SHADER_PARAMETER(uint32, MaxEntries)
		SHADER_PARAMETER(uint32, MaxBricks)
		SHADER_PARAMETER(uint32, UpdateBudget)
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

class FLumenWorldCacheSampleMaterial : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenWorldCacheSampleMaterial)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenHardwareRayTracingShaderBase::FSharedParameters, SharedParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenWorldCacheHashKeys)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenWorldCacheSurfacePoints)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, EntryUpdateList)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, EntryUpdateCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWEntryUpdateAlbedo)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWEntryUpdateEmissive)
		SHADER_PARAMETER(float, MaterialRayBias)
		RDG_BUFFER_ACCESS(HardwareRayTracingIndirectArgs, ERHIAccess::IndirectArgs | ERHIAccess::SRVCompute)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType, /*bSupportsSimplifiedMaterialMode*/ true);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::RayTracingMaterial;
	}
};

IMPLEMENT_LUMEN_RAYGEN_RAYTRACING_SHADER(FLumenWorldCacheSampleMaterial)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheSampleMaterialRGS, "/Engine/Private/Lumen/LumenWorldCacheSampleMaterial.usf", "LumenWorldCacheSampleMaterialRGS", SF_RayGen);

class FLumenWorldCacheTraceLighting : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenWorldCacheTraceLighting)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenHardwareRayTracingShaderBase::FSharedParameters, SharedParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenWorldCacheHashKeys)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenWorldCacheSurfacePoints)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWLumenWorldCacheLighting)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, EntryUpdateList)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, EntryUpdateCount)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, EntryUpdateAlbedo)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, EntryUpdateEmissive)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
		SHADER_PARAMETER(uint32, FrameIndex)
		SHADER_PARAMETER(float, MaxTraceDistance)
		SHADER_PARAMETER(float, MaxFramesAccumulated)
		SHADER_PARAMETER(float, MaxRayIntensity)
		SHADER_PARAMETER(FVector2f, LightingRayBias)
		SHADER_PARAMETER(uint32, MaxLocalLightCandidateSamples)
		RDG_BUFFER_ACCESS(HardwareRayTracingIndirectArgs, ERHIAccess::IndirectArgs | ERHIAccess::SRVCompute)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_IES_PROFILE"), 1);
	}
};

IMPLEMENT_LUMEN_COMPUTE_RAYTRACING_SHADER(FLumenWorldCacheTraceLighting)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheTraceLightingCS, "/Engine/Private/Lumen/LumenWorldCacheTraceLighting.usf", "LumenWorldCacheTraceLightingCS", SF_Compute);

void LumenWorldCache::PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenWorldCache::IsEnabled(*View.Family))
	{
		TShaderRef<FLumenWorldCacheSampleMaterialRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenWorldCacheSampleMaterialRGS>(
			FLumenWorldCacheSampleMaterialRGS::MakePermutationVector(FLumenWorldCacheSampleMaterial::FPermutationDomain(), View));
		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

#endif // RHI_RAYTRACING

static void InitLumenWorldCacheViewContext(FRDGBuilder& GraphBuilder, FViewInfo& View, ERDGPassFlags ComputePassFlags, FLumenWorldCacheViewContext& ViewContext)
{
	// Has to be pow2 as shader replaces modulo with a shift
	const uint32 MaxEntriesLog2 = FMath::Clamp(CVarLumenWorldCacheMaxEntriesLog2.GetValueOnRenderThread(), 7, 28);
	const uint32 MaxEntries = 1u << MaxEntriesLog2;
	const uint32 MaxBricksLog2 = FMath::Clamp(int32(MaxEntriesLog2) + CVarLumenWorldCacheMaxBricksLog2Bias.GetValueOnRenderThread(), 6, int32(MaxEntriesLog2));
	const uint32 MaxBricks = 1u << MaxBricksLog2;
	const EPixelFormat EntryStateFormat = LumenWorldCache::GetEntryStateFormat();
	const EPixelFormat LightingDataFormat = Lumen::GetLightingDataFormat();

	ViewContext.View = &View;
	ViewContext.MaxEntries = MaxEntries;
	ViewContext.MaxEntriesLog2 = MaxEntriesLog2;
	ViewContext.MaxBricksLog2 = MaxBricksLog2;
	ViewContext.CellSize = 1.0f / FMath::Clamp(CVarLumenWorldCacheCellDensity.GetValueOnRenderThread(), 1.0f, 63.0f);
	ViewContext.CacheOrigin = -View.ViewMatrices.GetPreViewTranslation();
	ViewContext.HistoryCacheOrigin = ViewContext.CacheOrigin;

	// Snap camera position to the finest (LUMEN_WORLD_CACHE_KEY_MIN_CLIPMAP) grid coordinates
	{
		const double MinClipmapCellSize = double(1u << LUMEN_WORLD_CACHE_KEY_MIN_CLIPMAP) * ViewContext.CellSize;
		const FVector CameraPosition = -View.ViewMatrices.GetPreViewTranslation();

		const FVector CameraCellCoord(
			FMath::FloorToDouble(CameraPosition.X / MinClipmapCellSize),
			FMath::FloorToDouble(CameraPosition.Y / MinClipmapCellSize),
			FMath::FloorToDouble(CameraPosition.Z / MinClipmapCellSize));

		ViewContext.SnappedCameraPosition = CameraCellCoord * MinClipmapCellSize;
		ViewContext.SnappedCameraCellCoord = FIntVector(
			static_cast<int32>(static_cast<uint32>(static_cast<int64>(CameraCellCoord.X))),
			static_cast<int32>(static_cast<uint32>(static_cast<int64>(CameraCellCoord.Y))),
			static_cast<int32>(static_cast<uint32>(static_cast<int64>(CameraCellCoord.Z))));
	}

	if (View.ViewState
		&& !View.bCameraCut
		&& !View.bPrevTransformsReset)
	{
		const FLumenWorldCacheState& CacheState = View.ViewState->Lumen.WorldCache;

		if (CacheState.MaxEntries == MaxEntries
			&& CacheState.LightingFormat == LightingDataFormat
			&& CacheState.CellSize == ViewContext.CellSize
			&& CacheState.HashKeys
			&& CacheState.EntryStates
			&& CacheState.SurfacePoints
			&& CacheState.Lighting)
		{
			ViewContext.HashKeys = GraphBuilder.RegisterExternalBuffer(CacheState.HashKeys);
			ViewContext.EntryStates = GraphBuilder.RegisterExternalBuffer(CacheState.EntryStates);
			ViewContext.SurfacePoints = GraphBuilder.RegisterExternalBuffer(CacheState.SurfacePoints);
			ViewContext.Lighting = GraphBuilder.RegisterExternalBuffer(CacheState.Lighting);
			ViewContext.HistoryCacheOrigin = CacheState.CacheOrigin;
			ViewContext.bFrozen = CVarLumenWorldCacheFreeze.GetValueOnRenderThread();

			// Brick hash table is emptied every frame by brick selection, so it can be resized without discarding entries
			if (CacheState.MaxBricks == MaxBricks
				&& CacheState.BrickHashKeys
				&& CacheState.BrickMasks
				&& CacheState.BrickPrioritySums)
			{
				ViewContext.BrickHashKeys = GraphBuilder.RegisterExternalBuffer(CacheState.BrickHashKeys);
				ViewContext.BrickMasks = GraphBuilder.RegisterExternalBuffer(CacheState.BrickMasks);
				ViewContext.BrickPrioritySums = GraphBuilder.RegisterExternalBuffer(CacheState.BrickPrioritySums);
			}
		}
	}

	bool bClear = false;

	// #lumen_todo: make it work with multiple views. Now only the first view will get a reset
	if (GLumenWorldCacheReset != 0)
	{
		bClear = true;
		GLumenWorldCacheReset = 0;
	}

	if (!ViewContext.HashKeys)
	{
		// Entry resources
		ViewContext.HashKeys = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MaxEntries), TEXT("Lumen.WorldCache.HashKeys"));
		ViewContext.EntryStates = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[EntryStateFormat].BlockBytes, MaxEntries), TEXT("Lumen.WorldCache.EntryStates"));
		ViewContext.SurfacePoints = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), MaxEntries), TEXT("Lumen.WorldCache.SurfacePoints"));
		ViewContext.Lighting = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[LightingDataFormat].BlockBytes, MaxEntries), TEXT("Lumen.WorldCache.Lighting"));

		bClear = true;
	}

	bool bClearBricks = bClear;

	if (!ViewContext.BrickHashKeys)
	{
		const uint32 BrickMaskNumWords = LUMEN_WORLD_CACHE_ENTRIES_PER_BRICK / 32;
		ViewContext.BrickHashKeys = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MaxBricks), TEXT("Lumen.WorldCache.BrickHashKeys"));
		ViewContext.BrickMasks = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), BrickMaskNumWords * MaxBricks), TEXT("Lumen.WorldCache.BrickMasks"));
		ViewContext.BrickPrioritySums = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MaxBricks), TEXT("Lumen.WorldCache.BrickPrioritySums"));

		bClearBricks = true;
	}

	if (bClear)
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.HashKeys), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.EntryStates, EntryStateFormat), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.SurfacePoints), 0, ComputePassFlags);
		AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.Lighting, LightingDataFormat), 0.0f, ComputePassFlags);
	}

	if (bClearBricks)
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.BrickHashKeys), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.BrickMasks), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.BrickPrioritySums), 0, ComputePassFlags);
	}

	ViewContext.HashKeysSamplingUAV = GraphBuilder.CreateUAV(ViewContext.HashKeys, ERDGUnorderedAccessViewFlags::SkipBarrier);
	ViewContext.SurfacePointsSamplingUAV = GraphBuilder.CreateUAV(ViewContext.SurfacePoints, ERDGUnorderedAccessViewFlags::SkipBarrier);
	ViewContext.EntryStatesSamplingUAV = GraphBuilder.CreateUAV(ViewContext.EntryStates, EntryStateFormat, ERDGUnorderedAccessViewFlags::SkipBarrier);

	if (ViewContext.bFrozen)
	{
		// Keep clipmaps centered around the position where the cache was frozen, so that the camera can move around without changing entry keys
		ViewContext.CacheOrigin = ViewContext.HistoryCacheOrigin;
	}

	if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
	{
		FLumenWorldCacheState& CacheState = View.ViewState->Lumen.WorldCache;

		GraphBuilder.QueueBufferExtraction(ViewContext.HashKeys, &CacheState.HashKeys);
		GraphBuilder.QueueBufferExtraction(ViewContext.EntryStates, &CacheState.EntryStates);
		GraphBuilder.QueueBufferExtraction(ViewContext.SurfacePoints, &CacheState.SurfacePoints);
		GraphBuilder.QueueBufferExtraction(ViewContext.Lighting, &CacheState.Lighting);
		GraphBuilder.QueueBufferExtraction(ViewContext.BrickHashKeys, &CacheState.BrickHashKeys);
		GraphBuilder.QueueBufferExtraction(ViewContext.BrickMasks, &CacheState.BrickMasks);
		GraphBuilder.QueueBufferExtraction(ViewContext.BrickPrioritySums, &CacheState.BrickPrioritySums);

		CacheState.MaxEntries = MaxEntries;
		CacheState.MaxBricks = MaxBricks;
		CacheState.LightingFormat = LightingDataFormat;
		CacheState.CellSize = ViewContext.CellSize;
		CacheState.CacheOrigin = ViewContext.CacheOrigin;
	}
}

DECLARE_GPU_STAT(LumenWorldCache);

void FDeferredShadingSceneRenderer::RenderLumenWorldCache(
	FRDGBuilder& GraphBuilder,
	FLumenSceneFrameTemporaries& FrameTemporaries)
{
#if RHI_RAYTRACING
	if (!LumenWorldCache::IsEnabled(ViewFamily))
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, LumenWorldCache, "LumenWorldCache");

	const ERDGPassFlags ComputePassFlags = LumenWorldCache::UseAsyncCompute(ViewFamily) ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;

	check(FrameTemporaries.WorldCacheViewContexts.IsEmpty());
	FrameTemporaries.WorldCacheViewContexts.SetNum(Views.Num());

	const bool bDebug = LumenWorldCache::IsDebugEnabled();
	if (bDebug)
	{
		ShaderPrint::SetEnabled(true);
	}

	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		FViewInfo& View = Views[ViewIndex];
		if (GetViewPipelineState(View).DiffuseIndirectMethod != EDiffuseIndirectMethod::Lumen)
		{
			continue;
		}

		FLumenWorldCacheViewContext& ViewContext = FrameTemporaries.WorldCacheViewContexts[ViewIndex];
		InitLumenWorldCacheViewContext(GraphBuilder, View, ComputePassFlags, ViewContext);

		if (ViewContext.bFrozen)
		{
			continue;
		}

		RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
		RDG_EVENT_SCOPE_CONDITIONAL(GraphBuilder, Views.Num() > 1, "View%d", ViewIndex);

		FLumenCardTracingParameters TracingParameters;
		GetLumenCardTracingParameters(GraphBuilder, View, ViewIndex, Lumen::GetLumenSceneData(*Scene, View), FrameTemporaries, /*bSurfaceCacheFeedback*/ false, TracingParameters);
		TracingParameters.WorldCache.RWLumenWorldCacheHashKeys = nullptr;
		TracingParameters.WorldCache.RWLumenWorldCacheSurfacePoints = nullptr;
		TracingParameters.WorldCache.RWLumenWorldCacheEntryStates = GraphBuilder.CreateUAV(ViewContext.EntryStates, LumenWorldCache::GetEntryStateFormat());
		TracingParameters.WorldCache.LumenWorldCacheLighting = nullptr;

		FLumenWorldCacheCommonParameters CommonParameters;
		LumenWorldCache::SetCommonParameters(&ViewContext, CommonParameters);

		const uint32 FrameIndex = StochasticLighting::GetStateFrameIndex(View.ViewState);

		const int32 UpdateBudgetCVar = CVarLumenWorldCacheUpdateBudget.GetValueOnRenderThread();
		const uint32 UpdateBudget = UpdateBudgetCVar > 0 ? FMath::Min<uint32>(UpdateBudgetCVar, ViewContext.MaxEntries) : ViewContext.MaxEntries;
		const uint32 MaxBricks = 1u << ViewContext.MaxBricksLog2;

		FRDGBufferRef ActiveBrickList = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MaxBricks), TEXT("Lumen.WorldCache.ActiveBrickList"));
		FRDGBufferRef ActiveBrickCount = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("Lumen.WorldCache.ActiveBrickCount"));
		FRDGBufferRef PriorityHistogram = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), LUMEN_WORLD_CACHE_PRIORITY_HISTOGRAM_SIZE), TEXT("Lumen.WorldCache.PriorityHistogram"));
		FRDGBufferRef BrickSelectionState = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 4), TEXT("Lumen.WorldCache.BrickSelectionState"));

		FRDGBufferRef EntryUpdateList = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), UpdateBudget), TEXT("Lumen.WorldCache.EntryUpdateList"));
		FRDGBufferRef EntryUpdateCount = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("Lumen.WorldCache.EntryUpdateCount"));
		const EPixelFormat EntryUpdateAlbedoFormat = PF_R8G8B8A8;
		const EPixelFormat EntryUpdateEmissiveFormat = Lumen::GetLightingDataFormat();
		FRDGBufferRef EntryUpdateAlbedo = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[EntryUpdateAlbedoFormat].BlockBytes, UpdateBudget), TEXT("Lumen.WorldCache.EntryUpdateAlbedo"));
		FRDGBufferRef EntryUpdateEmissive = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[EntryUpdateEmissiveFormat].BlockBytes, UpdateBudget), TEXT("Lumen.WorldCache.EntryUpdateEmissive"));

		FRDGBufferRef SelectedBrickList = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), FMath::Min(MaxBricks, UpdateBudget)), TEXT("Lumen.WorldCache.SelectedBrickList"));
		FRDGBufferRef SelectBricksIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("Lumen.WorldCache.SelectBricksIndirectArgs"));
		FRDGBufferRef ExpandBricksToEntriesIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("Lumen.WorldCache.ExpandBricksToEntriesIndirectArgs"));
		FRDGBufferRef SampleMaterialIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("Lumen.WorldCache.SampleMaterialIndirectArgs"));
		FRDGBufferRef TraceLightingIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("Lumen.WorldCache.TraceLightingIndirectArgs"));

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ActiveBrickCount), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(PriorityHistogram), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(EntryUpdateCount), 0, ComputePassFlags);

		FLumenWorldCacheBrickHashParameters BrickHashParameters;
		BrickHashParameters.RWBrickHashKeys = GraphBuilder.CreateUAV(ViewContext.BrickHashKeys);
		BrickHashParameters.RWBrickMasks = GraphBuilder.CreateUAV(ViewContext.BrickMasks);
		BrickHashParameters.RWBrickPrioritySums = GraphBuilder.CreateUAV(ViewContext.BrickPrioritySums);
		BrickHashParameters.MaxBricks = MaxBricks;
		BrickHashParameters.BrickHashToIndexShift = 32 - ViewContext.MaxBricksLog2;

		FRDGBufferRef DebugStats = nullptr;

		if (bDebug)
		{
			DebugStats = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 64), TEXT("Lumen.WorldCache.DebugStats"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(DebugStats), 0, ComputePassFlags);
		}

		// Update entry state
		{
			FLumenWorldCacheUpdateEntryStateCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheUpdateEntryStateCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->Common = CommonParameters;
			PassParameters->BrickHash = BrickHashParameters;
			PassParameters->RWLumenWorldCacheHashKeys = GraphBuilder.CreateUAV(ViewContext.HashKeys);
			PassParameters->RWLumenWorldCacheEntryStates = GraphBuilder.CreateUAV(ViewContext.EntryStates, LumenWorldCache::GetEntryStateFormat());
			PassParameters->RWLumenWorldCacheLighting = GraphBuilder.CreateUAV(ViewContext.Lighting, Lumen::GetLightingDataFormat());
			PassParameters->MaxFramesUnused = FMath::Clamp(CVarLumenWorldCacheMaxFramesUnused.GetValueOnRenderThread(), 1, 255);
			PassParameters->RWDebugStats = DebugStats ? GraphBuilder.CreateUAV(DebugStats) : nullptr;

			FLumenWorldCacheUpdateEntryStateCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenWorldCacheUpdateEntryStateCS::FDebugMode>(bDebug);
			TShaderMapRef<FLumenWorldCacheUpdateEntryStateCS> ComputeShader(View.ShaderMap, PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("UpdateEntryState"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FComputeShaderUtils::GetGroupCountWrapped(ViewContext.MaxEntries, FLumenWorldCacheUpdateEntryStateCS::GetThreadGroupSize()));
		}

		// Gather bricks and fill brick priority histogram
		{
			FLumenWorldCacheGatherBricksCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheGatherBricksCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->BrickHash = BrickHashParameters;
			PassParameters->RWActiveBrickList = GraphBuilder.CreateUAV(ActiveBrickList);
			PassParameters->RWActiveBrickCount = GraphBuilder.CreateUAV(ActiveBrickCount);
			PassParameters->RWPriorityHistogram = GraphBuilder.CreateUAV(PriorityHistogram);

			TShaderMapRef<FLumenWorldCacheGatherBricksCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("GatherBricks"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FComputeShaderUtils::GetGroupCountWrapped(MaxBricks, FLumenWorldCacheGatherBricksCS::GetThreadGroupSize()));
		}

		// Find priority threshold bin which fits into the update budget
		{
			FLumenWorldCacheFindPriorityThresholdCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheFindPriorityThresholdCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->PriorityHistogram = GraphBuilder.CreateSRV(PriorityHistogram);
			PassParameters->ActiveBrickCount = GraphBuilder.CreateSRV(ActiveBrickCount);
			PassParameters->RWBrickSelectionState = GraphBuilder.CreateUAV(BrickSelectionState);
			PassParameters->RWSelectBricksIndirectArgs = GraphBuilder.CreateUAV(SelectBricksIndirectArgs, PF_R32_UINT);
			PassParameters->UpdateBudget = UpdateBudget;
			PassParameters->SelectBricksThreadGroupSize = FLumenWorldCacheSelectBricksCS::GetThreadGroupSize();
			PassParameters->MaxDispatchThreadGroupsPerDimension = FUintVector2(GRHIMaxDispatchThreadGroupsPerDimension.X, GRHIMaxDispatchThreadGroupsPerDimension.Y);

			TShaderMapRef<FLumenWorldCacheFindPriorityThresholdCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("FindPriorityThreshold"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		// Select bricks which require updating this frame
		{
			FLumenWorldCacheSelectBricksCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheSelectBricksCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->BrickHash = BrickHashParameters;
			PassParameters->ActiveBrickList = GraphBuilder.CreateSRV(ActiveBrickList);
			PassParameters->ActiveBrickCount = GraphBuilder.CreateSRV(ActiveBrickCount);
			PassParameters->RWBrickSelectionState = GraphBuilder.CreateUAV(BrickSelectionState);
			PassParameters->RWSelectedBrickList = GraphBuilder.CreateUAV(SelectedBrickList);
			PassParameters->RWEntryUpdateCount = GraphBuilder.CreateUAV(EntryUpdateCount);
			PassParameters->IndirectArgs = SelectBricksIndirectArgs;

			TShaderMapRef<FLumenWorldCacheSelectBricksCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("SelectBricks"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				SelectBricksIndirectArgs,
				0);
		}

		{
			FLumenWorldCacheInitIndirectArgsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheInitIndirectArgsCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->EntryUpdateCount = GraphBuilder.CreateSRV(EntryUpdateCount);
			PassParameters->BrickSelectionState = GraphBuilder.CreateSRV(BrickSelectionState);
			PassParameters->RWExpandBricksToEntriesIndirectArgs = GraphBuilder.CreateUAV(ExpandBricksToEntriesIndirectArgs, PF_R32_UINT);
			PassParameters->RWSampleMaterialIndirectArgs = GraphBuilder.CreateUAV(SampleMaterialIndirectArgs, PF_R32_UINT);
			PassParameters->RWTraceLightingIndirectArgs = GraphBuilder.CreateUAV(TraceLightingIndirectArgs, PF_R32_UINT);
			PassParameters->TraceLightingThreadGroupSize = FLumenWorldCacheTraceLightingCS::GetThreadGroupSize(View.GetShaderPlatform()).X;
			PassParameters->MaxDispatchThreadGroupsPerDimension = FUintVector2(GRHIMaxDispatchThreadGroupsPerDimension.X, GRHIMaxDispatchThreadGroupsPerDimension.Y);

			TShaderMapRef<FLumenWorldCacheInitIndirectArgsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("InitIndirectArgs"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		// Expand selected bricks to entries to update this frame
		{
			FLumenWorldCacheExpandBricksToEntriesCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheExpandBricksToEntriesCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			PassParameters->Common = CommonParameters;
			PassParameters->BrickHash = BrickHashParameters;
			PassParameters->RWLumenWorldCacheHashKeys = GraphBuilder.CreateUAV(ViewContext.HashKeys);
			PassParameters->BrickSelectionState = GraphBuilder.CreateSRV(BrickSelectionState);
			PassParameters->SelectedBrickList = GraphBuilder.CreateSRV(SelectedBrickList);
			PassParameters->RWEntryUpdateList = GraphBuilder.CreateUAV(EntryUpdateList);
			PassParameters->IndirectArgs = ExpandBricksToEntriesIndirectArgs;

			TShaderMapRef<FLumenWorldCacheExpandBricksToEntriesCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("ExpandBricksToEntries"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				ExpandBricksToEntriesIndirectArgs,
				0);
		}

		if (bDebug)
		{
			FLumenWorldCacheDebugStatsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheDebugStatsCS::FParameters>();
			PassParameters->View = View.ViewUniformBuffer;
			ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, PassParameters->ShaderPrintUniformBuffer);
			PassParameters->DebugStats = GraphBuilder.CreateSRV(DebugStats);
			PassParameters->EntryUpdateCount = GraphBuilder.CreateSRV(EntryUpdateCount);
			PassParameters->BrickSelectionState = GraphBuilder.CreateSRV(BrickSelectionState);
			PassParameters->ActiveBrickCount = GraphBuilder.CreateSRV(ActiveBrickCount);
			PassParameters->PriorityHistogram = GraphBuilder.CreateSRV(PriorityHistogram);
			PassParameters->MaxEntries = ViewContext.MaxEntries;
			PassParameters->MaxBricks = MaxBricks;
			PassParameters->UpdateBudget = UpdateBudget;

			TShaderMapRef<FLumenWorldCacheDebugStatsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("DebugStats"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		// Update entry material
		{
			FLumenWorldCacheSampleMaterial::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheSampleMaterial::FParameters>();
			SetLumenHardwareRayTracingSharedParameters(GraphBuilder, View, TracingParameters, &PassParameters->SharedParameters);
			PassParameters->LumenWorldCacheHashKeys = GraphBuilder.CreateSRV(ViewContext.HashKeys);
			PassParameters->LumenWorldCacheSurfacePoints = GraphBuilder.CreateSRV(ViewContext.SurfacePoints);
			PassParameters->EntryUpdateList = GraphBuilder.CreateSRV(EntryUpdateList);
			PassParameters->EntryUpdateCount = GraphBuilder.CreateSRV(EntryUpdateCount);
			PassParameters->RWEntryUpdateAlbedo = GraphBuilder.CreateUAV(EntryUpdateAlbedo, EntryUpdateAlbedoFormat);
			PassParameters->RWEntryUpdateEmissive = GraphBuilder.CreateUAV(EntryUpdateEmissive, EntryUpdateEmissiveFormat);
			PassParameters->MaterialRayBias = FMath::Max(CVarLumenWorldCacheMaterialRayBias.GetValueOnRenderThread(), 0.01f);
			PassParameters->HardwareRayTracingIndirectArgs = SampleMaterialIndirectArgs;

			FLumenWorldCacheSampleMaterialRGS::AddLumenRayTracingDispatchIndirect(
				GraphBuilder,
				RDG_EVENT_NAME("SampleMaterial"),
				View,
				FLumenWorldCacheSampleMaterial::FPermutationDomain(),
				PassParameters,
				SampleMaterialIndirectArgs,
				0,
				ComputePassFlags);
		}

		// Update entry lighting
		{
			FLumenWorldCacheTraceLighting::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTraceLighting::FParameters>();
			SetLumenHardwareRayTracingSharedParameters(GraphBuilder, View, TracingParameters, &PassParameters->SharedParameters);
			PassParameters->LumenWorldCacheHashKeys = GraphBuilder.CreateSRV(ViewContext.HashKeys);
			PassParameters->LumenWorldCacheSurfacePoints = GraphBuilder.CreateSRV(ViewContext.SurfacePoints);
			PassParameters->RWLumenWorldCacheLighting = GraphBuilder.CreateUAV(ViewContext.Lighting, Lumen::GetLightingDataFormat());
			PassParameters->EntryUpdateList = GraphBuilder.CreateSRV(EntryUpdateList);
			PassParameters->EntryUpdateCount = GraphBuilder.CreateSRV(EntryUpdateCount);
			PassParameters->EntryUpdateAlbedo = GraphBuilder.CreateSRV(EntryUpdateAlbedo, EntryUpdateAlbedoFormat);
			PassParameters->EntryUpdateEmissive = GraphBuilder.CreateSRV(EntryUpdateEmissive, EntryUpdateEmissiveFormat);
			PassParameters->BlueNoise = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), UniformBuffer_SingleDraw);
			PassParameters->FrameIndex = FrameIndex;
			PassParameters->MaxTraceDistance = Lumen::GetMaxTraceDistance(View);
			PassParameters->MaxFramesAccumulated = FMath::Clamp(CVarLumenWorldCacheMaxFramesAccumulated.GetValueOnRenderThread(), 1.0f, 255.0f);
			PassParameters->MaxRayIntensity = FMath::Max(CVarLumenWorldCacheMaxRayIntensity.GetValueOnRenderThread(), 0.0f);
			PassParameters->LightingRayBias.X = CVarLumenWorldCacheLightingRayBias.GetValueOnRenderThread();
			PassParameters->LightingRayBias.Y = CVarLumenWorldCacheLightingRayNormalBias.GetValueOnRenderThread();
			PassParameters->MaxLocalLightCandidateSamples = FMath::Max(CVarLumenWorldCacheMaxLocalLightCandidateSamples.GetValueOnRenderThread(), 0);
			PassParameters->HardwareRayTracingIndirectArgs = TraceLightingIndirectArgs;

			FLumenWorldCacheTraceLightingCS::AddLumenRayTracingDispatchIndirect(
				GraphBuilder,
				RDG_EVENT_NAME("TraceLighting"),
				View,
				FLumenWorldCacheTraceLighting::FPermutationDomain(),
				PassParameters,
				TraceLightingIndirectArgs,
				0,
				ComputePassFlags);
		}
	}
#endif // RHI_RAYTRACING
}
