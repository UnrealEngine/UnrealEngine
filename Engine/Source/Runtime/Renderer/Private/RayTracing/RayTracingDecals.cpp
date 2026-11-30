// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracingDecals.h"

#include "Decals/DecalSceneExtension.h"
#include "LogRenderer.h"
#include "Materials/MaterialInterface.h"
#include "PathTracing.h"
#include "PrimitiveSceneInfo.h"
#include "RayTracingDefinitions.h"
#include "RayTracingMaterialHitShaders.h"
#include "RayTracingShaderBindingLayout.h"
#include "RayTracingTypes.h"
#include "RHIDefinitions.h"
#include "RHIGlobals.h"
#include "SceneDefinitions.h"
#include "ScenePrivate.h"
#include "SceneUniformBuffer.h"
#include "SystemTextures.h"
#include <limits>

#if RHI_RAYTRACING

TAutoConsoleVariable<int32> CVarDecalGridResolution(
	TEXT("r.RayTracing.DecalGrid.Resolution"),
	32,
	TEXT("Controls the resolution of the 3D decal grid used to cull irrelevant decal from calculations."),
	ECVF_RenderThreadSafe
);

TAutoConsoleVariable<int32> CVarDecalGridMaxCount(
	TEXT("r.RayTracing.DecalGrid.MaxCount"),
	128,
	TEXT("Controls the maximum number of decals per cell in the decal grid. The minimum of this value and the number of decal in the scene is used."),
	ECVF_RenderThreadSafe
);

TAutoConsoleVariable<int32> CVarDecalGridNumClipmaps(
	TEXT("r.RayTracing.DecalGrid.NumClipmaps"),
	8,
	TEXT("Controls the number of clipmaps used for the 3D decal grid. Each level covers twice the size as the previous level."),
	ECVF_RenderThreadSafe
);

TAutoConsoleVariable<float> CVarDecalGridExtents(
	TEXT("r.RayTracing.DecalGrid.Extents"),
	1600.0f,
	TEXT("Controls the size in scene units of the first level of the clipmap."),
	ECVF_RenderThreadSafe
);

// Forward declaration.
static void GetDefaultPathTracingDecalSceneParameters(FPathTracingDecalSceneParameters& OutParameters, FRDGBuilder& GraphBuilder);


enum class EDecalsWriteFlags : uint32
{
	None						= 0,
	BaseColor					= (1 << 0),
	Normal						= (1 << 1),
	RoughnessSpecularMetallic	= (1 << 2),
	Emissive					= (1 << 3),
	AmbientOcclusion			= (1 << 4),
};

static uint32 CalculateDecalWriteFlags(FDecalBlendDesc DecalBlendDesc)
{
	uint32 Flags = (uint32)EDecalsWriteFlags::None;
#define SET_FLAG(BOOL_VAL, WRITE_FLAG) Flags |= uint32(DecalBlendDesc.BOOL_VAL ? EDecalsWriteFlags::WRITE_FLAG : EDecalsWriteFlags::None)
	SET_FLAG(bWriteBaseColor, BaseColor);
	SET_FLAG(bWriteNormal, Normal);
	SET_FLAG(bWriteRoughnessSpecularMetallic, RoughnessSpecularMetallic);
	SET_FLAG(bWriteEmissive, Emissive);
	SET_FLAG(bWriteAmbientOcclusion, AmbientOcclusion);
#undef SET_FLAG

	return Flags;
}

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FRayTracingDecals, "RayTracingDecals");

class FRayTracingBuildDecalGridCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRayTracingBuildDecalGridCS)
	SHADER_USE_PARAMETER_STRUCT(FRayTracingBuildDecalGridCS, FGlobalShader)

	static constexpr int32 ThreadGroupSize = 8;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return PathTracing::ShouldCompilePathTracingShadersForProject(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
		OutEnvironment.SetDefine(TEXT("THREADGROUPSIZE_X"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("THREADGROUPSIZE_Y"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("THREADGROUPSIZE_Z"), ThreadGroupSize);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FRayTracingDecal>, SceneDecals)
		SHADER_PARAMETER(uint32, SceneDecalCount)
		SHADER_PARAMETER(unsigned, DecalGridResolution)
		SHADER_PARAMETER(unsigned, DecalGridMaxCount)
		SHADER_PARAMETER(unsigned, DecalGridNumClipmaps)
		SHADER_PARAMETER(float   , DecalGridExtents)

		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<uint>, RWDecalGrid)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWDecalGridData)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_SHADER_TYPE(, FRayTracingBuildDecalGridCS, TEXT("/Engine/Private/RayTracing/RayTracingBuildDecalGrid.usf"), TEXT("BuildDecalGridCS"), SF_Compute);

