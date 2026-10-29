// Copyright Epic Games, Inc. All Rights Reserved.

#include "LumenRefWorldCache.h"
#include "LumenRef.h"
#include "LumenRefInternal.h"
#include "Lumen/Lumen.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"
#include "SceneViewState.h"
#include "RenderGraphUtils.h"
#include "SystemTextures.h"
#include "Nanite/NaniteRayTracing.h"

static TAutoConsoleVariable<bool> CVarLumenRefWorldCache(
	TEXT("r.LumenRef.WorldCache"),
	true,
	TEXT("Whether to use LumenRef world-space cache."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefWorldCacheMark(
	TEXT("r.LumenRef.WorldCache.Mark"),
	true,
	TEXT("Whether to mark world cache cells. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefWorldCacheFreeze(
	TEXT("r.LumenRef.WorldCache.Freeze"),
	false,
	TEXT("Whether to freeze world cache update. Useful for debugging."),
	ECVF_RenderThreadSafe
);

int32 GLumenRefWorldCacheReset = 0;
static FAutoConsoleVariableRef  CVarLumenRefWorldCacheReset(
	TEXT("r.LumenRef.WorldCache.Reset"),
	GLumenRefWorldCacheReset,
	TEXT("Whether to reset world cache. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefWorldCacheCellSizeScale(
	TEXT("r.LumenRef.WorldCache.CellSizeScale"),
	20.0f,
	TEXT("Scale of the cell size in world space. Higher values reduce world cache artifacts but require more memory and make it slower to update."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefWorldCacheDirectLighting(
	TEXT("r.LumenRef.WorldCache.DirectLighting"),
	true,
	TEXT("Whether to compute direct lighting for world cache entries. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefWorldCacheIndirectLighting(
	TEXT("r.LumenRef.WorldCache.IndirectLighting"),
	true,
	TEXT("Whether to compute indirect lighting for world cache entries. Useful for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefWorldCacheDebugMode(
	TEXT("r.LumenRef.WorldCache.DebugMode"),
	0,
	TEXT("Which rays to visualize for the selected world cache entry.\n")
	TEXT("0 - Visualize ray which spawned the selected cell\n")
	TEXT("1 - Visualize direct lighting rays\n")
	TEXT("2 - Visualize indirect lighting rays"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefWorldCacheMaxFramesAccumulated(
	TEXT("r.LumenRef.WorldCache.MaxFramesAccumulated"),
	12.0f,
	TEXT("Max history length when accumulating frames. Lower values have less ghosting and temporal lag, but more exhibit more noise."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefWorldCacheMaxEntries(
	TEXT("r.LumenRef.WorldCache.MaxEntries"),
	1024,
	TEXT("Max number of entries multiplied by 1024."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

namespace LumenRefWorldCache
{
	bool IsEnabled(const FSceneViewFamily& ViewFamily)
	{
		return LumenRef::IsEnabledForIndirectLighting(ViewFamily) && CVarLumenRefWorldCache.GetValueOnRenderThread();
	}

	bool IsFrozen()
	{
		return CVarLumenRefWorldCacheFreeze.GetValueOnRenderThread();
	}
}

class FLumenRefWorldCacheUpdateCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenRefWorldCacheUpdateCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenRefWorldCacheUpdateCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenRefWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWWorldCacheCompactedEntryList)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWWorldCacheCompactedEntryCount)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 ThreadGroupSize = 64;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenRef::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenRefWorldCacheUpdateCS, "/Engine/Private/LumenRef/LumenRefWorldCacheUpdate.usf", "LumenRefWorldCacheUpdateCS", SF_Compute);

class FLumenRefWorldCacheInitIndirectArgsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenRefWorldCacheInitIndirectArgsCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenRefWorldCacheInitIndirectArgsCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheCompactedEntryCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWWorldCacheCompactedEntryIndirectArgs)
		SHADER_PARAMETER(uint32, OutputThreadGroupSize)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenRef::ShouldCompileShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenRefWorldCacheInitIndirectArgsCS, "/Engine/Private/LumenRef/LumenRefWorldCacheUpdate.usf", "LumenRefWorldCacheInitIndirectArgsCS", SF_Compute);

#if RHI_RAYTRACING

class FLumenRefWorldCacheLighting : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenRefWorldCacheLighting)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefRayTracingParameters, RayTracingParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenRefWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LumenRefWorldCacheData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenRefWorldCacheMaterial)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float3>, RWLumenRefWorldCacheLighting)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheCompactedEntryList)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheCompactedEntryCount)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheSelectedEntry)
		SHADER_PARAMETER(float, MaxFramesAccumulated)
		SHADER_PARAMETER(uint32, bWorldCacheDirectLighting)
		SHADER_PARAMETER(uint32, bWorldCacheIndirectLighting)
		SHADER_PARAMETER(uint32, WorldCacheDebugMode)
		RDG_BUFFER_ACCESS(HardwareRayTracingIndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain, FDebugMode>;

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (RemapPermutation(PermutationVector) != PermutationVector)
		{
			return false;
		}

		return LumenRef::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType);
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
		LumenRef::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::LumenMinimal;
	}
};

IMPLEMENT_LUMEN_REF_RAYGEN_RAYTRACING_SHADER(FLumenRefWorldCacheLighting)

IMPLEMENT_GLOBAL_SHADER(FLumenRefWorldCacheLightingRGS, "/Engine/Private/LumenRef/LumenRefWorldCacheLighting.usf", "LumenRefWorldCacheLightingRGS", SF_RayGen);

class FLumenRefWorldCacheSampleMaterial : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenRefWorldCacheSampleMaterial)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefRayTracingParameters, RayTracingParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenRefWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LumenRefWorldCacheData)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, RWLumenRefWorldCacheMaterial)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, LumenRefWorldCacheLighting)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheCompactedEntryList)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheCompactedEntryCount)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheSelectedEntry)
		RDG_BUFFER_ACCESS(HardwareRayTracingIndirectArgs, ERHIAccess::IndirectArgs)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain, FDebugMode>;

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		FPermutationDomain PermutationVector(Parameters.PermutationId);

		if (RemapPermutation(PermutationVector) != PermutationVector)
		{
			return false;
		}

		return LumenRef::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType);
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
		LumenRef::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::RayTracingMaterial;
	}
};

