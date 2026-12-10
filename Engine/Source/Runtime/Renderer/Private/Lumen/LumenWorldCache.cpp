// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LumenWorldCache.h"
#include "BlueNoise.h"
#include "ComponentRecreateRenderStateContext.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Lumen/LumenSceneRenderer.h"
#include "Lumen.h"
#include "LumenDefinitions.h"
#include "LumenHardwareRayTracingCommon.h"
#include "LumenReflections.h"
#include "LumenSceneData.h"
#include "LumenSceneExtension.h"
#include "LumenTracingUtils.h"
#include "LumenViewState.h"
#include "Nanite/NaniteRayTracing.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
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

static TAutoConsoleVariable<float> CVarLumenWorldCacheDataEntriesFraction(
	TEXT("r.Lumen.WorldCache.DataEntriesFraction"),
	0.5f,
	TEXT("Fraction of hash table entries (1 << r.Lumen.WorldCache.MaxEntriesLog2) that can actually be allocated.\n")
	TEXT("The hash table needs to be fairly sparse to keep collisions low so it is wasteful to allocate data (e.g. lighting) for all hash entries.\n")
	TEXT("A lower value reduces memory usage but new entries fail to allocate once all slots are in use and sampling them will be a cache miss."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenWorldCacheDefragDataEntriesPerFrame(
	TEXT("r.Lumen.WorldCache.DefragDataEntriesPerFrame"),
	256,
	TEXT("Max number of data entries to defrag per frame."),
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

static TAutoConsoleVariable<bool> CVarLumenWorldCacheMaterialSort(
	TEXT("r.Lumen.WorldCache.MaterialSort"),
	false,
	TEXT("Whether to trace path bounces with inline ray tracing, sort the path vertices by material and evaluate materials in a resolve RGS, in order to improve material coherence."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenWorldCacheContinueProbability(
	TEXT("r.Lumen.WorldCache.ContinueProbability"),
	0.5f,
	TEXT("Probability of a path continuing to the next material bounce."),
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
		static FShaderPlatformCachedIniValue<bool> CVarPlatformSupported(TEXT("r.Lumen.WorldCache.Supported"));
		return CVarPlatformSupported.Get(ShaderPlatform)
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
			&& GRHISupportsWaveOperations
			&& Lumen::UseHardwareRayTracing(ViewFamily)
			&& LumenHardwareRayTracing::IsRayGenSupported(ViewFamily.GetShaderPlatform(), /*bSupportsSimplifiedMaterialMode*/ true)
			&& LumenHardwareRayTracing::IsInlineSupported(ViewFamily.GetShaderPlatform());
	}

	static bool IsDebugEnabled()
	{
		return CVarLumenWorldCacheDebug.GetValueOnRenderThread();
	}

	// Must match TRACE_PATHS_PASS_* in LumenWorldCacheTracePaths.usf
	enum class ETracePathsPass : uint8
	{
		BookmarkTrace,
		BookmarkResolve,
		MaterialTrace,
		LastBounce,
		MAX
	};

	static bool UseMaterialSort()
	{
		return CVarLumenWorldCacheMaterialSort.GetValueOnRenderThread();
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
		OutParameters.LumenWorldCacheMaxDataEntries = ViewContext ? ViewContext->MaxDataEntries : 0;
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
			OutParameters.LumenWorldCacheHashTable = GraphBuilder.CreateSRV(ViewContext->HashTable);
			OutParameters.LumenWorldCacheLighting = GraphBuilder.CreateSRV(ViewContext->Lighting, LightingFormat);
		}
		else
		{
			OutParameters.LumenWorldCacheHashTable = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FUintVector2)));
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

	uint32 GetMaxDataEntries(uint32 MaxEntries)
	{
		const float Fraction = FMath::Clamp(CVarLumenWorldCacheDataEntriesFraction.GetValueOnRenderThread(), 0.0f, 1.0f);
		return FMath::Max<uint32>(MaxEntries * Fraction, 1u);
	}

	int32 GetNumDefragThreads()
	{
		return FMath::Clamp(CVarLumenWorldCacheDefragDataEntriesPerFrame.GetValueOnRenderThread(), 0, 1024);
	}
}

void FLumenWorldCacheState::SafeRelease()
{
	HashTable.SafeRelease();
	EntryState.SafeRelease();
	Lighting.SafeRelease();
	Accumulation.SafeRelease();
	IndirectLighting.SafeRelease();
	IndirectAccumulation.SafeRelease();
	EntryInfo.SafeRelease();
	FreeList.SafeRelease();
	Allocator.SafeRelease();

	MaxEntries = 0;
	MaxDataEntries = 0;
	LightingFormat = PF_Unknown;
	FirstClipmapRadius = 0.0f;
	ClipmapResolution = 0;
}

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheUpdateParameters, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, RWLumenWorldCacheHashTable)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, RWLumenWorldCacheEntryInfo)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheFreeList)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheAllocator)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWLumenWorldCacheEntryState)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float4>, RWLumenWorldCacheLighting)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, RWLumenWorldCacheAccumulation)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float4>, RWLumenWorldCacheIndirectLighting)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint3>, RWLumenWorldCacheIndirectAccumulation)
	SHADER_PARAMETER(uint32, LumenWorldCacheFrameIndex)
	SHADER_PARAMETER(float, LumenWorldCacheMaxRayIntensity)
	SHADER_PARAMETER(uint32, PathDownsampleFactor)
	SHADER_PARAMETER(FIntPoint, NumPaths2D)
	SHADER_PARAMETER(float, MaxTraceDistance)
	SHADER_PARAMETER(FVector2f, RayHitRayBias)
	SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
END_SHADER_PARAMETER_STRUCT()

class FLumenWorldCacheUpdateIndirectArgsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheUpdateIndirectArgsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheUpdateIndirectArgsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, LumenWorldCacheMaxDataEntries)
		SHADER_PARAMETER(uint32, UpdateThreadGroupSize)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheAllocator)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWNextLumenWorldCacheAllocator)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWUpdateIndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		return FGlobalShader::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheUpdateIndirectArgsCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheUpdateIndirectArgsCS", SF_Compute);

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
		SHADER_PARAMETER(uint32, MaxEntryCellOffset)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenWorldCacheAllocator)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWDebugStats)
		RDG_BUFFER_ACCESS(UpdateIndirectArgs, ERHIAccess::IndirectArgs)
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
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheUpdateCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheUpdateCS", SF_Compute);

class FLumenWorldCacheDefragCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheDefragCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheDefragCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, NumDefragThreads)
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, CommonParameters)
	END_SHADER_PARAMETER_STRUCT()

	class FStoreIndirectLighting : SHADER_PERMUTATION_BOOL("LUMEN_WORLD_CACHE_STORE_INDIRECT_LIGHTING");
	using FPermutationDomain = TShaderPermutationDomain<FStoreIndirectLighting>;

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
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheDefragCS, "/Engine/Private/Lumen/LumenWorldCacheUpdate.usf", "LumenWorldCacheDefragCS", SF_Compute);

class FLumenWorldCacheDebugStatsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheDebugStatsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheDebugStatsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, CommonParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, DebugStats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, MaterialSortStats)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenWorldCacheAllocator)
		SHADER_PARAMETER(uint32, NumPaths)
		SHADER_PARAMETER(uint32, MaxBounces)
		SHADER_PARAMETER(uint32, MaterialSort)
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

class FLumenWorldCacheFragmentationStatsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheFragmentationStatsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheFragmentationStatsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenWorldCacheAllocator)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenWorldCacheEntryInfo)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWDebugStats)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr int32 ThreadGroupSize = 64;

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
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheFragmentationStatsCS, "/Engine/Private/Lumen/LumenWorldCacheDebug.usf", "LumenWorldCacheFragmentationStatsCS", SF_Compute);

class FLumenWorldCacheMaterialSortStatsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheMaterialSortStatsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheMaterialSortStatsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FIntPoint, NumPathVertices2D)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathVertexSortKey)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexListAllocator)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexList)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWMaterialSortStats)
	END_SHADER_PARAMETER_STRUCT()

	// Every group reads ThreadGroupSize consecutive path list entries and a TileSize x TileSize tile of path state
	static constexpr int32 ThreadGroupSize = 64;
	static constexpr int32 TileSize = 8;
	static_assert(TileSize * TileSize == ThreadGroupSize, "Every thread reads one path");

	static FIntVector GetGroupCount(FIntPoint NumPathVertices2D)
	{
		const FIntPoint NumStatsTiles = FIntPoint::DivideAndRoundUp(NumPathVertices2D, TileSize);
		return FComputeShaderUtils::GetGroupCountWrapped(NumStatsTiles.X * NumStatsTiles.Y);
	}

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

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("STATS_TILE_SIZE"), TileSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheMaterialSortStatsCS, "/Engine/Private/Lumen/LumenWorldCacheDebug.usf", "LumenWorldCacheMaterialSortStatsCS", SF_Compute);

class FLumenWorldCacheSortVerticesCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheSortVerticesCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheSortVerticesCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FIntPoint, NumPathVertices2D)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathVertexSortKey)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWVertexListAllocator)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWVertexList)
	END_SHADER_PARAMETER_STRUCT()

	// Square tile of paths sorted by one thread group
	static constexpr int32 TileSize = 64;
	static_assert(FMath::IsPowerOfTwo(TileSize), "Morton order covers a power of two square tile");

	static constexpr int32 ThreadGroupSize = 1024;
	static constexpr int32 ElementsPerThread = TileSize * TileSize / ThreadGroupSize;
	static_assert(ElementsPerThread * ThreadGroupSize == TileSize * TileSize, "Every thread sorts the same number of paths");

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("ELEMENTS_PER_THREAD"), ElementsPerThread);
		OutEnvironment.SetDefine(TEXT("SORT_TILE_SIZE"), TileSize);
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheSortVerticesCS, "/Engine/Private/Lumen/LumenWorldCacheMaterialSort.usf", "LumenWorldCacheSortVerticesCS", SF_Compute);

class FLumenWorldCacheBackpropCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheBackpropCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheBackpropCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, CommonParameters)
		SHADER_PARAMETER(uint32, MaxPathVertices)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathVertexSortKey)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathVertexContinuationRadiance)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathVertexEntry)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathVertexAlbedo)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathVertexDirectLighting)
	END_SHADER_PARAMETER_STRUCT()

	class FStoreIndirectLighting : SHADER_PERMUTATION_BOOL("LUMEN_WORLD_CACHE_STORE_INDIRECT_LIGHTING");
	using FPermutationDomain = TShaderPermutationDomain<FStoreIndirectLighting>;

	static constexpr int32 ThreadGroupSize = 8;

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

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheBackpropCS, "/Engine/Private/Lumen/LumenWorldCacheBackprop.usf", "LumenWorldCacheBackpropCS", SF_Compute);

class FLumenWorldCacheGeneratePathsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenWorldCacheGeneratePathsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenWorldCacheGeneratePathsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTexturesStruct)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSubstrateGlobalUniformParameters, Substrate)
		SHADER_PARAMETER_STRUCT_INCLUDE(LumenReflections::FCompositeParameters, ReflectionsCompositeParameters)
		SHADER_PARAMETER_STRUCT_REF(FBlueNoise, BlueNoise)
		SHADER_PARAMETER(uint32, LumenWorldCacheFrameIndex)
		SHADER_PARAMETER(uint32, MaxBounces)
		SHADER_PARAMETER(uint32, MaxPathVertices)
		SHADER_PARAMETER(uint32, PathDownsampleFactor)
		SHADER_PARAMETER(FIntPoint, NumPaths2D)
		SHADER_PARAMETER(uint32, TraceReflectionRays)
		SHADER_PARAMETER(FVector2f, GBufferRayBias)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint4>, RWPathVertexHitRay)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathVertexSortKey)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr int32 ThreadGroupSize = 8;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenWorldCache::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheGeneratePathsCS, "/Engine/Private/Lumen/LumenWorldCacheGeneratePaths.usf", "LumenWorldCacheGeneratePathsCS", SF_Compute);

#if RHI_RAYTRACING

class FLumenWorldCacheTracePaths : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenWorldCacheTracePaths)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenHardwareRayTracingShaderBase::FSharedParameters, SharedParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
		SHADER_PARAMETER(uint32, MaxBounces)
		SHADER_PARAMETER(uint32, MaxPathVertices)
		SHADER_PARAMETER(float, ContinueProbability)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint2>, RWPathVertexBookmark)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWPathVertexHitT)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathVertexSortKey)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint4>, RWPathVertexHitRay)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWPathVertexContinuationRadiance)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathVertexEntry)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWPathVertexAlbedo)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathVertexShadingNormal)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWPathVertexEmissive)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint4>, RWLastBounceRay)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWLastBounceVertex)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint2>, PathVertexBookmark)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, PathVertexHitT)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint4>, PathVertexHitRay)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexListAllocator)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexList)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	class FTracePathsPass : SHADER_PERMUTATION_ENUM_CLASS("TRACE_PATHS_PASS", LumenWorldCache::ETracePathsPass);
	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain, FDebugMode, FTracePathsPass>;

	// BookmarkResolve runs over a linear list of material sorted path vertices, all other passes over 2d tiles of paths
	static Lumen::EThreadGroupShape GetThreadGroupShape(const FPermutationDomain& PermutationVector)
	{
		return PermutationVector.Get<FTracePathsPass>() == LumenWorldCache::ETracePathsPass::BookmarkResolve ? Lumen::EThreadGroupShape::Linear : Lumen::EThreadGroupShape::Tile2D;
	}

	static constexpr int32 BookmarkResolveDispatchStride = 1024;

	static FIntPoint GetBookmarkResolveDispatchResolution(int32 NumPathVertices)
	{
		return FIntPoint(BookmarkResolveDispatchStride, FMath::DivideAndRoundUp(NumPathVertices, BookmarkResolveDispatchStride));
	}

	// Passes which evaluate materials are RayGen, all others are inline
	static bool IsRayGenPass(LumenWorldCache::ETracePathsPass TracePathsPass)
	{
		return TracePathsPass == LumenWorldCache::ETracePathsPass::BookmarkResolve
			|| TracePathsPass == LumenWorldCache::ETracePathsPass::MaterialTrace;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if ((ShaderDispatchType == Lumen::ERayTracingShaderDispatchType::RayGen) != IsRayGenPass(PermutationVector.Get<FTracePathsPass>()))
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

		return FLumenHardwareRayTracingShaderBase::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_ANY_HIT_SHADER"), 0);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_MISS_SHADER"), 0);

		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FTracePathsPass>() == LumenWorldCache::ETracePathsPass::BookmarkResolve)
		{
			OutEnvironment.SetDefine(TEXT("BOOKMARK_RESOLVE_DISPATCH_STRIDE"), BookmarkResolveDispatchStride);
		}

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