/** Fills the path tracer decal list entries (bounds, translated world to decal) and decal records from GPUScene, see RayTracingBuildDecalList.usf. */
class FRayTracingBuildDecalListCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRayTracingBuildDecalListCS)
	SHADER_USE_PARAMETER_STRUCT(FRayTracingBuildDecalListCS, FGlobalShader)

	static constexpr uint32 ThreadGroupSize = 64;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return PathTracing::ShouldCompilePathTracingShadersForProject(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.SetDefine(TEXT("THREADGROUPSIZE_X"), ThreadGroupSize);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FUintVector2>, DecalCalls)
		SHADER_PARAMETER(uint32, NumDecals)
		SHADER_PARAMETER(FVector3f, PreViewTranslationHigh)
		SHADER_PARAMETER(FVector3f, PreViewTranslationLow)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<FRayTracingDecal>, RWSceneDecals)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWDecalRecords)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_SHADER_TYPE(, FRayTracingBuildDecalListCS, TEXT("/Engine/Private/RayTracing/RayTracingBuildDecalList.usf"), TEXT("BuildDecalListCS"), SF_Compute);

class FRayTracingDecalMaterialShader : public FMaterialShader
{
	DECLARE_SHADER_TYPE(FRayTracingDecalMaterialShader, Material);
public:
	FRayTracingDecalMaterialShader() = default;
	FRayTracingDecalMaterialShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FMaterialShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FMaterialShaderPermutationParameters& Parameters)
	{
		if (!PathTracing::ShouldCompilePathTracingShadersForProject(Parameters.Platform))
		{
			// this shader is currently only used by the path tracer
			return false;
		}
		if (!RHISupportsRayTracingCallableShaders(Parameters.Platform))
		{
			return false;
		}
		if (Parameters.MaterialParameters.MaterialDomain != MD_DeferredDecal)
		{
			// only compile callable shader permutation of deferred decal material
			return false;
		}

		return true;
	}

	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		// DECAL_PRIMITIVE informs material templates which functions to expose when rendering decals.
		OutEnvironment.SetDefine(TEXT("DECAL_PRIMITIVE"), 1);

		// One callable shader slot per decal material: the write flags are a property of the material, the decal
		// itself (transform, colour, fades) is read from its record by the decal list index in the payload.
		const FDecalBlendDesc DecalBlendDesc = DecalRendering::ComputeDecalBlendDesc(Parameters.Platform, Parameters.MaterialParameters);
		OutEnvironment.SetDefine(TEXT("DECAL_PAYLOAD_FLAGS"), CalculateDecalWriteFlags(DecalBlendDesc));
	}

	static bool ValidateCompiledResult(EShaderPlatform Platform, const FShaderParameterMap& ParameterMap, TArray<FString>& OutError)
	{
		if (ParameterMap.ContainsParameterAllocation(FSceneTextureUniformParameters::FTypeInfo::GetStructMetadata()->GetShaderVariableName()))
		{
			OutError.Add(TEXT("Ray tracing callable shaders cannot read from the SceneTexturesStruct."));
			return false;
		}

		for (const auto& It : ParameterMap.GetParameterMap())
		{
			const FParameterAllocation& ParamAllocation = It.Value;
			if (ParamAllocation.Type != EShaderParameterType::UniformBuffer)
			{
				OutError.Add(FString::Printf(TEXT("Invalid ray tracing callable shader parameter '%s'. Only uniform buffers and loose data parameters are supported."), *(It.Key)));
				return false;
			}
		}

		return true;
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::Decals;
	}

	static const FShaderBindingLayout* GetShaderBindingLayout(const FShaderPermutationParameters& Parameters)
	{
		return RayTracing::GetShaderBindingLayout(Parameters.Platform);
	}

	void GetShaderBindings(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FViewInfo& View,
		FMeshDrawSingleShaderBindings& ShaderBindings) const
	{
		FMaterialShader::GetShaderBindings(Scene, FeatureLevel, MaterialRenderProxy, Material, ShaderBindings);

		// The scene uniform buffer (decal records) is bound by FRayTracingShaderCommand::SetRayTracingShaderBindings.
		ShaderBindings.Add(GetUniformBufferParameter<FViewUniformShaderParameters>(), View.ViewUniformBuffer);
		// Materials see the decal through the GetPrimitiveData override (DecalPrimitiveData.ush), not the primitive uniform buffer.
		ShaderBindings.Add(GetUniformBufferParameter<FPrimitiveUniformShaderParameters>(), GIdentityPrimitiveUniformBuffer);
	}
};

IMPLEMENT_RT_PAYLOAD_TYPE(ERayTracingPayloadType::Decals, 52);

