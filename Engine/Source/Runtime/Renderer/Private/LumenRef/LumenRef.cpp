// Copyright Epic Games, Inc. All Rights Reserved.

#include "LumenRef.h"
#include "LumenRefInternal.h"
#include "LumenRefWorldCache.h"
#include "LumenRefVisualize.h"
#include "CanvasTypes.h"
#include "DeferredShadingRenderer.h"
#include "BasePassRendering.h"
#include "SceneTextures.h"
#include "ScreenSpaceDenoise.h"
#include "Nanite/NaniteRayTracing.h"
#include "Lumen/LumenSceneData.h"
#include "Lumen/LumenTracingUtils.h"
#include "RenderUtils.h"
#include "Lumen/LumenHardwareRayTracingCommon.h"
#include "ScenePrivate.h"
#include "SceneViewState.h"
#include "PostProcess/PostProcessEyeAdaptation.h"
#include "Quantization.h"

static TAutoConsoleVariable<bool> CVarLumenRefSupported(
	TEXT("r.LumenRef.Supported"),
	false,
	TEXT("Whether LumenRef is supported at all for the project, regardless of platform. This can be used to avoid compiling LumenRef shaders."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefAllowed(
	TEXT("r.LumenRef.Allowed"),
	true,
	TEXT("Whether the LumenRef allowed by scalability and device profiles."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefDirectLighting(
	TEXT("r.LumenRef.DirectLighting"),
	true,
	TEXT("Whether LumenRef should handle direct lighting."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefIndirectLighting(
	TEXT("r.LumenRef.IndirectLighting"),
	true,
	TEXT("Whether LumenRef should handle indirect lighting."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefAsyncCompute(
	TEXT("r.LumenRef.AsyncCompute"),
	false,
	TEXT("Whether to run LumenRef passes on the async compute pipe."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefMaxBounces(
	TEXT("r.LumenRef.MaxBounces"),
	2,
	TEXT("Max number of bounces before path is terminated."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefMaxLocalLightCandidateSamples(
	TEXT("r.LumenRef.MaxLocalLightCandidateSamples"),
	16,
	TEXT("Maximum number of local lights from the light grid cell evaluated per sample when selecting a light to sample. Higher values increase quality, but reduce performance."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefMaxTraceDistance(
	TEXT("r.LumenRef.MaxTraceDistance"),
	1e5f,
	TEXT("Max distance of world space traces."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefMaxRayIntensity(
	TEXT("r.LumenRef.MaxRayIntensity"),
	40.0f,
	TEXT("Clamps the maximum ray lighting intensity (PreExposure relative). Lower values reduce fireflies, but remove interesting bright features."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefGBufferRayBias(
	TEXT("r.LumenRef.GBufferRayBias"),
	0.5f,
	TEXT("Constant bias for rays traced from the GBuffer (rasterized geometry). Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefGBufferRayNormalBias(
	TEXT("r.LumenRef.GBufferRayNormalBias"),
	0.25f,
	TEXT("Normal bias for rays traced from the GBuffer (rasterized geometry). Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefRayHitRayBias(
	TEXT("r.LumenRef.RayHitRayBias"),
	0.1f,
	TEXT("Constant bias for rays traced from the RT geometry hit. Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefRayHitRayNormalBias(
	TEXT("r.LumenRef.RayHitRayNormalBias"),
	0.05f,
	TEXT("Normal bias for rays traced from the RT geometry hit. Increasing it reduces self-shadowing artifacts but can increase leaking."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefLightEndBias(
	TEXT("r.LumenRef.LightEndBias"),
	1.0f,
	TEXT("Bias for the end of a shadow ray. Can be used to fix self-occlusion artifacts between a light and nearby geometry like an enclosure mesh."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarLumenRefScreenTraces(
	TEXT("r.LumenRef.ScreenTraces"),
	true,
	TEXT("Whether to trace screen space to fix mismatches between GBuffer and RT scene representation."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefScreenTracesPullbackBias(
	TEXT("r.LumenRef.ScreenTraces.PullbackBias"),
	10.0f,
	TEXT("How far to pull back before continuing a ray using hardware ray tracing. This helps with mismatches between raster and RT representation where screen trace moved ray into the RT representation."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefScreenTracesPullbackTMin(
	TEXT("r.LumenRef.ScreenTraces.PullbackTMin"),
	1.0f,
	TEXT("Distance from the ray origin which the pullback is never allowed to re-enter. This avoids self-intersection artifacts when pullback bias pushes a short ray back into the surface."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefScreenTracesMaxDistance(
	TEXT("r.LumenRef.ScreenTraces.MaxDistance"),
	100.0f,
	TEXT("Max distance in world space for screen space tracing."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarLumenRefScreenTraceRelativeDepthThreshold(
	TEXT("r.LumenRef.ScreenTraces.RelativeDepthThickness"),
	0.005f,
	TEXT("Determines depth thickness of objects hit by screen tracing, as a relative depth threshold."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefScreenTracesMaxIterations(
	TEXT("r.LumenRef.ScreenTraces.MaxIterations"),
	50,
	TEXT("Max iterations for screen tracing."),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefLightingDataFormat(
	TEXT("r.LumenRef.LightingDataFormat"),
	0,
	TEXT("Data format for surfaces storing lighting information (e.g. radiance, irradiance).\n")
	TEXT("0 - Float_R11G11B10 (fast default)\n")
	TEXT("1 - Float16_RGBA (slow but higher precision, mostly for testing)\n")
	TEXT("2 - Float32_RGBA (reference for testing)"),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefFixedFrameIndex(
	TEXT("r.LumenRef.FixedFrameIndex"),
	-1,
	TEXT("Whether to override View.StateFrameIndex for debugging."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefDebug(
	TEXT("r.LumenRef.Debug"),
	0,
	TEXT("Whether to enabled debug mode, which prints various extra debug information from shaders\n")
	TEXT("0 - Disabled\n")
	TEXT("1 - Direct lighting\n")
	TEXT("2 - Indirect lighting opaque\n")
	TEXT("3 - World cache"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefDebugCursorX(
	TEXT("r.LumenRef.Debug.CursorX"),
	-1,
	TEXT("Override default debug visualization cursor position."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarLumenRefDebugCursorY(
	TEXT("r.LumenRef.Debug.CursorY"),
	-1,
	TEXT("Override default debug visualization cursor position."),
	ECVF_RenderThreadSafe
);

namespace LumenRef
{
	void ModifyCompilationEnvironment(EShaderPlatform Platform, FShaderCompilerEnvironment& OutEnvironment)
	{
		FForwardLightingParameters::ModifyCompilationEnvironment(Platform, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Platform, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("USE_LIGHT_FUNCTION_ATLAS"), 1);

		// Enable precomputed error-diffusion texture for FRandomSequence API
		OutEnvironment.SetDefine(TEXT("RANDSEQ_SFC_TEXTURE"), 1);

		// Enable HitObjects
		OutEnvironment.SetDefine(TEXT("RAY_TRACING_USE_SER"), 1);

		// Enable extracting geometry normal from HitObjects without running a CHS
		OutEnvironment.SetDefine(TEXT("LUMEN_HARDWARE_INLINE_RAYTRACING"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);

		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
	}

	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform)
	{
		// Update LumenRef::WriteWarnings() when changing conditions here
		return CVarLumenRefSupported.GetValueOnAnyThread()
			&& IsFeatureLevelSupported(ShaderPlatform, ERHIFeatureLevel::SM6)
			&& RHISupportsWaveOperations(ShaderPlatform)
			&& RHISupportsRayTracing(ShaderPlatform)
			&& FDataDrivenShaderPlatformInfo::GetSupportsShaderExecutionReordering(ShaderPlatform);
	}

	bool IsEnabledInProject(EShaderPlatform ShaderPlatform)
	{
		// Update LumenRef::WriteWarnings() when changing conditions here
		return ShouldCompileShaders(ShaderPlatform)
			&& CVarLumenRefAllowed.GetValueOnRenderThread()
			&& IsRayTracingEnabled()
			&& GRHIGlobals.RayTracing.SupportsShaders
			&& GRHIGlobals.SupportsShaderExecutionReordering;
	}

	bool IsEnabled(const FSceneViewFamily& ViewFamily)
	{
		return IsEnabledInProject(ViewFamily.GetShaderPlatform())
			&& ViewFamily.Views[0]->IsRayTracingAllowedForView();
	}

	bool IsEnabledForDirectLighting(const FSceneViewFamily& ViewFamily)
	{
		return IsEnabled(ViewFamily) && CVarLumenRefDirectLighting.GetValueOnRenderThread();
	}

	bool IsEnabledForIndirectLighting(const FSceneViewFamily& ViewFamily)
	{
		return IsEnabled(ViewFamily) && CVarLumenRefIndirectLighting.GetValueOnRenderThread();
	}

	bool UseAsyncCompute(const FViewFamilyInfo& ViewFamily)
	{
		return GRHIGlobals.RayTracing.SupportsAsyncRayTraceDispatch
			&& GSupportsEfficientAsyncCompute
			&& CVarLumenRefAsyncCompute.GetValueOnRenderThread();
	}

	bool IsUsingRayTracingLightingGrid(const FViewInfo& View)
	{
		return IsEnabled(*View.Family);
	}

	uint32 GetStateFrameIndex(FSceneViewState* ViewState)
	{
		uint32 StateFrameIndex = ViewState ? ViewState->GetFrameIndex() : 0;

		if (CVarLumenRefFixedFrameIndex.GetValueOnRenderThread() >= 0)
		{
			StateFrameIndex = CVarLumenRefFixedFrameIndex.GetValueOnRenderThread();
		}

		if (StochasticLighting::IsStateFrameIndexOverridden())
		{
			StateFrameIndex = StochasticLighting::GetStateFrameIndex(ViewState);
		}

		return StateFrameIndex;
	}

	EPixelFormat GetLightingDataFormat()
	{
		if (CVarLumenRefLightingDataFormat.GetValueOnRenderThread() == 2)
		{
			return PF_A32B32G32R32F;
		}
		else if (CVarLumenRefLightingDataFormat.GetValueOnRenderThread() == 1)
		{
			return PF_FloatRGBA;
		}
		else
		{
			return PF_FloatR11G11B10;
		}
	}

	bool UseScreenTraces()
	{
		return 
			CVarLumenRefScreenTraces.GetValueOnRenderThread() 
			&& CVarLumenRefScreenTracesMaxDistance.GetValueOnRenderThread() > 0.0f;
	}

	bool IsUsingClosestHZB(const FSceneViewFamily& ViewFamily)
	{
		if (!IsEnabled(ViewFamily))
		{
			return false;
		}

		return UseScreenTraces();
	}

	bool IsDebugEnabled()
	{
		const int32 DebugMode = CVarLumenRefDebug.GetValueOnRenderThread();
		return DebugMode >= 1 && DebugMode <= 3;
	}

	bool WriteWarnings(const FSceneViewFamily& ViewFamily, FScreenMessageWriter* Writer)
	{
		const bool bVisualizeButDisabled = GetVisualizeMode() > 0 && !IsEnabled(ViewFamily);

		if (bVisualizeButDisabled && Writer)
		{
			static const FText MainMessage = NSLOCTEXT("Renderer", "LumenRefCantVisualize", "LumenRef visualization is enabled but cannot render, because LumenRef is disabled.");
			Writer->DrawLine(MainMessage);

			const EShaderPlatform ShaderPlatform = ViewFamily.GetShaderPlatform();

			if (!CVarLumenRefSupported.GetValueOnAnyThread())
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToSupported", "- Enable 'r.LumenRef.Supported' in a project config file (read-only console variable).");
				Writer->DrawLine(Message);
			}

			if (!IsFeatureLevelSupported(ShaderPlatform, ERHIFeatureLevel::SM6))
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToSM6", "- Shader platform doesn't support Shader Model 6.");
				Writer->DrawLine(Message);
			}

			if (!RHISupportsWaveOperations(ShaderPlatform))
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToWaveOps", "- Shader platform doesn't support wave operations.");
				Writer->DrawLine(Message);
			}

			if (!RHISupportsRayTracing(ShaderPlatform))
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToPlatformRayTracing", "- Shader platform doesn't support ray tracing.");
				Writer->DrawLine(Message);
			}

			if (!FDataDrivenShaderPlatformInfo::GetSupportsShaderExecutionReordering(ShaderPlatform))
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToPlatformSER", "- Shader platform doesn't support Shader Execution Reordering.");
				Writer->DrawLine(Message);
			}

			if (!CVarLumenRefAllowed.GetValueOnRenderThread())
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToAllowed", "- Enable 'r.LumenRef.Allowed'.");
				Writer->DrawLine(Message);
			}

			if (!IsRayTracingAllowed())
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToHWRTNotAllowed", "- Hardware Ray Tracing is not allowed. Check log for more info.");
				Writer->DrawLine(Message);
			}
			else if (!IsRayTracingEnabled())
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToHWRTDisabled", "- Enable 'r.RayTracing.Enable'.");
				Writer->DrawLine(Message);
			}

			if (!GRHIGlobals.RayTracing.SupportsShaders)
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToRayTracingShaders", "- Current RHI doesn't support ray tracing shaders. Enable Full Ray Tracing in platform settings.");
				Writer->DrawLine(Message);
			}

			if (!GRHIGlobals.SupportsShaderExecutionReordering)
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToSER", "- Current RHI doesn't support Shader Execution Reordering.");
				Writer->DrawLine(Message);
			}

			if (!ViewFamily.Views[0]->IsRayTracingAllowedForView())
			{
				static const FText Message = NSLOCTEXT("Renderer", "LumenRefCantVisualizeDueToView", "- Ray Tracing not allowed on the View.");
				Writer->DrawLine(Message);
			}
		}

		return bVisualizeButDisabled;
	}
}

class FLumenRefPathResolveCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLumenRefPathResolveCS)
	SHADER_USE_PARAMETER_STRUCT(FLumenRefPathResolveCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenRefWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, RWLumenRefWorldCacheData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, LumenRefWorldCacheLighting)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathRadiance)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float3>, PathThroughput)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PathWorldCacheEntryIndexAndFlags)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWSceneColor)
	END_SHADER_PARAMETER_STRUCT()

	class FDebugMode : SHADER_PERMUTATION_BOOL("DEBUG_MODE");
	using FPermutationDomain = TShaderPermutationDomain<FDebugMode>;

	static constexpr uint32 ThreadGroupSize = 8;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return LumenRef::ShouldCompileShaders(Parameters.Platform);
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
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLumenRefPathResolveCS, "/Engine/Private/LumenRef/LumenRefPathResolve.usf", "LumenRefPathResolveCS", SF_Compute);

#if RHI_RAYTRACING

class FLumenRefInitialSampling : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenRefInitialSampling)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefRayTracingParameters, RayTracingParameters)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, RWPathRadiance)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, RWPathThroughput)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWPathWorldCacheEntryIndexAndFlags)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefWorldCacheParameters, LumenRefWorldCacheParameters)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHashTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenRefWorldCacheHeader)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, RWLumenRefWorldCacheData)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, RWLumenRefWorldCacheDebugData)
		SHADER_PARAMETER_STRUCT_INCLUDE(FHZBParameters, HZBParameters)
		SHADER_PARAMETER(float, ScreenTraceMaxIterations)
		SHADER_PARAMETER(float, ScreenTraceRelativeDepthThickness)
		SHADER_PARAMETER(float, ScreenTraceMaxTraceDistance)
		SHADER_PARAMETER(float, ScreenTracePullbackBias)
		SHADER_PARAMETER(float, ScreenTracePullbackTMin)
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

IMPLEMENT_LUMEN_REF_RAYGEN_RAYTRACING_SHADER(FLumenRefInitialSampling);

IMPLEMENT_GLOBAL_SHADER(FLumenRefInitialSamplingRGS, "/Engine/Private/LumenRef/LumenRefInitialSampling.usf", "LumenRefInitialSamplingRGS", SF_RayGen);

class FLumenRefDirectLighting : public FLumenHardwareRayTracingShaderBase
{
	DECLARE_LUMEN_RAYTRACING_SHADER(FLumenRefDirectLighting)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefParameters, LumenRefParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLumenRefRayTracingParameters, RayTracingParameters)
		SHADER_PARAMETER_STRUCT_INCLUDE(FHZBParameters, HZBParameters)
		SHADER_PARAMETER(float, ScreenTraceMaxIterations)
		SHADER_PARAMETER(float, ScreenTraceRelativeDepthThickness)
		SHADER_PARAMETER(float, ScreenTraceMaxTraceDistance)
		SHADER_PARAMETER(float, ScreenTracePullbackBias)
		SHADER_PARAMETER(float, ScreenTracePullbackTMin)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWSceneColor)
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

IMPLEMENT_LUMEN_REF_RAYGEN_RAYTRACING_SHADER(FLumenRefDirectLighting);

IMPLEMENT_GLOBAL_SHADER(FLumenRefDirectLightingRGS, "/Engine/Private/LumenRef/LumenRefDirectLighting.usf", "LumenRefDirectLightingRGS", SF_RayGen);

void LumenRef::PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenRef::IsEnabledForIndirectLighting(*View.Family))
	{
		FLumenRefInitialSamplingRGS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenRefInitialSamplingRGS::FDebugMode>(LumenRef::IsDebugEnabled());
		PermutationVector = FLumenRefInitialSamplingRGS::MakePermutationVector(PermutationVector, View);
		PermutationVector = FLumenRefInitialSamplingRGS::RemapPermutation(PermutationVector);

		TShaderRef<FLumenRefInitialSamplingRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenRefInitialSamplingRGS>(PermutationVector);

		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

void LumenRef::PrepareHardwareRayTracingLumenMaterial(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	if (LumenRef::IsEnabledForDirectLighting(*View.Family))
	{
		FLumenRefDirectLightingRGS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenRefDirectLightingRGS::FDebugMode>(LumenRef::IsDebugEnabled());
		PermutationVector = FLumenRefDirectLightingRGS::MakePermutationVector(PermutationVector, View);
		PermutationVector = FLumenRefDirectLightingRGS::RemapPermutation(PermutationVector);

		TShaderRef<FLumenRefDirectLightingRGS> RayGenerationShader = View.ShaderMap->GetShader<FLumenRefDirectLightingRGS>(PermutationVector);

		OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	}
}

#endif // RHI_RAYTRACING

TSharedPtr<FLumenRefFrameTemporaries> LumenRef::InitFrameTemporaries(FRDGBuilder& GraphBuilder, TArrayView<FViewInfo> Views, const FSceneTextures& SceneTextures)
{
	bool bEnabledForAnyView = false;

	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		const FViewInfo& View = Views[ViewIndex];
		if (IsEnabled(*View.Family))
		{
			bEnabledForAnyView = true;
			break;
		}
	}

	TSharedPtr<FLumenRefFrameTemporaries> FrameTemporaries(new FLumenRefFrameTemporaries);

	if (bEnabledForAnyView)
	{
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			FLumenRefViewContext& ViewContext = FrameTemporaries->ViewContexts.AddDefaulted_GetRef();

			const FViewInfo& View = Views[ViewIndex];
			if (IsEnabled(*View.Family))
			{
				FLumenRefParameters& LumenRefParameters = ViewContext.LumenRefParameters;
				{
					LumenRefParameters.ViewUniformBuffer = View.ViewUniformBuffer;
					LumenRefParameters.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
					LumenRefParameters.SceneTextures = GetSceneTextureParameters(GraphBuilder, SceneTextures.UniformBuffer);
					LumenRefParameters.SceneTexturesStruct = CreateSceneTextureUniformBuffer(
						GraphBuilder,
						&SceneTextures,
						View.GetFeatureLevel(),
						ESceneTextureSetupMode::SceneDepth | ESceneTextureSetupMode::GBuffers);
					LumenRefParameters.Substrate = Substrate::BindSubstrateGlobalUniformParameters(View);
					LumenRefParameters.RandomSequenceSpaceFillingCurve = GSystemTextures.GetSpaceFillingCurveTexture(GraphBuilder);
					LumenRefParameters.LumenRefFrameIndex = LumenRef::GetStateFrameIndex(View.ViewState);
					LumenRefParameters.LumenRefScreenTraces = LumenRef::UseScreenTraces() ? 1 : 0;
					LumenRefParameters.LumenRefMaxBounces = FMath::Clamp(CVarLumenRefMaxBounces.GetValueOnRenderThread(), 0, 32);
					LumenRefParameters.LumenRefMaxTraceDistance = CVarLumenRefMaxTraceDistance.GetValueOnRenderThread();
					LumenRefParameters.MaxRayIntensity = CVarLumenRefMaxRayIntensity.GetValueOnRenderThread();
					LumenRefParameters.MaxLocalLightCandidateSamples = FMath::Max(CVarLumenRefMaxLocalLightCandidateSamples.GetValueOnRenderThread(), 0);
					LumenRefParameters.LumenRefCachedLightingPreExposure = EyeAdaptation::GetCachedLightingPreExposure();
					LumenRefParameters.LumenRefOneOverCachedLightingPreExposure = 1.0f / LumenRefParameters.LumenRefCachedLightingPreExposure;
					LumenRefParameters.LumenRefLightingQuantizationError = ComputePixelFormatQuantizationError(LumenRef::GetLightingDataFormat());

					LumenRefParameters.ReflectionStruct = CreateReflectionUniformBuffer(GraphBuilder, View);
					LumenRefParameters.ForwardLightStruct = View.ForwardLightingResources.ForwardLightUniformBuffer;
					LumenRefParameters.LightFunctionAtlas = LightFunctionAtlas::BindGlobalParameters(GraphBuilder, View);

					if (View.ForwardLightingResources.SelectedForwardDirectionalLightProxy
						&& View.ForwardLightingResources.SelectedForwardDirectionalLightIndex >= 0
						&& View.ForwardLightingResources.ForwardLightUniformParameters
						&& View.ForwardLightingResources.ForwardLightUniformParameters->DirectionalLightStochasticLighting != 0)
					{
						const FScene* Scene = (FScene*)View.Family->Scene;
						const FLightSceneInfo* LightSceneInfo = View.ForwardLightingResources.SelectedForwardDirectionalLightProxy->GetLightSceneInfo();
						LumenRefParameters.bCloudShadowEnabled = SetupLightCloudTransmittanceParameters(GraphBuilder, Scene, View, LightSceneInfo, LumenRefParameters.CloudShadow);
						LumenRefParameters.SelectedForwardDirectionalLightIndex = View.ForwardLightingResources.SelectedForwardDirectionalLightIndex;
						LumenRefParameters.bDirectionalLightPerPixelTransmittanceEnabled = View.ForwardLightingResources.SelectedForwardDirectionalLightProxy->GetPerPixelTransmittanceEnabled() ? 1 : 0;
					}
					else
					{
						LumenRefParameters.bCloudShadowEnabled = SetupLightCloudTransmittanceParameters(GraphBuilder, nullptr, View, nullptr, LumenRefParameters.CloudShadow);
						LumenRefParameters.SelectedForwardDirectionalLightIndex = INDEX_NONE;
						LumenRefParameters.bDirectionalLightPerPixelTransmittanceEnabled = 0;
					}

					if (LumenRef::IsDebugEnabled())
					{
						ShaderPrint::SetEnabled(true);
						ShaderPrint::RequestSpaceForLines(1024u);
						ShaderPrint::RequestSpaceForTriangles(1024u);
						ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, LumenRefParameters.ShaderPrintUniformBuffer);
					}

					LumenRefParameters.DebugMode = CVarLumenRefDebug.GetValueOnRenderThread();
					LumenRefParameters.DebugCursorPosition.X = CVarLumenRefDebugCursorX.GetValueOnRenderThread();
					LumenRefParameters.DebugCursorPosition.Y = CVarLumenRefDebugCursorY.GetValueOnRenderThread();

					// If editor is disabled then we don't have a valid cursor position and have to force it to the center of the screen
					if (!GIsEditor && (LumenRefParameters.DebugCursorPosition.X < 0 || LumenRefParameters.DebugCursorPosition.Y < 0))
					{
						LumenRefParameters.DebugCursorPosition.X = View.ViewRect.Min.X + View.ViewRect.Width() / 2;
						LumenRefParameters.DebugCursorPosition.Y = View.ViewRect.Min.Y + View.ViewRect.Height() / 2;
					}
				}
			}
		}
	}

	return FrameTemporaries;
}

void LumenRef::SetRayTracingParameters(FRDGBuilder& GraphBuilder, const FViewInfo& View, FLumenRefRayTracingParameters& RayTracingParameters)
{
#if RHI_RAYTRACING
	checkf(View.HasRayTracingScene(), TEXT("TLAS does not exist. Verify that LumenRef is handled in AnyRayTracingPassEnabled()"));
	RayTracingParameters.TLAS = View.GetRayTracingSceneLayerViewChecked(ERayTracingSceneLayer::Base);
	RayTracingParameters.FarFieldTLAS = View.GetRayTracingSceneLayerViewChecked(ERayTracingSceneLayer::FarField);
	RayTracingParameters.HitGroupData = View.LumenHardwareRayTracingHitDataBuffer ? GraphBuilder.CreateSRV(View.LumenHardwareRayTracingHitDataBuffer) : nullptr;
	RayTracingParameters.LumenHardwareRayTracingUniformBuffer = View.LumenHardwareRayTracingUniformBuffer;
	RayTracingParameters.RayTracingSceneMetadata = View.InlineRayTracingBindingDataBuffer ? GraphBuilder.CreateSRV(View.InlineRayTracingBindingDataBuffer) : nullptr;
	RayTracingParameters.NaniteRayTracing = Nanite::GetRayTracingUniformBuffer(GraphBuilder);
	RayTracingParameters.RWInstanceHitCountBuffer = View.GetRayTracingInstanceHitCountUAV(GraphBuilder);
	RayTracingParameters.GBufferRayBias.X = CVarLumenRefGBufferRayBias.GetValueOnRenderThread();
	RayTracingParameters.GBufferRayBias.Y = CVarLumenRefGBufferRayNormalBias.GetValueOnRenderThread();
	RayTracingParameters.RayHitRayBias.X = CVarLumenRefRayHitRayBias.GetValueOnRenderThread();
	RayTracingParameters.RayHitRayBias.Y = CVarLumenRefRayHitRayNormalBias.GetValueOnRenderThread();
	RayTracingParameters.LightEndBias = CVarLumenRefLightEndBias.GetValueOnRenderThread();
#endif
}

DECLARE_GPU_STAT(LumenRef);

void FDeferredShadingSceneRenderer::RenderLumenRefDirectLighting(
	FRDGBuilder& GraphBuilder,
	const FSceneTextures& SceneTextures,
	const TSharedPtr<FLumenRefFrameTemporaries>& LumenRefFrameTemporaries)
{
	if (!LumenRef::IsEnabledForDirectLighting(ViewFamily))
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, LumenRef, "LumenRef");

	#if RHI_RAYTRACING
	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
	{
		FViewInfo& View = Views[ViewIndex];
		const FLumenRefViewContext& ViewContext = LumenRefFrameTemporaries->ViewContexts[ViewIndex];

		RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
		RDG_EVENT_SCOPE_CONDITIONAL(GraphBuilder, Views.Num() > 1, "View%d", ViewIndex);

		FLumenRefDirectLighting::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefDirectLighting::FParameters>();

		LumenRef::SetRayTracingParameters(GraphBuilder, View, PassParameters->RayTracingParameters);
		PassParameters->LumenRefParameters = ViewContext.LumenRefParameters;
		PassParameters->RWSceneColor = GraphBuilder.CreateUAV(SceneTextures.Color.Target);

		// Screen tracing
		const float RelativeDepthThickness = CVarLumenRefScreenTraceRelativeDepthThreshold.GetValueOnRenderThread() * View.ViewMatrices.GetPerProjectionDepthThicknessScale();
		PassParameters->ScreenTraceMaxIterations = CVarLumenRefScreenTracesMaxIterations.GetValueOnRenderThread();
		PassParameters->ScreenTraceRelativeDepthThickness = RelativeDepthThickness;
		PassParameters->ScreenTracePullbackBias = FMath::Max(CVarLumenRefScreenTracesPullbackBias.GetValueOnRenderThread(), 0.0f);
		PassParameters->ScreenTracePullbackTMin = FMath::Max(CVarLumenRefScreenTracesPullbackTMin.GetValueOnRenderThread(), 0.0f);
		PassParameters->ScreenTraceMaxTraceDistance = CVarLumenRefScreenTracesMaxDistance.GetValueOnRenderThread();
		PassParameters->HZBParameters = GetHZBParameters(GraphBuilder, View, EHZBType::ClosestHZB);

		FLumenRefDirectLighting::FPermutationDomain PermutationVector;
		PermutationVector.Set<FLumenRefDirectLighting::FDebugMode>(LumenRef::IsDebugEnabled());
		PermutationVector = FLumenRefDirectLighting::RemapPermutation(PermutationVector);

		const FIntPoint DispatchResolution = View.ViewRect.Size();

		FLumenRefDirectLightingRGS::AddLumenRefRayTracingDispatch(
			GraphBuilder,
			RDG_EVENT_NAME("DirectLighting"),
			View,
			PermutationVector,
			PassParameters,
			DispatchResolution,
			/*bUseMinimalPayload*/ true,
			ERDGPassFlags::Compute);
	}
	#endif
}

void FDeferredShadingSceneRenderer::RenderLumenRef(
	FRDGBuilder& GraphBuilder,
	FViewInfo& View,
	int32 ViewIndex,
	const FSceneTextures& SceneTextures,
	const TSharedPtr<FLumenRefFrameTemporaries>& LumenRefFrameTemporaries,
	ERDGPassFlags ComputePassFlags)
{
	if (!LumenRef::IsEnabledForIndirectLighting(*View.Family))
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, LumenRef, "LumenRef");

	FLumenRefViewContext& ViewContext = LumenRefFrameTemporaries->ViewContexts[ViewIndex];

	#if RHI_RAYTRACING
	{
		LumenRefWorldCache::InitFrameTemporaries(GraphBuilder, View, ViewContext, ComputePassFlags);

		const EPixelFormat LightingDataFormat = LumenRef::GetLightingDataFormat();
		FRDGTextureRef PathRadiance = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, LightingDataFormat, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
			TEXT("LumenRef.PathRadiance"));

		FRDGTextureRef PathThroughput = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, LightingDataFormat, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
			TEXT("LumenRef.PathThroughput"));

		FRDGTextureRef PathWorldCacheEntryIndexAndFlags = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, PF_R32_UINT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
			TEXT("LumenRef.PathWorldCacheEntryIndexAndFlags"));

		{
			FLumenRefInitialSampling::FParameters* PassParameters = GraphBuilder.AllocParameters<FLumenRefInitialSampling::FParameters>();

			PassParameters->RWPathRadiance = GraphBuilder.CreateUAV(PathRadiance);
			PassParameters->RWPathThroughput = GraphBuilder.CreateUAV(PathThroughput);
			PassParameters->RWPathWorldCacheEntryIndexAndFlags = GraphBuilder.CreateUAV(PathWorldCacheEntryIndexAndFlags);
			LumenRef::SetRayTracingParameters(GraphBuilder, View, PassParameters->RayTracingParameters);
			PassParameters->LumenRefParameters = ViewContext.LumenRefParameters;

			// World Cache
			PassParameters->LumenRefWorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;
			PassParameters->RWLumenRefWorldCacheHashTable = GraphBuilder.CreateUAV(ViewContext.WorldCacheHashTable);
			PassParameters->RWLumenRefWorldCacheHeader = GraphBuilder.CreateUAV(ViewContext.WorldCacheHeader);
			PassParameters->RWLumenRefWorldCacheData = GraphBuilder.CreateUAV(ViewContext.WorldCacheData);
			PassParameters->RWLumenRefWorldCacheDebugData = GraphBuilder.CreateUAV(ViewContext.WorldCacheDebugData);

			// Screen tracing
			const float RelativeDepthThickness = CVarLumenRefScreenTraceRelativeDepthThreshold.GetValueOnRenderThread() * View.ViewMatrices.GetPerProjectionDepthThicknessScale();
			PassParameters->ScreenTraceMaxIterations = CVarLumenRefScreenTracesMaxIterations.GetValueOnRenderThread();
			PassParameters->ScreenTraceRelativeDepthThickness = RelativeDepthThickness;
			PassParameters->ScreenTracePullbackBias = FMath::Max(CVarLumenRefScreenTracesPullbackBias.GetValueOnRenderThread(), 0.0f);
			PassParameters->ScreenTracePullbackTMin = FMath::Max(CVarLumenRefScreenTracesPullbackTMin.GetValueOnRenderThread(), 0.0f);
			PassParameters->ScreenTraceMaxTraceDistance = CVarLumenRefScreenTracesMaxDistance.GetValueOnRenderThread();
			PassParameters->HZBParameters = GetHZBParameters(GraphBuilder, View, EHZBType::ClosestHZB);

			FLumenRefInitialSampling::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenRefInitialSampling::FDebugMode>(LumenRef::IsDebugEnabled());
			PermutationVector = FLumenRefInitialSampling::RemapPermutation(PermutationVector);

			const FIntPoint DispatchResolution = View.ViewRect.Size();

			FLumenRefInitialSamplingRGS::AddLumenRefRayTracingDispatch(
				GraphBuilder,
				RDG_EVENT_NAME("InitialSampling"),
				View,
				PermutationVector,
				PassParameters,
				DispatchResolution,
				/*bUseMinimalPayload*/ false,
				ComputePassFlags);
		}

		LumenRefWorldCache::Update(GraphBuilder, View, ViewContext, ComputePassFlags);

		{
			FLumenRefPathResolveCS::FParameters* ResolvePassParameters = GraphBuilder.AllocParameters<FLumenRefPathResolveCS::FParameters>();

			ResolvePassParameters->LumenRefParameters = ViewContext.LumenRefParameters;
			ResolvePassParameters->LumenRefWorldCacheParameters = ViewContext.LumenRefWorldCacheParameters;
			ResolvePassParameters->RWLumenRefWorldCacheHashTable = GraphBuilder.CreateUAV(ViewContext.WorldCacheHashTable);
			ResolvePassParameters->RWLumenRefWorldCacheHeader = GraphBuilder.CreateUAV(ViewContext.WorldCacheHeader);
			ResolvePassParameters->RWLumenRefWorldCacheData = GraphBuilder.CreateUAV(ViewContext.WorldCacheData);
			ResolvePassParameters->LumenRefWorldCacheLighting = GraphBuilder.CreateSRV(ViewContext.WorldCacheLighting, ViewContext.WorldCacheLightingFormat);
			ResolvePassParameters->PathRadiance = PathRadiance;
			ResolvePassParameters->PathThroughput = PathThroughput;
			ResolvePassParameters->PathWorldCacheEntryIndexAndFlags = PathWorldCacheEntryIndexAndFlags;
			ResolvePassParameters->RWSceneColor = GraphBuilder.CreateUAV(SceneTextures.Color.Target);

			FLumenRefPathResolveCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FLumenRefPathResolveCS::FDebugMode>(LumenRef::IsDebugEnabled());

			TShaderMapRef<FLumenRefPathResolveCS> ComputeShader(View.ShaderMap, PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("Resolve"),
				ComputePassFlags,
				ComputeShader,
				ResolvePassParameters,
				FComputeShaderUtils::GetGroupCount(View.ViewRect.Size(), FLumenRefPathResolveCS::ThreadGroupSize));
		}
	}
	#endif
}

