// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalFogVolumeRendering.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/LightingShowFlags.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RHIStaticStates.h"
#include "ScenePrivate.h"
#include "DirectionalLightSceneExtension.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "RendererUtils.h"
#include "ScreenPass.h"
#include "LocalFogVolumeSceneProxy.h"
#include "LocalFogVolumeDefinitions.h"
#include "MobileFogRendering.h"
#include "PixelShaderUtils.h"
#include "StateStream/LocalFogVolumeStateStream.h"
#include "StateStream/RenderStateStreamConsumer.h"
#include "StateStream/StateStreamRenderInterface.h"
#include "StateStream/StateStreamSceneExtension.h"


// The runtime ON/OFF toggle
static TAutoConsoleVariable<int32> CVarLocalFogVolume(
	TEXT("r.LocalFogVolume"), 1,
	TEXT("Project settings enabling the rendering of Local Fog Volumes."),
	ECVF_RenderThreadSafe);

// The project setting (disable runtime and shader code)
static TAutoConsoleVariable<int32> CVarSupportLocalFogVolumes(
	TEXT("r.SupportLocalFogVolumes"),
	1,
	TEXT("Enables local fog volume rendering and shader code."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeRenderDuringHeightFogPass(
	TEXT("r.LocalFogVolume.RenderDuringHeightFogPass"), 0,
	TEXT("LocalFogVolume are going to be rendered during the height fog pass, skipping the tiled rendering pass specific to them. Only work on the non mobile path as an experiment."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeRenderIntoVolumetricFog(
	TEXT("r.LocalFogVolume.RenderIntoVolumetricFog"), 1,
	TEXT("Enables the voxelization of local fog volumes into the volumetric fog rendering system. Otherwise, local fog volumes will remain isolated."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarLocalFogVolumeMaxDensityIntoVolumetricFog(
	TEXT("r.LocalFogVolume.MaxDensityIntoVolumetricFog"), 0.01f,
	TEXT("LocalFogVolume height fog mode can become exponentially dense in the bottom part. VolumetricFog temporal reprojection then can leak du to high density. Clamping density is a way to get that visual artefact under control."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeApplyOnTranslucent(
	TEXT("r.LocalFogVolume.ApplyOnTranslucent"), 0,
	TEXT("Project settings enabling the sampling of local fog volumes on translucent elements."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeTilePixelSize(
	TEXT("r.LocalFogVolume.TilePixelSize"), 128,
	TEXT("Tile size on screen in pixel at which we cull the local fog volumes."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeTileMaxInstanceCount(
	TEXT("r.LocalFogVolume.TileMaxInstanceCount"), 32,
	TEXT("Maximum number of local fog volumes to account for per view (and per tile or consistency)."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeTileCullingUseAsync(
	TEXT("r.LocalFogVolume.TileCullingUseAsync"), 1,
	TEXT("Enables running the culling process on the async compute pipe."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeTileDebug(
	TEXT("r.LocalFogVolume.TileDebug"), 0,
	TEXT("Debug the tiled rendering data complexity. 1: show per tile LFV count as color ; 2: same as one but also show the effect of pixel discard/clipping."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarLocalFogVolumeGlobalStartDistance(
	TEXT("r.LocalFogVolume.GlobalStartDistance"), 1000.0f,
	TEXT("The start distance in centimeter from which local fog volumes starts to appear. Default to 10 meters. This will push away from the camera all the local fog volume visibility independenly of their own start distance."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeUseHZB(
	TEXT("r.LocalFogVolume.UseHZB"), 1,
	TEXT("Enables the use of the HZB to cull local fog volumes away.\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarLocalFogVolumeHalfResolution(
	TEXT("r.LocalFogVolume.HalfResolution"), 0,
	TEXT("Enables half resolution rendering of local fog volumes with an upsampling to full resolution later. Only works for the mobile path for now.\n"),
	ECVF_RenderThreadSafe);

// Example of tile setup
//  - 1920x1080 => 15x9 tiles
//  - Allowing max 32 volumes at once => culling list buffer = 15 * 9 * 32 * 1 byte = 4320 bytes = 4.3KB

static uint32 GetLocalFogVolumeTilePixelSize()
{
	return FMath::Max(8u, FMath::Min(512u, (uint32)CVarLocalFogVolumeTilePixelSize.GetValueOnRenderThread()));
}

static bool GetLocalFogVolumeTileCullingUseAsync()
{
	return GSupportsEfficientAsyncCompute && CVarLocalFogVolumeTileCullingUseAsync.GetValueOnRenderThread() > 0;
}

static float GetLocalFogVolumeMaxDensityIntoVolumetricFog()
{
	return FMath::Max(0.0f, CVarLocalFogVolumeMaxDensityIntoVolumetricFog.GetValueOnRenderThread());
}

// Whether the instance data is bound as a real uniform block, see UB_UNIFORM_BLOCK_DECL.
static bool UseLocalFogVolumeInstanceUniformBlock(EShaderPlatform ShaderPlatform)
{
	return FDataDrivenShaderPlatformInfo::GetSupportsUniformBufferObjects(ShaderPlatform);
}

static TAutoConsoleVariable<int32> CVarLocalFogVolumeViewFrustumCulling(
	TEXT("r.LocalFogVolume.ViewFrustumCulling"), 1,
	TEXT("Cull the local fog volumes against the view frustum on the CPU, with the same bounding sphere as the GPU tile culling. Views without any visible volume then skip the local fog volume passes and permutations."),
	ECVF_RenderThreadSafe);

static uint32 GetLocalFogVolumeTileMaxInstanceCount(EShaderPlatform ShaderPlatform)
{
	static_assert(LOCAL_FOG_VOLUME_MAX_UBO_INSTANCE_COUNT <= LOCAL_FOG_VOLUME_MAX_INSTANCE_COUNT && LOCAL_FOG_VOLUME_MAX_INSTANCE_COUNT <= 256);
	const uint32 MaxInstanceCount = UseLocalFogVolumeInstanceUniformBlock(ShaderPlatform) ? LOCAL_FOG_VOLUME_MAX_UBO_INSTANCE_COUNT : LOCAL_FOG_VOLUME_MAX_INSTANCE_COUNT;
	return FMath::Max(1u, FMath::Min(MaxInstanceCount, (uint32)CVarLocalFogVolumeTileMaxInstanceCount.GetValueOnRenderThread()));
}

int32 GetLocalFogVolumeTileDebugMode(const FEngineShowFlags& EngineShowFlags)
{
	return EngineShowFlags.As<FVisualizeShowFlags>().VisualizeLocalFogVolumes ? 2 : FMath::Clamp(CVarLocalFogVolumeTileDebug.GetValueOnAnyThread(), 0, 2);
}

bool ProjectSupportsLocalFogVolumes()
{
	// Read-only, so any thread can read it, e.g. the game thread creating the scene extensions.
	return CVarSupportLocalFogVolumes.GetValueOnAnyThread() > 0;
}

bool ShouldRenderLocalFogVolume(const FScene* Scene, const FSceneViewFamily& SceneViewFamily)
{
	const FEngineShowFlags& EngineShowFlags = SceneViewFamily.EngineShowFlags;
	if (Scene && Scene->GetExtension<FLocalFogVolumeSceneExtension>().HasAnyLocalFogVolume() && EngineShowFlags.As<FLightingShowFlags>().Fog && !SceneViewFamily.UseDebugViewPS())
	{
		return ProjectSupportsLocalFogVolumes() && (CVarLocalFogVolume.GetValueOnRenderThread() > 0);
	}
	return false;
}

bool ShouldRenderLocalFogVolumeDuringHeightFogPass(const FScene* Scene, const FSceneViewFamily& SceneViewFamily)
{
	if (ShouldRenderLocalFogVolume(Scene, SceneViewFamily))
	{
		return CVarLocalFogVolumeRenderDuringHeightFogPass.GetValueOnRenderThread() > 0;
	}
	return false;
}

bool ShouldRenderLocalFogVolumeInVolumetricFog(const FScene* Scene, const FSceneViewFamily& SceneViewFamily, bool bShouldRenderVolumetricFog)
{
	if (ShouldRenderLocalFogVolume(Scene, SceneViewFamily) && bShouldRenderVolumetricFog)
	{
		return CVarLocalFogVolumeRenderIntoVolumetricFog.GetValueOnRenderThread() > 0;
	}
	return false;
}


float GetLocalFogVolumeGlobalStartDistance()
{
	return FMath::Max(10.0f, CVarLocalFogVolumeGlobalStartDistance.GetValueOnRenderThread());
}

float GetLocalFogVolumeViewStartDistance(const FViewInfo& View)
{
	const float FinalStartDistance = FMath::Max(GetLocalFogVolumeGlobalStartDistance(), View.LocalFogVolumeViewData.DepthBoundStartDistance);
	return FinalStartDistance;
}

bool IsLocalFogVolumeHalfResolution()
{
	return CVarLocalFogVolumeHalfResolution.GetValueOnRenderThread() > 0;
}

DECLARE_GPU_STAT(LocalFogVolumeVolumes);

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FLocalFogVolumeUniformParameters, "LocalFogVolumeUB");

static_assert(sizeof(FLocalFogVolumeGPUInstanceData) == LOCAL_FOG_VOLUME_INSTANCE_FLOAT4_COUNT * sizeof(FVector4f));
static_assert(LOCAL_FOG_VOLUME_MAX_UBO_INSTANCE_COUNT * LOCAL_FOG_VOLUME_INSTANCE_FLOAT4_COUNT == 448, "Must match the LocalFogVolumeInstances uniform block size.");

// The view of a real uniform block must cover its full declared size; the StructuredBuffer fallback only needs the instances.
static FRDGBufferSRVRef CreateLocalFogVolumeInstanceUniformBlock(FRDGBuilder& GraphBuilder, const FLocalFogVolumeGPUInstanceData* InstanceData, uint32 InstanceCount, bool bFullUniformBlock)
{
	check(InstanceCount > 0 && InstanceCount <= (bFullUniformBlock ? LOCAL_FOG_VOLUME_MAX_UBO_INSTANCE_COUNT : LOCAL_FOG_VOLUME_MAX_INSTANCE_COUNT));
	const uint32 BufferInstanceCount = bFullUniformBlock ? LOCAL_FOG_VOLUME_MAX_UBO_INSTANCE_COUNT : InstanceCount;
	FRDGBufferDesc Desc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), BufferInstanceCount * LOCAL_FOG_VOLUME_INSTANCE_FLOAT4_COUNT);
	Desc.Usage |= EBufferUsageFlags::UniformBuffer;
	FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(Desc, TEXT("LocalFogVolume.GPUInstanceData"));
	GraphBuilder.QueueBufferUpload(Buffer, InstanceData, sizeof(FLocalFogVolumeGPUInstanceData) * InstanceCount, ERDGInitialDataFlags::NoCopy);
	return GraphBuilder.CreateSRV(Buffer);
}

static FRDGBufferSRVRef CreateDummyLocalFogVolumeInstanceUniformBlock(FRDGBuilder& GraphBuilder)
{
	static FLocalFogVolumeGPUInstanceData DummyData;	// Static data so ERDGInitialDataFlags::NoCopy can be used.
	// Full size, so the dummy is valid for both uniform block forms without knowing the shader platform.
	return CreateLocalFogVolumeInstanceUniformBlock(GraphBuilder, &DummyData, 1, true);
}

void SetDummyLocalFogVolumeUniformParametersStruct(FRDGBuilder& GraphBuilder, FLocalFogVolumeUniformParameters& UniformParametersStruct)
{
	UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTileDataTextureResolution = FUintVector2(1, 1);
	UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeInstanceCount = 0;
	UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTilePixelSize = GetLocalFogVolumeTilePixelSize();
	UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeMaxDensityIntoVolumetricFog = GetLocalFogVolumeMaxDensityIntoVolumetricFog();
	UniformParametersStruct.LocalFogVolumeCommon.ShouldRenderLocalFogVolumeInVolumetricFog = 0;
	UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor = FVector3f::Zero();
	UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightDirection = FVector3f::Zero();
	UniformParametersStruct.LocalFogVolumeCommon.GlobalStartDistance = 0.0f;
	UniformParametersStruct.LocalFogVolumeCommon.HalfResTextureSizeAndInvSize = FVector4f(1.0f, 1.0f, 1.0f, 1.0f);

	UniformParametersStruct.LocalFogVolumeTileDataTexture = GraphBuilder.CreateSRV(GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder));
	UniformParametersStruct.LocalFogVolumeInstances = CreateDummyLocalFogVolumeInstanceUniformBlock(GraphBuilder);
}

void SetDummyLocalFogVolumeForView(FRDGBuilder& GraphBuilder, FViewInfo& View)
{
	View.LocalFogVolumeViewData.GPUInstanceCount			= 0;
	View.LocalFogVolumeViewData.DepthBoundStartDistance		= FLT_MAX;

	View.LocalFogVolumeViewData.GPUInstanceDataBufferSRV = CreateDummyLocalFogVolumeInstanceUniformBlock(GraphBuilder);
	View.LocalFogVolumeViewData.GPUInstanceDataBuffer = View.LocalFogVolumeViewData.GPUInstanceDataBufferSRV->GetParent();

	static FVector4f DummyCullingData(EForceInit::ForceInitToZero);
	View.LocalFogVolumeViewData.GPUInstanceCullingDataBuffer	= CreateVertexBuffer(GraphBuilder, TEXT("DUMMYLocalFogVolumeGPUInstanceCullingDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), 1), &DummyCullingData, sizeof(FVector4f) * 1, ERDGInitialDataFlags::NoCopy);
	View.LocalFogVolumeViewData.GPUInstanceCullingDataBufferSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.GPUInstanceCullingDataBuffer, PF_A32B32G32R32F);

	View.LocalFogVolumeViewData.TileDataTextureArray			= GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder);
	View.LocalFogVolumeViewData.TileDataTextureArraySRV			= GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.TileDataTextureArray);
	View.LocalFogVolumeViewData.TileDataTextureArrayUAV			= nullptr;	// Should never be written by culling passes if there are no instances.

	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTileDataTextureResolution	= FUintVector2(1, 1);
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeInstanceCount				= View.LocalFogVolumeViewData.GPUInstanceCount;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTilePixelSize				= GetLocalFogVolumeTilePixelSize();
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeMaxDensityIntoVolumetricFog	= GetLocalFogVolumeMaxDensityIntoVolumetricFog();
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.ShouldRenderLocalFogVolumeInVolumetricFog	= 0;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeInstances											= View.LocalFogVolumeViewData.GPUInstanceDataBufferSRV;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor						= FVector3f::Zero();
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightDirection					= FVector3f::Zero();
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.GlobalStartDistance						= 0.0f;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.HalfResTextureSizeAndInvSize				= FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeTileDataTexture									= View.LocalFogVolumeViewData.TileDataTextureArraySRV;
	View.LocalFogVolumeViewData.UniformBuffer																			= GraphBuilder.CreateUniformBuffer(&View.LocalFogVolumeViewData.UniformParametersStruct);

	// This buffer must remain a basic vertex buffer for mobile to be able to read it from vertex shader
	View.LocalFogVolumeViewData.GPUTileDataBuffer		= CreateVertexBuffer(
		GraphBuilder, TEXT("LocalFogVolume.GPUTileDataBuffer"), FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1 * 1 * LFV_TILE_DATA_BUFFER_STRIDE), nullptr, 0);
	View.LocalFogVolumeViewData.GPUTileDataBufferSRV	= GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.GPUTileDataBuffer, PF_R32_UINT);
	View.LocalFogVolumeViewData.GPUTileDataBufferUAV	= nullptr;	// Should never be written by culling passes if there are no instances.

	View.LocalFogVolumeViewData.GPUTileDrawIndirectBuffer	= GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(), TEXT("LocalFogVolume.DispatchIndirectBuffer"));
	View.LocalFogVolumeViewData.GPUTileDrawIndirectBufferUAV= nullptr;

	View.LocalFogVolumeViewData.bUseHalfResLocalFogVolume = false;
	View.LocalFogVolumeViewData.HalfResLocalFogVolumeView = GSystemTextures.GetBlackAlphaOneDummy(GraphBuilder);
	View.LocalFogVolumeViewData.HalfResLocalFogVolumeViewSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.HalfResLocalFogVolumeView);
	View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth = GSystemTextures.GetBlackDummy(GraphBuilder);
	View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepthSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth);
}

void SetDummyLocalFogVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& Views)
{
	for (FViewInfo& View : Views)
	{
		SetDummyLocalFogVolumeForView(GraphBuilder, View);
	}
}

void SetDummyLocalFogVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo*>& Views)
{
	for (FViewInfo* View : Views)
	{
		SetDummyLocalFogVolumeForView(GraphBuilder, *View);
	}
}


/*=============================================================================
	FScene functions
=============================================================================*/

IMPLEMENT_SCENE_EXTENSION(FLocalFogVolumeSceneExtension);

using FLocalFogVolumeEntity = UE::StateStream::LocalFogVolume::FEntity;
using FLocalFogVolumeContext = UE::StateStream::TRenderConsumerContext<FLocalFogVolumeEntity>;
using FLocalFogVolumeParameters = UE::StateStream::LocalFogVolume::FParametersComponent;
using FLocalFogVolumeTransform = UE::StateStream::LocalFogVolume::FTransformComponent;

void FLocalFogVolumeSceneExtension::InitExtension(FScene& InScene)
{
	if (FStateStreamSceneExtension* StateStreamExtension = InScene.GetExtensionPtr<FStateStreamSceneExtension>())
	{
		StateStreamExtension->AddStateStreams<FLocalFogVolumeEntity>();
	}
}

void FLocalFogVolumeSceneExtension::UpdateSceneLocalFogVolumes()
{
	UE::StateStream::FRenderStateStreamConsumer* Consumer = UE::StateStream::GetRenderConsumer(&Scene);
	if (!Consumer)
	{
		return;
	}

	Consumer->ForeachDeletedEntities([this, Consumer](const FLocalFogVolumeEntity&, const FLocalFogVolumeContext& Context)
	{
		const int32 Id = Context.SceneDataId;
		// Never added (created and deleted within one window).
		if (Id == INDEX_NONE)
		{
			return;
		}
		LocalFogVolumes.RemoveAt(Id);
		// Its id is freed: a stale binding would hide a recreated entity from the created walk.
		Consumer->RemoveRenderData<FLocalFogVolumeEntity>(Context.EntityIndex);
	});

	// Created walks only report unbound entities, so each volume is added once.
	Consumer->ForeachCreatedEntities([this, Consumer](const FLocalFogVolumeEntity&, const FLocalFogVolumeContext& Context)
	{
		if (Context.bIsDeleted)
		{
			return;
		}
		FLocalFogVolumeParameters Parameters;
		FLocalFogVolumeTransform Transform;
		const bool bHasParameters = Consumer->ExtractComponentData<FLocalFogVolumeEntity>(Context.EntityIndex, Parameters);
		const bool bHasTransform = Consumer->ExtractComponentData<FLocalFogVolumeEntity>(Context.EntityIndex, Transform);
		if (!ensureMsgf(bHasParameters && bHasTransform, TEXT("A local fog volume entity was created without its parameters or transform")))
		{
			return;
		}
		Consumer->AddRenderData<FLocalFogVolumeEntity>(Context.EntityIndex, LocalFogVolumes.Emplace(Parameters, Transform.Transform));
	});

	// Dirty walks only report bound entities, with the values interpolated for this frame.
	Consumer->ForeachDirtyComponents([this](const FLocalFogVolumeParameters& ComponentData, const FLocalFogVolumeContext& Context)
	{
		LocalFogVolumes[Context.SceneDataId].SetParameters(ComponentData);
	});
	Consumer->ForeachDirtyComponents([this](const FLocalFogVolumeTransform& ComponentData, const FLocalFogVolumeContext& Context)
	{
		LocalFogVolumes[Context.SceneDataId].SetTransform(ComponentData.Transform);
	});
}

/*=============================================================================
	Local height fog tiled culling
=============================================================================*/


class FLocalFogVolumeTiledCullingCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLocalFogVolumeTiledCullingCS);
	SHADER_USE_PARAMETER_STRUCT(FLocalFogVolumeTiledCullingCS, FGlobalShader);

	class FUseHZB : SHADER_PERMUTATION_BOOL("USE_HZB");
	using FPermutationDomain = TShaderPermutationDomain<FUseHZB>;

public:
	const static uint32 GroupSize = 8;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FLocalFogVolumeCommonParameters, LFV)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<uint>, LocalFogVolumeTileDataTextureUAV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, LocalFogVolumeCullingDataBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, TileDataBufferUAV)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, TileDrawIndirectBufferUAV)
		SHADER_PARAMETER_STRUCT_INCLUDE(FHZBParameters, HZBParameters)
		SHADER_PARAMETER(FVector2f, ViewToTileSpaceRatio)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
	}
};
IMPLEMENT_GLOBAL_SHADER(FLocalFogVolumeTiledCullingCS, "/Engine/Private/LocalFogVolumes/LocalFogVolumeTiledCulling.usf", "LocalFogVolumeTiledCullingCS", SF_Compute);

static void LocalFogVolumeViewTiledCullingPass(FViewInfo& View, FRDGBuilder& GraphBuilder)
{
	check(View.LocalFogVolumeViewData.GPUInstanceCount > 0);
	FIntVector TileDataTextureSize = View.LocalFogVolumeViewData.TileDataTextureArray->Desc.GetSize();

	FLocalFogVolumeTiledCullingCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FLocalFogVolumeTiledCullingCS::FParameters>();
	PassParameters->View								= View.ViewUniformBuffer;
	PassParameters->LFV									= View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon;
	PassParameters->LocalFogVolumeCullingDataBuffer		= View.LocalFogVolumeViewData.GPUInstanceCullingDataBufferSRV;
	PassParameters->LocalFogVolumeTileDataTextureUAV	= View.LocalFogVolumeViewData.TileDataTextureArrayUAV;
	PassParameters->TileDataBufferUAV					= View.LocalFogVolumeViewData.GPUTileDataBufferUAV;
	PassParameters->TileDrawIndirectBufferUAV			= View.LocalFogVolumeViewData.GPUTileDrawIndirectBufferUAV;
	PassParameters->HZBParameters 						= GetHZBParameters(GraphBuilder, View, EHZBType::FurthestHZB);

	float TileCoveredResolutionX = View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTilePixelSize * View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTileDataTextureResolution.X;
	float TileCoveredResolutionY = View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTilePixelSize * View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTileDataTextureResolution.Y;
	PassParameters->ViewToTileSpaceRatio = FVector2f(TileCoveredResolutionX * View.CachedViewUniformShaderParameters->ViewSizeAndInvSize.Z, TileCoveredResolutionY * View.CachedViewUniformShaderParameters->ViewSizeAndInvSize.W);
 
	ERDGPassFlags PassFlag = GetLocalFogVolumeTileCullingUseAsync() ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;

	TileDataTextureSize.Z = 1;
	const FIntVector NumGroups = FIntVector::DivideAndRoundUp(TileDataTextureSize, FLocalFogVolumeTiledCullingCS::GroupSize);

	
	FLocalFogVolumeTiledCullingCS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FLocalFogVolumeTiledCullingCS::FUseHZB>(IsHZBValid(View, EHZBType::FurthestHZB) && CVarLocalFogVolumeUseHZB.GetValueOnRenderThread());
	TShaderMapRef<FLocalFogVolumeTiledCullingCS> ComputeShader(View.ShaderMap, PermutationVector);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("LocalFogVolume.TiledCulling"), PassFlag, ComputeShader, PassParameters, NumGroups);
}


/*=============================================================================
	Local height fog rendering common function
=============================================================================*/

// This is view data because the transform is expressed in translated world space
void GetLocalFogVolumeViewSortingData(const FScene* Scene, const FViewInfo& View, FRDGBuilder& GraphBuilder, FLocalFogVolumeSortingData& Out)
{
	const TSparseArray<FLocalFogVolumeSceneProxy>& LocalFogVolumes = Scene->GetExtension<FLocalFogVolumeSceneExtension>().GetLocalFogVolumes();
	check(LocalFogVolumes.Num() > 0); // We should not get there if there is not any local fog volume.

	Out.LocalFogVolumeInstanceCount = LocalFogVolumes.Num();
	Out.LocalFogVolumeInstanceCountFinal = 0;
	Out.LocalFogVolumeGPUInstanceData = (FLocalFogVolumeGPUInstanceData*)GraphBuilder.Alloc(sizeof(FLocalFogVolumeGPUInstanceData) * Out.LocalFogVolumeInstanceCount, 16);
	Out.LocalFogVolumeCenterPos = (FVector*)GraphBuilder.Alloc(sizeof(FVector) * Out.LocalFogVolumeInstanceCount, 16);
	Out.LocalFogVolumeStartDistanceAndUniformScale = (FVector2f*)GraphBuilder.Alloc(sizeof(FVector2f) * Out.LocalFogVolumeInstanceCount, 16);
	Out.LocalFogVolumeSortKeys.SetNumUninitialized(Out.LocalFogVolumeInstanceCount);
	const bool bViewFrustumCulling = CVarLocalFogVolumeViewFrustumCulling.GetValueOnRenderThread() > 0;
	// Built from the current projection like the GPU tile culling: with the temporal AA jitter, and without the far plane a scene capture's max view distance adds to View.ViewFrustum.
	FConvexVolume CullingFrustum;
	if (bViewFrustumCulling)
	{
		GetViewFrustumBounds(CullingFrustum, View.ViewMatrices.GetWorldToClip(), false);
	}
	for (const FLocalFogVolumeSceneProxy& LHF : LocalFogVolumes)
	{
		if ((LHF.RadialFogExtinction <= 0.0f && LHF.HeightFogExtinction <= 0.0f) || !(LHF.FogUniformScale > 0.0f))
		{
			continue; // this volume will never be visible
		}

		// Same bounding sphere as the GPU tile culling (LocalFogVolumeTiledCulling.usf): a volume outside the view frustum touches no tile.
		// Views without any visible volume then skip the half resolution pass and the local fog volume permutation of the height fog.
		if (bViewFrustumCulling && !CullingFrustum.IntersectSphere(LHF.FogTransform.GetTranslation(), LHF.FogUniformScale))
		{
			continue;
		}

		FLocalFogVolumeGPUInstanceData* LocalFogVolumeGPUInstanceDataIt = &Out.LocalFogVolumeGPUInstanceData[Out.LocalFogVolumeInstanceCountFinal];

		// Falloff needs to be made safe in order to avoid artifact when the camera is looking toward the horizon at the level of the offset.
		const float SafeFalloffThreshold = 1.0f;
		const float FalloffScaleUI = 0.01f;
		const float SafeFallOff = FMath::Max(LHF.HeightFogFalloff, SafeFalloffThreshold) * FalloffScaleUI;

		FTransform RotationScaleMatrix = LHF.FogTransform;
		RotationScaleMatrix.SetTranslation(FVector::ZeroVector);
		FMatrix44f InvTransform = FMatrix44f(RotationScaleMatrix.ToMatrixWithScale().Inverse());

		FVector3f XVec(InvTransform.M[0][0], InvTransform.M[0][1], InvTransform.M[0][2]);
		FVector3f YVec(InvTransform.M[1][0], InvTransform.M[1][1], InvTransform.M[1][2]);
		FVector3f TranslatedWorldPosition(View.ViewMatrices.GetPreViewTranslation() + LHF.FogTransform.GetTranslation());

		// Normalization requires small tolerance for large volumes.
		const float NormalizeTolerance = 1.e-32f;
		XVec.Normalize(NormalizeTolerance);
		YVec.Normalize(NormalizeTolerance);

		auto AsUint32 = [](float X)
		{
			union { float F; uint32 U; } FU = { X };
			return FU.U;
		};

		// Rows of the inverse rotation, scaled to the unit sphere space.
		const float UniformScaleInv = 1.0f / LHF.FogUniformScale;
		const FVector3f ZVec = FVector3f::CrossProduct(XVec, YVec);
		const FVector3f XVecU = XVec * UniformScaleInv;
		const FVector3f YVecU = YVec * UniformScaleInv;
		const FVector3f ZVecU = ZVec * UniformScaleInv;

		// Translation and scale at fp32 for stability. Further optimization: we could use fp16 if translated/view space position would be sent.
		LocalFogVolumeGPUInstanceDataIt->Data0[0] = AsUint32(TranslatedWorldPosition.X);
		LocalFogVolumeGPUInstanceDataIt->Data0[1] = AsUint32(TranslatedWorldPosition.Y);
		LocalFogVolumeGPUInstanceDataIt->Data0[2] = AsUint32(TranslatedWorldPosition.Z);
		LocalFogVolumeGPUInstanceDataIt->Data0[3] = AsUint32(LHF.FogUniformScale);

		LocalFogVolumeGPUInstanceDataIt->Data1[0] = AsUint32(XVecU.X);
		LocalFogVolumeGPUInstanceDataIt->Data1[1] = AsUint32(XVecU.Y);
		LocalFogVolumeGPUInstanceDataIt->Data1[2] = AsUint32(XVecU.Z);
		LocalFogVolumeGPUInstanceDataIt->Data1[3] = AsUint32(LHF.FogStartDistance);

		LocalFogVolumeGPUInstanceDataIt->Data2[0] = AsUint32(YVecU.X);
		LocalFogVolumeGPUInstanceDataIt->Data2[1] = AsUint32(YVecU.Y);
		LocalFogVolumeGPUInstanceDataIt->Data2[2] = AsUint32(YVecU.Z);
		LocalFogVolumeGPUInstanceDataIt->Data2[3] = AsUint32(UniformScaleInv);

		LocalFogVolumeGPUInstanceDataIt->Data3[0] = AsUint32(ZVecU.X);
		LocalFogVolumeGPUInstanceDataIt->Data3[1] = AsUint32(ZVecU.Y);
		LocalFogVolumeGPUInstanceDataIt->Data3[2] = AsUint32(ZVecU.Z);
		LocalFogVolumeGPUInstanceDataIt->Data3[3] = AsUint32(LHF.HeightFogOffset);

		// Positive extinctions and emissive, albedo in [0, 1]. Phase G stays below 1 (the property's ClampMax, which Blueprint setters bypass) since Henyey-Greenstein is singular at 1.
		LocalFogVolumeGPUInstanceDataIt->Data4[0] = AsUint32(FMath::Max(LHF.RadialFogExtinction, 0.0f));
		LocalFogVolumeGPUInstanceDataIt->Data4[1] = AsUint32(FMath::Max(LHF.HeightFogExtinction, 0.0f));
		LocalFogVolumeGPUInstanceDataIt->Data4[2] = AsUint32(SafeFallOff);
		LocalFogVolumeGPUInstanceDataIt->Data4[3] = AsUint32(FMath::Clamp(LHF.FogPhaseG, 0.0f, 0.999f));

		LocalFogVolumeGPUInstanceDataIt->Data5[0] = AsUint32(FMath::Max(LHF.FogEmissive.R, 0.0f));
		LocalFogVolumeGPUInstanceDataIt->Data5[1] = AsUint32(FMath::Max(LHF.FogEmissive.G, 0.0f));
		LocalFogVolumeGPUInstanceDataIt->Data5[2] = AsUint32(FMath::Max(LHF.FogEmissive.B, 0.0f));
		LocalFogVolumeGPUInstanceDataIt->Data5[3] = 0;

		LocalFogVolumeGPUInstanceDataIt->Data6[0] = AsUint32(FMath::Clamp(LHF.FogAlbedo.R, 0.0f, 1.0f));
		LocalFogVolumeGPUInstanceDataIt->Data6[1] = AsUint32(FMath::Clamp(LHF.FogAlbedo.G, 0.0f, 1.0f));
		LocalFogVolumeGPUInstanceDataIt->Data6[2] = AsUint32(FMath::Clamp(LHF.FogAlbedo.B, 0.0f, 1.0f));
		LocalFogVolumeGPUInstanceDataIt->Data6[3] = 0;

		// Register the sorting data
		Out.LocalFogVolumeCenterPos[Out.LocalFogVolumeInstanceCountFinal]					= LHF.FogTransform.GetTranslation();
		Out.LocalFogVolumeStartDistanceAndUniformScale[Out.LocalFogVolumeInstanceCountFinal]= FVector2f(LHF.FogStartDistance, LHF.FogUniformScale);

		FLocalFogVolumeSortKey* LocalFogVolumeSortKeysIt= &Out.LocalFogVolumeSortKeys[Out.LocalFogVolumeInstanceCountFinal];
		LocalFogVolumeSortKeysIt->FogVolume.Index		= Out.LocalFogVolumeInstanceCountFinal;
		LocalFogVolumeSortKeysIt->FogVolume.Distance	= 0;	// Filled up right before sorting according to a view
		LocalFogVolumeSortKeysIt->FogVolume.Priority	= LHF.FogSortPriority;

		Out.LocalFogVolumeInstanceCountFinal++;
	}
	// Shrink the array to only what is needed in order for the sort to correctly work on only what is needed.
	Out.LocalFogVolumeSortKeys.SetNum(Out.LocalFogVolumeInstanceCountFinal, EAllowShrinking::No);
}

static void CreateViewLocalFogVolumeBufferSRV(const FDirectionalLightSceneExtension& DirectionalLightExtension, FViewInfo& View, FRDGBuilder& GraphBuilder, FLocalFogVolumeSortingData& SortingData, bool bShouldRenderLocalFogVolumeInVolumetricFog, bool bUseHalfResLocalFogVolume)
{
	if (SortingData.LocalFogVolumeInstanceCountFinal == 0)
	{
		SetDummyLocalFogVolumeForView(GraphBuilder, View);
		return;
	}

	const FVector ViewSpaceCorner = View.ViewMatrices.GetClipToView().TransformFVector4(FVector4(1, 1, 1, 1));
	const float ViewToFogDistanceDepthRatio = ViewSpaceCorner.Z > 0.0f ? ViewSpaceCorner.Size() / ViewSpaceCorner.Z : 0.0f;

	// 1. Sort all the volumes
	const FVector ViewOrigin = View.ViewMatrices.GetViewOrigin();
	float DepthBoundStartDistance = FLT_MAX;
	for (uint32 i = 0; i < SortingData.LocalFogVolumeInstanceCountFinal; ++i)
	{
		const uint64 Index = SortingData.LocalFogVolumeSortKeys[i].FogVolume.Index;
		const FVector FogCenterPos = SortingData.LocalFogVolumeCenterPos[Index];	// Recovered form the original array via index because the sorting of the previous view might have changed the order.
		const FVector2f FogStartDistanceAndUniformScale = SortingData.LocalFogVolumeStartDistanceAndUniformScale[Index];
		const float FogStartDistance = float(FogStartDistanceAndUniformScale.X);
		const float FogUniformScale = float(FogStartDistanceAndUniformScale.Y);

		// Not using view depth as sort distance because it is unstable under camera rotation
		const float DistanceToView = float((FogCenterPos - ViewOrigin).Size());
		SortingData.LocalFogVolumeSortKeys[i].FogVolume.Distance = BitCast<uint32>(DistanceToView);

		// Inverse project view space depth to a distance along a view frustum side edge (i.e. from camera to one of the frustum far corners)
		// because GetDepthBoundSetup and some other places in code assume fog start distance is a distance along that edge
		const float CenterViewDepth = View.ViewMatrices.GetWorldToView().TransformPosition(FogCenterPos).Z;
		const float StartDistanceFromViewDepth = (CenterViewDepth - FogUniformScale) * ViewToFogDistanceDepthRatio;

		// For a volume, if the camera is inside, the closest start distance is FogStartDistance.
		// Otherwise it is the inverse projected nearest view depth or distance to the closest point on the sphere, whichever is farther
		const float StartDistance = FMath::Max(FogStartDistance, FMath::Max(DistanceToView - FogUniformScale, StartDistanceFromViewDepth));
		DepthBoundStartDistance = FMath::Min(DepthBoundStartDistance, StartDistance);
	}
	SortingData.LocalFogVolumeSortKeys.Sort();

	// We limit the instance count to the maximum of instance we can have per tile
	const bool bInstanceUniformBlock = UseLocalFogVolumeInstanceUniformBlock(View.GetShaderPlatform());
	const uint32 LocalFogVolumeTileMaxInstanceCount = GetLocalFogVolumeTileMaxInstanceCount(View.GetShaderPlatform());
	const uint32 DiscardedOffset = (uint32)FMath::Max(0, int32(SortingData.LocalFogVolumeInstanceCountFinal) - int32(LocalFogVolumeTileMaxInstanceCount));
	SortingData.LocalFogVolumeInstanceCountFinal = FMath::Min(SortingData.LocalFogVolumeInstanceCountFinal, LocalFogVolumeTileMaxInstanceCount);

	// 2. Create the buffer containing all the fog volume data instance sorted according to their key for the current view.
	FLocalFogVolumeGPUInstanceData* LocalFogVolumeGPUSortedInstanceData = (FLocalFogVolumeGPUInstanceData*)GraphBuilder.Alloc(sizeof(FLocalFogVolumeGPUInstanceData) * SortingData.LocalFogVolumeInstanceCountFinal, 16);
	FVector4f* LocalFogVolumeGPUSortedInstanceCullingData = (FVector4f*)GraphBuilder.Alloc(sizeof(FVector4f) * SortingData.LocalFogVolumeInstanceCountFinal, 16);
	for (uint32 i = 0; i < SortingData.LocalFogVolumeInstanceCountFinal; i++)
	{
		FLocalFogVolumeSortKey LFVKey = SortingData.LocalFogVolumeSortKeys[i + DiscardedOffset];

		// We could also have an indirection buffer on GPU but choosing to go with the sorting + copy on CPU since it is expected to not have many local height fog volumes.
		LocalFogVolumeGPUSortedInstanceData[i] = SortingData.LocalFogVolumeGPUInstanceData[LFVKey.FogVolume.Index];

		const FVector& LFVPosition = SortingData.LocalFogVolumeCenterPos[LFVKey.FogVolume.Index];
		LocalFogVolumeGPUSortedInstanceCullingData[i] = FVector4f(LFVPosition.X, LFVPosition.Y, LFVPosition.Z, LocalFogVolumeGPUSortedInstanceData[i].GetUniformScale());
	}

	// 3. Allocate buffer and initialize with sorted data to upload to GPU
	View.LocalFogVolumeViewData.GPUInstanceCount			= SortingData.LocalFogVolumeInstanceCountFinal;
	View.LocalFogVolumeViewData.DepthBoundStartDistance		= DepthBoundStartDistance;

	View.LocalFogVolumeViewData.GPUInstanceDataBufferSRV = CreateLocalFogVolumeInstanceUniformBlock(GraphBuilder, LocalFogVolumeGPUSortedInstanceData, SortingData.LocalFogVolumeInstanceCountFinal, bInstanceUniformBlock);
	View.LocalFogVolumeViewData.GPUInstanceDataBuffer = View.LocalFogVolumeViewData.GPUInstanceDataBufferSRV->GetParent();

	View.LocalFogVolumeViewData.GPUInstanceCullingDataBuffer = CreateVertexBuffer(
		GraphBuilder, TEXT("LocalFogVolume.GPUInstanceCullingDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), SortingData.LocalFogVolumeInstanceCountFinal),
		LocalFogVolumeGPUSortedInstanceCullingData, SortingData.LocalFogVolumeInstanceCountFinal * sizeof(FVector4f), ERDGInitialDataFlags::NoCopy);
	View.LocalFogVolumeViewData.GPUInstanceCullingDataBufferSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.GPUInstanceCullingDataBuffer, PF_A32B32G32R32F); // LFV_TODO use byte buffer to leverage scalar pipe in the culling compute shader.

	// Create the texture that will contain the tiled culled result: count in the first slice and indices in the remaining slices
	const uint32 LocalFogVolumeTilePixelSize				= GetLocalFogVolumeTilePixelSize();

	const FIntPoint TileDataTextureResolutionUnsafe			= FIntPoint::DivideAndRoundUp(View.ViewRect.Size(), FIntPoint(LocalFogVolumeTilePixelSize, LocalFogVolumeTilePixelSize));
	const FIntPoint TileDataTextureResolution				= FIntPoint(FMath::Max(1, TileDataTextureResolutionUnsafe.X), FMath::Max(1, TileDataTextureResolutionUnsafe.Y));
	const uint32 TileDataTextureSliceCount					= LocalFogVolumeTileMaxInstanceCount + 1; // +1 because the first slice is the culled instance count

	EPixelFormat TileDataFormat = PF_R8_UINT;	
	if(!UE::PixelFormat::HasCapabilities(TileDataFormat, EPixelFormatCapabilities::UAV))
	{
		// Some mobile platforms do not support UAV onto R8. A 32bit format is required.
		TileDataFormat = PF_R8G8B8A8_UINT;
		check(UE::PixelFormat::HasCapabilities(TileDataFormat, EPixelFormatCapabilities::UAV));
	}

	FRDGTextureDesc Texture2DArrayDesc(FRDGTextureDesc::Create2DArray(TileDataTextureResolution, TileDataFormat, FClearValueBinding(EClearBinding::ENoneBound), TexCreate_ShaderResource | TexCreate_UAV | TexCreate_ReduceMemoryWithTilingMode | TexCreate_3DTiling, TileDataTextureSliceCount));
	// LFV TODO, consider FFastVramConfig onto Texture2DArrayDesc

	View.LocalFogVolumeViewData.TileDataTextureArray		= GraphBuilder.CreateTexture(Texture2DArrayDesc, TEXT("LocalFogVolume.CullingDataTexture"));
	View.LocalFogVolumeViewData.TileDataTextureArraySRV		= GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.LocalFogVolumeViewData.TileDataTextureArray));
	View.LocalFogVolumeViewData.TileDataTextureArrayUAV		= GraphBuilder.CreateUAV(FRDGTextureUAVDesc(View.LocalFogVolumeViewData.TileDataTextureArray));

	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTileDataTextureResolution	= FUintVector2(TileDataTextureResolution.X, TileDataTextureResolution.Y);
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeInstanceCount				= View.LocalFogVolumeViewData.GPUInstanceCount;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTilePixelSize				= LocalFogVolumeTilePixelSize;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeMaxDensityIntoVolumetricFog	= GetLocalFogVolumeMaxDensityIntoVolumetricFog();
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.ShouldRenderLocalFogVolumeInVolumetricFog	= bShouldRenderLocalFogVolumeInVolumetricFog ? 1 : 0;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeInstances = View.LocalFogVolumeViewData.GPUInstanceDataBufferSRV;
	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.GlobalStartDistance						= GetLocalFogVolumeGlobalStartDistance();
	const FLightSceneProxy* ApproximatePerPixelTransmittanceProxy = nullptr; // by default ignore
	if (IsMobilePlatform(View.GetShaderPlatform()))
	{
		// On mobile there is a separate FMobileDirectionalLightShaderParameters UB which holds all directional light data.
		// See SetupMobileDirectionalLightUniformParameters

		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor					= FVector3f::Zero();
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightDirection				= FVector3f::Zero();
		for (uint32 ChannelIdx = 0; ChannelIdx < NUM_LIGHTING_CHANNELS; ChannelIdx++)
		{
			FLightSceneInfo* Light = DirectionalLightExtension.GetMobileDirectionalLightForView(ChannelIdx, View);
			if (Light != nullptr)
			{
				ApproximatePerPixelTransmittanceProxy = Light->Proxy;
				View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor			= FVector3f( Light->Proxy->GetSunIlluminanceAccountingForSkyAtmospherePerPixelTransmittance());
				View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightDirection		= FVector3f(-Light->Proxy->GetDirection());
				break;
			}
		}
	}
	else if (View.ForwardLightingResources.SelectedForwardDirectionalLightProxy)
	{
		const FLightSceneProxy* SelectedForwardDirectionalLightProxy = View.ForwardLightingResources.SelectedForwardDirectionalLightProxy;
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor					= FVector3f( SelectedForwardDirectionalLightProxy->GetSunIlluminanceAccountingForSkyAtmospherePerPixelTransmittance());
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightDirection				= FVector3f(-SelectedForwardDirectionalLightProxy->GetDirection());
		ApproximatePerPixelTransmittanceProxy = SelectedForwardDirectionalLightProxy;
	}
	else
	{
		const FDirectionalLightSceneParameters DirectionalLight = View.GetSceneUniforms().Get(SceneUB::DirectionalLight);
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor					= FVector3f(DirectionalLight.Color);
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightDirection				= DirectionalLight.Direction;
	}

	if (ApproximatePerPixelTransmittanceProxy && ApproximatePerPixelTransmittanceProxy->GetUsePerPixelAtmosphereTransmittance())
	{
		// When using PerPixelTransmittance, transmittance is evaluated per pixel by sampling the transmittance texture. It gives better gradient on large scale objects such as mountains.
		// However, to skip doing that texture sampling in Local Fog Splatting shader, we use the simple planet top ground transmittance as a simplification.
		// That will work for most of the cases for most of the map/terrain at the top of the virtual planet.
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.DirectionalLightColor *= FVector3f(ApproximatePerPixelTransmittanceProxy->GetAtmosphereTransmittanceTowardSun());
	}

	// This buffer must remain a basic vertex buffer for mobile to be able to read it from vertex shader
	View.LocalFogVolumeViewData.GPUTileDataBuffer = CreateVertexBuffer(
		GraphBuilder, TEXT("LocalFogVolume.GPUTileDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), TileDataTextureResolution.X * TileDataTextureResolution.Y * LFV_TILE_DATA_BUFFER_STRIDE), nullptr, 0);
	View.LocalFogVolumeViewData.GPUTileDataBufferSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.GPUTileDataBuffer, PF_R32_UINT);
	View.LocalFogVolumeViewData.GPUTileDataBufferUAV = GraphBuilder.CreateUAV(View.LocalFogVolumeViewData.GPUTileDataBuffer, PF_R32_UINT);

	View.LocalFogVolumeViewData.GPUTileDrawIndirectBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(), TEXT("LocalFogVolume.DispatchIndirectBuffer"));
	View.LocalFogVolumeViewData.GPUTileDrawIndirectBufferUAV = GraphBuilder.CreateUAV(View.LocalFogVolumeViewData.GPUTileDrawIndirectBuffer, PF_R32_UINT);
	AddClearUAVPass(GraphBuilder, View.LocalFogVolumeViewData.GPUTileDrawIndirectBufferUAV, 0, GetLocalFogVolumeTileCullingUseAsync() ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute);

	View.LocalFogVolumeViewData.bUseHalfResLocalFogVolume = bUseHalfResLocalFogVolume;
	if (View.LocalFogVolumeViewData.bUseHalfResLocalFogVolume)
	{
		FIntRect ViewRectAtOrigin = View.ViewRect;
		ViewRectAtOrigin.Max -= ViewRectAtOrigin.Min;
		ViewRectAtOrigin.Min -= ViewRectAtOrigin.Min;
		FIntRect HalfResRect = GetDownscaledViewport(FScreenPassTextureViewport(ViewRectAtOrigin), FIntPoint(2, 2)).Rect;
		View.LocalFogVolumeViewData.HalfResResolution = HalfResRect.Max - HalfResRect.Min;

		const FIntPoint& HalfResSize = View.LocalFogVolumeViewData.HalfResResolution;
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.HalfResTextureSizeAndInvSize = FVector4f(HalfResSize.X, HalfResSize.Y, 1.0f/float(HalfResSize.X), 1.0f/float(HalfResSize.Y));

		FRDGTextureDesc Texture2DHalfResLFVDesc(FRDGTextureDesc::Create2D(View.LocalFogVolumeViewData.HalfResResolution, PF_FloatRGBA, FClearValueBinding(EClearBinding::ENoneBound), TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_ReduceMemoryWithTilingMode | TexCreate_NoFastClear));

		View.LocalFogVolumeViewData.HalfResLocalFogVolumeView = GraphBuilder.CreateTexture(Texture2DHalfResLFVDesc, TEXT("LocalFogVolume.HalfResLocalFogVolumeView"));
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeViewSRV = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.LocalFogVolumeViewData.HalfResLocalFogVolumeView));

		Texture2DHalfResLFVDesc.Format = PF_R16F;
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth = GraphBuilder.CreateTexture(Texture2DHalfResLFVDesc, TEXT("LocalFogVolume.HalfResLocalFogVolumeDepth"));
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepthSRV = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth));
	}
	else
	{
		View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.HalfResTextureSizeAndInvSize = FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeView = GSystemTextures.GetBlackAlphaOneDummy(GraphBuilder);
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeViewSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.HalfResLocalFogVolumeView);
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth = GSystemTextures.GetBlackDummy(GraphBuilder);
		View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepthSRV = GraphBuilder.CreateSRV(View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth);
	}

	View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeTileDataTexture = View.LocalFogVolumeViewData.TileDataTextureArraySRV;
	View.LocalFogVolumeViewData.UniformBuffer = GraphBuilder.CreateUniformBuffer(&View.LocalFogVolumeViewData.UniformParametersStruct);
}