IMPLEMENT_SHADER_TYPE(, FRayTracingDecalMaterialShader, TEXT("/Engine/Private/RayTracing/RayTracingDecalMaterialShader.usf"), TEXT("RayTracingDecalMaterialShader"), SF_RayCallable);

static bool DecalNeedsAnyHitShader(EBlendMode BlendMode)
{
	return BlendMode != BLEND_Opaque;
}

template<bool bUseAnyHitShader>
class TRayTracingDecalMaterial : public FMeshMaterialShader
{
	DECLARE_SHADER_TYPE(TRayTracingDecalMaterial, MeshMaterial);
public:
	TRayTracingDecalMaterial() = default;

	TRayTracingDecalMaterial(const FMeshMaterialShaderType::CompiledShaderInitializerType& Initializer)
		: FMeshMaterialShader(Initializer)
	{}

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		if (!PathTracing::ShouldCompilePathTracingShadersForProject(Parameters.Platform))
		{
			// this shader is currently only used by the path tracer
			return false;
		}
		if (!Parameters.VertexFactoryType->SupportsRayTracing())
		{
			// does the VF support ray tracing at all?
			return false;
		}
		if (Parameters.MaterialParameters.MaterialDomain != MD_DeferredDecal)
		{
			return false;
		}
		if (DecalNeedsAnyHitShader(Parameters.MaterialParameters.BlendMode) != bUseAnyHitShader)
		{
			// the anyhit permutation is only required if the material is masked or has a non-opaque blend mode
			return false;
		}

		return true;
	}

	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		check(Parameters.MaterialParameters.MaterialDomain == MD_DeferredDecal);

		FDecalBlendDesc DecalBlendDesc = DecalRendering::ComputeDecalBlendDesc(Parameters.Platform, Parameters.MaterialParameters);

		OutEnvironment.SetDefine(TEXT("DECAL_PAYLOAD_FLAGS"), CalculateDecalWriteFlags(DecalBlendDesc));
		OutEnvironment.SetDefine(TEXT("USE_MATERIAL_ANY_HIT_SHADER"), bUseAnyHitShader ? 1 : 0);
	}

	static bool ValidateCompiledResult(EShaderPlatform Platform, const FShaderParameterMap& ParameterMap, TArray<FString>& OutError)
	{
		if (ParameterMap.ContainsParameterAllocation(FSceneTextureUniformParameters::FTypeInfo::GetStructMetadata()->GetShaderVariableName()))
		{
			OutError.Add(TEXT("Ray tracing closest hit shaders cannot read from the SceneTexturesStruct."));
			return false;
		}

		for (const auto& It : ParameterMap.GetParameterMap())
		{
			const FParameterAllocation& ParamAllocation = It.Value;
			if (ParamAllocation.Type != EShaderParameterType::UniformBuffer
				&& ParamAllocation.Type != EShaderParameterType::LooseData)
			{
				OutError.Add(FString::Printf(TEXT("Invalid ray tracing shader parameter '%s'. Only uniform buffers and loose data parameters are supported."), *(It.Key)));
				return false;
			}
		}

		return true;
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::Decals;
	}

	static const FShaderBindingLayout* GetShaderBindingLayout(const FShaderPermutationParameters& Parameters)
	{
		return RayTracing::GetShaderBindingLayout(Parameters.Platform);
	}
};

using FRayTracingDecalMaterialCHS = TRayTracingDecalMaterial<false>;
using FRayTracingDecalMaterialCHS_AHS = TRayTracingDecalMaterial<true>;

IMPLEMENT_MATERIAL_SHADER_TYPE(template<>, FRayTracingDecalMaterialCHS, TEXT("/Engine/Private/RayTracing/RayTracingDecalMaterialShader.usf"), TEXT("closesthit=RayTracingDecalMaterialCHS"), SF_RayHitGroup);
IMPLEMENT_MATERIAL_SHADER_TYPE(template<>, FRayTracingDecalMaterialCHS_AHS, TEXT("/Engine/Private/RayTracing/RayTracingDecalMaterialShader.usf"), TEXT("closesthit=RayTracingDecalMaterialCHS anyhit=RayTracingDecalMaterialAHS"), SF_RayHitGroup);

FShaderType* GetRayTracingDecalMaterialShaderType(EBlendMode BlendMode)
{
	if (DecalNeedsAnyHitShader(BlendMode))
	{
		return &FRayTracingDecalMaterialCHS_AHS::GetStaticType();
	}
	else
	{
		return &FRayTracingDecalMaterialCHS::GetStaticType();
	}
}