IMPLEMENT_LUMEN_RAYGEN_RAYTRACING_SHADER(FLumenWorldCacheTracePaths)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheTracePathsRGS, "/Engine/Private/Lumen/LumenWorldCacheTracePaths.usf", "LumenWorldCacheTracePathsRGS", SF_RayGen);

IMPLEMENT_LUMEN_COMPUTE_RAYTRACING_SHADER(FLumenWorldCacheTracePaths)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheTracePathsCS, "/Engine/Private/Lumen/LumenWorldCacheTracePaths.usf", "LumenWorldCacheTracePathsCS", SF_Compute);

class FLumenWorldCacheDirectLighting : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenWorldCacheDirectLighting)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenHardwareRayTracingShaderBase::FSharedParameters, SharedParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheUpdateParameters, UpdateParameters)
		SHADER_PARAMETER(uint32, MaxBounces)
		SHADER_PARAMETER(uint32, MaxLocalLightCandidateSamples)
		SHADER_PARAMETER(uint32, MaxPathVertices)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathVertexSortKey)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, PathVertexHitT)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint4>, PathVertexHitRay)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathVertexEntry)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathVertexAlbedo)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathVertexShadingNormal)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathVertexEmissive)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexListAllocator)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexList)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWPathVertexDirectLighting)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	class FSortedVertexList : SHADER_PERMUTATION_BOOL("SORTED_VERTEX_LIST");
	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain, FDebugMode, FSortedVertexList>;

	// Without the sorted path list a thread group covers a 2d tile of path vertices
	static Lumen::EThreadGroupShape GetThreadGroupShape(const FPermutationDomain& PermutationVector)
	{
		return PermutationVector.Get<FSortedVertexList>() ? Lumen::EThreadGroupShape::Linear : Lumen::EThreadGroupShape::Tile2D;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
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

		return FLumenHardwareRayTracingShaderBase::ShouldPrecachePermutation(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_ANY_HIT_SHADER"), 0);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_MISS_SHADER"), 0);

		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (PermutationVector.Get<FDebugMode>())
		{
			ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		}
	}
};

IMPLEMENT_LUMEN_COMPUTE_RAYTRACING_SHADER(FLumenWorldCacheDirectLighting)

IMPLEMENT_GLOBAL_SHADER(FLumenWorldCacheDirectLightingCS, "/Engine/Private/Lumen/LumenWorldCacheDirectLighting.usf", "LumenWorldCacheDirectLightingCS", SF_Compute);

void LumenWorldCache::PrepareHardwareRayTracing(const FViewInfo& View, EDiffuseIndirectMethod DiffuseIndirectMethod, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenWorldCache::IsEnabled(*View.Family))
	{
		const bool bDebug = LumenWorldCache::IsDebugEnabled();

		FLumenWorldCacheTracePathsRGS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenWorldCacheTracePathsRGS::FDebugMode>(bDebug);
		PermutationVector.Set<FLumenWorldCacheTracePathsRGS::FTracePathsPass>(LumenWorldCache::UseMaterialSort() ? LumenWorldCache::ETracePathsPass::BookmarkResolve : LumenWorldCache::ETracePathsPass::MaterialTrace);

		TShaderRef<FLumenWorldCacheTracePathsRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenWorldCacheTracePathsRGS>(PermutationVector);
		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

#endif // RHI_RAYTRACING

static FRDGBufferRef CreateLumenWorldCacheAllocator(FRDGBuilder& GraphBuilder)
{
	return GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 4), TEXT("Lumen.WorldCache.Allocator"));
}

static void InitLumenWorldCacheViewContext(FRDGBuilder& GraphBuilder, FViewInfo& View, EDiffuseIndirectMethod DiffuseIndirectMethod, ERDGPassFlags ComputePassFlags, FLumenWorldCacheViewContext& ViewContext)
{
	// Has to be pow2 as shader replaces modulo with a shift
	const uint32 MaxEntriesLog2 = FMath::Clamp(CVarLumenWorldCacheMaxEntriesLog2.GetValueOnRenderThread(), 1, 28);
	const uint32 MaxEntries = 1u << MaxEntriesLog2;
	const uint32 MaxDataEntries = LumenWorldCache::GetMaxDataEntries(MaxEntries);
	const EPixelFormat EntryStateFormat = LumenWorldCache::GetEntryStateFormat();
	const EPixelFormat LightingFormat = Lumen::GetLightingDataFormat();
	const bool bStoreIndirectLighting = LumenWorldCache::ShouldStoreIndirectLighting(View, DiffuseIndirectMethod);

	ViewContext.View = &View;
	ViewContext.MaxEntries = MaxEntries;
	ViewContext.MaxEntriesLog2 = MaxEntriesLog2;
	ViewContext.MaxDataEntries = MaxDataEntries;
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
			&& WorldCacheState.MaxDataEntries == MaxDataEntries
			&& WorldCacheState.LightingFormat == LightingFormat
			&& WorldCacheState.FirstClipmapRadius == ViewContext.FirstClipmapRadius
			&& WorldCacheState.ClipmapResolution == ViewContext.ClipmapResolution
			&& WorldCacheState.HashTable
			&& WorldCacheState.EntryState
			&& WorldCacheState.Lighting
			&& WorldCacheState.Accumulation
			&& WorldCacheState.IndirectLighting.IsValid() == bStoreIndirectLighting
			&& WorldCacheState.IndirectAccumulation.IsValid() == bStoreIndirectLighting
			&& WorldCacheState.EntryInfo
			&& WorldCacheState.FreeList
			&& WorldCacheState.Allocator)
		{
			ViewContext.HashTable = GraphBuilder.RegisterExternalBuffer(WorldCacheState.HashTable);
			ViewContext.EntryState = GraphBuilder.RegisterExternalBuffer(WorldCacheState.EntryState);
			ViewContext.Lighting = GraphBuilder.RegisterExternalBuffer(WorldCacheState.Lighting);
			ViewContext.Accumulation = GraphBuilder.RegisterExternalBuffer(WorldCacheState.Accumulation);

			if (bStoreIndirectLighting)
			{
				ViewContext.IndirectLighting = GraphBuilder.RegisterExternalBuffer(WorldCacheState.IndirectLighting);
				ViewContext.IndirectAccumulation = GraphBuilder.RegisterExternalBuffer(WorldCacheState.IndirectAccumulation);
			}

			ViewContext.EntryInfo = GraphBuilder.RegisterExternalBuffer(WorldCacheState.EntryInfo);
			ViewContext.FreeList = GraphBuilder.RegisterExternalBuffer(WorldCacheState.FreeList);
			ViewContext.Allocator = GraphBuilder.RegisterExternalBuffer(WorldCacheState.Allocator);

			ViewContext.HistoryCacheOrigin = WorldCacheState.CacheOrigin;
			ViewContext.bFrozen = CVarLumenWorldCacheFreeze.GetValueOnRenderThread() || View.bStatePrevViewInfoIsReadOnly;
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

	if (!ViewContext.HashTable)
	{
		ViewContext.HashTable = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), MaxEntries), TEXT("Lumen.WorldCache.HashTable"));
		ViewContext.EntryState = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[EntryStateFormat].BlockBytes, MaxDataEntries), TEXT("Lumen.WorldCache.EntryState"));
		ViewContext.Lighting = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[LightingFormat].BlockBytes, MaxDataEntries), TEXT("Lumen.WorldCache.Lighting"));
		ViewContext.Accumulation = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector4), MaxDataEntries), TEXT("Lumen.WorldCache.Accumulation"));

		if (bStoreIndirectLighting)
		{
			ViewContext.IndirectLighting = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[LightingFormat].BlockBytes, MaxDataEntries), TEXT("Lumen.WorldCache.IndirectLighting"));
			ViewContext.IndirectAccumulation = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector3), MaxDataEntries), TEXT("Lumen.WorldCache.IndirectAccumulation"));
		}

		ViewContext.EntryInfo = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), MaxDataEntries), TEXT("Lumen.WorldCache.EntryInfo"));
		ViewContext.FreeList = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MaxDataEntries), TEXT("Lumen.WorldCache.FreeList"));
		ViewContext.Allocator = CreateLumenWorldCacheAllocator(GraphBuilder);

		bClear = true;
	}

	if (bClear)
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.HashTable), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.EntryState, EntryStateFormat), 0, ComputePassFlags);
		AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.Lighting, LightingFormat), 0.0f, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.Accumulation), 0, ComputePassFlags);

		if (bStoreIndirectLighting)
		{
			AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.IndirectLighting, LightingFormat), 0.0f, ComputePassFlags);
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.IndirectAccumulation), 0, ComputePassFlags);
		}

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.EntryInfo), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.FreeList), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(ViewContext.Allocator), 0, ComputePassFlags);

		// Empty cache gets refilled for one frame before freezing again
		ViewContext.bFrozen = false;
	}

	if (ViewContext.bFrozen)
	{
		// Keep clipmaps centered around the position where the cache was frozen, so that the camera can move around without changing entry keys
		ViewContext.CacheOrigin = ViewContext.HistoryCacheOrigin;
	}
}