void InitLocalFogVolumesForViews(
	const FScene* Scene,
	TArray<FViewInfo>& Views,
	const FSceneViewFamily& SceneViewFamily,
	FRDGBuilder& GraphBuilder,
	bool bShouldRenderVolumetricFog,
	bool bUseHalfResLocalFogVolume)
{
	const bool bShouldRenderLocalFogVolume = ShouldRenderLocalFogVolume(Scene, SceneViewFamily);
	if (bShouldRenderLocalFogVolume)
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, LocalFogVolumeVolumes, "LocalFogVolumeVolumes");

		const bool bShouldRenderLocalFogVolumeInVolumetricFog = ShouldRenderLocalFogVolumeInVolumetricFog(Scene, SceneViewFamily, bShouldRenderVolumetricFog);
		const FDirectionalLightSceneExtension& DirectionalLightExtension = Scene->GetExtension<FDirectionalLightSceneExtension>();

		for (FViewInfo& View : Views)
		{
			FLocalFogVolumeSortingData SortingData;
			GetLocalFogVolumeViewSortingData(Scene, View, GraphBuilder, SortingData);

			CreateViewLocalFogVolumeBufferSRV(DirectionalLightExtension, View, GraphBuilder, SortingData, bShouldRenderLocalFogVolumeInVolumetricFog, bUseHalfResLocalFogVolume);

			if (View.LocalFogVolumeViewData.GPUInstanceCount > 0)
			{
				LocalFogVolumeViewTiledCullingPass(View, GraphBuilder);
			}
		}
	}
	else
	{
		SetDummyLocalFogVolumeForViews(GraphBuilder, Views);
	}
}