class FDefaultOpaqueMeshDecalHitGroup : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDefaultOpaqueMeshDecalHitGroup)
	SHADER_USE_ROOT_PARAMETER_STRUCT(FDefaultOpaqueMeshDecalHitGroup, FGlobalShader)

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return PathTracing::ShouldCompilePathTracingShadersForProject(Parameters.Platform);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::Decals;
	}

	static const FShaderBindingLayout* GetShaderBindingLayout(const FShaderPermutationParameters& Parameters)
	{
		return RayTracing::GetShaderBindingLayout(Parameters.Platform);
	}

	using FParameters = FEmptyShaderParameters;
};

IMPLEMENT_SHADER_TYPE(, FDefaultOpaqueMeshDecalHitGroup, TEXT("/Engine/Private/RayTracing/RayTracingDefaultDecalHitShader.usf"), TEXT("closesthit=RayTracingDefaultOpaqueDecalMaterialCHS"), SF_RayHitGroup);

class FDefaultHiddenMeshDecalHitGroup : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDefaultHiddenMeshDecalHitGroup)
	SHADER_USE_ROOT_PARAMETER_STRUCT(FDefaultHiddenMeshDecalHitGroup, FGlobalShader)

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return PathTracing::ShouldCompilePathTracingShadersForProject(Parameters.Platform);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::Decals;
	}

	static const FShaderBindingLayout* GetShaderBindingLayout(const FShaderPermutationParameters& Parameters)
	{
		return RayTracing::GetShaderBindingLayout(Parameters.Platform);
	}

	using FParameters = FEmptyShaderParameters;
};

IMPLEMENT_SHADER_TYPE(, FDefaultHiddenMeshDecalHitGroup, TEXT("/Engine/Private/RayTracing/RayTracingDefaultDecalHitShader.usf"), TEXT("closesthit=RayTracingDefaultHiddenDecalMaterialCHS anyhit=RayTracingDefaultHiddenDecalMaterialAHS"), SF_RayHitGroup);

FRHIRayTracingShader* GetDefaultOpaqueMeshDecalHitShader(const FGlobalShaderMap* ShaderMap)
{
	return ShaderMap->GetShader<FDefaultOpaqueMeshDecalHitGroup>().GetRayTracingShader();
}

FRHIRayTracingShader* GetDefaultHiddenMeshDecalHitShader(const FGlobalShaderMap* ShaderMap)
{
	return ShaderMap->GetShader<FDefaultHiddenMeshDecalHitGroup>().GetRayTracingShader();
}