IMPLEMENT_LUMEN_REF_RAYGEN_RAYTRACING_SHADER(FLumenRefWorldCacheSampleMaterial)

IMPLEMENT_GLOBAL_SHADER(FLumenRefWorldCacheSampleMaterialRGS, "/Engine/Private/LumenRef/LumenRefWorldCacheSampleMaterial.usf", "LumenRefWorldCacheSampleMaterialRGS", SF_RayGen);

class FLumenRefWorldCacheVisualize : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenRefWorldCacheVisualize)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefRayTracingParameters, RayTracingParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LumenRefWorldCacheData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenRefWorldCacheMaterial)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, LumenRefWorldCacheLighting)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LumenRefWorldCacheDebugData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WorldCacheCompactedEntryCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWWorldCacheSelectedEntry)
		SHADER_PARAMETER(uint32, WorldCacheDebugMode)
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<FLumenHardwareRayTracingShaderBase::FBasePermutationDomain>;

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType)
	{
		return LumenRef::ShouldCompileShaders(Parameters.Platform)
			&& FLumenHardwareRayTracingShaderBase::ShouldCompilePermutation(Parameters, ShaderDispatchType);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, Lumen::ERayTracingShaderDispatchType ShaderDispatchType, FShaderCompilerEnvironment& OutEnvironment)
	{
		FLumenHardwareRayTracingShaderBase::ModifyCompilationEnvironment(Parameters, ShaderDispatchType, Lumen::ESurfaceCacheSampling::AlwaysResidentPagesWithoutFeedback, OutEnvironment);
		LumenRef::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);

		// Enable ShaderPrint for debug drawing
		OutEnvironment.SetDefine(TEXT("DEBUG_MODE"), 1);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::LumenMinimal;
	}
};

IMPLEMENT_LUMEN_REF_RAYGEN_RAYTRACING_SHADER(FLumenRefWorldCacheVisualize)

IMPLEMENT_GLOBAL_SHADER(FLumenRefWorldCacheVisualizeRGS, "/Engine/Private/LumenRef/LumenRefWorldCacheVisualize.usf", "LumenRefWorldCacheVisualizeRGS", SF_RayGen);