/*=============================================================================
	Local height fog rendering - non mobile
=============================================================================*/

class FLocalFogVolumeTiledRenderVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLocalFogVolumeTiledRenderVS);
	SHADER_USE_PARAMETER_STRUCT(FLocalFogVolumeTiledRenderVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FLocalFogVolumeUniformParameters, LFV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, TileDataBuffer)
		SHADER_PARAMETER(float, StartDepthZ)
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (IsMobilePlatform(Parameters.Platform))
		{
			return false;
		}
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LFV_TILED_VS"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FLocalFogVolumeTiledRenderVS, "/Engine/Private/LocalFogVolumes/LocalFogVolumeSplat.usf", "LocalFogVolumeTiledVS", SF_Vertex);

class FLocalFogVolumeTiledRenderPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FLocalFogVolumeTiledRenderPS);
	SHADER_USE_PARAMETER_STRUCT(FLocalFogVolumeTiledRenderPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FLocalFogVolumeUniformParameters, LFV)
	END_SHADER_PARAMETER_STRUCT()

	/** Writes LocalFogVolume.Tiles instead of the fog. */
	class FEncodeTilesForVisualization : SHADER_PERMUTATION_BOOL("LFV_ENCODE_TILES_FOR_VISUALIZATION");
	using FPermutationDomain = TShaderPermutationDomain<FEncodeTilesForVisualization>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (IsMobilePlatform(Parameters.Platform))
		{
			return false;
		}
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LFV_TILED_PS"), 1);

		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FEncodeTilesForVisualization>())
		{
			OutEnvironment.SetRenderTargetOutputFormat(0, PF_R8_UINT);
		}
	}
};