/** Creates the decal grid resources of the uniform buffer, the grid is filled later by AddRayTracingDecalPasses. */
static void CreateDecalGridResources(FRDGBuilder& GraphBuilder, uint32 NumDecals, FRayTracingDecals& OutParameters)
{
	auto PixelFormatFromMaximumValue = [](uint32 MaxValue) -> EPixelFormat
	{
		if (MaxValue <= MAX_uint8)
		{
			return EPixelFormat::PF_R8_UINT;
		}
		if (MaxValue <= MAX_uint16)
		{
			return EPixelFormat::PF_R16_UINT;
		}
		return EPixelFormat::PF_R32_UINT;
	};

	auto PixelFormatElementSize = [](EPixelFormat PixelFormat) -> size_t
	{
		switch (PixelFormat)
		{
			case EPixelFormat::PF_R8_UINT: return sizeof(uint8);
			case EPixelFormat::PF_R16_UINT: return sizeof(uint16);
			case EPixelFormat::PF_R32_UINT: return sizeof(uint32);
		}
		return 0;
	};

	// if we have some decals -- build a decal grid
	if (NumDecals > 0)
	{
		// A multiple of the thread group size, so that no thread group spans two clipmaps.
		const uint32 Resolution = FMath::DivideAndRoundUp(FMath::Clamp(CVarDecalGridResolution.GetValueOnRenderThread(), 1, 64), FRayTracingBuildDecalGridCS::ThreadGroupSize) * FRayTracingBuildDecalGridCS::ThreadGroupSize;
		const uint32 NumClipmaps = FMath::Clamp(CVarDecalGridNumClipmaps.GetValueOnRenderThread(), 1, 32);
		// The grid data holds MaxCount decal indices per cell. Keep it within the typed buffer element limit of the platform.
		const uint64 NumCells = uint64(Resolution) * Resolution * Resolution * NumClipmaps;
		const uint64 MaxCountForTypedBuffer = FMath::Max<uint64>(GRHIGlobals.MaxViewDimensionForTypedBuffer / NumCells, 1);
		const int32 RequestedMaxCount = FMath::Clamp(CVarDecalGridMaxCount.GetValueOnRenderThread(), 1, FMath::Min((int32)NumDecals, RAY_TRACING_DECAL_COUNT_MAXIMUM));
		const uint32 MaxCount = (uint32)FMath::Min<uint64>(RequestedMaxCount, MaxCountForTypedBuffer);
		OutParameters.GridResolution = Resolution;
		OutParameters.GridMaxCount = MaxCount;
		OutParameters.GridNumClipmaps = NumClipmaps;
		OutParameters.GridExtents = FMath::Clamp(CVarDecalGridExtents.GetValueOnRenderThread(), 16.0f, 16384.0f);
		
		FRDGTextureDesc DecalGridDesc = FRDGTextureDesc::Create3D(
			FIntVector(Resolution, Resolution, Resolution * OutParameters.GridNumClipmaps),
			PixelFormatFromMaximumValue(MaxCount),
			FClearValueBinding::None,
			TexCreate_ShaderResource | TexCreate_UAV);
		FRDGTexture* DecalGridTexture = GraphBuilder.CreateTexture(DecalGridDesc, TEXT("PathTracer.DecalGrid"), ERDGTextureFlags::None);

		// DecalGridData holds indices into the path tracer decal list, in [0, NumDecals - 1]
		EPixelFormat DecalGridDataFormat = PixelFormatFromMaximumValue(NumDecals - 1);
		size_t DecalGridDataNumBytes = PixelFormatElementSize(DecalGridDataFormat);
		FRDGBufferDesc DecalGridDataDesc = FRDGBufferDesc::CreateBufferDesc(DecalGridDataNumBytes, MaxCount * DecalGridDesc.Extent.X * DecalGridDesc.Extent.Y * DecalGridDesc.Depth);
		FRDGBuffer* DecalGridData = GraphBuilder.CreateBuffer(DecalGridDataDesc, TEXT("PathTracer.DecalGridData"));

		// hookup to the actual rendering pass
		OutParameters.Grid = DecalGridTexture;
		OutParameters.GridData = GraphBuilder.CreateSRV(DecalGridData, DecalGridDataFormat);
	}
	else
	{
		// light grid is not needed - just hookup dummy data

		FRDGBufferDesc DecalGridDataDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint8), 1);
		FRDGBuffer* DecalGridData = GraphBuilder.CreateBuffer(DecalGridDataDesc, TEXT("PathTracer.DecalGridData"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(DecalGridData, PF_R8_UINT), 0);

		OutParameters.GridResolution = 0;
		OutParameters.GridMaxCount = 0;
		OutParameters.GridNumClipmaps = 0;
		OutParameters.GridExtents = 0;
		OutParameters.Grid = GSystemTextures.GetVolumetricBlackUintDummy(GraphBuilder);
		OutParameters.GridData = GraphBuilder.CreateSRV(DecalGridData, PF_R8_UINT);
	}
}

static FRDGBufferSRVRef CreateDecalCallsSRV(FRDGBuilder& GraphBuilder, TConstArrayView<FUintVector2> InDecalCalls)
{
	// Zero sized buffers are not allowed
	const FUintVector2 Dummy(0, 0);
	TConstArrayView<FUintVector2> Data = InDecalCalls.IsEmpty() ? TConstArrayView<FUintVector2>(&Dummy, 1) : InDecalCalls;
	FRDGBufferRef Buffer = CreateStructuredBuffer(GraphBuilder, TEXT("PathTracer.DecalCalls"), sizeof(FUintVector2), Data.Num(), Data.GetData(), Data.Num() * sizeof(FUintVector2));
	return GraphBuilder.CreateSRV(Buffer);
}

TRDGUniformBufferRef<FRayTracingDecals> CreateNullRayTracingDecalsUniformBuffer(FRDGBuilder& GraphBuilder)
{
	auto* OutParameters = GraphBuilder.AllocParameters<FRayTracingDecals>();
	OutParameters->Count = 0;
	OutParameters->Calls = CreateDecalCallsSRV(GraphBuilder, {});
	CreateDecalGridResources(GraphBuilder, 0, *OutParameters);

	return GraphBuilder.CreateUniformBuffer(OutParameters);
}