void LumenRefWorldCache::PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenRefWorldCache::IsEnabled(*View.Family))
	{
		FLumenRefWorldCacheSampleMaterialRGS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenRefWorldCacheSampleMaterialRGS::FDebugMode>(LumenRef::IsDebugEnabled());
		PermutationVector = FLumenRefWorldCacheSampleMaterialRGS::MakePermutationVector(PermutationVector, View);
		PermutationVector = FLumenRefWorldCacheSampleMaterialRGS::RemapPermutation(PermutationVector);

		TShaderRef<FLumenRefWorldCacheSampleMaterialRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenRefWorldCacheSampleMaterialRGS>(PermutationVector);
		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

void LumenRefWorldCache::PrepareHardwareRayTracingLumenMaterial(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenRefWorldCache::IsEnabled(*View.Family))
	{
		{
			FLumenRefWorldCacheLightingRGS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenRefWorldCacheLightingRGS::FDebugMode>(LumenRef::IsDebugEnabled());
			PermutationVector = FLumenRefWorldCacheLightingRGS::MakePermutationVector(PermutationVector, View);
			PermutationVector = FLumenRefWorldCacheLightingRGS::RemapPermutation(PermutationVector);

			TShaderRef<FLumenRefWorldCacheLightingRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenRefWorldCacheLightingRGS>(PermutationVector);
			OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
		}

		if (LumenRef::IsDebugEnabled())
		{
			FLumenRefWorldCacheVisualizeRGS::FPermutationDomain PermutationVector;
			PermutationVector = FLumenRefWorldCacheVisualizeRGS::MakePermutationVector(PermutationVector, View);
			PermutationVector = FLumenRefWorldCacheVisualizeRGS::RemapPermutation(PermutationVector);

			TShaderRef<FLumenRefWorldCacheVisualizeRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenRefWorldCacheVisualizeRGS>(PermutationVector);
			OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
		}
	}
}

#endif // RHI_RAYTRACING