IMPLEMENT_GLOBAL_SHADER(FLocalFogVolumeTiledRenderPS, "/Engine/Private/LocalFogVolumes/LocalFogVolumeSplat.usf", "LocalFogVolumeTiledPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FLocalFogVolumeTiledPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FLocalFogVolumeTiledRenderVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FLocalFogVolumeTiledRenderPS::FParameters, PS)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
	RDG_BUFFER_ACCESS(TileDrawIndirectBuffer, ERHIAccess::IndirectArgs)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

struct FDepthBoundSetup
{
	bool bEnabled = false;
	float FogClipDeviceZ = 0.0f;
	float MinDeviceZ = 0.0f;
	float MaxDeviceZ = 1.0f;
};

static FDepthBoundSetup GetDepthBoundSetup(float FogStartDistance, FMatrix ViewProjectionMatrix, FMatrix ViewInvProjectionMatrix)
{
	FDepthBoundSetup DepthBoundSetup;

	// Here we compute the nearest z value the fog can start
	// to skip shader execution on pixels that are closer.
	// This means with a bigger distance specified more pixels are
	// are culled and don't need to be rendered. This is faster if
	// there is opaque content nearer than the computed z.
	// This optimization is achieved using depth bound tests.
	// Mobile platforms typically does not support that feature 
	// but typically renders the world using forward shading 
	// with height fog evaluated as part of the material vertex or pixel shader.
	FVector ViewSpaceCorner = ViewInvProjectionMatrix.TransformFVector4(FVector4(1, 1, 1, 1));
	float Ratio = ViewSpaceCorner.Z / ViewSpaceCorner.Size();
	FVector ViewSpaceStartFogPoint(0.0f, 0.0f, FogStartDistance * Ratio);
	FVector4f ClipSpaceMaxDistance = (FVector4f)ViewProjectionMatrix.TransformPosition(ViewSpaceStartFogPoint); // LWC_TODO: precision loss
	float FogClipSpaceZ = ClipSpaceMaxDistance.Z / ClipSpaceMaxDistance.W;
	DepthBoundSetup.FogClipDeviceZ = FMath::Clamp(FogClipSpaceZ, 0.f, 1.f);

	DepthBoundSetup.bEnabled = GSupportsDepthBoundsTest;
	DepthBoundSetup.MinDeviceZ = 0.0f;
	DepthBoundSetup.MaxDeviceZ = DepthBoundSetup.FogClipDeviceZ;

	return DepthBoundSetup;
}

/** Draws the tiles of the view's local fog volumes into ColorTexture, depth tested against SceneDepthTexture. */
static void AddLocalFogVolumePass(
	const FViewInfo& View,
	FRDGBuilder& GraphBuilder,
	FRenderTargetBinding ColorTarget,
	FRDGTextureRef SceneDepthTexture,
	TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
	bool bEncodeTilesForVisualization)
{
	// This distance is the start distance account for global and all local fog volume start distance from the camera.
	const float FinalStartDistance = GetLocalFogVolumeViewStartDistance(View);

	const FIntRect ViewRect = View.ViewRect;
	const FMatrix ViewProjectionMatrix = View.ViewMatrices.GetViewToClip();
	const FMatrix ViewInvProjectionMatrix = View.ViewMatrices.GetClipToView();
	FDepthBoundSetup DepthBoundSetup = GetDepthBoundSetup(FinalStartDistance, ViewProjectionMatrix, ViewInvProjectionMatrix);

	FLocalFogVolumeTiledPassParameters* PassParameters = GraphBuilder.AllocParameters<FLocalFogVolumeTiledPassParameters>();

	PassParameters->VS.View = GetShaderBinding(View.ViewUniformBuffer);
	PassParameters->VS.LFV = View.LocalFogVolumeViewData.UniformBuffer;
	PassParameters->VS.TileDataBuffer = View.LocalFogVolumeViewData.GPUTileDataBufferSRV;
	PassParameters->VS.StartDepthZ = DepthBoundSetup.FogClipDeviceZ;

	PassParameters->PS.View = GetShaderBinding(View.ViewUniformBuffer);
	PassParameters->PS.LFV = View.LocalFogVolumeViewData.UniformBuffer;
	PassParameters->PS.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);

	PassParameters->SceneTextures = SceneTextures;
	PassParameters->TileDrawIndirectBuffer = View.LocalFogVolumeViewData.GPUTileDrawIndirectBuffer;
	PassParameters->RenderTargets[0] = ColorTarget;
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(SceneDepthTexture, ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthRead_StencilWrite);

	FLocalFogVolumeTiledRenderVS::FPermutationDomain VSPermutationVector;
	auto VertexShader = View.ShaderMap->GetShader< FLocalFogVolumeTiledRenderVS >(VSPermutationVector);

	FLocalFogVolumeTiledRenderPS::FPermutationDomain PsPermutationVector;
	PsPermutationVector.Set<FLocalFogVolumeTiledRenderPS::FEncodeTilesForVisualization>(bEncodeTilesForVisualization);
	auto PixelShader = View.ShaderMap->GetShader< FLocalFogVolumeTiledRenderPS >(PsPermutationVector);

	ClearUnusedGraphResources(VertexShader, &PassParameters->VS);
	ClearUnusedGraphResources(PixelShader, &PassParameters->PS);

	FUintVector2& LocalFogVolumeTileDataTextureResolution = View.LocalFogVolumeViewData.UniformParametersStruct.LocalFogVolumeCommon.LocalFogVolumeTileDataTextureResolution;

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("LocalFogVolume.Tiled (%u x %u)", LocalFogVolumeTileDataTextureResolution.X, LocalFogVolumeTileDataTextureResolution.Y),
		PassParameters,
		ERDGPassFlags::Raster,
		[VertexShader, PixelShader, PassParameters, ViewRect, DepthBoundSetup, bEncodeTilesForVisualization](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			FGraphicsPipelineStateInitializer GraphicsPSOInit;
			RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);

			RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

			// Render back faces only since camera may intersect
			GraphicsPSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
			GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
			GraphicsPSOInit.BlendState = bEncodeTilesForVisualization
				? TStaticBlendState<>::GetRHI()
				: TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha>::GetRHI();
			GraphicsPSOInit.PrimitiveType = PT_TriangleList; // LFV_TODO check if rects are supported and use them if so

			GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
			GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			GraphicsPSOInit.bDepthBounds = DepthBoundSetup.bEnabled;

			SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

			RHICmdList.SetDepthBounds(DepthBoundSetup.MinDeviceZ, DepthBoundSetup.MaxDeviceZ);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.SetStreamSource(0, nullptr, 0);
			RHICmdList.DrawPrimitiveIndirect(PassParameters->TileDrawIndirectBuffer->GetIndirectRHICallBuffer(), 0);
		});
}