void GatherRayTracingDecals(FScene const& InScene, FSceneView const* InView, const ERHIFeatureLevel::Type InFeatureLevel, const bool bInRequireCallableShader, FRayTracingDecalList& OutList)
{
	OutList.Materials.Reset();
	OutList.Decals.Reset();

	const FDecalSceneExtension* DecalExtension = InScene.GetExtensionPtr<FDecalSceneExtension>();
	if (!DecalExtension || DecalExtension->GetNumDecals() == 0)
	{
		return;
	}

	const EShaderPlatform ShaderPlatform = InScene.GetShaderPlatform();

	// One range of GPUScene instances per decal primitive (all its instances share material and sort order).
	struct FDecalRange
	{
		uint64 SortKey;
		uint32 FirstInstanceId;
		uint32 NumInstances;
		uint32 MaterialSlot;
	};
	TArray<FDecalRange> Ranges;
	Ranges.Reserve(DecalExtension->GetNumDecals());

	TMap<FMaterialRenderProxy const*, int32> MaterialToSlot;
	TArray<bool> MaterialHasShader;
	uint32 NumDecals = 0;

	for (const SceneData::FPrimitiveId PrimitiveId : DecalExtension->GetDecalPrimitives())
	{
		FPrimitiveSceneInfo const* PrimitiveSceneInfo = InScene.GetPrimitiveSceneInfo(PrimitiveId);
		if (!PrimitiveSceneInfo || (InView && !PrimitiveSceneInfo->Proxy->IsShown(InView)))
		{
			continue;
		}

		const FDecalPrimitiveData& DecalData = DecalExtension->GetDecalPrimitiveData(PrimitiveId);
		FMaterialRenderProxy const* MaterialProxy = DecalData.Material ? DecalData.Material->GetRenderProxy() : nullptr;
		if (!MaterialProxy)
		{
			continue;
		}

		// GPU-only instances (written by compute) are listed like CPU-built ones, their data is read from GPUScene.
		const int32 FirstInstanceId = PrimitiveSceneInfo->GetInstanceSceneDataOffset();
		// GPUScene holds no instance from MAX_INSTANCE_ID on, its uploads stop there too.
		const int32 NumInstances = FMath::Min(PrimitiveSceneInfo->GetNumInstanceSceneDataEntries(), int32(MAX_INSTANCE_ID) - FirstInstanceId);
		if (FirstInstanceId == INDEX_NONE || NumInstances <= 0)
		{
			continue;
		}

		// Sort key from a potentially incomplete material, as the raster passes.
		const FMaterial& IncompleteMaterial = MaterialProxy->GetIncompleteMaterialWithFallback(InFeatureLevel);
		const FDecalBlendDesc BlendDesc = DecalRendering::ComputeDecalBlendDesc(ShaderPlatform, IncompleteMaterial);
		const uint64 SortKey = FDecalSceneExtension::GetSortKey(DecalData.SortOrder, PrimitiveSceneInfo->PrimitiveComponentId, *MaterialProxy, BlendDesc);

		// The material that shades the decal, the fallback while the decal material compiles.
		FMaterialRenderProxy const* ShadingMaterialProxy = MaterialProxy;
		const FMaterial& ShadingMaterial = MaterialProxy->GetMaterialWithFallback(InFeatureLevel, ShadingMaterialProxy);

		int32 MaterialSlot = INDEX_NONE;
		if (int32 const* FoundSlot = MaterialToSlot.Find(ShadingMaterialProxy))
		{
			MaterialSlot = *FoundSlot;
		}
		else
		{
			bool bHasShader = true;
			if (bInRequireCallableShader)
			{
				FMaterialShaderMap const* MaterialShaderMap = ShadingMaterial.GetRenderingThreadShaderMap();
				bHasShader = MaterialShaderMap && MaterialShaderMap->GetShader<FRayTracingDecalMaterialShader>().IsValid();
			}
			MaterialSlot = OutList.Materials.Num();
			MaterialToSlot.Add(ShadingMaterialProxy, MaterialSlot);
			MaterialHasShader.Add(bHasShader);
			OutList.Materials.Add({ ShadingMaterialProxy, &ShadingMaterial });
		}

		if (!MaterialHasShader[MaterialSlot])
		{
			continue;
		}

		Ranges.Add({ SortKey, uint32(FirstInstanceId), uint32(NumInstances), uint32(MaterialSlot) });
		NumDecals += NumInstances;
	}

	// Drop materials without a callable shader and compact the slots.
	TArray<int32> SlotRemap;
	SlotRemap.SetNumUninitialized(OutList.Materials.Num());
	int32 NumSlots = 0;
	for (int32 Slot = 0; Slot < OutList.Materials.Num(); ++Slot)
	{
		SlotRemap[Slot] = MaterialHasShader[Slot] ? NumSlots : INDEX_NONE;
		if (MaterialHasShader[Slot])
		{
			OutList.Materials[NumSlots++] = OutList.Materials[Slot];
		}
	}
	OutList.Materials.SetNum(NumSlots);

	// Same order as the mesh decal passes: sort order, normal writers first, blend description, material, primitive, then
	// instance order inside a primitive. Stable, primitives with equal keys keep the extension order.
	Ranges.StableSort([](FDecalRange const& A, FDecalRange const& B)
	{
		return A.SortKey < B.SortKey;
	});

	OutList.Decals.Reserve(NumDecals);
	for (FDecalRange const& Range : Ranges)
	{
		const uint32 Slot = uint32(SlotRemap[Range.MaterialSlot]);
		for (uint32 Instance = 0; Instance < Range.NumInstances; ++Instance)
		{
			OutList.Decals.Add(FUintVector2(Range.FirstInstanceId + Instance, Slot));
		}
	}
}