void LumenRefWorldCache::InitFrameTemporaries(
	FRDGBuilder& GraphBuilder,
	FViewInfo& View,
	FLumenRefViewContext& ViewContext,
	ERDGPassFlags ComputePassFlags)
{
	uint32 MaxCacheEntries = 0;
	uint32 MaxCacheDebugEntries = 0;
	const EPixelFormat LightingDataFormat = LumenRef::GetLightingDataFormat();
	FVector3d UpdateOrigin = View.ViewMatrices.GetViewOrigin();

	FRDGBufferRef WorldCacheHashTable = nullptr;
	FRDGBufferRef WorldCacheHeader = nullptr;
	FRDGBufferRef WorldCacheData = nullptr;
	FRDGBufferRef WorldCacheMaterial = nullptr;
	FRDGBufferRef WorldCacheLighting = nullptr;
	FRDGBufferRef WorldCacheDebugData = nullptr;

	if (LumenRefWorldCache::IsEnabled(*View.Family))
	{
		MaxCacheEntries = FMath::Clamp(CVarLumenRefWorldCacheMaxEntries.GetValueOnRenderThread(), 1, 256 * 1024) * 1024;

		if (LumenRef::IsDebugEnabled())
		{
			MaxCacheDebugEntries = MaxCacheEntries;
		}

		if (View.ViewState
			&& !View.bCameraCut
			&& !View.bPrevTransformsReset)
		{
			const FLumenRefWorldCacheState& WorldCacheViewState = View.ViewState->LumenRef.WorldCache;

			if (WorldCacheViewState.MaxCacheEntries == MaxCacheEntries
				&& WorldCacheViewState.CacheLightingFormat == LightingDataFormat
				&& WorldCacheViewState.CacheHashTable
				&& WorldCacheViewState.CacheHeader
				&& WorldCacheViewState.CacheData
				&& WorldCacheViewState.CacheMaterial
				&& WorldCacheViewState.CacheLighting)
			{
				WorldCacheHashTable = GraphBuilder.RegisterExternalBuffer(WorldCacheViewState.CacheHashTable);
				WorldCacheHeader = GraphBuilder.RegisterExternalBuffer(WorldCacheViewState.CacheHeader);
				WorldCacheData = GraphBuilder.RegisterExternalBuffer(WorldCacheViewState.CacheData);
				WorldCacheMaterial = GraphBuilder.RegisterExternalBuffer(WorldCacheViewState.CacheMaterial);
				WorldCacheLighting = GraphBuilder.RegisterExternalBuffer(WorldCacheViewState.CacheLighting);

				if (WorldCacheViewState.CacheDebugData)
				{
					WorldCacheDebugData = GraphBuilder.RegisterExternalBuffer(WorldCacheViewState.CacheDebugData);
				}
			}

			if (LumenRefWorldCache::IsFrozen())
			{
				UpdateOrigin = WorldCacheViewState.UpdateOrigin;
			}
		}
	}

	bool bClearHashTable = false;

	// #LUMEN_REF_TODO: make it work with multiple views. Now only first view will get a reset
	if (GLumenRefWorldCacheReset != 0)
	{
		bClearHashTable = true;
		GLumenRefWorldCacheReset = 0;
	}

	if (!WorldCacheHashTable)
	{
		const uint32 NumCacheEntriesToAlloc = FMath::Max(MaxCacheEntries, 1u);

		WorldCacheHashTable = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumCacheEntriesToAlloc), TEXT("LumenRef.WorldCacheHashTable"));
		WorldCacheHeader = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumCacheEntriesToAlloc), TEXT("LumenRef.WorldCacheHeader"));
		WorldCacheData = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector4), NumCacheEntriesToAlloc), TEXT("LumenRef.WorldCacheData"));
		WorldCacheMaterial = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), NumCacheEntriesToAlloc), TEXT("LumenRef.WorldCacheMaterial"));
		WorldCacheLighting = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(GPixelFormats[LightingDataFormat].BlockBytes, NumCacheEntriesToAlloc), TEXT("LumenRef.WorldCacheLighting"));
		bClearHashTable = true;
	}

	if (bClearHashTable)
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheHashTable), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheHeader), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheData), 0, ComputePassFlags);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheMaterial), 0, ComputePassFlags);
		AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheLighting, LightingDataFormat), 0.0f, ComputePassFlags);
	}

	bool bClearDebugData = false;

	if (!WorldCacheDebugData)
	{
		const uint32 NumCacheEntriesToAlloc = FMath::Max(MaxCacheDebugEntries, 1u);

		WorldCacheDebugData = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector4), NumCacheEntriesToAlloc), TEXT("LumenRef.WorldCacheDebugData"));
		bClearDebugData = true;
	}

	if (bClearDebugData || bClearHashTable)
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheDebugData), 0, ComputePassFlags);
	}

	FLumenRefWorldCacheParameters& WorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;
	{
		const float WorldCacheCellSizeScale = FMath::Clamp(CVarLumenRefWorldCacheCellSizeScale.GetValueOnRenderThread(), 1.0f, 1024.0f);

		WorldCacheParameters.WorldCacheMaxEntries = MaxCacheEntries;
		WorldCacheParameters.WorldCacheDebugMaxEntries = MaxCacheDebugEntries;
		WorldCacheParameters.WorldCacheDebugOriginOffset = LumenRefWorldCache::IsFrozen() ? FVector3f(View.ViewMatrices.GetViewOrigin() - UpdateOrigin) : FVector3f(0.0f, 0.0f, 0.0f);
		WorldCacheParameters.OneOverWorldCacheCellSizeScale = 1.0f / WorldCacheCellSizeScale;
		WorldCacheParameters.bLumenRefWorldCacheMark = !LumenRefWorldCache::IsFrozen() && CVarLumenRefWorldCacheMark.GetValueOnRenderThread() ? 1 : 0;
	}

	ViewContext.WorldCacheHashTable = WorldCacheHashTable;
	ViewContext.WorldCacheHeader = WorldCacheHeader;
	ViewContext.WorldCacheData = WorldCacheData;
	ViewContext.WorldCacheMaterial = WorldCacheMaterial;
	ViewContext.WorldCacheLighting = WorldCacheLighting;
	ViewContext.WorldCacheDebugData = WorldCacheDebugData;
	ViewContext.WorldCacheLightingFormat = LightingDataFormat;

	if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
	{
		FLumenRefWorldCacheState& WorldCacheViewState = View.ViewState->LumenRef.WorldCache;

		if (MaxCacheEntries > 0 && WorldCacheHashTable)
		{
			GraphBuilder.QueueBufferExtraction(WorldCacheHashTable, &WorldCacheViewState.CacheHashTable);
			GraphBuilder.QueueBufferExtraction(WorldCacheHeader, &WorldCacheViewState.CacheHeader);
			GraphBuilder.QueueBufferExtraction(WorldCacheData, &WorldCacheViewState.CacheData);
			GraphBuilder.QueueBufferExtraction(WorldCacheMaterial, &WorldCacheViewState.CacheMaterial);
			GraphBuilder.QueueBufferExtraction(WorldCacheLighting, &WorldCacheViewState.CacheLighting);

			WorldCacheViewState.MaxCacheEntries = MaxCacheEntries;
			WorldCacheViewState.CacheLightingFormat = LightingDataFormat;
			WorldCacheViewState.UpdateOrigin = UpdateOrigin;
		}
		else
		{
			WorldCacheViewState.CacheHashTable = nullptr;
			WorldCacheViewState.CacheHeader = nullptr;
			WorldCacheViewState.CacheData = nullptr;
			WorldCacheViewState.CacheMaterial = nullptr;
			WorldCacheViewState.CacheLighting = nullptr;

			WorldCacheViewState.MaxCacheEntries = 0;
			WorldCacheViewState.UpdateOrigin = FVector3d(0.0, 0.0, 0.0);
		}

		if (MaxCacheDebugEntries > 0 && WorldCacheDebugData)
		{
			GraphBuilder.QueueBufferExtraction(WorldCacheDebugData, &WorldCacheViewState.CacheDebugData);
		}
		else
		{
			WorldCacheViewState.CacheDebugData = nullptr;
		}
	}
}