void RenderLocalFogVolume(
	const FScene* Scene,
	TArray<FViewInfo>& Views,
	const FSceneViewFamily& SceneViewFamily,
	FRDGBuilder& GraphBuilder,
	const FMinimalSceneTextures& SceneTextures,
	FRDGTextureRef LightShaftOcclusionTexture)
{
	if (ShouldRenderLocalFogVolume(Scene, SceneViewFamily))
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, LocalFogVolumeVolumes, "LocalFogVolume.Render");

		FRDGTextureRef SceneColorTexture = SceneTextures.Color.Resolve;
		FRDGTextureRef SceneDepthTexture = SceneTextures.Depth.Target;

		for (FViewInfo& View : Views)
		{
			if (View.LocalFogVolumeViewData.GPUInstanceCount > 0)
			{
				const bool bEncodeTilesForVisualization = false;
				AddLocalFogVolumePass(View, GraphBuilder, FRenderTargetBinding(SceneColorTexture, ERenderTargetLoadAction::ENoAction), SceneDepthTexture, SceneTextures.UniformBuffer, bEncodeTilesForVisualization);
			}
		}
	}
}

FRDGTextureRef RenderLocalFogVolumeTiles(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FMinimalSceneTextures& SceneTextures)
{
	check(View.LocalFogVolumeViewData.GPUInstanceCount > 0);
	RDG_EVENT_SCOPE(GraphBuilder, "LocalFogVolume.Tiles");

	// The extent of the scene depth it's depth tested against.
	const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(SceneTextures.Config.Extent, PF_R8_UINT, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable);
	FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("LocalFogVolume.Tiles"));

	const bool bEncodeTilesForVisualization = true;
	// Depth tested against the depth LookupDeviceZ reads from the scene texture uniform buffer, single sampled like Texture.
	AddLocalFogVolumePass(View, GraphBuilder, FRenderTargetBinding(Texture, ERenderTargetLoadAction::EClear), SceneTextures.Depth.Resolve, SceneTextures.UniformBuffer, bEncodeTilesForVisualization);
	return Texture;
}