TRDGUniformBufferRef<FRayTracingDecals> CreateRayTracingDecalData(FRDGBuilder& GraphBuilder, FScene& Scene, const FViewInfo& View, uint32 BaseCallableSlotIndex, uint32& OutNumCallableSlots)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreateRayTracingDecalData);

	// Decals come from the decal scene extension and GPUScene. The path tracer sees every decal shown in the view (no
	// frustum culling) in the decal sort order. Callable shader slots are per decal material, the callable shader reads
	// the decal (transform, colour, fades) from the record AddRayTracingDecalPasses resolves from GPUScene. Screen size and
	// lifetime fades are evaluated in that pass, so nothing in the list depends on the view but the IsShown filter.
	FRayTracingDecalList DecalList;
	GatherRayTracingDecals(Scene, &View, View.GetFeatureLevel(), true, DecalList);

	// The callable shaders read the view's records from the scene uniform buffer the shader binding layout binds when the
	// path tracer renders. Without the layout their shader records hold a scene uniform buffer created before the records.
	if (!DecalList.Decals.IsEmpty() && RayTracing::GetShaderBindingLayout(View.GetShaderPlatform()) == nullptr)
	{
		UE_CALL_ONCE([]()
		{
			UE_LOGF(LogRenderer, Warning, "The path tracer draws no projected decals without bindless ray tracing (BindlessConfiguration of the shader platform).");
		});
		DecalList.Materials.Reset();
		DecalList.Decals.Reset();
	}

	for (int32 Slot = 0; Slot < DecalList.Materials.Num(); ++Slot)
	{
		FRayTracingDecalList::FMaterialSlot const& MaterialSlot = DecalList.Materials[Slot];
		TShaderRef<FRayTracingDecalMaterialShader> CallableShader = MaterialSlot.Material->GetRenderingThreadShaderMap()->GetShader<FRayTracingDecalMaterialShader>();

		FRayTracingShaderCommand& Command = Scene.RayTracingSBT.CallableCommands.AddDefaulted_GetRef();
		Command.SetShader(CallableShader);
		Command.SlotInScene = BaseCallableSlotIndex + Slot;

		FMeshDrawSingleShaderBindings SingleShaderBindings = Command.ShaderBindings.GetSingleShaderBindings(SF_RayCallable);
		CallableShader->GetShaderBindings(&Scene, Scene.GetFeatureLevel(), *MaterialSlot.MaterialProxy, *MaterialSlot.Material, View, SingleShaderBindings);
	}
	// The caller reserves exactly these slots in the shader binding table. The slot count depends on the number of
	// decal materials only, never on the number of decals or instances (batched decal primitives hold many decals), so
	// every decal call below indexes a reserved slot.
	OutNumCallableSlots = DecalList.Materials.Num();

	// Absolute callable slots for the shaders.
	for (FUintVector2& DecalCall : DecalList.Decals)
	{
		check(DecalCall.Y < OutNumCallableSlots);
		DecalCall.Y += BaseCallableSlotIndex;
	}

	const uint32 NumDecals = DecalList.Decals.Num();
	auto* OutParameters = GraphBuilder.AllocParameters<FRayTracingDecals>();
	OutParameters->Count = NumDecals;
	OutParameters->Calls = CreateDecalCallsSRV(GraphBuilder, DecalList.Decals);

	// The grid is filled from GPUScene when the path tracer renders the view (AddRayTracingDecalPasses), after this
	// frame's GPUScene uploads and compute instance writes.
	CreateDecalGridResources(GraphBuilder, NumDecals, *OutParameters);

	return GraphBuilder.CreateUniformBuffer(OutParameters);
}