void LumenRefWorldCache::Update(
	FRDGBuilder& GraphBuilder,
	FViewInfo& View,
	FLumenRefViewContext& ViewContext,
	ERDGPassFlags ComputePassFlags)
{
	if (!LumenRefWorldCache::IsEnabled(*View.Family))
	{
		return;
	}


	RDG_EVENT_SCOPE(GraphBuilder, "WorldCache");

	// Compacted list of active hash table entries
	FRDGBufferRef WorldCacheCompactedEntryList = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), ViewContext.LumenRefWorldCacheParameters.WorldCacheMaxEntries), TEXT("LumenRef.WorldCacheCompactedEntryList"));
	FRDGBufferRef WorldCacheCompactedEntryCount = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("LumenRef.WorldCacheCompactedEntryCount"));
	FRDGBufferRef WorldCacheCompactedEntryIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc(4), TEXT("LumenRef.WorldCacheCompactedEntryIndirectArgs"));

	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheCompactedEntryCount), 0, ComputePassFlags);

	if (LumenRefWorldCache::IsFrozen())
	{
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheCompactedEntryList), 0, ComputePassFlags);
	}
	else
	{
		FLumenRefWorldCacheUpdateCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefWorldCacheUpdateCS::FParameters>();
		PassParameters->LumenRefParameters = ViewContext.LumenRefParameters;

		// World cache
		PassParameters->LumenRefWorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;
		PassParameters->RWLumenRefWorldCacheHashTable = GraphBuilder.CreateUAV(ViewContext.WorldCacheHashTable);
		PassParameters->RWLumenRefWorldCacheHeader = GraphBuilder.CreateUAV(ViewContext.WorldCacheHeader);

		PassParameters->RWWorldCacheCompactedEntryList = GraphBuilder.CreateUAV(WorldCacheCompactedEntryList);
		PassParameters->RWWorldCacheCompactedEntryCount = GraphBuilder.CreateUAV(WorldCacheCompactedEntryCount);

		TShaderMapRef<FLumenRefWorldCacheUpdateCS> ComputeShader(View.ShaderMap);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("WorldCacheUpdate"),
			ComputePassFlags,
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCountWrapped(ViewContext.LumenRefWorldCacheParameters.WorldCacheMaxEntries, FLumenRefWorldCacheUpdateCS::ThreadGroupSize));
	}

	{
		FLumenRefWorldCacheInitIndirectArgsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefWorldCacheInitIndirectArgsCS::FParameters>();
		PassParameters->WorldCacheCompactedEntryCount = GraphBuilder.CreateSRV(WorldCacheCompactedEntryCount);
		PassParameters->RWWorldCacheCompactedEntryIndirectArgs = GraphBuilder.CreateUAV(WorldCacheCompactedEntryIndirectArgs, PF_R32_UINT);
		PassParameters->OutputThreadGroupSize = 1;

		TShaderMapRef<FLumenRefWorldCacheInitIndirectArgsCS> ComputeShader(View.ShaderMap);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("WorldCacheInitIndirectArgs"),
			ComputePassFlags,
			ComputeShader,
			PassParameters,
			FIntVector(1, 1, 1));
	}

	FLumenRefRayTracingParameters RayTracingParameters;
	LumenRef::SetRayTracingParameters(GraphBuilder, View, RayTracingParameters);

	// Selected table entry for debugging
	FRDGBufferRef WorldCacheSelectedEntry = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 1), TEXT("LumenRef.WorldCacheSelectedEntry"));
	AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(WorldCacheSelectedEntry), 0xFFFFFFFFu);

	#if RHI_RAYTRACING
	if (LumenRef::IsDebugEnabled())
	{
		FLumenRefWorldCacheVisualize::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefWorldCacheVisualize::FParameters>();
		PassParameters->LumenRefParameters = ViewContext.LumenRefParameters;
		PassParameters->RayTracingParameters = RayTracingParameters;
		PassParameters->LumenWorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;

		PassParameters->LumenRefWorldCacheHashTable = GraphBuilder.CreateSRV(ViewContext.WorldCacheHashTable);
		PassParameters->LumenRefWorldCacheHeader = GraphBuilder.CreateSRV(ViewContext.WorldCacheHeader);
		PassParameters->LumenRefWorldCacheData = GraphBuilder.CreateSRV(ViewContext.WorldCacheData);
		PassParameters->LumenRefWorldCacheMaterial = GraphBuilder.CreateSRV(ViewContext.WorldCacheMaterial);
		PassParameters->LumenRefWorldCacheLighting = GraphBuilder.CreateSRV(ViewContext.WorldCacheLighting, ViewContext.WorldCacheLightingFormat);
		PassParameters->LumenRefWorldCacheDebugData = GraphBuilder.CreateSRV(ViewContext.WorldCacheDebugData);

		PassParameters->WorldCacheCompactedEntryCount = GraphBuilder.CreateSRV(WorldCacheCompactedEntryCount);
		PassParameters->RWWorldCacheSelectedEntry = GraphBuilder.CreateUAV(WorldCacheSelectedEntry);
		PassParameters->WorldCacheDebugMode = CVarLumenRefWorldCacheDebugMode.GetValueOnRenderThread();

		FLumenRefWorldCacheVisualize::FPermutationDomain PermutationVector;
		PermutationVector = FLumenRefWorldCacheVisualize::RemapPermutation(PermutationVector);

		// Visualize world cache cell under the mouse cursor
		FLumenRefWorldCacheVisualizeRGS::AddLumenRefRayTracingDispatch(
			GraphBuilder,
			RDG_EVENT_NAME("WorldCacheVisualize"),
			View,
			PermutationVector,
			PassParameters,
			FIntPoint(1, 1),
			/*bUseMinimalPayload*/ true,
			ERDGPassFlags::Compute);
	}
	#endif

	{
		// #LUMEN_REF_TODO: one indirect arg setup shader
		FRDGBufferRef WorldCacheSampleMaterialIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc(4), TEXT("LumenRef.WorldCacheSampleMaterialIndirectArgs"));

		{
			FLumenRefWorldCacheInitIndirectArgsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefWorldCacheInitIndirectArgsCS::FParameters>();
			PassParameters->WorldCacheCompactedEntryCount = GraphBuilder.CreateSRV(WorldCacheCompactedEntryCount);
			PassParameters->RWWorldCacheCompactedEntryIndirectArgs = GraphBuilder.CreateUAV(WorldCacheSampleMaterialIndirectArgs, PF_R32_UINT);
			PassParameters->OutputThreadGroupSize = 1;

			TShaderMapRef<FLumenRefWorldCacheInitIndirectArgsCS> ComputeShader(View.ShaderMap);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("WorldCacheSampleMaterialInitIndirectArgs"),
				ComputePassFlags,
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		#if RHI_RAYTRACING
		{
			FLumenRefWorldCacheSampleMaterial::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefWorldCacheSampleMaterial::FParameters>();
			PassParameters->LumenRefParameters = ViewContext.LumenRefParameters;
			PassParameters->RayTracingParameters = RayTracingParameters;

			// World cache
			PassParameters->LumenRefWorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;
			PassParameters->LumenRefWorldCacheHashTable = GraphBuilder.CreateSRV(ViewContext.WorldCacheHashTable);
			PassParameters->LumenRefWorldCacheHeader = GraphBuilder.CreateSRV(ViewContext.WorldCacheHeader);
			PassParameters->LumenRefWorldCacheData = GraphBuilder.CreateSRV(ViewContext.WorldCacheData);
			PassParameters->RWLumenRefWorldCacheMaterial = GraphBuilder.CreateUAV(ViewContext.WorldCacheMaterial);
			PassParameters->LumenRefWorldCacheLighting = GraphBuilder.CreateSRV(ViewContext.WorldCacheLighting, ViewContext.WorldCacheLightingFormat);

			PassParameters->WorldCacheCompactedEntryList = GraphBuilder.CreateSRV(WorldCacheCompactedEntryList);
			PassParameters->WorldCacheCompactedEntryCount = GraphBuilder.CreateSRV(WorldCacheCompactedEntryCount);
			PassParameters->WorldCacheSelectedEntry = GraphBuilder.CreateSRV(WorldCacheSelectedEntry);
			PassParameters->HardwareRayTracingIndirectArgs = WorldCacheSampleMaterialIndirectArgs;

			FLumenRefWorldCacheSampleMaterial::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenRefWorldCacheSampleMaterial::FDebugMode>(LumenRef::IsDebugEnabled());
			PermutationVector = FLumenRefWorldCacheSampleMaterial::RemapPermutation(PermutationVector);

			FLumenRefWorldCacheSampleMaterialRGS::AddLumenRefRayTracingDispatchIndirect(
				GraphBuilder,
				RDG_EVENT_NAME("WorldCacheSampleMaterial"),
				View,
				PermutationVector,
				PassParameters,
				PassParameters->HardwareRayTracingIndirectArgs,
				0,
				/*bUseMinimalPayload*/ false,
				ComputePassFlags);
		}
		#endif
	}

	#if RHI_RAYTRACING
	{
		FLumenRefWorldCacheLighting::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefWorldCacheLighting::FParameters>();
		PassParameters->LumenRefParameters = ViewContext.LumenRefParameters;
		PassParameters->RayTracingParameters = RayTracingParameters;

		// World cache
		PassParameters->LumenRefWorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;
		PassParameters->LumenRefWorldCacheHashTable = GraphBuilder.CreateSRV(ViewContext.WorldCacheHashTable);
		PassParameters->RWLumenRefWorldCacheHeader = GraphBuilder.CreateUAV(ViewContext.WorldCacheHeader);
		PassParameters->LumenRefWorldCacheData = GraphBuilder.CreateSRV(ViewContext.WorldCacheData);
		PassParameters->LumenRefWorldCacheMaterial = GraphBuilder.CreateSRV(ViewContext.WorldCacheMaterial);
		PassParameters->RWLumenRefWorldCacheLighting = GraphBuilder.CreateUAV(ViewContext.WorldCacheLighting, ViewContext.WorldCacheLightingFormat);

		PassParameters->WorldCacheCompactedEntryList = GraphBuilder.CreateSRV(WorldCacheCompactedEntryList);
		PassParameters->WorldCacheCompactedEntryCount = GraphBuilder.CreateSRV(WorldCacheCompactedEntryCount);
		PassParameters->WorldCacheSelectedEntry = GraphBuilder.CreateSRV(WorldCacheSelectedEntry);
		PassParameters->MaxFramesAccumulated = FMath::Max(CVarLumenRefWorldCacheMaxFramesAccumulated.GetValueOnRenderThread(), 1.0f);
		PassParameters->bWorldCacheDirectLighting = CVarLumenRefWorldCacheDirectLighting.GetValueOnRenderThread() ? 1 : 0;
		PassParameters->bWorldCacheIndirectLighting = CVarLumenRefWorldCacheIndirectLighting.GetValueOnRenderThread() ? 1 : 0;
		PassParameters->WorldCacheDebugMode = CVarLumenRefWorldCacheDebugMode.GetValueOnRenderThread();
		PassParameters->HardwareRayTracingIndirectArgs = WorldCacheCompactedEntryIndirectArgs;

		FLumenRefWorldCacheLighting::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenRefWorldCacheLighting::FDebugMode>(LumenRef::IsDebugEnabled());
		PermutationVector = FLumenRefWorldCacheLighting::RemapPermutation(PermutationVector);

		FLumenRefWorldCacheLightingRGS::AddLumenRefRayTracingDispatchIndirect(
			GraphBuilder,
			RDG_EVENT_NAME("WorldCacheLighting"),
			View,
			PermutationVector,
			PassParameters,
			PassParameters->HardwareRayTracingIndirectArgs,
			0,
			/*bUseMinimalPayload*/ true,
			ComputePassFlags);
	}
	#endif
}