/*=============================================================================
	Local height fog rendering - mobile
=============================================================================*/

class FMobileLocalFogVolumeTiledRenderVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMobileLocalFogVolumeTiledRenderVS);
	SHADER_USE_PARAMETER_STRUCT(FMobileLocalFogVolumeTiledRenderVS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FLocalFogVolumeUniformParameters, LFV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, TileDataBuffer)
		RDG_BUFFER_ACCESS(TileDrawIndirectBuffer, ERHIAccess::IndirectArgs)
		SHADER_PARAMETER(float, StartDepthZ)
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (!IsMobilePlatform(Parameters.Platform))
		{
			return false;
		}
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		const bool bMobileForceDepthRead = MobileUsesFullDepthPrepass(Parameters.Platform);
		OutEnvironment.SetDefine(TEXT("LFV_TILED_VS"), 1);
		OutEnvironment.SetDefine(TEXT("IS_MOBILE_DEPTHREAD_SUBPASS"), bMobileForceDepthRead ? 0u : 1u);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMobileLocalFogVolumeTiledRenderVS, "/Engine/Private/LocalFogVolumes/LocalFogVolumeSplat.usf", "LocalFogVolumeTiledVS", SF_Vertex);

class FMobileLocalFogVolumeTiledRenderPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMobileLocalFogVolumeTiledRenderPS);
	SHADER_USE_PARAMETER_STRUCT(FMobileLocalFogVolumeTiledRenderPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMobileFogUniformParameters, MobileFog)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FLocalFogVolumeUniformParameters, LFV)
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (!IsMobilePlatform(Parameters.Platform))
		{
			return false;
		}
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		const bool bMobileForceDepthRead = MobileUsesFullDepthPrepass(Parameters.Platform);
		OutEnvironment.SetDefine(TEXT("LFV_TILED_PS"), 1);
		OutEnvironment.SetDefine(TEXT("IS_MOBILE_DEPTHREAD_SUBPASS"), bMobileForceDepthRead ? 0u : 1u);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMobileLocalFogVolumeTiledRenderPS, "/Engine/Private/LocalFogVolumes/LocalFogVolumeSplat.usf", "LocalFogVolumeTiledPS", SF_Pixel);