/** Fills the decal grid and the decal records from GPUScene. Returns true when the records were published in the scene uniform buffer. */
static bool AddRayTracingDecalPasses(FRDGBuilder& GraphBuilder, FViewInfo const& View)
{
	if (!View.RayTracingDecalUniformBuffer)
	{
		return false;
	}

	FRayTracingDecals const& Parameters = *View.RayTracingDecalUniformBuffer->GetContents();
	const uint32 NumDecals = Parameters.Count;
	if (NumDecals == 0 || Parameters.GridResolution == 0)
	{
		return false;
	}

	RDG_EVENT_SCOPE(GraphBuilder, "PathTracer Decals");

	// Bounds and translated world to decal transforms of the grid build, from GPUScene.
	FRDGBufferRef DecalsBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FRayTracingDecal), NumDecals), TEXT("PathTracer.DecalsBuffer"));
	// The decals resolved for the callable shaders, which run once per shaded point and overlapping decal.
	FRDGBufferRef DecalRecords = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(NumDecals * sizeof(FRayTracingDecalRecord)), TEXT("PathTracer.DecalRecords"));
	{
		const FDFVector3 PreViewTranslation(View.ViewMatrices.GetPreViewTranslation());

		auto* PassParameters = GraphBuilder.AllocParameters<FRayTracingBuildDecalListCS::FParameters>();
		PassParameters->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
		// The view, for the screen size fade.
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->DecalCalls = Parameters.Calls;
		PassParameters->NumDecals = NumDecals;
		PassParameters->PreViewTranslationHigh = PreViewTranslation.High;
		PassParameters->PreViewTranslationLow = PreViewTranslation.Low;
		PassParameters->RWSceneDecals = GraphBuilder.CreateUAV(DecalsBuffer);
		PassParameters->RWDecalRecords = GraphBuilder.CreateUAV(DecalRecords);

		TShaderMapRef<FRayTracingBuildDecalListCS> ComputeShader(View.ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("Decals From GPUScene (%u decals)", NumDecals),
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(NumDecals, FRayTracingBuildDecalListCS::ThreadGroupSize));

		FPathTracingDecalSceneParameters SceneParameters;
		SceneParameters.Records = GraphBuilder.CreateSRV(DecalRecords);
		View.GetSceneUniforms().Set(SceneUB::PathTracingDecals, SceneParameters);
	}

	{
		FRDGTextureRef DecalGridTexture = Parameters.Grid;
		FRDGBufferRef DecalGridData = Parameters.GridData->GetParent();
		const EPixelFormat DecalGridDataFormat = Parameters.GridData->Desc.Format;
		const FIntVector GridSize(DecalGridTexture->Desc.Extent.X, DecalGridTexture->Desc.Extent.Y, DecalGridTexture->Desc.Depth);

		auto* PassParameters = GraphBuilder.AllocParameters<FRayTracingBuildDecalGridCS::FParameters>();
		PassParameters->RWDecalGrid = GraphBuilder.CreateUAV(DecalGridTexture);
		PassParameters->RWDecalGridData = GraphBuilder.CreateUAV(DecalGridData, DecalGridDataFormat);
		PassParameters->SceneDecals = GraphBuilder.CreateSRV(DecalsBuffer);
		PassParameters->SceneDecalCount = NumDecals;
		PassParameters->DecalGridResolution = Parameters.GridResolution;
		PassParameters->DecalGridMaxCount = Parameters.GridMaxCount;
		PassParameters->DecalGridNumClipmaps = Parameters.GridNumClipmaps;
		PassParameters->DecalGridExtents = Parameters.GridExtents;

		TShaderMapRef<FRayTracingBuildDecalGridCS> ComputeShader(View.ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("Decal Grid Create (%u decals) (%dx%dx%d)", NumDecals, GridSize.X, GridSize.Y, GridSize.Z),
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(GridSize, FIntVector(FRayTracingBuildDecalGridCS::ThreadGroupSize)));
	}

	return true;
}

FScopedRayTracingDecals::FScopedRayTracingDecals(FRDGBuilder& InGraphBuilder, FViewInfo const& InView)
	: GraphBuilder(InGraphBuilder)
	, View(InView)
{
	// The path tracing passes of every GPU read the decal data.
	RDG_GPU_MASK_SCOPE(GraphBuilder, FRHIGPUMask::All());
	bPublishedRecords = AddRayTracingDecalPasses(GraphBuilder, View);
}

FScopedRayTracingDecals::~FScopedRayTracingDecals()
{
	if (!bPublishedRecords)
	{
		return;
	}

	// The scene uniform buffer is shared by the views and the later passes of the frame. Leaving the records in it would
	// make every later pass that binds it depend on the decal record pass, also once the path tracer has converged and
	// adds no more sample passes.
	FPathTracingDecalSceneParameters DefaultSceneParameters;
	GetDefaultPathTracingDecalSceneParameters(DefaultSceneParameters, GraphBuilder);
	View.GetSceneUniforms().Set(SceneUB::PathTracingDecals, DefaultSceneParameters);
}

#endif // RHI_RAYTRACING

static void GetDefaultPathTracingDecalSceneParameters(FPathTracingDecalSceneParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	OutParameters.Records = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultByteAddressBuffer(GraphBuilder, sizeof(uint32)));
}

// Registered on every platform, see the declaration.
IMPLEMENT_SCENE_UB_STRUCT(FPathTracingDecalSceneParameters, PathTracingDecals, GetDefaultPathTracingDecalSceneParameters);