static void UpdateLumenWorldCacheViewState(FRDGBuilder& GraphBuilder, FViewInfo& View, const FLumenWorldCacheViewContext& ViewContext)
{
	if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
	{
		FLumenWorldCacheState& WorldCacheState = View.ViewState->Lumen.WorldCache;

		GraphBuilder.QueueBufferExtraction(ViewContext.HashTable, &WorldCacheState.HashTable);
		GraphBuilder.QueueBufferExtraction(ViewContext.EntryState, &WorldCacheState.EntryState);
		GraphBuilder.QueueBufferExtraction(ViewContext.Lighting, &WorldCacheState.Lighting);
		GraphBuilder.QueueBufferExtraction(ViewContext.Accumulation, &WorldCacheState.Accumulation);

		if (ViewContext.IndirectLighting)
		{
			GraphBuilder.QueueBufferExtraction(ViewContext.IndirectLighting, &WorldCacheState.IndirectLighting);
			GraphBuilder.QueueBufferExtraction(ViewContext.IndirectAccumulation, &WorldCacheState.IndirectAccumulation);
		}
		else
		{
			WorldCacheState.IndirectLighting.SafeRelease();
			WorldCacheState.IndirectAccumulation.SafeRelease();
		}

		GraphBuilder.QueueBufferExtraction(ViewContext.EntryInfo, &WorldCacheState.EntryInfo);
		GraphBuilder.QueueBufferExtraction(ViewContext.FreeList, &WorldCacheState.FreeList);
		GraphBuilder.QueueBufferExtraction(ViewContext.Allocator, &WorldCacheState.Allocator);

		WorldCacheState.MaxEntries = ViewContext.MaxEntries;
		WorldCacheState.MaxDataEntries = ViewContext.MaxDataEntries;
		WorldCacheState.LightingFormat = Lumen::GetLightingDataFormat();
		WorldCacheState.FirstClipmapRadius = ViewContext.FirstClipmapRadius;
		WorldCacheState.ClipmapResolution = ViewContext.ClipmapResolution;
		WorldCacheState.CacheOrigin = ViewContext.CacheOrigin;
	}
}

DECLARE_GPU_STAT(LumenWorldCache);