class FMobileLocalFogVolumeTiledRenderHalfResPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMobileLocalFogVolumeTiledRenderHalfResPS);
	SHADER_USE_PARAMETER_STRUCT(FMobileLocalFogVolumeTiledRenderHalfResPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FMobileFogUniformParameters, MobileFog)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FLocalFogVolumeUniformParameters, LFV)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	using FPermutationDomain = TShaderPermutationDomain<>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		if (!IsMobilePlatform(Parameters.Platform))
		{
			return false;
		}
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		const bool bMobileForceDepthRead = MobileUsesFullDepthPrepass(Parameters.Platform);
		OutEnvironment.SetDefine(TEXT("LFV_TILED_PS"), 1);
		OutEnvironment.SetDefine(TEXT("LFV_HALFRES_PS"), 1);
		OutEnvironment.SetDefine(TEXT("IS_MOBILE_DEPTHREAD_SUBPASS"), bMobileForceDepthRead ? 0u : 1u);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMobileLocalFogVolumeTiledRenderHalfResPS, "/Engine/Private/LocalFogVolumes/LocalFogVolumeSplat.usf", "LocalFogVolumeTiledPS", SF_Pixel);

void RenderLocalFogVolumeMobile(
	FRHICommandList& RHICmdList,
	const FViewInfo& View,
	const TRDGUniformBufferBinding<FSceneUniformParameters>& SceneUniformBuffer)
{
	if (View.LocalFogVolumeViewData.GPUInstanceCount == 0)
	{
		return;
	}

	SCOPED_DRAW_EVENT(RHICmdList, LocalFogVolumeVolumes);

	FMobileLocalFogVolumeTiledRenderVS::FPermutationDomain VSPermutationVector;
	auto VertexShader = View.ShaderMap->GetShader< FMobileLocalFogVolumeTiledRenderVS >(VSPermutationVector);

	FMobileLocalFogVolumeTiledRenderPS::FPermutationDomain PsPermutationVector;
	auto PixelShader = View.ShaderMap->GetShader< FMobileLocalFogVolumeTiledRenderPS >(PsPermutationVector);

	FGraphicsPipelineStateInitializer GraphicsPSOInit;
	RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);

	const FIntRect ViewRect = View.ViewRect;
	RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

	// Render back faces only since camera may intersect
	GraphicsPSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
	GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
	GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		CW_NONE, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero>::GetRHI();

	GraphicsPSOInit.PrimitiveType = PT_TriangleList; // LFV_TODO check if rects are supported and use them if so

	GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
	GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
	GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

	// This distance is the start distance account for global and all local fog volume start distance from the camera.
	const float FinalStartDistance = GetLocalFogVolumeViewStartDistance(View);

	FDepthBoundSetup DepthBoundSetup = GetDepthBoundSetup(FinalStartDistance, View.ViewMatrices.GetViewToClip(), View.ViewMatrices.GetClipToView());
	GraphicsPSOInit.bDepthBounds = DepthBoundSetup.bEnabled;

	SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

	RHICmdList.SetDepthBounds(DepthBoundSetup.MinDeviceZ, DepthBoundSetup.MaxDeviceZ);

	FMobileLocalFogVolumeTiledRenderVS::FParameters VSParameters;
	VSParameters.View = View.GetShaderParameters();
	VSParameters.LFV = View.LocalFogVolumeViewData.UniformBuffer;
	VSParameters.TileDataBuffer = View.LocalFogVolumeViewData.GPUTileDataBufferSRV;
	VSParameters.TileDrawIndirectBuffer = View.LocalFogVolumeViewData.GPUTileDrawIndirectBuffer;
	VSParameters.StartDepthZ = DepthBoundSetup.FogClipDeviceZ;
	SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), VSParameters);

	FMobileLocalFogVolumeTiledRenderPS::FParameters PSParameters;
	PSParameters.View = View.GetShaderParameters();
	PSParameters.LFV = View.LocalFogVolumeViewData.UniformBuffer;
	PSParameters.Scene = SceneUniformBuffer;
	// MobileFog is bound by the enclosing RDG pass.
	SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PSParameters);

	RHICmdList.SetStreamSource(0, nullptr, 0);
	RHICmdList.DrawPrimitiveIndirect(View.LocalFogVolumeViewData.GPUTileDrawIndirectBuffer->GetIndirectRHICallBuffer(), 0);
}

void RenderLocalFogVolumeHalfResMobile(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View)
{
	if (View.LocalFogVolumeViewData.GPUInstanceCount == 0)
	{
		return;
	}
	FMobileLocalFogVolumeTiledRenderHalfResPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMobileLocalFogVolumeTiledRenderHalfResPS::FParameters>();

	PassParameters->View = View.GetShaderParameters();
	PassParameters->LFV = View.LocalFogVolumeViewData.UniformBuffer;
	PassParameters->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
	PassParameters->MobileFog = CreateMobileFogUniformBuffer(GraphBuilder, View, ESceneTextureSetupMode::SceneDepth);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(View.LocalFogVolumeViewData.HalfResLocalFogVolumeView, ERenderTargetLoadAction::ENoAction);
	PassParameters->RenderTargets[1] = FRenderTargetBinding(View.LocalFogVolumeViewData.HalfResLocalFogVolumeDepth, ERenderTargetLoadAction::ENoAction);

	FMobileLocalFogVolumeTiledRenderHalfResPS::FPermutationDomain PsPermutationVector;
	auto PixelShader = View.ShaderMap->GetShader< FMobileLocalFogVolumeTiledRenderHalfResPS >(PsPermutationVector);
	ClearUnusedGraphResources(PixelShader, PassParameters);

	const FIntPoint HalfResolution = View.LocalFogVolumeViewData.HalfResResolution;
	FPixelShaderUtils::AddFullscreenPass<FMobileLocalFogVolumeTiledRenderHalfResPS>(
		GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("LocalFogVolume.HalfRes"), PixelShader, PassParameters,
		FIntRect(0, 0, HalfResolution.X, HalfResolution.Y));
}