void FLumenSceneRenderer::RenderWorldCache(
	FRDGBuilder& GraphBuilder,
	const FSceneTextures& SceneTextures,
	FLumenSceneFrameTemporaries& FrameTemporaries)
{
#if RHI_RAYTRACING
	if (!LumenWorldCache::IsEnabled(*ViewFamily))
	{
		return;
	}

	const ERDGPassFlags ComputePassFlags = LumenWorldCache::UseAsyncCompute(*ViewFamily) ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;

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
		const FLumenViewMethods& ViewMethods = FrameTemporaries.GetViewMethods(View);
		if (ViewMethods.DiffuseIndirectMethod != EDiffuseIndirectMethod::Lumen)
		{
			continue;
		}

		RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
		RDG_EVENT_SCOPE_CONDITIONAL(GraphBuilder, Views.Num() > 1, "View%d", ViewIndex);

		FLumenWorldCacheViewContext& ViewContext = FrameTemporaries.WorldCacheViewContexts[ViewIndex];
		InitLumenWorldCacheViewContext(GraphBuilder, View, ViewMethods.DiffuseIndirectMethod, ComputePassFlags, ViewContext);

		if (ViewContext.bFrozen)
		{
			continue;
		}

		const bool bSurfaceCacheFeedback = false;
		FLumenCardTracingParameters TracingParameters;
		GetLumenCardTracingParameters(GraphBuilder, View, ViewIndex, Lumen::GetLumenSceneData(Scene, View), FrameTemporaries, bSurfaceCacheFeedback, TracingParameters);
		TracingParameters.WorldCache.LumenWorldCacheHashTable = nullptr;
		TracingParameters.WorldCache.LumenWorldCacheLighting = nullptr;
		TracingParameters.WorldCache.LumenWorldCacheIndirectLighting = nullptr;

		const int32 MaxBounces = FMath::Clamp(CVarLumenWorldCacheMaxBounces.GetValueOnRenderThread(), 1, LUMEN_WORLD_CACHE_MAX_BOUNCES);
		const int32 MaxPathVertices = FMath::Max(MaxBounces - 1, 1);
		const bool bTraceLastBounceRay = MaxBounces > MaxPathVertices;

		const FIntPoint Extent = SceneTextures.Config.Extent;
		const int32 MaxTextureDimension = GetMax2DTextureDimension();
		const int32 MaxPathsPerAxis = FMath::Min(1 << LUMEN_WORLD_CACHE_PATH_COORD_BITS, MaxTextureDimension);
		const int32 MinPathDownsampleFactor = FMath::Max3(
			FMath::DivideAndRoundUp(FMath::Max(Extent.X, Extent.Y), MaxPathsPerAxis),
			FMath::DivideAndRoundUp(Extent.Y, MaxTextureDimension / MaxPathVertices),
			1);
		const int32 PathDownsampleFactor = FMath::Clamp(CVarLumenWorldCachePathDownsampleFactor.GetValueOnRenderThread(), MinPathDownsampleFactor, 1024);
		const FIntPoint NumPaths2D = FIntPoint::DivideAndRoundUp(View.ViewRect.Size(), PathDownsampleFactor);
		const bool bMaterialSort = LumenWorldCache::UseMaterialSort();

		const FIntPoint PathTextureSize = FIntPoint::DivideAndRoundUp(Extent, PathDownsampleFactor);

		const bool bStoreIndirectLighting = ViewContext.IndirectLighting != nullptr;

		FLumenWorldCacheUpdateParameters UpdateParameters;
		UpdateParameters.RWLumenWorldCacheHashTable = GraphBuilder.CreateUAV(ViewContext.HashTable);
		UpdateParameters.RWLumenWorldCacheEntryInfo = GraphBuilder.CreateUAV(ViewContext.EntryInfo);
		UpdateParameters.RWLumenWorldCacheFreeList = GraphBuilder.CreateUAV(ViewContext.FreeList);
		UpdateParameters.RWLumenWorldCacheAllocator = GraphBuilder.CreateUAV(ViewContext.Allocator);
		UpdateParameters.RWLumenWorldCacheEntryState = GraphBuilder.CreateUAV(ViewContext.EntryState, LumenWorldCache::GetEntryStateFormat());
		UpdateParameters.RWLumenWorldCacheLighting = GraphBuilder.CreateUAV(ViewContext.Lighting, Lumen::GetLightingDataFormat());
		UpdateParameters.RWLumenWorldCacheAccumulation = GraphBuilder.CreateUAV(ViewContext.Accumulation);
		UpdateParameters.RWLumenWorldCacheIndirectLighting = bStoreIndirectLighting ? GraphBuilder.CreateUAV(ViewContext.IndirectLighting, Lumen::GetLightingDataFormat()) : nullptr;
		UpdateParameters.RWLumenWorldCacheIndirectAccumulation = bStoreIndirectLighting ? GraphBuilder.CreateUAV(ViewContext.IndirectAccumulation) : nullptr;
		UpdateParameters.LumenWorldCacheFrameIndex = StochasticLighting::GetStateFrameIndex(View.ViewState);
		UpdateParameters.LumenWorldCacheMaxRayIntensity = FMath::Max(CVarLumenWorldCacheMaxRayIntensity.GetValueOnRenderThread(), 0.0f);
		UpdateParameters.PathDownsampleFactor = PathDownsampleFactor;
		UpdateParameters.NumPaths2D = NumPaths2D;
		UpdateParameters.MaxTraceDistance = Lumen::GetMaxTraceDistance(View);
		UpdateParameters.RayHitRayBias.X = FMath::Max(CVarLumenWorldCacheRayHitRayBias.GetValueOnRenderThread(), 0.0f);
		UpdateParameters.RayHitRayBias.Y = FMath::Max(CVarLumenWorldCacheRayHitRayNormalBias.GetValueOnRenderThread(), 0.0f);

		if (bDebug)
		{
			ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, UpdateParameters.ShaderPrintUniformBuffer);
		}

		// Trace path in order to update cache
		const EReflectionsMethod ReflectionsMethod = ViewMethods.ReflectionsMethod;
		LumenReflections::FCompositeParameters ReflectionsCompositeParameters;
		LumenReflections::SetupCompositeParameters(View, ReflectionsMethod, ReflectionsCompositeParameters);

		TUniformBufferRef<FBlueNoise> BlueNoiseUniformBuffer = CreateUniformBufferImmediate(GetBlueNoiseGlobalParameters(), EUniformBufferUsage::UniformBuffer_SingleFrame);

		FRDGBufferRef MaterialSortStats = nullptr;

		if (bDebug)
		{
			MaterialSortStats = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 64), TEXT("Lumen.WorldCache.MaterialSortStats"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(MaterialSortStats), 0, ComputePassFlags);
		}

		const FIntPoint PathVertexTextureSize(PathTextureSize.X, PathTextureSize.Y * MaxPathVertices);
		const FIntPoint NumPathVertices2D(NumPaths2D.X, NumPaths2D.Y * MaxPathVertices);
		const int32 NumPathVertices = NumPathVertices2D.X * NumPathVertices2D.Y;

		FRDGTextureRef PathVertexHitT = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_R32_FLOAT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexHitT"));
		FRDGTextureRef PathVertexSortKey = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_R16_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexSortKey"));
		FRDGTextureRef PathVertexHitRay = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_R32G32B32A32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexHitRay"));
		FRDGTextureRef PathVertexContinuationRadiance = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_FloatR11G11B10, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexContinuationRadiance"));
		FRDGTextureRef PathVertexEntry = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_R32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexEntry"));
		FRDGTextureRef PathVertexAlbedo = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_FloatR11G11B10, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexAlbedo"));
		FRDGTextureRef PathVertexShadingNormal = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_R32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexShadingNormal"));
		FRDGTextureRef PathVertexEmissive = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_FloatR11G11B10, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexEmissive"));
		FRDGTextureRef PathVertexDirectLighting = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_FloatR11G11B10, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexDirectLighting"));

		FRDGBufferRef SortedVertexListAllocator = nullptr;
		FRDGBufferRef SortedVertexList = nullptr;

		// First path ray from the GBuffer for every path
		{
			FLumenWorldCacheGeneratePathsCS::FParameters* GenerateParameters = GraphBuilder.AllocParameters<FLumenWorldCacheGeneratePathsCS::FParameters>();
			GenerateParameters->View = View.ViewUniformBuffer;
			GenerateParameters->SceneTexturesStruct = SceneTextures.UniformBuffer;
			GenerateParameters->Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
			GenerateParameters->ReflectionsCompositeParameters = ReflectionsCompositeParameters;
			GenerateParameters->BlueNoise = BlueNoiseUniformBuffer;
			GenerateParameters->LumenWorldCacheFrameIndex = UpdateParameters.LumenWorldCacheFrameIndex;
			GenerateParameters->MaxBounces = MaxBounces;
			GenerateParameters->MaxPathVertices = MaxPathVertices;
			GenerateParameters->PathDownsampleFactor = PathDownsampleFactor;
			GenerateParameters->NumPaths2D = NumPaths2D;
			GenerateParameters->TraceReflectionRays = ReflectionsMethod == EReflectionsMethod::Lumen ? 1 : 0;
			GenerateParameters->GBufferRayBias.X = FMath::Max(CVarLumenWorldCacheGBufferRayBias.GetValueOnRenderThread(), 0.0f);
			GenerateParameters->GBufferRayBias.Y = FMath::Max(CVarLumenWorldCacheGBufferRayNormalBias.GetValueOnRenderThread(), 0.0f);
			GenerateParameters->RWPathVertexHitRay = GraphBuilder.CreateUAV(PathVertexHitRay);
			GenerateParameters->RWPathVertexSortKey = GraphBuilder.CreateUAV(PathVertexSortKey);

			TShaderMapRef<FLumenWorldCacheGeneratePathsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("GeneratePaths %dx%d", NumPaths2D.X, NumPaths2D.Y),
				ComputePassFlags,
				ComputeShader,
				GenerateParameters,
				FComputeShaderUtils::GetGroupCount(NumPaths2D, FLumenWorldCacheGeneratePathsCS::ThreadGroupSize));
		}

		{
			FLumenWorldCacheDefragCS::FParameters* DefragParameters = GraphBuilder.AllocParameters<FLumenWorldCacheDefragCS::FParameters>();
			DefragParameters->NumDefragThreads = LumenWorldCache::GetNumDefragThreads();
			DefragParameters->View = View.ViewUniformBuffer;
			DefragParameters->UpdateParameters = UpdateParameters;
			LumenWorldCache::SetCommonParameters(&ViewContext, DefragParameters->CommonParameters);

			FLumenWorldCacheDefragCS::FPermutationDomain DefragPermutationVector;
			DefragPermutationVector.Set<FLumenWorldCacheDefragCS::FStoreIndirectLighting>(bStoreIndirectLighting);
			TShaderMapRef<FLumenWorldCacheDefragCS> ComputeShader(View.ShaderMap, DefragPermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("Defrag"),
				ComputePassFlags,
				ComputeShader,
				DefragParameters,
				FComputeShaderUtils::GetGroupCount(FMath::Max(DefragParameters->NumDefragThreads, 1u), FLumenWorldCacheDefragCS::ThreadGroupSize));
		}

		FLumenWorldCacheTracePaths::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTracePaths::FParameters>();
		SetLumenHardwareRayTracingSharedParameters(GraphBuilder, View, TracingParameters, &PassParameters->SharedParameters);
		PassParameters->UpdateParameters = UpdateParameters;
		PassParameters->MaxBounces = MaxBounces;
		PassParameters->MaxPathVertices = MaxPathVertices;

		PassParameters->ContinueProbability = FMath::Clamp(CVarLumenWorldCacheContinueProbability.GetValueOnRenderThread(), 0.0f, 1.0f);

		FLumenWorldCacheTracePaths::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenWorldCacheTracePaths::FDebugMode>(bDebug);

		FRDGBufferUAVRef HashTableSkipBarrierUAV = nullptr;

		if (bMaterialSort)
		{
			FRDGTextureRef PathVertexBookmark = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathVertexTextureSize, PF_R32G32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_UAV), TEXT("Lumen.WorldCache.PathVertexBookmark"));
			SortedVertexListAllocator = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("Lumen.WorldCache.SortedVertexListAllocator"));
			SortedVertexList = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), PathVertexTextureSize.X * PathVertexTextureSize.Y), TEXT("Lumen.WorldCache.SortedVertexList"));

			// Inline trace of all bounces into path vertices
			{
				FLumenWorldCacheTracePaths::FParameters* TraceParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTracePaths::FParameters>(PassParameters);
				TraceParameters->RWPathVertexBookmark = GraphBuilder.CreateUAV(PathVertexBookmark);
				TraceParameters->RWPathVertexHitT = GraphBuilder.CreateUAV(PathVertexHitT);
				TraceParameters->RWPathVertexSortKey = GraphBuilder.CreateUAV(PathVertexSortKey);
				TraceParameters->RWPathVertexHitRay = GraphBuilder.CreateUAV(PathVertexHitRay);
				TraceParameters->RWPathVertexContinuationRadiance = GraphBuilder.CreateUAV(PathVertexContinuationRadiance);

				FLumenWorldCacheTracePaths::FPermutationDomain TracePermutationVector = PermutationVector;
				TracePermutationVector.Set<FLumenWorldCacheTracePaths::FTracePathsPass>(LumenWorldCache::ETracePathsPass::BookmarkTrace);

				FLumenWorldCacheTracePathsCS::AddLumenRayTracingDispatch(
					GraphBuilder,
					RDG_EVENT_NAME("TracePaths BookmarkTrace %dx%d", NumPaths2D.X, NumPaths2D.Y),
					View,
					TracePermutationVector,
					TraceParameters,
					FComputeShaderUtils::GetGroupCount(NumPaths2D, FLumenWorldCacheTracePathsCS::GetThreadGroupSize(View.GetShaderPlatform(), TracePermutationVector)),
					ComputePassFlags);
			}

			// Sort the path vertices of all bounces by material
			{
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(SortedVertexListAllocator, PF_R32_UINT), 0, ComputePassFlags);

				FLumenWorldCacheSortVerticesCS::FParameters* SortParameters = GraphBuilder.AllocParameters<FLumenWorldCacheSortVerticesCS::FParameters>();
				SortParameters->NumPathVertices2D = NumPathVertices2D;
				SortParameters->PathVertexSortKey = PathVertexSortKey;
				SortParameters->RWVertexListAllocator = GraphBuilder.CreateUAV(SortedVertexListAllocator, PF_R32_UINT);
				SortParameters->RWVertexList = GraphBuilder.CreateUAV(SortedVertexList, PF_R32_UINT);

				TShaderMapRef<FLumenWorldCacheSortVerticesCS> ComputeShader(View.ShaderMap);

				FComputeShaderUtils::AddPass(
					GraphBuilder,
					RDG_EVENT_NAME("SortVertices"),
					ComputePassFlags,
					ComputeShader,
					SortParameters,
					FComputeShaderUtils::GetGroupCount(NumPathVertices2D, FLumenWorldCacheSortVerticesCS::TileSize));
			}

			// Debug sort stats
			if (bDebug)
			{
				FLumenWorldCacheMaterialSortStatsCS::FParameters* StatsParameters = GraphBuilder.AllocParameters<FLumenWorldCacheMaterialSortStatsCS::FParameters>();
				StatsParameters->NumPathVertices2D = NumPathVertices2D;
				StatsParameters->PathVertexSortKey = PathVertexSortKey;
				StatsParameters->VertexListAllocator = GraphBuilder.CreateSRV(SortedVertexListAllocator, PF_R32_UINT);
				StatsParameters->VertexList = GraphBuilder.CreateSRV(SortedVertexList, PF_R32_UINT);
				StatsParameters->RWMaterialSortStats = GraphBuilder.CreateUAV(MaterialSortStats);

				TShaderMapRef<FLumenWorldCacheMaterialSortStatsCS> ComputeShader(View.ShaderMap);

				FComputeShaderUtils::AddPass(
					GraphBuilder,
					RDG_EVENT_NAME("MaterialSortStats"),
					ComputePassFlags,
					ComputeShader,
					StatsParameters,
					FLumenWorldCacheMaterialSortStatsCS::GetGroupCount(NumPathVertices2D));
			}

			// Retrace bookmarks of all path vertices in order to evaluate materials
			{
				FLumenWorldCacheTracePaths::FParameters* BookmarkResolveParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTracePaths::FParameters>(PassParameters);
				BookmarkResolveParameters->PathVertexBookmark = PathVertexBookmark;
				BookmarkResolveParameters->PathVertexHitT = PathVertexHitT;
				BookmarkResolveParameters->PathVertexHitRay = PathVertexHitRay;
				BookmarkResolveParameters->VertexListAllocator = GraphBuilder.CreateSRV(SortedVertexListAllocator, PF_R32_UINT);
				BookmarkResolveParameters->VertexList = GraphBuilder.CreateSRV(SortedVertexList, PF_R32_UINT);
				BookmarkResolveParameters->RWPathVertexEntry = GraphBuilder.CreateUAV(PathVertexEntry);
				BookmarkResolveParameters->RWPathVertexAlbedo = GraphBuilder.CreateUAV(PathVertexAlbedo);
				BookmarkResolveParameters->RWPathVertexShadingNormal = GraphBuilder.CreateUAV(PathVertexShadingNormal);
				BookmarkResolveParameters->RWPathVertexEmissive = GraphBuilder.CreateUAV(PathVertexEmissive);

				FLumenWorldCacheTracePaths::FPermutationDomain BookmarkResolvePermutationVector = PermutationVector;
				BookmarkResolvePermutationVector.Set<FLumenWorldCacheTracePaths::FTracePathsPass>(LumenWorldCache::ETracePathsPass::BookmarkResolve);

				FLumenWorldCacheTracePathsRGS::AddLumenRayTracingDispatch(
					GraphBuilder,
					RDG_EVENT_NAME("TracePaths BookmarkResolve %d", NumPathVertices),
					View,
					BookmarkResolvePermutationVector,
					BookmarkResolveParameters,
					FLumenWorldCacheTracePaths::GetBookmarkResolveDispatchResolution(NumPathVertices),
					ComputePassFlags);
			}
		}
		else
		{
			FRDGTextureRef LastBounceRay = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathTextureSize, PF_R32G32B32A32_UINT, FClearValueBinding::None, TexCreate_UAV), TEXT("Lumen.WorldCache.LastBounceRay"));
			FRDGTextureRef LastBounceVertex = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(PathTextureSize, PF_R32_UINT, FClearValueBinding::None, TexCreate_UAV), TEXT("Lumen.WorldCache.LastBounceVertex"));
			FRDGTextureUAVRef LastBounceRayUAV = GraphBuilder.CreateUAV(LastBounceRay);
			FRDGTextureUAVRef LastBounceVertexUAV = GraphBuilder.CreateUAV(LastBounceVertex);

			// RGS traces with material evaluation for all dispatches
			{
				FLumenWorldCacheTracePaths::FParameters* TraceParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTracePaths::FParameters>(PassParameters);
				TraceParameters->RWLastBounceRay = LastBounceRayUAV;
				TraceParameters->RWLastBounceVertex = LastBounceVertexUAV;
				TraceParameters->RWPathVertexHitT = GraphBuilder.CreateUAV(PathVertexHitT);
				TraceParameters->RWPathVertexSortKey = GraphBuilder.CreateUAV(PathVertexSortKey);
				TraceParameters->RWPathVertexHitRay = GraphBuilder.CreateUAV(PathVertexHitRay);
				TraceParameters->RWPathVertexContinuationRadiance = GraphBuilder.CreateUAV(PathVertexContinuationRadiance);
				TraceParameters->RWPathVertexEntry = GraphBuilder.CreateUAV(PathVertexEntry);
				TraceParameters->RWPathVertexAlbedo = GraphBuilder.CreateUAV(PathVertexAlbedo);
				TraceParameters->RWPathVertexShadingNormal = GraphBuilder.CreateUAV(PathVertexShadingNormal);
				TraceParameters->RWPathVertexEmissive = GraphBuilder.CreateUAV(PathVertexEmissive);

				FLumenWorldCacheTracePaths::FPermutationDomain TracePermutationVector = PermutationVector;
				TracePermutationVector.Set<FLumenWorldCacheTracePaths::FTracePathsPass>(LumenWorldCache::ETracePathsPass::MaterialTrace);

				FLumenWorldCacheTracePathsRGS::AddLumenRayTracingDispatch(
					GraphBuilder,
					RDG_EVENT_NAME("TracePaths MaterialTrace %dx%d", NumPaths2D.X, NumPaths2D.Y),
					View,
					TracePermutationVector,
					TraceParameters,
					NumPaths2D,
					ComputePassFlags);
			}

			// Last bounce rays left in the path state
			if (bTraceLastBounceRay)
			{
				HashTableSkipBarrierUAV = GraphBuilder.CreateUAV(ViewContext.HashTable, ERDGUnorderedAccessViewFlags::SkipBarrier);

				FLumenWorldCacheTracePaths::FParameters* LastBounceParameters = GraphBuilder.AllocParameters<FLumenWorldCacheTracePaths::FParameters>(PassParameters);
				LastBounceParameters->UpdateParameters.RWLumenWorldCacheHashTable = HashTableSkipBarrierUAV;
				LastBounceParameters->RWPathVertexContinuationRadiance = GraphBuilder.CreateUAV(PathVertexContinuationRadiance);
				LastBounceParameters->RWLastBounceRay = LastBounceRayUAV;
				LastBounceParameters->RWLastBounceVertex = LastBounceVertexUAV;

				FLumenWorldCacheTracePaths::FPermutationDomain LastBouncePermutationVector = PermutationVector;
				LastBouncePermutationVector.Set<FLumenWorldCacheTracePaths::FTracePathsPass>(LumenWorldCache::ETracePathsPass::LastBounce);

				FLumenWorldCacheTracePathsCS::AddLumenRayTracingDispatch(
					GraphBuilder,
					RDG_EVENT_NAME("TracePaths LastBounce %dx%d", NumPaths2D.X, NumPaths2D.Y),
					View,
					LastBouncePermutationVector,
					LastBounceParameters,
					FComputeShaderUtils::GetGroupCount(NumPaths2D, FLumenWorldCacheTracePathsCS::GetThreadGroupSize(View.GetShaderPlatform(), LastBouncePermutationVector)),
					ComputePassFlags);
			}
		}

		// Sample direct lighting at shaded path vertices with inline shadow rays, over the material sorted list with material sort, otherwise over 2d tiles of all path vertices
		{
			const bool bSortedVertexList = SortedVertexList != nullptr;

			FLumenWorldCacheDirectLighting::FParameters* DirectLightingParameters = GraphBuilder.AllocParameters<FLumenWorldCacheDirectLighting::FParameters>();
			DirectLightingParameters->SharedParameters = PassParameters->SharedParameters;
			DirectLightingParameters->UpdateParameters = UpdateParameters;
			DirectLightingParameters->MaxBounces = MaxBounces;
			DirectLightingParameters->MaxLocalLightCandidateSamples = FMath::Max(CVarLumenWorldCacheMaxLocalLightCandidateSamples.GetValueOnRenderThread(), 0);
			DirectLightingParameters->MaxPathVertices = MaxPathVertices;
			DirectLightingParameters->PathVertexSortKey = PathVertexSortKey;
			DirectLightingParameters->PathVertexHitT = PathVertexHitT;
			DirectLightingParameters->PathVertexHitRay = PathVertexHitRay;
			DirectLightingParameters->RWPathVertexEntry = GraphBuilder.CreateUAV(PathVertexEntry);
			DirectLightingParameters->PathVertexAlbedo = PathVertexAlbedo;
			DirectLightingParameters->PathVertexShadingNormal = PathVertexShadingNormal;
			DirectLightingParameters->PathVertexEmissive = PathVertexEmissive;
			DirectLightingParameters->VertexListAllocator = bSortedVertexList ? GraphBuilder.CreateSRV(SortedVertexListAllocator, PF_R32_UINT) : nullptr;
			DirectLightingParameters->VertexList = bSortedVertexList ? GraphBuilder.CreateSRV(SortedVertexList, PF_R32_UINT) : nullptr;
			DirectLightingParameters->RWPathVertexDirectLighting = GraphBuilder.CreateUAV(PathVertexDirectLighting);

			if (HashTableSkipBarrierUAV)
			{
				DirectLightingParameters->UpdateParameters.RWLumenWorldCacheHashTable = HashTableSkipBarrierUAV;
			}

			FLumenWorldCacheDirectLighting::FPermutationDomain DirectLightingPermutationVector;
			DirectLightingPermutationVector.Set<FLumenWorldCacheDirectLighting::FDebugMode>(bDebug);
			DirectLightingPermutationVector.Set<FLumenWorldCacheDirectLighting::FSortedVertexList>(bSortedVertexList);

			const FIntPoint DirectLightingThreadGroupSize = FLumenWorldCacheDirectLightingCS::GetThreadGroupSize(View.GetShaderPlatform(), DirectLightingPermutationVector);
			const int32 DirectLightingGroupSize = DirectLightingThreadGroupSize.X * DirectLightingThreadGroupSize.Y;

			FLumenWorldCacheDirectLightingCS::AddLumenRayTracingDispatch(
				GraphBuilder,
				RDG_EVENT_NAME("DirectLighting %d", NumPathVertices),
				View,
				DirectLightingPermutationVector,
				DirectLightingParameters,
				bSortedVertexList
					? FComputeShaderUtils::GetGroupCountWrapped(NumPathVertices, DirectLightingGroupSize)
					: FComputeShaderUtils::GetGroupCount(NumPathVertices2D, DirectLightingThreadGroupSize),
				ComputePassFlags);
		}

		// Accumulates every shaded path vertex into its entry as one sample, its lighting plus the radiance arriving along its continuation ray
		{
			FLumenWorldCacheBackpropCS::FParameters* BackpropParameters = GraphBuilder.AllocParameters<FLumenWorldCacheBackpropCS::FParameters>();
			BackpropParameters->View = View.ViewUniformBuffer;
			BackpropParameters->UpdateParameters = UpdateParameters;
			LumenWorldCache::SetCommonParameters(&ViewContext, BackpropParameters->CommonParameters);
			BackpropParameters->MaxPathVertices = MaxPathVertices;
			BackpropParameters->PathVertexSortKey = PathVertexSortKey;
			BackpropParameters->PathVertexContinuationRadiance = PathVertexContinuationRadiance;
			BackpropParameters->PathVertexEntry = PathVertexEntry;
			BackpropParameters->PathVertexAlbedo = PathVertexAlbedo;
			BackpropParameters->PathVertexDirectLighting = PathVertexDirectLighting;

			FLumenWorldCacheBackpropCS::FPermutationDomain BackpropPermutationVector;
			BackpropPermutationVector.Set<FLumenWorldCacheBackpropCS::FStoreIndirectLighting>(bStoreIndirectLighting);
			TShaderMapRef<FLumenWorldCacheBackpropCS> ComputeShader(View.ShaderMap, BackpropPermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("Backprop %dx%d", NumPaths2D.X, NumPaths2D.Y),
				ComputePassFlags,
				ComputeShader,
				BackpropParameters,
				FComputeShaderUtils::GetGroupCount(NumPaths2D, FLumenWorldCacheBackpropCS::ThreadGroupSize));
		}

		FRDGBufferRef UpdateIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(1), TEXT("Lumen.WorldCache.UpdateIndirectArgs"));
		FRDGBufferRef NewAllocator = CreateLumenWorldCacheAllocator(GraphBuilder);
		{
			FLumenWorldCacheUpdateIndirectArgsCS::FParameters* ArgsParameters = GraphBuilder.AllocParameters< FLumenWorldCacheUpdateIndirectArgsCS::FParameters>();
			ArgsParameters->LumenWorldCacheMaxDataEntries = ViewContext.MaxDataEntries;
			ArgsParameters->UpdateThreadGroupSize = FLumenWorldCacheUpdateCS::ThreadGroupSize;
			ArgsParameters->RWLumenWorldCacheAllocator = UpdateParameters.RWLumenWorldCacheAllocator;
			ArgsParameters->RWNextLumenWorldCacheAllocator = GraphBuilder.CreateUAV(NewAllocator);
			ArgsParameters->RWUpdateIndirectArgs = GraphBuilder.CreateUAV(UpdateIndirectArgs, PF_R32_UINT);

			FLumenWorldCacheUpdateIndirectArgsCS::FPermutationDomain ArgsPermutationVector;
			TShaderMapRef<FLumenWorldCacheUpdateIndirectArgsCS> ComputeShader(View.ShaderMap, ArgsPermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("UpdateIndirectArgs"),
				ComputePassFlags,
				ComputeShader,
				ArgsParameters,
				FIntVector(1, 1, 1));

			UpdateParameters.RWLumenWorldCacheAllocator = ArgsParameters->RWNextLumenWorldCacheAllocator;
		}

		FRDGBufferRef DebugStats = nullptr;

		if (bDebug)
		{
			DebugStats = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 64), TEXT("Lumen.WorldCache.DebugStats"));
			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(DebugStats), 0, ComputePassFlags);
		}

		// Evicts old entries and updates new lighting based on the accumulated data
		{
			FLumenWorldCacheUpdateCS::FParameters* UpdatePassParameters = GraphBuilder.AllocParameters<FLumenWorldCacheUpdateCS::FParameters>();
			UpdatePassParameters->View = View.ViewUniformBuffer;
			UpdatePassParameters->UpdateParameters = UpdateParameters;
			LumenWorldCache::SetCommonParameters(&ViewContext, UpdatePassParameters->CommonParameters);
			UpdatePassParameters->NumFramesToKeepUnusedEntries = FMath::Clamp(CVarLumenWorldCacheNumFramesToKeepUnusedEntries.GetValueOnRenderThread(), 1, 255);
			UpdatePassParameters->MaxFramesAccumulated = FMath::Clamp(CVarLumenWorldCacheMaxFramesAccumulated.GetValueOnRenderThread(), 1.0f, 255.0f);
			UpdatePassParameters->MaxEntryCellOffset = LumenWorldCache::GetMaxEntryCellOffset(ViewContext.ClipmapResolution);
			UpdatePassParameters->RWDebugStats = DebugStats ? GraphBuilder.CreateUAV(DebugStats) : nullptr;
			UpdatePassParameters->LumenWorldCacheAllocator = GraphBuilder.CreateSRV(ViewContext.Allocator);
			UpdatePassParameters->UpdateIndirectArgs = UpdateIndirectArgs;

			FLumenWorldCacheUpdateCS::FPermutationDomain UpdatePermutationVector;
			UpdatePermutationVector.Set<FLumenWorldCacheUpdateCS::FDebugMode>(bDebug);
			UpdatePermutationVector.Set<FLumenWorldCacheUpdateCS::FStoreIndirectLighting>(bStoreIndirectLighting);
			TShaderMapRef<FLumenWorldCacheUpdateCS> ComputeShader(View.ShaderMap, UpdatePermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("Update"),
				ComputePassFlags,
				ComputeShader,
				UpdatePassParameters,
				UpdateIndirectArgs,
				0 /*IndirectArgsOffset*/);

			ViewContext.Allocator = NewAllocator;
		}

		if (bDebug)
		{
			FLumenWorldCacheFragmentationStatsCS::FParameters* StatsParameters = GraphBuilder.AllocParameters<FLumenWorldCacheFragmentationStatsCS::FParameters>();
			StatsParameters->LumenWorldCacheAllocator = GraphBuilder.CreateSRV(ViewContext.Allocator);
			StatsParameters->LumenWorldCacheEntryInfo = GraphBuilder.CreateSRV(ViewContext.EntryInfo);
			StatsParameters->RWDebugStats = GraphBuilder.CreateUAV(DebugStats);

			TShaderMapRef<FLumenWorldCacheFragmentationStatsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("FragmentationStats"),
				ComputePassFlags,
				ComputeShader,
				StatsParameters,
				FComputeShaderUtils::GetGroupCountWrapped(ViewContext.MaxDataEntries, FLumenWorldCacheFragmentationStatsCS::ThreadGroupSize));
		}

		if (bDebug)
		{
			FLumenWorldCacheDebugStatsCS::FParameters* DebugStatsParameters = GraphBuilder.AllocParameters<FLumenWorldCacheDebugStatsCS::FParameters>();
			ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, DebugStatsParameters->ShaderPrintUniformBuffer);
			LumenWorldCache::SetCommonParameters(&ViewContext, DebugStatsParameters->CommonParameters);
			DebugStatsParameters->DebugStats = GraphBuilder.CreateSRV(DebugStats);
			DebugStatsParameters->MaterialSortStats = GraphBuilder.CreateSRV(MaterialSortStats);
			DebugStatsParameters->LumenWorldCacheAllocator = GraphBuilder.CreateSRV(ViewContext.Allocator);
			DebugStatsParameters->NumPaths = NumPaths2D.X * NumPaths2D.Y;
			DebugStatsParameters->MaxBounces = MaxBounces;
			DebugStatsParameters->MaterialSort = bMaterialSort ? 1 : 0;

			TShaderMapRef<FLumenWorldCacheDebugStatsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("DebugStats"),
				ComputePassFlags,
				ComputeShader,
				DebugStatsParameters,
				FIntVector(1, 1, 1));
		}

		UpdateLumenWorldCacheViewState(GraphBuilder, View, ViewContext);
	}
#endif // RHI_RAYTRACING
}
