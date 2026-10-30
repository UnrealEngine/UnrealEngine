// Copyright Epic Games, Inc. All Rights Reserved.

#include "AmbientLightingVolumeRendering.h"
#include "ScenePrivate.h"
#include "ReflectionEnvironmentSceneExtension.h"
#include "RendererUtils.h"
#include "ScreenPass.h"
#include "PixelShaderUtils.h"
#include "AmbientLightingVolumeSceneProxy.h"
#include "Engine/Engine.h"
#include "CanvasTypes.h"
#include "RenderUtils.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "PrimitiveDrawingUtils.h"
#include "UnrealEngine.h"
#endif


// The runtime ON/OFF toggle
static TAutoConsoleVariable<bool> CVarAmbientLightingVolume(
	TEXT("r.AmbientLightingVolume"), 1,
	TEXT("Project settings enabling the rendering of Ambient Lighting Volumes."),
	ECVF_RenderThreadSafe);

// The project setting (disable runtime and shader code)
static TAutoConsoleVariable<bool> CVarSupportAmbientLightingVolumes(
	TEXT("r.SupportAmbientLightingVolumes"),
	1,
	TEXT("Enables ambient lighting volume rendering and shader code."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeTilePixelSize(
	TEXT("r.AmbientLightingVolume.TilePixelSize"), 128,
	TEXT("Tile size on screen in pixel at which we cull the ambient lighting volumes."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeTileMaxInstanceCount(
	TEXT("r.AmbientLightingVolume.TileMaxInstanceCount"), 32,
	TEXT("Maximum number of ambient lighting volumes to account for per view (and per tile for consistency). Hard capped to ALV_MAX_INSTANCE_COUNT (64), the size of the instance constant buffer array."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeMaxPerPixel(
	TEXT("r.AmbientLightingVolume.MaxPerPixel"), 64,
	TEXT("Maximum number of ambient lighting volume candidates retained per screen tile for per-pixel evaluation.\n")
	TEXT("Keeps the highest-priority candidates. Clamped to 1-64, default 64.\n")
	TEXT("Candidates with zero coverage at a pixel count toward the limit."),
	ECVF_RenderThreadSafe | ECVF_Scalability);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeTileCullingUseAsync(
	TEXT("r.AmbientLightingVolume.TileCullingUseAsync"), 1,
	TEXT("Enables running the ambient lighting volume culling process on the async compute pipe."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeTileDebug(
	TEXT("r.AmbientLightingVolume.TileDebug"), 0,
	TEXT("Debug the ambient lighting volume tiled rendering data complexity. 1: show per tile ALV count as color ; 2: same as one but also show the effect of pixel discard/clipping."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeWorldCullingUseAsync(
	TEXT("r.AmbientLightingVolume.WorldCullingUseAsync"), 1,
	TEXT("Enables running the ambient lighting volume world culling process on the async compute pipe."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeWorldCullingSize(
	TEXT("r.AmbientLightingVolume.WorldCullingSize"), 64,
	TEXT("Resolution along the horizontal X and Y axes of the 3D world culling texture driving the granularity we cull the ambient lighting volumes (clamped to [8, 128]).\n")
	TEXT("See r.AmbientLightingVolume.WorldCullingVerticalSubdivision for the vertical Z axis."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeWorldCullingVerticalSubdivision(
	TEXT("r.AmbientLightingVolume.WorldCullingVerticalSubdivision"), 4,
	TEXT("Number of voxel slices along the vertical top-down Z axis of the 3D world culling texture (clamped to [1, 32]).\n")
	TEXT("Reduced when (VerticalSubdivision * (WorldCullingMaxVoxelInstanceCount + 1)) exceeds the platform maximum volume texture dimension."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeWorldCullingMaxVoxelInstanceCount(
	TEXT("r.AmbientLightingVolume.WorldCullingMaxVoxelInstanceCount"), 8,
	TEXT("Maximum number of ambient lighting volumes to store per world culling voxel after culling. The remaining ones are dropped based on distance and priority. Hard capped to ALV_MAX_INSTANCE_COUNT (64)."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeDebugWireframe(
	TEXT("r.AmbientLightingVolume.DebugWireframe"), 0,
	TEXT("Draws every ambient lighting volume in the scene as a wireframe colored by its VolumeSortPriority.\n")
	TEXT("Hue ramps from blue (lowest priority present in the scene) to red (highest). Dimmed volumes were skipped when building\n")
	TEXT("the instance buffer, e.g. tint disabled, or culled by the r.AmbientLightingVolume.TileMaxInstanceCount budget."),
	ECVF_RenderThreadSafe | ECVF_Cheat);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeDebugWireframeLegend(
	TEXT("r.AmbientLightingVolume.DebugWireframe.Legend"), 1,
	TEXT("When r.AmbientLightingVolume.DebugWireframe is enabled, draws an on-screen gradient strip labelled with the range of Priority,\n")
	TEXT("plus the submitted volume count."),
	ECVF_RenderThreadSafe | ECVF_Cheat);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeEnableForLumen(
	TEXT("r.AmbientLightingVolume.EnableForLumen"), 0,
	TEXT("When enabled, Ambient Lighting Volumes also modulate the global illumination contribution evaluated by Lumen (HW and SW ray tracing). Default disabled."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeSingleVolumePerVoxel(
	TEXT("r.AmbientLightingVolume.SingleVolumePerVoxel"), 0,
	TEXT("Reduces ALV cost on low end platforms. The world culling pass keeps a single volume per voxel, which shaders read with one fetch instead of looping over a list.\n")
	TEXT("Overlapping volumes don't blend, since each voxel only applies its highest priority volume, so partial overlaps can show voxel sized seams.\n")
	TEXT("Overrides r.AmbientLightingVolume.WorldCullingMaxVoxelInstanceCount to 1, and disables the mobile deferred baked tints pass.\n")
	TEXT("Set it per platform in Engine.ini. Shaders are recompiled when it changes."),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeMobileBakedTintsDownsample(
	TEXT("r.AmbientLightingVolume.MobileBakedTintsDownsample"), 2,
	TEXT("Mobile deferred only. Downsample factor of the baked ambient lighting volume tints, upsampled by the lighting passes.\n")
	TEXT("  1: full resolution\n")
	TEXT("  2: half resolution (default)"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeMobileBakedTintsUpsampleMethod(
	TEXT("r.AmbientLightingVolume.MobileBakedTintsUpsampleMethod"), 1,
	TEXT("Mobile deferred only. How the lighting passes upsample the half resolution baked ambient lighting volume tints.\n")
	TEXT("  0: surrounding texel closest in depth, chosen by the bake, slightly faster\n")
	TEXT("  1: blend of the surrounding texels on the same surface as the pixel, chosen by the bake (default)"),
	ECVF_ReadOnly | ECVF_RenderThreadSafe);

static_assert(sizeof(FAmbientLightingVolumeGPUInstanceData) == ALV_UINT4_PER_INSTANCE * sizeof(FUintVector4), "FAmbientLightingVolumeGPUInstanceData must be ALV_UINT4_PER_INSTANCE uint4 wide, see AmbientLightingVolumeDefinitions.h.");

static uint32 GetAmbientLightingVolumeTilePixelSize()
{
	return FMath::Max(8u, FMath::Min(512u, (uint32)CVarAmbientLightingVolumeTilePixelSize.GetValueOnRenderThread()));
}

static bool GetAmbientLightingVolumeTileCullingUseAsync()
{
	return GSupportsEfficientAsyncCompute && CVarAmbientLightingVolumeTileCullingUseAsync.GetValueOnRenderThread() > 0;
}

static uint32 GetAmbientLightingVolumeTileMaxInstanceCount()
{
	// Instances are stored in a fixed size constant buffer array so we cannot submit more than ALV_MAX_INSTANCE_COUNT.
	// This also keeps the culled indices below 255 since they might be stored as u8 values.
	static_assert(ALV_MAX_INSTANCE_COUNT <= 255, "Culled instance indices might be stored as u8 values.");
	return FMath::Clamp((uint32)CVarAmbientLightingVolumeTileMaxInstanceCount.GetValueOnRenderThread(), 1u, (uint32)ALV_MAX_INSTANCE_COUNT);
}

static uint32 GetMobileAmbientLightingVolumeBakedTintsDownsampleFactor()
{
	return FMath::Clamp((uint32)CVarAmbientLightingVolumeMobileBakedTintsDownsample.GetValueOnRenderThread(), 1u, 2u);
}

static int32 GetAmbientLightingVolumeTileDebugMode(const FEngineShowFlags& EngineShowFlags)
{
	return EngineShowFlags.VisualizeAmbientLightingVolumesTileCulling ? 2 : FMath::Clamp(CVarAmbientLightingVolumeTileDebug.GetValueOnRenderThread(), 0, 2);
}

static bool GetAmbientLightingVolumeWorldCullingUseAsync()
{
	return GSupportsEfficientAsyncCompute && CVarAmbientLightingVolumeWorldCullingUseAsync.GetValueOnRenderThread() > 0;
}

static uint32 GetAmbientLightingVolumeWorldCullingSize()
{
	return FMath::Clamp((uint32)CVarAmbientLightingVolumeWorldCullingSize.GetValueOnRenderThread(), 8u, 128u);
}

static uint32 GetAmbientLightingVolumeWorldCullingVerticalSubdivision()
{
	return FMath::Clamp((uint32)CVarAmbientLightingVolumeWorldCullingVerticalSubdivision.GetValueOnRenderThread(), 1u, 32u);
}

static uint32 GetAmbientLightingVolumeWorldCullingMaxVoxelInstanceCount(FStaticShaderPlatform Platform)
{
	if (PlatformUsesAmbientLightingVolumeSingleVolumePerVoxel(Platform))
	{
		return 1;
	}

	// This is the per voxel list length, not the submitted instance count (which is bounded by ALV_MAX_INSTANCE_COUNT).
	// We do not allow more than 255 instances since culled indices might be stored as u8 values.
	static_assert(ALV_MAX_INSTANCE_COUNT <= 255, "Culled instance indices might be stored as u8 values.");
	return FMath::Clamp((uint32)CVarAmbientLightingVolumeWorldCullingMaxVoxelInstanceCount.GetValueOnRenderThread(), 1u, (uint32)ALV_MAX_INSTANCE_COUNT);
}

static bool ShouldDrawAmbientLightingVolumeDebugWireframes()
{
#if UE_ENABLE_DEBUG_DRAWING
	return CVarAmbientLightingVolumeDebugWireframe.GetValueOnRenderThread() != 0;
#else
	return false;
#endif // UE_ENABLE_DEBUG_DRAWING
}

static bool ShouldDrawAmbientLightingVolumeDebugWireframeLegend()
{
#if UE_ENABLE_DEBUG_DRAWING
	return ShouldDrawAmbientLightingVolumeDebugWireframes() && CVarAmbientLightingVolumeDebugWireframeLegend.GetValueOnRenderThread() != 0;
#else
	return false;
#endif // UE_ENABLE_DEBUG_DRAWING
}


bool ProjectSupportsAmbientLightingVolumes(FStaticShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<bool> SupportAmbientLightingVolumesIniValue(TEXT("r.SupportAmbientLightingVolumes"));
	return SupportAmbientLightingVolumesIniValue.Get(Platform);
}

// Must match how PROJECT_SUPPORTS_AMBIENTLIGHTINGVOLUME_ON_LUMEN is set in ShaderCompiler.cpp
// and how the "ALVLMN" shader map key is appended in Shader.cpp.
bool PlatformSupportsAmbientLightingVolumesOnLumen(FStaticShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<int32> EnableForLumenIniValue(TEXT("r.AmbientLightingVolume.EnableForLumen"));
	return ProjectSupportsAmbientLightingVolumes(Platform) && EnableForLumenIniValue.Get(Platform) > 0;
}

bool PlatformSupportsDiffuseFromCapture(FStaticShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<bool> DiffuseFromCaptureIniValue(TEXT("r.ReflectionCapture.DiffuseFromCapture"));
	return ProjectSupportsAmbientLightingVolumes(Platform) && DiffuseFromCaptureIniValue.Get(Platform);
}

bool PlatformUsesAmbientLightingVolumeBilinearUpsample(FStaticShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<int32> UpsampleMethodIniValue(TEXT("r.AmbientLightingVolume.MobileBakedTintsUpsampleMethod"));
	return IsMobilePlatform(Platform) && ProjectSupportsAmbientLightingVolumes(Platform) && UpsampleMethodIniValue.Get(Platform) == 1;
}

// Must match how PROJECT_AMBIENTLIGHTINGVOLUME_SINGLE_VOLUME_PER_VOXEL is set in ShaderCompiler.cpp
// and how the "ALVSNGV" shader map key is appended in Shader.cpp.
bool PlatformUsesAmbientLightingVolumeSingleVolumePerVoxel(FStaticShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<int32> SingleVolumePerVoxelIniValue(TEXT("r.AmbientLightingVolume.SingleVolumePerVoxel"));
	return ProjectSupportsAmbientLightingVolumes(Platform) && SingleVolumePerVoxelIniValue.Get(Platform) > 0;
}

bool ShouldRenderAmbientLightingVolume(const FScene* Scene, const FSceneViewFamily& SceneViewFamily)
{
	// Check bIsReflectionCapture rather than bIsSceneCapture to specifically exclude ALVs from their own scene captures
	if (Scene && Scene->HasAnyAmbientLightingVolume()
		&& !SceneViewFamily.UseDebugViewPS()
		&& SceneViewFamily.Views.Num()
		&& !SceneViewFamily.Views[0]->bIsReflectionCapture)
	{
		return ProjectSupportsAmbientLightingVolumes(Scene->GetShaderPlatform()) && CVarAmbientLightingVolume.GetValueOnRenderThread();
	}
	return false;
}

bool ShouldRenderAmbientLightingVolumeVisualizationPass(const FScene* Scene, const FSceneViewFamily& SceneViewFamily)
{
	if (ShouldRenderAmbientLightingVolume(Scene, SceneViewFamily)
		&& !SceneViewFamily.EngineShowFlags.VisualizeAmbientLightingVolumesTileCulling		// When this is set, the debug is rendered using the post process chain.
		&& !SceneViewFamily.EngineShowFlags.VisualizeAmbientLightingVolumesWorldCulling)	// Idem
	{
		const FEngineShowFlags& EngineShowFlags = SceneViewFamily.EngineShowFlags;
		return GetAmbientLightingVolumeTileDebugMode(EngineShowFlags) > 0;
	}
	return false;
}

static bool ShouldAddALVsWorldCullingPass(FViewInfo& View)
{
	return View.AmbientLightingVolumeViewData.GPUInstanceCount > 0;
}

DECLARE_GPU_STAT(AmbientLightingVolumes);

// Not emulated on OpenGL because the instance array is larger than the plain uniform storage GLES guarantees.
IMPLEMENT_UNIFORM_BUFFER_STRUCT_EX(FAmbientLightingVolumeUniformParameters, "ALV", FShaderParametersMetadata::EUsageFlags::NoEmulatedUniformBuffer);

// The instance constant buffer array must be able to hold exactly ALV_MAX_INSTANCE_COUNT packed instances.
static_assert(sizeof(FAmbientLightingVolumeUniformParameters::AmbientLightingVolumeInstances) == ALV_MAX_INSTANCE_COUNT * sizeof(FAmbientLightingVolumeGPUInstanceData),
	"The AmbientLightingVolumeInstances constant buffer array does not match ALV_MAX_INSTANCE_COUNT packed instances.");

// Copies the sorted packed instances into the constant buffer array of the uniform parameters.
static void SetAmbientLightingVolumeInstanceConstants(FAmbientLightingVolumeUniformParameters& OutUniformParameters, const FAmbientLightingVolumeGPUInstanceData* InstanceData, uint32 InstanceCount)
{
	check(InstanceCount <= ALV_MAX_INSTANCE_COUNT);
	const uint32 ValidBytes = InstanceCount * sizeof(FAmbientLightingVolumeGPUInstanceData);
	uint8* Dest = reinterpret_cast<uint8*>(OutUniformParameters.AmbientLightingVolumeInstances.GetData());
	if (ValidBytes > 0 && InstanceData!=nullptr)
	{
		FMemory::Memcpy(Dest, InstanceData, ValidBytes);
	}
	else
	{
		// With r.AmbientLightingVolume.SingleVolumePerVoxel, SampleAmbientLightingVolumesFromWorld() reads the first
		// instance without testing whether the voxel holds one, so it is zeroed when there is nothing to copy. A zeroed
		// instance has a falloff scale of zero, which makes its coverage zero at every position.
		FMemory::Memzero(Dest, sizeof(FAmbientLightingVolumeGPUInstanceData));
	}
	// Optimisation: remaining bytes are left uninitialized.
}

static void SetDummyAmbientLightingVolumeUniformParameters(FAmbientLightingVolumeUniformParameters& UniformParameters, FRDGTextureSRVRef TileCullingDataTextureArraySRV, FRDGTextureSRVRef WorldCullingDataTextureSRV)
{
	UniformParameters.AmbientLightingVolumeTileCullingDataTextureResolution = FUintVector2(1, 1);
	UniformParameters.AmbientLightingVolumeInstanceCount = 0;
	UniformParameters.AmbientLightingVolumeTilePixelSize = GetAmbientLightingVolumeTilePixelSize();
	SetAmbientLightingVolumeInstanceConstants(UniformParameters, nullptr, 0);
	UniformParameters.AmbientLightingVolumeTileCullingDataTexture = TileCullingDataTextureArraySRV;

	UniformParameters.AmbientLightingVolumeWorldCullingDataTextureResolution = FUintVector3(1, 1, 1);
	UniformParameters.AmbientLightingVolumeWorldCullingDataTextureResolutionInv = FVector3f(1.0f, 1.0f, 1.0f);
	UniformParameters.AmbientLightingVolumeTranslatedWorldCullingAABBMin = FVector3f::Zero();
	UniformParameters.AmbientLightingVolumeTranslatedWorldCullingAABBMax = FVector3f::One();
	UniformParameters.AmbientLightingVolumeWorldCullingMaxVoxelInstanceCount = 0;
	UniformParameters.AmbientLightingVolumeWorldCullingDataTexture = WorldCullingDataTextureSRV;
}

void SetDummyAmbientLightingVolumeUniformParameters(FRDGBuilder& GraphBuilder, FAmbientLightingVolumeUniformParameters& UniformParameters)
{
	FRDGTextureSRVRef TileCullingDataTextureArraySRV = GraphBuilder.CreateSRV(GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder));
	FRDGTextureSRVRef WorldCullingDataTextureSRV = GraphBuilder.CreateSRV(GSystemTextures.GetVolumetricBlackUintDummy(GraphBuilder));
	SetDummyAmbientLightingVolumeUniformParameters(UniformParameters, TileCullingDataTextureArraySRV, WorldCullingDataTextureSRV);
}

void SetDummyAmbientLightingVolumeForView(FRDGBuilder& GraphBuilder, FViewInfo& View)
{
	View.AmbientLightingVolumeViewData.GPUInstanceCount = 0;

	static FVector4f DummyCullingData(EForceInit::ForceInitToZero);
	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer = CreateVertexBuffer(GraphBuilder, TEXT("DUMMYAmbientLightingVolumeGPUInstanceCullingDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), 1), &DummyCullingData, sizeof(FVector4f) * 1, ERDGInitialDataFlags::NoCopy);
	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer, PF_A32B32G32R32F);

	View.AmbientLightingVolumeViewData.TileCullingDataTextureArray		= GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder);
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV	= GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray);
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV	= nullptr;

	View.AmbientLightingVolumeViewData.WorldCullingDataTexture = GSystemTextures.GetVolumetricBlackUintDummy(GraphBuilder);
	View.AmbientLightingVolumeViewData.WorldCullingDataTextureSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.WorldCullingDataTexture);
	View.AmbientLightingVolumeViewData.WorldCullingDataTextureUAV = nullptr;

	FAmbientLightingVolumeUniformParameters* UniformParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeUniformParameters>();
	SetDummyAmbientLightingVolumeUniformParameters(*UniformParameters, View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV, View.AmbientLightingVolumeViewData.WorldCullingDataTextureSRV);

	View.AmbientLightingVolumeViewData.UniformParameters = UniformParameters;
	View.AmbientLightingVolumeViewData.UniformBuffer = GraphBuilder.CreateUniformBuffer(UniformParameters);
	View.AmbientLightingVolumeViewData.CullingUniformBuffer = nullptr;	// No culling pass runs without instances.
}

void SetDummyAmbientLightingVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo>& Views)
{
	for (FViewInfo& View : Views)
	{
		SetDummyAmbientLightingVolumeForView(GraphBuilder, View);
	}
}

void SetDummyAmbientLightingVolumeForViews(FRDGBuilder& GraphBuilder, TArray<FViewInfo*>& Views)
{
	for (FViewInfo* View : Views)
	{
		SetDummyAmbientLightingVolumeForView(GraphBuilder, *View);
	}
}


/*=============================================================================
	FScene functions
=============================================================================*/

/** Whether the volume's runtime reflection capture should be registered in the scene. */
static bool ShouldRegisterAmbientLightingVolumeSceneCapture(const FAmbientLightingVolumeSceneProxy* VolumeProxy, EShaderPlatform ShaderPlatform)
{
	static auto* CVarRuntimeCapture = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.AmbientLightingVolume.AllowSceneCapture"));

	// Skip registration if we are in specified cubemap mode but have not specified a cubemap.
	if (VolumeProxy->FillMode == EReflectionCaptureFillMode::RuntimeCubemapCopy && !VolumeProxy->SourceCubemap)
	{
		return false;
	}

	const bool bContributesDiffuse = VolumeProxy->bSceneCaptureContributesDiffuse && PlatformSupportsDiffuseFromCapture(ShaderPlatform);

	return (bContributesDiffuse || VolumeProxy->bSceneCaptureContributesSpecular)
		&& CVarRuntimeCapture && CVarRuntimeCapture->GetValueOnAnyThread() != 0;
}

/** Whether a volume's skylight tint should be registered in Scene->AmbientLightingVolumes and applied to the scene. */
static bool ShouldRegisterAmbientLightingVolumeTint(const FAmbientLightingVolumeSceneProxy* VolumeProxy)
{
	static auto* CVarSkylightTint = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.AmbientLightingVolume.AllowSkylightTint"));

	return VolumeProxy->bTintEnabled && CVarSkylightTint && CVarSkylightTint->GetValueOnAnyThread() != 0;
}

void FScene::AddAmbientLightingVolume(class FAmbientLightingVolumeSceneProxy* VolumeProxy)
{
	check(VolumeProxy);
	if (!ProjectSupportsAmbientLightingVolumes(ShaderPlatform))
	{
		return; // Skip adding anything to skip later culling, rendering, etc.
	}

	FScene* Scene = this;

	// Tint registration is register-time and budget-independent: a volume contributes skylight tint whenever the tint
	// feature is on and the proxy is present in Scene->AmbientLightingVolumes, whether or not runtime capture is enabled
	// or currently within budget.
	if (ShouldRegisterAmbientLightingVolumeTint(VolumeProxy))
	{
		ENQUEUE_RENDER_COMMAND(FAddAmbientLightingVolumeTintCommand)(
			[Scene, VolumeProxy](FRHICommandListBase&)
		{
			check(!Scene->AmbientLightingVolumes.Contains(VolumeProxy));
			Scene->AmbientLightingVolumes.Push(VolumeProxy);
		});
	}

	// Every runtime captured volume is a budget candidate and starts active in the consume paths; the budget loop in
	// AllocateReflectionCaptures deactivates the over-budget subset and reactivates when back in budget.
	if (ShouldRegisterAmbientLightingVolumeSceneCapture(VolumeProxy, ShaderPlatform))
	{
		FReflectionEnvironmentSceneExtension& Extension = GetExtension<FReflectionEnvironmentSceneExtension>();

		if (VolumeProxy->FillMode == EReflectionCaptureFillMode::RuntimeSceneCapture)
		{
			Extension.ReflectionSceneData.RuntimeCaptureBudgetCandidates.AddUnique(VolumeProxy->ComponentGT);
		}

		Extension.ActivateRuntimeReflectionCapture(VolumeProxy);
	}
}

void FReflectionEnvironmentSceneExtension::UpdateAmbientLightingVolumeTransform(FAmbientLightingVolumeSceneProxy* VolumeProxy, const FMatrix& Transform)
{
	check(VolumeProxy);
	if (!ProjectSupportsAmbientLightingVolumes(Scene.GetShaderPlatform()))
	{
		return; // Nothing was ever registered, so there is nothing to update.
	}

	ENQUEUE_RENDER_COMMAND(FUpdateAmbientLightingVolumeTransformCommand)(
		[this, VolumeProxy, Transform](FRHICommandListBase& RHICmdList)
	{
		// FAmbientLightingVolumeSceneProxy::SetTransform derives InfluenceRadius from scale internally, so unlike the
		// baked path there is no radius to assign here.
		VolumeProxy->SetTransform(Transform);

		// No registry slot means nothing to republish, see UpdateAmbientLightingVolumeData
		if (VolumeProxy->PackedIndex != INDEX_NONE)
		{
			RefreshReflectionCaptureBounds(VolumeProxy, Transform, RHICmdList);
		}
	});
}

void FReflectionEnvironmentSceneExtension::UpdateAmbientLightingVolumeData(FAmbientLightingVolumeSceneProxy* VolumeProxy, const FAmbientLightingVolumeRenderData& NewData)
{
	check(VolumeProxy);
	if (!ProjectSupportsAmbientLightingVolumes(Scene.GetShaderPlatform()))
	{
		return; // Nothing was ever registered, so there is nothing to update.
	}

	ENQUEUE_RENDER_COMMAND(FUpdateAmbientLightingVolumeDataCommand)(
		[this, VolumeProxy, NewData](FRHICommandListBase& RHICmdList)
	{
		const bool bShapeChanged = VolumeProxy->VolumeShape != NewData.VolumeShape;
		const bool bTransitionDistanceChanged = VolumeProxy->SoftTransitionDistance != NewData.SoftTransitionDistance;
		const bool bCullDistanceChanged = VolumeProxy->CullDistance != NewData.CullDistance || VolumeProxy->CullDistanceFadeRange != NewData.CullDistanceFadeRange;

		VolumeProxy->ApplyRenderData(NewData);

		const bool bShouldRegisterTint = ShouldRegisterAmbientLightingVolumeTint(VolumeProxy);
		const bool bIsRegisteredForTint = Scene.AmbientLightingVolumes.Contains(VolumeProxy);
		if (bShouldRegisterTint && !bIsRegisteredForTint)
		{
			Scene.AmbientLightingVolumes.Push(VolumeProxy);
		}
		else if (!bShouldRegisterTint && bIsRegisteredForTint)
		{
			Scene.AmbientLightingVolumes.RemoveSingle(VolumeProxy);
		}

		// The cull distance is send into reflection capture uniform buffer along with the bounds.
		const bool bNeedsReflectionRegistryRefresh = bShapeChanged || bTransitionDistanceChanged || bCullDistanceChanged;

		// A tint-only volume, one disabled by r.AmbientLightingVolume.AllowSceneCapture, or one the budget loop
		// deactivated has no registry slot, so there is nothing to republish there and the refresh would only cost a
		// needless uniform buffer rebuild.
		const bool bNeedsBoundsRepublish = bNeedsReflectionRegistryRefresh && VolumeProxy->PackedIndex != INDEX_NONE;

		if (bShapeChanged || bNeedsBoundsRepublish)
		{
			const FMatrix CurrentTransform = VolumeProxy->VolumeTransform.ToMatrixWithScale();

			// InfluenceRadius changes depending on the selected shape, so we need to rederive it in SetTransform before publishing if the shape changed
			// And even if we don't need to republish, we still want to update InfluenceRadius so it's properly cached
			if (bShapeChanged)
			{
				VolumeProxy->SetTransform(CurrentTransform);
			}

			if (bNeedsBoundsRepublish)
			{
				RefreshReflectionCaptureBounds(VolumeProxy, CurrentTransform, RHICmdList);
			}
		}
	});
}

void FReflectionEnvironmentSceneExtension::ActivateRuntimeReflectionCapture(FAmbientLightingVolumeSceneProxy* VolumeProxy)
{
	check(VolumeProxy);

	ReflectionSceneData.AllocatedAmbientLightingVolumesGameThread.Add(VolumeProxy->ComponentGT);

	// A cubemap-sourced volume is added to PendingCubemapFills rather than RuntimeCaptureBudgetCandidates.
	if (VolumeProxy->FillMode == EReflectionCaptureFillMode::RuntimeCubemapCopy && SupportsTextureCubeArray(Scene.GetFeatureLevel()))
	{
		ReflectionSceneData.PendingCubemapFills.AddUnique(VolumeProxy->ComponentGT);
	}

	// Component is passed to the render thread but only as a key, and should not be dereferenced
	const UAmbientLightingVolumeComponent* ComponentKey = VolumeProxy->ComponentGT;

	// The extension is allocated for the lifetime of the scene, so capturing it is as safe as capturing the scene was.
	ENQUEUE_RENDER_COMMAND(FActivateRuntimeReflectionCaptureCommand)(
		[this, VolumeProxy, ComponentKey](FRHICommandListBase& RHICmdList)
	{
		// Already in the consume paths -- reactivating an active volume is a no-op (register-time add then a budget re-activate).
		if (VolumeProxy->PackedIndex != INDEX_NONE)
		{
			return;
		}

		ReflectionSceneData.SetRegisteredReflectionCapturesHasChanged();
		const int32 PackedIndex = ReflectionSceneData.RegisteredReflectionCaptures.Add(VolumeProxy);

		VolumeProxy->PackedIndex = PackedIndex;
		ReflectionSceneData.RegisteredReflectionCapturePositionAndRadius.Add(FSphere(VolumeProxy->Position.GetVector3d(), VolumeProxy->InfluenceRadius));

		if (Scene.GetFeatureLevel() <= ERHIFeatureLevel::ES3_1)
		{
			VolumeProxy->UpdateMobileUniformBuffer(RHICmdList);
		}

		// Suppress shading until the timesliced capture has produced a full cubemap. A reactivated volume
		// re-allocates a slot and re-renders, so any prior bRenderedForShading state must not leak through the fade-in.
		if (FCaptureComponentSceneState* State = ReflectionSceneData.AllocatedAmbientLightingVolumeState.Find(ComponentKey))
		{
			State->bRenderedForShading = false;
			ReflectionSceneData.AllocatedReflectionCaptureStateHasChanged = true;
		}

		checkSlow(ReflectionSceneData.RegisteredReflectionCaptures.Num() == ReflectionSceneData.RegisteredReflectionCapturePositionAndRadius.Num());
	});
}

void FReflectionEnvironmentSceneExtension::DeactivateRuntimeReflectionCapture(FAmbientLightingVolumeSceneProxy* VolumeProxy)
{
	check(VolumeProxy);

	ReflectionSceneData.AllocatedAmbientLightingVolumesGameThread.Remove(VolumeProxy->ComponentGT);

	// Drop any queued cubemap fill; the slot this volume owned is released below, so filling it would be pointless and
	// would leave a dangling entry keeping the capture path awake.
	ReflectionSceneData.PendingCubemapFills.Remove(VolumeProxy->ComponentGT);

	// Drop the in-flight timeslice if it belonged to this volume, so the render dispatch doesn't keep capturing faces
	// for a volume that is no longer active.
	if (ReflectionSceneData.RuntimeCaptureTimesliceComponent == VolumeProxy->ComponentGT)
	{
		ReflectionSceneData.RuntimeCaptureTimesliceComponent = nullptr;
	}

	// Reset runtime capture related values to defaults, so it starts at a fresh state if it is reactivated
	VolumeProxy->ComponentGT->RuntimeCaptureResetState();

	// Component is passed to the render thread but only as a key, and should not be dereferenced
	const UAmbientLightingVolumeComponent* ComponentKey = VolumeProxy->ComponentGT;

	ENQUEUE_RENDER_COMMAND(FDeactivateRuntimeReflectionCaptureCommand)(
		[this, VolumeProxy, ComponentKey](FRHICommandListBase&)
	{
		// Free any in-flight refresh blend owned by this volume so its reserved slot becomes available again.
		for (FReflectionEnvironmentSceneData::FSmoothBlendEntry& Entry : ReflectionSceneData.RuntimeSmoothBlendSlots)
		{
			if (Entry.OwningComponent == ComponentKey)
			{
				Entry = {};
			}
		}

		// Release the cubemap slot and shading state this volume owns, mirroring the baked ReleaseReflectionCubemap.
		if (const FCaptureComponentSceneState* State = ReflectionSceneData.AllocatedAmbientLightingVolumeState.Find(ComponentKey))
		{
			bool bReleaseSlot = true;

			// A shared slot is only released with its last member.
			if (FReflectionEnvironmentSceneData::FSharedCubemapSlot* SharedSlot = !State->SharedCubemapHash.IsZero() ? ReflectionSceneData.SharedCubemapSlots.Find(State->SharedCubemapHash) : nullptr)
			{
				SharedSlot->Members.RemoveSingleSwap(ComponentKey);

				bReleaseSlot = SharedSlot->Members.IsEmpty();
				if (bReleaseSlot)
				{
					ReflectionSceneData.SharedCubemapSlots.Remove(State->SharedCubemapHash);
				}
			}

			if (bReleaseSlot && ReflectionSceneData.CubemapArraySlotsUsed.IsValidIndex(State->CubemapIndex))
			{
				ReflectionSceneData.CubemapArraySlotsUsed[State->CubemapIndex] = false;
			}

			ReflectionSceneData.AllocatedAmbientLightingVolumeState.Remove(ComponentKey);
			ReflectionSceneData.AllocatedReflectionCaptureStateHasChanged = true;
		}

		if (ShouldCacheReflectionCaptures())
		{
			RemoveCachedReflectionCaptureFromAllPrimitives(VolumeProxy);
		}

		// Remove the capture from registered reflection captures and condense the array.
		if (!ReflectionSceneData.RegisteredReflectionCaptures.IsValidIndex(VolumeProxy->PackedIndex))
		{
			return;
		}

		ReflectionSceneData.SetRegisteredReflectionCapturesHasChanged();

		const int32 CaptureIndex = VolumeProxy->PackedIndex;
		ReflectionSceneData.RegisteredReflectionCaptures.RemoveAtSwap(CaptureIndex);
		ReflectionSceneData.RegisteredReflectionCapturePositionAndRadius.RemoveAtSwap(CaptureIndex);
		VolumeProxy->PackedIndex = INDEX_NONE;

		if (ReflectionSceneData.RegisteredReflectionCaptures.IsValidIndex(CaptureIndex))
		{
			FReflectionCaptureProxyBase* OtherCapture = ReflectionSceneData.RegisteredReflectionCaptures[CaptureIndex];
			OtherCapture->PackedIndex = CaptureIndex;
		}

		checkSlow(ReflectionSceneData.RegisteredReflectionCaptures.Num() == ReflectionSceneData.RegisteredReflectionCapturePositionAndRadius.Num());
	});
}

void FScene::RemoveAmbientLightingVolume(class FAmbientLightingVolumeSceneProxy* VolumeProxy)
{
	check(VolumeProxy);

	FScene* Scene = this;

	// If Ambient Lighting Volumes are unsupported, the proxy will not have been added to consume paths.
	const bool bSupported = ProjectSupportsAmbientLightingVolumes(ShaderPlatform);

	if (bSupported)
	{
		// Pull the volume out of the runtime consume paths first (enqueued before the delete below, so no registry entry is
		// left pointing at a proxy about to be freed), then forget it as a budget candidate.
		FReflectionEnvironmentSceneExtension& Extension = GetExtension<FReflectionEnvironmentSceneExtension>();
		Extension.DeactivateRuntimeReflectionCapture(VolumeProxy);
		Extension.ReflectionSceneData.RuntimeCaptureBudgetCandidates.Remove(VolumeProxy->ComponentGT);
	}

	ENQUEUE_RENDER_COMMAND(FRemoveAmbientLightingVolumeCommand)(
		[Scene, VolumeProxy, bSupported](FRHICommandListBase&)
	{
		if (bSupported)
		{
			Scene->AmbientLightingVolumes.RemoveSingle(VolumeProxy);
		}

		delete VolumeProxy;
	});
}

bool FScene::HasAnyAmbientLightingVolume() const
{
	return AmbientLightingVolumes.Num() > 0;
}


/*=============================================================================
	Ambient lighting volume tiled culling
=============================================================================*/

class FAmbientLightingVolumeTiledCullingCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeTiledCullingCS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeTiledCullingCS, FGlobalShader);

public:
	const static uint32 GroupSize = 8;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, MaxALVCount)
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAmbientLightingVolumeUniformParameters, ALV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, AmbientLightingVolumeCullingDataBuffer)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<uint>, AmbientLightingVolumeTileCullingDataTextureUAV)
		SHADER_PARAMETER(FVector4f, LeftPlane)
		SHADER_PARAMETER(FVector4f, RightPlane)
		SHADER_PARAMETER(FVector4f, TopPlane)
		SHADER_PARAMETER(FVector4f, BottomPlane)
		SHADER_PARAMETER(FVector4f, NearPlane)
		SHADER_PARAMETER(FVector2f, ViewToTileSpaceRatio)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
	}
};
IMPLEMENT_GLOBAL_SHADER(FAmbientLightingVolumeTiledCullingCS, "/Engine/Private/AmbientLightingVolumes/AmbientLightingVolumeCulling.usf", "AmbientLightingVolumeTiledCullingCS", SF_Compute);

#if !D_ALV_DISABLE_TILE_CULLING
static void AmbientLightingVolumeViewTiledCullingPass(FViewInfo& View, FRDGBuilder& GraphBuilder)
{
	check(View.AmbientLightingVolumeViewData.GPUInstanceCount > 0);
	FIntVector TileCullingDataTextureSize = View.AmbientLightingVolumeViewData.TileCullingDataTextureArray->Desc.GetSize();

	FAmbientLightingVolumeTiledCullingCS::FParameters* PassParameters	= GraphBuilder.AllocParameters<FAmbientLightingVolumeTiledCullingCS::FParameters>();
	PassParameters->MaxALVCount = View.AmbientLightingVolumeViewData.TileCullingDataTextureArray->Desc.ArraySize - 1;
	PassParameters->View												= View.ViewUniformBuffer;

	// This pass writes the culling data textures, so bind the culling variant of the uniform buffer: it references dummy culling data textures instead.
	PassParameters->ALV													= View.AmbientLightingVolumeViewData.CullingUniformBuffer;

	PassParameters->AmbientLightingVolumeCullingDataBuffer				= View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV;
	PassParameters->AmbientLightingVolumeTileCullingDataTextureUAV		= View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV;

	auto ConvertPlaneToVector4f = [&](FVector4f& OutVec4f, auto& Plane, bool bFlipPlane)
	{
		OutVec4f.X = Plane.X;
		OutVec4f.Y = Plane.Y;
		OutVec4f.Z = Plane.Z;
		OutVec4f.W = Plane.W;
		if (bFlipPlane)
		{
			// We swap some of the planes normal so that they are lerpable while avoiding potential null normal and precision issue at the middle of the frustum.
			OutVec4f.X *= -1.0f;
			OutVec4f.Y *= -1.0f;
			OutVec4f.Z *= -1.0f;
			OutVec4f.W *= -1.0f;
		}
	};

	const FMatrix& TranslatedWorldToClip = View.ViewMatrices.GetTranslatedWorldToClip();

	// Create the TranslatedWorld clip planes used for culling similarly to SetupViewFrustum().
	FConvexVolume TranslatedWorldViewFrustum;
	GetViewFrustumBounds(TranslatedWorldViewFrustum, TranslatedWorldToClip, false);

	if (TranslatedWorldViewFrustum.Planes.Num() >= 4)
	{
		FPlane NearClippingPlane = FPlane(EForceInit::ForceInit);
		TranslatedWorldToClip.GetFrustumNearPlane(NearClippingPlane);

		ConvertPlaneToVector4f(PassParameters->LeftPlane,	TranslatedWorldViewFrustum.Planes[0],	false);
		ConvertPlaneToVector4f(PassParameters->RightPlane,	TranslatedWorldViewFrustum.Planes[1],	true);
		ConvertPlaneToVector4f(PassParameters->TopPlane,	TranslatedWorldViewFrustum.Planes[2],	true);
		ConvertPlaneToVector4f(PassParameters->BottomPlane,	TranslatedWorldViewFrustum.Planes[3],	false);

		ConvertPlaneToVector4f(PassParameters->NearPlane,	NearClippingPlane, false);
	}
	else
	{
		// Disable culling and make each volume visible.
		PassParameters->LeftPlane	= FVector4f::Zero();
		PassParameters->RightPlane	= FVector4f::Zero();
		PassParameters->TopPlane	= FVector4f::Zero();
		PassParameters->BottomPlane	= FVector4f::Zero();
		PassParameters->NearPlane	= FVector4f::Zero();
	}

	float TileCoveredResolutionX = View.AmbientLightingVolumeViewData.UniformParameters->AmbientLightingVolumeTilePixelSize * View.AmbientLightingVolumeViewData.UniformParameters->AmbientLightingVolumeTileCullingDataTextureResolution.X;
	float TileCoveredResolutionY = View.AmbientLightingVolumeViewData.UniformParameters->AmbientLightingVolumeTilePixelSize * View.AmbientLightingVolumeViewData.UniformParameters->AmbientLightingVolumeTileCullingDataTextureResolution.Y;
	PassParameters->ViewToTileSpaceRatio = FVector2f(TileCoveredResolutionX * View.CachedViewUniformShaderParameters->ViewSizeAndInvSize.Z, TileCoveredResolutionY * View.CachedViewUniformShaderParameters->ViewSizeAndInvSize.W);

	TileCullingDataTextureSize.Z = 1;
	const FIntVector NumGroups = FIntVector::DivideAndRoundUp(TileCullingDataTextureSize, FAmbientLightingVolumeTiledCullingCS::GroupSize);

	ERDGPassFlags PassFlag = GetAmbientLightingVolumeTileCullingUseAsync() ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;
	TShaderMapRef<FAmbientLightingVolumeTiledCullingCS> ComputeShader(View.ShaderMap);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("AmbientLightingVolume.TiledCulling"), PassFlag, ComputeShader, PassParameters, NumGroups);
}
#endif // !D_ALV_DISABLE_TILE_CULLING


/*=============================================================================
	Ambient lighting volume world culling
=============================================================================*/

class FAmbientLightingVolumeWorldCullingCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeWorldCullingCS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeWorldCullingCS, FGlobalShader);

public:
	const static uint32 GroupSize = 4;	// 4x4x4 threads, one per voxel of the 3D culling grid.

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAmbientLightingVolumeUniformParameters, ALV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, AmbientLightingVolumeCullingDataBuffer)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<uint>, AmbientLightingVolumeWorldCullingDataTextureUAV)
	END_SHADER_PARAMETER_STRUCT()

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
	}
};
IMPLEMENT_GLOBAL_SHADER(FAmbientLightingVolumeWorldCullingCS, "/Engine/Private/AmbientLightingVolumes/AmbientLightingVolumeCulling.usf", "AmbientLightingVolumeWorldCullingCS", SF_Compute);

static void AmbientLightingVolumeViewWorldCullingPass(FViewInfo& View, FRDGBuilder& GraphBuilder)
{
	check(View.AmbientLightingVolumeViewData.GPUInstanceCount > 0);

	FAmbientLightingVolumeWorldCullingCS::FParameters* PassParameters	= GraphBuilder.AllocParameters<FAmbientLightingVolumeWorldCullingCS	::FParameters>();
	PassParameters->View												= View.ViewUniformBuffer;

	// This pass writes the culling data textures, so bind the culling variant of the uniform buffer: it references dummy culling data textures instead.
	PassParameters->ALV													= View.AmbientLightingVolumeViewData.CullingUniformBuffer;

	PassParameters->AmbientLightingVolumeCullingDataBuffer				= View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV;
	PassParameters->AmbientLightingVolumeWorldCullingDataTextureUAV		= View.AmbientLightingVolumeViewData.WorldCullingDataTextureUAV;

	// One thread per voxel of the culling grid (the texture Z dimension also contains the per voxel instance lists, so do not dispatch over it).
	const FUintVector3& WorldCullingResolution = View.AmbientLightingVolumeViewData.UniformParameters->AmbientLightingVolumeWorldCullingDataTextureResolution;
	const FIntVector NumGroups = FIntVector::DivideAndRoundUp(FIntVector(WorldCullingResolution.X, WorldCullingResolution.Y, WorldCullingResolution.Z), FAmbientLightingVolumeWorldCullingCS::GroupSize);

	ERDGPassFlags PassFlag = GetAmbientLightingVolumeWorldCullingUseAsync() ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;
	TShaderMapRef<FAmbientLightingVolumeWorldCullingCS> ComputeShader(View.ShaderMap);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("AmbientLightingVolume.WorldCulling"), PassFlag, ComputeShader, PassParameters, NumGroups);
}


/*=============================================================================
	Ambient lighting volume visualization shaders
=============================================================================*/

class FAmbientLightingVolumeTileCullingVisualisePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeTileCullingVisualisePS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeTileCullingVisualisePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAmbientLightingVolumeUniformParameters, ALV)
		SHADER_PARAMETER(int32, AmbientLightingVolumeTileDebug)
		RENDER_TARGET_BINDING_SLOTS()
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
		OutEnvironment.SetDefine(TEXT("ALV_VIS_TILECULLING_PS"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FAmbientLightingVolumeTileCullingVisualisePS, "/Engine/Private/AmbientLightingVolumes/AmbientLightingVolumeVis.usf", "AmbientLightingVolumeTileCullingVisualisePS", SF_Pixel);

class FAmbientLightingVolumeWorldCullingVisualisePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeWorldCullingVisualisePS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeWorldCullingVisualisePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAmbientLightingVolumeUniformParameters, ALV)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepthTexture)
		RENDER_TARGET_BINDING_SLOTS()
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
		OutEnvironment.SetDefine(TEXT("ALV_VIS_WORLDCULLING_PS"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FAmbientLightingVolumeWorldCullingVisualisePS, "/Engine/Private/AmbientLightingVolumes/AmbientLightingVolumeVis.usf", "AmbientLightingVolumeWorldCullingVisualisePS", SF_Pixel);


/*=============================================================================
	Ambient lighting volume priority debug coloring
=============================================================================*/

#if UE_ENABLE_DEBUG_DRAWING

namespace AmbientLightingVolumeDebug
{
	// Hue 170 (blue) to 0 (red).
	static constexpr float LowestPriorityHue = 170.0f; // Blue
	static constexpr float HighestPriorityHue = 0.0f; // Red

	// Scale applied to volumes that were culled never reached the GPU instance buffer.
	static constexpr float DroppedVolumeColorScale = 0.25f;

	/** Range of authored priorities across the scene's volumes.  False when the scene has none, leaving the outputs untouched. */
	static bool GetScenePriorityRange(const FScene* Scene, int32& OutMinPriority, int32& OutMaxPriority)
	{
		if (Scene->AmbientLightingVolumes.IsEmpty())
		{
			return false;
		}

		OutMinPriority = MAX_int32;
		OutMaxPriority = MIN_int32;
		for (const FAmbientLightingVolumeSceneProxy* Proxy : Scene->AmbientLightingVolumes)
		{
			const int32 Priority = Proxy->VolumeSortPriority;
			OutMinPriority = FMath::Min(OutMinPriority, Priority);
			OutMaxPriority = FMath::Max(OutMaxPriority, Priority);
		}

		return true;
	}

	/** Using a precalculated Min/MaxPriority from GetScenePriorityRange, return the color corresponding to a given VolumeSortPriority for this scene. */
	static FLinearColor GetPriorityRampColor(int32 Priority, int32 MinPriority, int32 MaxPriority)
	{
		check(MaxPriority >= MinPriority);

		// If MaxPriority == MinPriority, then all volumes in the scene share a priority. Default to the middle hue.
		// Saturate so a Priority outside the range cannot push the hue outside [HighestPriorityHue, LowestPriorityHue] and wrap the uint8.
		const float Alpha = (MaxPriority > MinPriority) ? FMath::Clamp(float(Priority - MinPriority) / float(MaxPriority - MinPriority), 0.0f, 1.0f) : 0.5f;
		const uint8 Hue = uint8(FMath::RoundToInt(FMath::Lerp(LowestPriorityHue, HighestPriorityHue, Alpha)));

		FLinearColor Color = FLinearColor::MakeFromHSV8(Hue, 0xFF, 0xFF);
		Color.A = 1.0f;
		return Color;
	}
}

static void DrawAmbientLightingVolumeDebugWireframes(const FScene* Scene, FViewInfo& View, const TBitArray<>& SubmittedMask)
{
	int32 MinPriority = 0;
	int32 MaxPriority = 0;
	if (!ShouldDrawAmbientLightingVolumeDebugWireframes() || !AmbientLightingVolumeDebug::GetScenePriorityRange(Scene, MinPriority, MaxPriority))
	{
		return;
	}

	FSimpleElementCollector& DebugPDI = View.DebugSimpleElementCollector;

	for (int32 VolumeIndex = 0; VolumeIndex < Scene->AmbientLightingVolumes.Num(); ++VolumeIndex)
	{
		FAmbientLightingVolumeSceneProxy* Proxy = Scene->AmbientLightingVolumes[VolumeIndex];

		FLinearColor Color = AmbientLightingVolumeDebug::GetPriorityRampColor(Proxy->VolumeSortPriority, MinPriority, MaxPriority);
		if (!SubmittedMask.IsValidIndex(VolumeIndex) || !SubmittedMask[VolumeIndex])
		{
			Color *= AmbientLightingVolumeDebug::DroppedVolumeColorScale;
			Color.A = 1.0f;
		}

		if (Proxy->VolumeShape == EAmbientLightingVolumeShape::Sphere)
		{
			DrawWireSphereAutoSides(&DebugPDI, Proxy->VolumeTransform, Color, 1.0f, SDPG_Foreground);
		}
		else
		{
			DrawWireBox(&DebugPDI, Proxy->VolumeTransform.ToMatrixWithScale(), FBox::BuildAABB(FVector::Zero(), FVector::One()), Color, SDPG_Foreground);
		}
	}
}

#else // UE_ENABLE_DEBUG_DRAWING

static void DrawAmbientLightingVolumeDebugWireframes(const FScene* Scene, FViewInfo& View, const TBitArray<>& SubmittedMask)
{
}

#endif // UE_ENABLE_DEBUG_DRAWING


/*=============================================================================
	Ambient lighting volume priority legend
=============================================================================*/

bool ShouldRenderAmbientLightingVolumePriorityLegend(const FScene* Scene, const FSceneViewFamily& SceneViewFamily)
{
#if UE_ENABLE_DEBUG_DRAWING
	int32 MinPriority = 0;
	int32 MaxPriority = 0;

	return Scene != nullptr
		&& ShouldRenderAmbientLightingVolume(Scene, SceneViewFamily)
		&& SceneViewFamily.EngineShowFlags.OnScreenDebug
		&& ShouldDrawAmbientLightingVolumeDebugWireframeLegend()
		&& AmbientLightingVolumeDebug::GetScenePriorityRange(Scene, MinPriority, MaxPriority);
#else
	return false;
#endif // UE_ENABLE_DEBUG_DRAWING
}

void AddAmbientLightingVolumePriorityLegendPass(FRDGBuilder& GraphBuilder, const FScene* Scene, const FViewInfo& View, FScreenPassRenderTarget Output)
{
#if UE_ENABLE_DEBUG_DRAWING
	int32 MinPriority = 0;
	int32 MaxPriority = 0;
	if (!Output.IsValid() || !AmbientLightingVolumeDebug::GetScenePriorityRange(Scene, MinPriority, MaxPriority))
	{
		return;
	}

	// Snapshot everything the canvas lambda reads, so it does not reach back into the scene or the view.
	const uint32 SubmittedCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
	const int32 TotalCount = Scene->AmbientLightingVolumes.Num();

	// Collect information on scene capture cubemap array slots used. ALVs with CaptureSource=SpecifiedCubemap can
	// share a cubemap array slot if multiple reference the same source cubemap UTexture and have the same SourceCubemapAngle and bApplyDiffuse.
	const FReflectionEnvironmentSceneData& ReflectionSceneData = Scene->GetExtension<FReflectionEnvironmentSceneExtension>().ReflectionSceneData;
	const int32 SharedSlotCount = ReflectionSceneData.SharedCubemapSlots.Num();
	int32 SharedMemberCount = 0;
	for (const TPair<FXxHash64, FReflectionEnvironmentSceneData::FSharedCubemapSlot>& Pair : ReflectionSceneData.SharedCubemapSlots)
	{
		SharedMemberCount += Pair.Value.Members.Num();
	}
	const int32 ArraySlotsUsed = ReflectionSceneData.CubemapArraySlotsUsed.CountSetBits();
	const int32 ArraySlotsMax = ReflectionSceneData.CubemapArray.IsValid() ? ReflectionSceneData.CubemapArray.GetMaxRegularCubemaps() : 0;

	AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("AmbientLightingVolume.PriorityLegend"), View, Output,
		[MinPriority, MaxPriority, SubmittedCount, TotalCount, SharedSlotCount, SharedMemberCount, ArraySlotsUsed, ArraySlotsMax](FCanvas& Canvas)
		{
			const FIntRect& OutputViewRect = Canvas.GetViewRect();

			const float DPIScale = Canvas.GetDPIScale();
			Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(OutputViewRect.Width(), OutputViewRect.Height())));

			const UFont* StatsFont = GetStatsFont();

			auto GetStringWidth = [StatsFont](const FString& Text)
			{
				int32 SizeX = 0;
				int32 SizeY = 0;
				StringSize(StatsFont, SizeX, SizeY, Text);
				return float(SizeX);
			};

			auto DrawString = [&Canvas, StatsFont](float X, float Y, const FString& Text)
			{
				Canvas.DrawShadowedString(X, Y, Text, StatsFont, FLinearColor::White);
			};

			const int32 BorderWidth = 2;
			const int32 OffsetFromViewBottom = 106;
			const int32 LegendWidth = 400;
			const int32 LegendHeight = 20;
			const int32 NumSlices = 64;
			const float LineHeight = 16.0f;

			const float LegendPosX = float(OutputViewRect.Min.X + (OutputViewRect.Width() / 2) - (LegendWidth / 2));
			const float LegendPosY = float(OutputViewRect.Max.Y - OffsetFromViewBottom);

			// Title, centered over the bar.
			const FString Title(TEXT("Ambient Lighting Volume Priority"));
			int32 TitleSizeX = 0;
			int32 TitleSizeY = 0;
			StringSize(StatsFont, TitleSizeX, TitleSizeY, Title);
			DrawString(LegendPosX + (LegendWidth * 0.5f) - (float(TitleSizeX) * 0.5f), LegendPosY - float(TitleSizeY) - 4.0f, Title);

			// Thin black border, drawn behind the ramp so the slices cover its interior.
			Canvas.DrawTile(LegendPosX - BorderWidth, LegendPosY - BorderWidth, LegendWidth + BorderWidth * 2, LegendHeight + BorderWidth * 2, 0, 0, 1, 1, FLinearColor::Black);

			// The ramp.  Slice edges are computed in float and rounded, and each slice is widened by a pixel, so integer
			// truncation cannot leave the black border showing through as seams between slices.
			const bool bHasRange = MaxPriority > MinPriority;
			for (int32 SliceIndex = 0; SliceIndex < NumSlices; ++SliceIndex)
			{
				const float SliceMinX = FMath::RoundToFloat(float(LegendWidth) * float(SliceIndex) / float(NumSlices));
				const float SliceMaxX = FMath::RoundToFloat(float(LegendWidth) * float(SliceIndex + 1) / float(NumSlices));

				const int32 SlicePriority = bHasRange
					? FMath::RoundToInt(FMath::Lerp(float(MinPriority), float(MaxPriority), float(SliceIndex) / float(NumSlices - 1)))
					: MinPriority;

				Canvas.DrawTile(LegendPosX + SliceMinX, LegendPosY, SliceMaxX - SliceMinX + 1.0f, LegendHeight, 0, 0, 1, 1, AmbientLightingVolumeDebug::GetPriorityRampColor(SlicePriority, MinPriority, MaxPriority));
			}

			// Range labels under the bar. A degenerate range gets a single centered label rather than two identical ends.
			float TextY = LegendPosY + LegendHeight + 4.0f;
			if (bHasRange)
			{
				const FString MaxLabel = FString::Printf(TEXT("%+d"), MaxPriority);
				DrawString(LegendPosX, TextY, FString::Printf(TEXT("%+d"), MinPriority));
				DrawString(LegendPosX + LegendWidth - GetStringWidth(MaxLabel), TextY, MaxLabel);
			}
			else
			{
				const FString OnlyLabel = FString::Printf(TEXT("all volumes at %+d"), MinPriority);
				DrawString(LegendPosX + (LegendWidth * 0.5f) - (GetStringWidth(OnlyLabel) * 0.5f), TextY, OnlyLabel);
			}

			// Info on how many volumes have been culled.
			TextY += LineHeight;
			DrawString(LegendPosX, TextY, FString::Printf(TEXT("Skylight Tint Volumes: %u / %d submitted (%d culled)"), SubmittedCount, TotalCount, TotalCount - SubmittedCount));

			TextY += LineHeight;
			DrawString(LegendPosX, TextY, FString::Printf(TEXT("Specified Cubemap Slots: %d (%d volumes) | Cubemap Array: %d / %d"), SharedSlotCount, SharedMemberCount, ArraySlotsUsed, ArraySlotsMax));
		});
#endif // UE_ENABLE_DEBUG_DRAWING
}


/*=============================================================================
	GPU instance buffer creation + culling dispatch
=============================================================================*/

float FAmbientLightingVolumeGPUInstanceData::GetMaximumScale() const
{
	// Each row is a unit axis divided by the half extent along it.
	const FVector3f Scales(
		1.0f / FVector3f(TranslatedWorldToUnitVolume[0]).Size(),
		1.0f / FVector3f(TranslatedWorldToUnitVolume[1]).Size(),
		1.0f / FVector3f(TranslatedWorldToUnitVolume[2]).Size());

	const uint32 VolumeShape = Flags & 0x1;

	if (VolumeShape == uint32(UAmbientLightingVolumeComponentShape::Sphere))
	{
		// Bounding sphere over the ellipsoid.
		return FMath::Max3(Scales.X, Scales.Y, Scales.Z);
	}

	// Box as AABB so bounding sphere of radius matching the diagonal.
	return FMath::Sqrt(Scales.X * Scales.X + Scales.Y * Scales.Y + Scales.Z * Scales.Z);
}

static void CreateViewAmbientLightingVolumeBufferSRV(const FScene* Scene, FViewInfo& View, FRDGBuilder& GraphBuilder, TBitArray<>* OutDebugSubmittedMask)
{
	const uint32 InstanceCount = (uint32)Scene->AmbientLightingVolumes.Num();
	if (InstanceCount == 0)
	{
		SetDummyAmbientLightingVolumeForView(GraphBuilder, View);
		return;
	}

	// Temporary unsorted GPU instance data and per-instance translated world-space center positions, used while we build the sort keys.
	FAmbientLightingVolumeGPUInstanceData* UnsortedInstanceData = (FAmbientLightingVolumeGPUInstanceData*)GraphBuilder.Alloc(sizeof(FAmbientLightingVolumeGPUInstanceData) * InstanceCount, 16);
	FVector3f* UnsortedCenterTranslatedWorldPos = (FVector3f*)GraphBuilder.Alloc(sizeof(FVector3f) * InstanceCount, 16);
	FBox3d*    UnsortedWorldAABB = (FBox3d*)GraphBuilder.Alloc(sizeof(FBox3d) * InstanceCount, 16);
	TArray<FAmbientLightingVolumeSortKey> SortKeys;
	SortKeys.SetNumUninitialized(InstanceCount);

#if UE_ENABLE_DEBUG_DRAWING
	TArray<int32> UnsortedSceneIndices;
	if (OutDebugSubmittedMask)
	{
		OutDebugSubmittedMask->Init(false, int32(InstanceCount));
		UnsortedSceneIndices.SetNumUninitialized(int32(InstanceCount));
	}
#endif // UE_ENABLE_DEBUG_DRAWING

	const FConvexVolume& ViewFrustum = View.GetCullingFrustum();
	const bool bLumenIsUsed = PlatformSupportsAmbientLightingVolumesOnLumen(View.GetShaderPlatform()) && (ShouldRenderLumenDiffuseGI(Scene, View) || ShouldRenderLumenReflections(View));

	uint32 FinalCount = 0;
	for (int32 VolumeIndex = 0; VolumeIndex < Scene->AmbientLightingVolumes.Num(); ++VolumeIndex)
	{
		FAmbientLightingVolumeSceneProxy* Proxy = Scene->AmbientLightingVolumes[VolumeIndex];

		const bool bIsIdentity = (Proxy->BlendMode == uint8(EAmbientLightingVolumeBlendMode::Multiply))
			&& Proxy->DiffuseTint.R == 1.0f && Proxy->DiffuseTint.G == 1.0f && Proxy->DiffuseTint.B == 1.0f
			&& Proxy->SpecularTint.R == 1.0f && Proxy->SpecularTint.G == 1.0f && Proxy->SpecularTint.B == 1.0f;
	
		if (!Proxy->bTintEnabled || bIsIdentity)
		{
			continue;
		}

		// Volumes beyond their cull distance are skipped entirely so that they do not extend the world voxel culling AABB.
		const float DistanceFade = FAmbientLightingVolumeRenderData::ComputeCullDistanceFade(
			float(FVector::Dist(View.ViewMatrices.GetViewOrigin(), Proxy->VolumeTransform.GetTranslation())),
			Proxy->CullDistance, Proxy->CullDistanceFadeRange);
		if (DistanceFade <= 0.0f)
		{
			continue;
		}

		const FVector3f VolumeTranslatedWorldPosition(View.ViewMatrices.GetPreViewTranslation() + Proxy->VolumeTransform.GetTranslation());

		// We compute a tight min/max box extent of the volume for world space voxel culling and view frustum culling.
		FVector BoxCenter = Proxy->VolumeTransform.GetTranslation();
		FMatrix VolumeTransformMatrix = Proxy->VolumeTransform.ToMatrixWithScale();
		const FVector BoxVertex000 = VolumeTransformMatrix.TransformVector(FVector(-1.0, -1.0, -1.0));
		const FVector BoxVertex001 = VolumeTransformMatrix.TransformVector(FVector(-1.0, -1.0,  1.0));
		const FVector BoxVertex011 = VolumeTransformMatrix.TransformVector(FVector(-1.0,  1.0,  1.0));
		const FVector BoxVertex010 = VolumeTransformMatrix.TransformVector(FVector(-1.0,  1.0, -1.0));

		FVector Points[8] = { -BoxVertex000, BoxVertex000, -BoxVertex001, BoxVertex001, -BoxVertex011, BoxVertex011, -BoxVertex010, BoxVertex010 };
		FBox3d WorldAABB(Points, 8);
		WorldAABB = WorldAABB.MoveTo(BoxCenter);

		// When lumen is not used, we can ignore volumes that are out of the view frustum.
		if (!bLumenIsUsed)
		{
			if (!ViewFrustum.IntersectBox(WorldAABB.GetCenter(), WorldAABB.GetExtent()))
			{
				continue;
			}
		}

		FAmbientLightingVolumeGPUInstanceData* It = &UnsortedInstanceData[FinalCount];

		// Keeps the inverse scales finite for degenerate volumes.
		const FVector3f Scales = FVector3f(Proxy->VolumeTransform.GetScale3D().GetAbs()).ComponentMax(FVector3f(0.0001f));
		const FVector3f InvScales = FVector3f(1.0f) / Scales;
		const float SoftTransitionDistance = Proxy->SoftTransitionDistance;
		const bool bIsSphere = uint32(Proxy->VolumeShape) == uint32(UAmbientLightingVolumeComponentShape::Sphere);

		auto MakeUnitVolumeRow = [&VolumeTranslatedWorldPosition](const FVector3f& UnitAxis, float InvScale)
		{
			const FVector3f ScaledAxis = UnitAxis * InvScale;
			return FVector4f(ScaledAxis, -FVector3f::DotProduct(ScaledAxis, VolumeTranslatedWorldPosition));
		};
		It->TranslatedWorldToUnitVolume[0] = MakeUnitVolumeRow(FVector3f(Proxy->VolumeTransform.GetUnitAxis(EAxis::X)), InvScales.X);
		It->TranslatedWorldToUnitVolume[1] = MakeUnitVolumeRow(FVector3f(Proxy->VolumeTransform.GetUnitAxis(EAxis::Y)), InvScales.Y);
		It->TranslatedWorldToUnitVolume[2] = MakeUnitVolumeRow(FVector3f(Proxy->VolumeTransform.GetUnitAxis(EAxis::Z)), InvScales.Z);

		It->FalloffScale	= bIsSphere ? InvScales * SoftTransitionDistance : Scales / SoftTransitionDistance;

		// No need to represent negative tints
		It->DiffuseTint		= FVector3f(FMath::Max(Proxy->DiffuseTint.R, 0.0f), FMath::Max(Proxy->DiffuseTint.G, 0.0f), FMath::Max(Proxy->DiffuseTint.B, 0.0f));
		It->SpecularTint	= FVector3f(FMath::Max(Proxy->SpecularTint.R, 0.0f), FMath::Max(Proxy->SpecularTint.G, 0.0f), FMath::Max(Proxy->SpecularTint.B, 0.0f));

		ensure(uint32(Proxy->VolumeShape) == 0 || uint32(Proxy->VolumeShape) == 1); // Only two shapes supported for now, see the Flags bits.
		ensure(uint32(Proxy->BlendMode) == 0 || uint32(Proxy->BlendMode) == 1);		// Only two blend modes supported for now, see the Flags bits.
		It->Flags			= (uint32(Proxy->VolumeShape) & 0x1) | ((Proxy->BlendMode == uint8(EAmbientLightingVolumeBlendMode::AlphaBlend) ? 1u : 0u) << 1);
		It->DistanceFade	= DistanceFade;
		It->Padding1		= 0;

		// Cache the translated world space center so we can compute the per-view distance for sorting below.
		UnsortedCenterTranslatedWorldPos[FinalCount] = VolumeTranslatedWorldPosition;
		UnsortedWorldAABB[FinalCount]				 = WorldAABB;

#if UE_ENABLE_DEBUG_DRAWING
		if (OutDebugSubmittedMask)
		{
			UnsortedSceneIndices[int32(FinalCount)] = VolumeIndex;
		}
#endif // UE_ENABLE_DEBUG_DRAWING

		FAmbientLightingVolumeSortKey* SortKey	= &SortKeys[FinalCount];
		SortKey->AmbientLightVolume.Index			= FinalCount;
		SortKey->AmbientLightVolume.Distance		= 0;	// Filled up right before sorting according to a view
		SortKey->AmbientLightVolume.Priority		= FAmbientLightingVolumeRenderData::MaxAbsVolumeSortPriority - Proxy->VolumeSortPriority; // Inverted so that the ascending sort puts the highest priority first

		FinalCount++;
	}

	if (FinalCount == 0)
	{
		SetDummyAmbientLightingVolumeForView(GraphBuilder, View);
		return;
	}

	// Shrink the array to only what is needed in order for the sort to correctly work on only what is needed.
	SortKeys.SetNum(FinalCount, EAllowShrinking::No);

	// 1. Sort all the volumes by priority then distance, highest priority and nearest first.
	const FVector3f ViewTranslatedWorldPosition = FVector3f(View.ViewMatrices.GetTranslatedViewMatrix().GetOrigin());
	for (uint32 i = 0; i < FinalCount; ++i)
	{
		const uint64 Index = SortKeys[i].AmbientLightVolume.Index;
		const float DistanceToView = (UnsortedCenterTranslatedWorldPos[Index] - ViewTranslatedWorldPosition).Size();
		SortKeys[i].AmbientLightVolume.Distance = BitCast<uint32>(DistanceToView);
	}
	SortKeys.Sort();

	// We limit the instance count to the maximum of instance we can have per tile. Lower priority/back-most volumes are discarded first.
	const uint32 AmbientLightingVolumeTileMaxInstanceCount = GetAmbientLightingVolumeTileMaxInstanceCount();
	FinalCount = FMath::Min(FinalCount, AmbientLightingVolumeTileMaxInstanceCount);

	FBox3d TranslatedWorldAABB(EForceInit::ForceInit);

	// 2. Build the final GPU data in sorted order: packed instances go to the constant buffer array, bounding spheres to the culling buffer.
	FAmbientLightingVolumeGPUInstanceData* InstanceData = (FAmbientLightingVolumeGPUInstanceData*)GraphBuilder.Alloc(sizeof(FAmbientLightingVolumeGPUInstanceData) * FinalCount, 16);
	FVector4f* TranslatedWorldCullingData = (FVector4f*)GraphBuilder.Alloc(sizeof(FVector4f) * FinalCount, 16);
	for (uint32 i = 0; i < FinalCount; ++i)
	{
		const FAmbientLightingVolumeSortKey SortedKey = SortKeys[i];
		const int32 CompactedIndex = int32(SortedKey.AmbientLightVolume.Index);
		InstanceData[i] = UnsortedInstanceData[CompactedIndex];

		// Culling data is a bounding sphere (center in translated world space, radius = maximum axis scale).
		const FVector3f& TranslatedWorldCenter = UnsortedCenterTranslatedWorldPos[CompactedIndex];
		const float SphereRadius = InstanceData[i].GetMaximumScale();
		TranslatedWorldCullingData[i] = FVector4f(TranslatedWorldCenter, SphereRadius);

		// Only extend the world voxel culling AABB if that volume needs to be accounted for.
		const FBox3d WorldAABB = UnsortedWorldAABB[CompactedIndex];
		FBox3d VolumeTranslatedWorldAABB = WorldAABB.MoveTo(WorldAABB.GetCenter() + View.ViewMatrices.GetPreViewTranslation());
		TranslatedWorldAABB += VolumeTranslatedWorldAABB;

#if UE_ENABLE_DEBUG_DRAWING
		if (OutDebugSubmittedMask)
		{
			const int32 SceneIndex = UnsortedSceneIndices[CompactedIndex];
			(*OutDebugSubmittedMask)[SceneIndex] = true;
		}
#endif // UE_ENABLE_DEBUG_DRAWING
	}

	// The world culling grid tightly fits the volumes bounds on each axis.
	// Make sure the box has a non null extent on each axis so that the world position to voxel mapping is well defined.
	TranslatedWorldAABB.Max.X = FMath::Max(TranslatedWorldAABB.Max.X, TranslatedWorldAABB.Min.X + SMALL_NUMBER);
	TranslatedWorldAABB.Max.Y = FMath::Max(TranslatedWorldAABB.Max.Y, TranslatedWorldAABB.Min.Y + SMALL_NUMBER);
	TranslatedWorldAABB.Max.Z = FMath::Max(TranslatedWorldAABB.Max.Z, TranslatedWorldAABB.Min.Z + SMALL_NUMBER);

	View.AmbientLightingVolumeViewData.GPUInstanceCount = FinalCount;
	View.AmbientLightingVolumeViewData.TranslatedWorldAABB = TranslatedWorldAABB;

	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer = CreateVertexBuffer(
		GraphBuilder, TEXT("AmbientLightingVolume.GPUInstanceCullingDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), FinalCount),
		TranslatedWorldCullingData, FinalCount * sizeof(FVector4f), ERDGInitialDataFlags::NoCopy);
	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer, PF_A32B32G32R32F);

	EPixelFormat TileDataFormat = PF_R8_UINT;
	if (!UE::PixelFormat::HasCapabilities(TileDataFormat, EPixelFormatCapabilities::UAV))
	{
		// Some mobile platforms do not support UAV onto R8. A 32bit format is required.
		TileDataFormat = PF_R8G8B8A8_UINT;
		check(UE::PixelFormat::HasCapabilities(TileDataFormat, EPixelFormatCapabilities::UAV));
	}

	const uint32 AmbientLightingVolumeTilePixelSize = GetAmbientLightingVolumeTilePixelSize();

#if D_ALV_DISABLE_TILE_CULLING
	// Tiled culling is disabled: always bind the dummy tile culling texture, the tiled culling pass is never dispatched.
	const FIntPoint TileCullingDataTextureResolution = FIntPoint(1, 1);

	View.AmbientLightingVolumeViewData.TileCullingDataTextureArray		= GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder);
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV	= GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray);
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV	= nullptr;
#else
	// Create the texture that will contain the tiled culled result: count in the first slice, indices in remaining slices.
	const FIntPoint TileCullingDataTextureResolutionUnsafe	= FIntPoint::DivideAndRoundUp(View.ViewRect.Size(), FIntPoint(AmbientLightingVolumeTilePixelSize, AmbientLightingVolumeTilePixelSize));
	const FIntPoint TileCullingDataTextureResolution		= FIntPoint(FMath::Max(1, TileCullingDataTextureResolutionUnsafe.X), FMath::Max(1, TileCullingDataTextureResolutionUnsafe.Y));
	const uint32 AmbientLightingVolumeMaxPerPixel			= FMath::Clamp(CVarAmbientLightingVolumeMaxPerPixel.GetValueOnRenderThread(), 1, ALV_MAX_INSTANCE_COUNT);
	const uint32 TileCullingDataTextureSliceCount			= FMath::Min(AmbientLightingVolumeTileMaxInstanceCount, AmbientLightingVolumeMaxPerPixel) + 1;

	FRDGTextureDesc TileCullingDataTexture2DArrayDesc(FRDGTextureDesc::Create2DArray(TileCullingDataTextureResolution, TileDataFormat, FClearValueBinding(EClearBinding::ENoneBound),
		TexCreate_ShaderResource | TexCreate_UAV | TexCreate_ReduceMemoryWithTilingMode | TexCreate_3DTiling, TileCullingDataTextureSliceCount));

	View.AmbientLightingVolumeViewData.TileCullingDataTextureArray		= GraphBuilder.CreateTexture(TileCullingDataTexture2DArrayDesc, TEXT("AmbientLightingVolume.TiledCullingDataTexture"));
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV	= GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray));
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV	= GraphBuilder.CreateUAV(FRDGTextureUAVDesc(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray));
#endif

	// Create the 3D texture that will contain the world culled result: a block of depth slices with the per voxel instance count, followed by one block of depth slices per culled instance index.
	const uint32 AmbientLightingVolumeWorldCullingMaxVoxelInstanceCount = GetAmbientLightingVolumeWorldCullingMaxVoxelInstanceCount(View.GetShaderPlatform());
	uint32 AmbientLightingVolumeWorldCullingSliceCount = AmbientLightingVolumeWorldCullingMaxVoxelInstanceCount + 1; // +1 because the first block of depth slices is the culled instance count
	if (PlatformUsesAmbientLightingVolumeSingleVolumePerVoxel(View.GetShaderPlatform()))
	{
		// The first block of depth slices stores the voxel's instance index plus one instead of the count, so no other block is needed.
		AmbientLightingVolumeWorldCullingSliceCount = 1;
	}

	// The texture Z dimension is (VerticalSubdivision * SliceCount): reduce the vertical subdivision only if that would exceed what the platform supports for volume textures.
	const uint32 MaxWorldCullingVerticalSubdivision = FMath::Max(1u, uint32(GMaxVolumeTextureDimensions) / AmbientLightingVolumeWorldCullingSliceCount);
	const uint32 AmbientLightingVolumeWorldCullingSize = GetAmbientLightingVolumeWorldCullingSize();
	const uint32 AmbientLightingVolumeWorldCullingVerticalSubdivision = FMath::Min(GetAmbientLightingVolumeWorldCullingVerticalSubdivision(), MaxWorldCullingVerticalSubdivision);
	const FIntVector WorldCullingDataTextureResolution = FIntVector(AmbientLightingVolumeWorldCullingSize, AmbientLightingVolumeWorldCullingSize, AmbientLightingVolumeWorldCullingVerticalSubdivision);
	const FIntVector WorldCullingDataTextureSize = FIntVector(WorldCullingDataTextureResolution.X, WorldCullingDataTextureResolution.Y, WorldCullingDataTextureResolution.Z * AmbientLightingVolumeWorldCullingSliceCount);
	FRDGTextureDesc WorldCullingDataTexture3DDesc(FRDGTextureDesc::Create3D(WorldCullingDataTextureSize, TileDataFormat, FClearValueBinding(EClearBinding::ENoneBound),
		TexCreate_ShaderResource | TexCreate_UAV | TexCreate_ReduceMemoryWithTilingMode));

	if (ShouldAddALVsWorldCullingPass(View))
	{
		View.AmbientLightingVolumeViewData.WorldCullingDataTexture = GraphBuilder.CreateTexture(WorldCullingDataTexture3DDesc, TEXT("AmbientLightingVolume.WorldCullingDataTexture"));
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureSRV = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.AmbientLightingVolumeViewData.WorldCullingDataTexture));
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureUAV = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(View.AmbientLightingVolumeViewData.WorldCullingDataTexture));
	}
	else
	{
		View.AmbientLightingVolumeViewData.WorldCullingDataTexture = GSystemTextures.GetVolumetricBlackUintDummy(GraphBuilder);
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.WorldCullingDataTexture);
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureUAV = nullptr;
	}

	FAmbientLightingVolumeUniformParameters* UniformParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeUniformParameters>();
	UniformParameters->AmbientLightingVolumeTileCullingDataTextureResolution = FUintVector2(TileCullingDataTextureResolution.X, TileCullingDataTextureResolution.Y);
	UniformParameters->AmbientLightingVolumeInstanceCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
	UniformParameters->AmbientLightingVolumeTilePixelSize = AmbientLightingVolumeTilePixelSize;
	SetAmbientLightingVolumeInstanceConstants(*UniformParameters, InstanceData, FinalCount);
	UniformParameters->AmbientLightingVolumeWorldCullingDataTextureResolution = FUintVector3(WorldCullingDataTextureResolution.X, WorldCullingDataTextureResolution.Y, WorldCullingDataTextureResolution.Z);
	UniformParameters->AmbientLightingVolumeWorldCullingDataTextureResolutionInv = FVector3f(1.0f / float(WorldCullingDataTextureResolution.X), 1.0f / float(WorldCullingDataTextureResolution.Y), 1.0f / float(WorldCullingDataTextureResolution.Z));
	UniformParameters->AmbientLightingVolumeTranslatedWorldCullingAABBMin = FVector3f(TranslatedWorldAABB.Min);
	UniformParameters->AmbientLightingVolumeTranslatedWorldCullingAABBMax = FVector3f(TranslatedWorldAABB.Max);
	UniformParameters->AmbientLightingVolumeWorldCullingMaxVoxelInstanceCount = AmbientLightingVolumeWorldCullingMaxVoxelInstanceCount;

	UniformParameters->AmbientLightingVolumeTileCullingDataTexture = View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV;
	UniformParameters->AmbientLightingVolumeWorldCullingDataTexture = View.AmbientLightingVolumeViewData.WorldCullingDataTextureSRV;

	View.AmbientLightingVolumeViewData.UniformParameters = UniformParameters;
	View.AmbientLightingVolumeViewData.UniformBuffer = GraphBuilder.CreateUniformBuffer(UniformParameters);

	// The culling passes write the culling data textures, so they cannot bind a uniform buffer referencing those as SRV (and null entries are not allowed in uniform buffers).
	// Create a culling variant referencing dummy textures instead, everything else being identical.
	FAmbientLightingVolumeUniformParameters* CullingUniformParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeUniformParameters>();
	*CullingUniformParameters = *UniformParameters;
	CullingUniformParameters->AmbientLightingVolumeTileCullingDataTexture = GraphBuilder.CreateSRV(GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder));
	CullingUniformParameters->AmbientLightingVolumeWorldCullingDataTexture = GraphBuilder.CreateSRV(GSystemTextures.GetVolumetricBlackUintDummy(GraphBuilder));
	View.AmbientLightingVolumeViewData.CullingUniformBuffer = GraphBuilder.CreateUniformBuffer(CullingUniformParameters);
}

void InitAmbientLightingVolumesForViews(
	const FScene* Scene,
	TArray<FViewInfo>& Views,
	const FSceneViewFamily& SceneViewFamily,
	FRDGBuilder& GraphBuilder)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(InitAmbientLightingVolumesForViews);

	const uint32 InstanceCount = Scene ? (uint32)Scene->AmbientLightingVolumes.Num() : 0;
	const bool bShouldRender = ShouldRenderAmbientLightingVolume(Scene, SceneViewFamily);
	if (InstanceCount > 0 && bShouldRender)
	{
		RDG_EVENT_SCOPE_STAT(GraphBuilder, AmbientLightingVolumes, "AmbientLightingVolumes");

		const bool bDrawDebugWireframes = ShouldDrawAmbientLightingVolumeDebugWireframes();

		for (FViewInfo& View : Views)
		{
			TBitArray<> DebugSubmittedMask;
			CreateViewAmbientLightingVolumeBufferSRV(Scene, View, GraphBuilder, bDrawDebugWireframes ? &DebugSubmittedMask : nullptr);

			if (View.AmbientLightingVolumeViewData.GPUInstanceCount > 0)
			{
#if !D_ALV_DISABLE_TILE_CULLING
				AmbientLightingVolumeViewTiledCullingPass(View, GraphBuilder);
#endif

				if (ShouldAddALVsWorldCullingPass(View))
				{
					AmbientLightingVolumeViewWorldCullingPass(View, GraphBuilder);
				}
			}

			if (bDrawDebugWireframes)
			{
				DrawAmbientLightingVolumeDebugWireframes(Scene, View, DebugSubmittedMask);
			}
		}
	}
	else
	{
		SetDummyAmbientLightingVolumeForViews(GraphBuilder, Views);
	}
}


/*=============================================================================
	Ambient lighting volume mobile deferred tints baking
=============================================================================*/

// Writes every pixel of the view rect, see AmbientLightingVolumeMobileBake.usf.
class FAmbientLightingVolumeMobileBakeTintsPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeMobileBakeTintsPS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeMobileBakeTintsPS, FGlobalShader);

public:
	class FBilinearUpsample : SHADER_PERMUTATION_BOOL("AMBIENT_LIGHTING_VOLUME_BILINEAR_UPSAMPLE");
	using FPermutationDomain = TShaderPermutationDomain<FBilinearUpsample>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FAmbientLightingVolumeUniformParameters, ALV)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepthTexture)
		SHADER_PARAMETER(uint32, DownsampleFactor)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return IsMobilePlatform(Parameters.Platform)
			&& IsMobileDeferredShadingEnabled(Parameters.Platform)
			&& ProjectSupportsAmbientLightingVolumes(Parameters.Platform)
			&& !PlatformUsesAmbientLightingVolumeSingleVolumePerVoxel(Parameters.Platform)	// The lighting passes read the voxel's volume directly, so nothing is baked.
			&& PermutationVector.Get<FBilinearUpsample>() == PlatformUsesAmbientLightingVolumeBilinearUpsample(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetRenderTargetOutputFormat(0, PF_R32G32_UINT);
	}
};
IMPLEMENT_GLOBAL_SHADER(FAmbientLightingVolumeMobileBakeTintsPS, "/Engine/Private/AmbientLightingVolumes/AmbientLightingVolumeMobileBake.usf", "AmbientLightingVolumeMobileBakeTintsPS", SF_Pixel);

void RenderMobileAmbientLightingVolumeBakedTints(
	FRDGBuilder& GraphBuilder,
	TArrayView<FViewInfo> Views,
	FRDGTextureRef SceneDepthTexture,
	FIntPoint Extent,
	bool bIsMobileMultiView,
	TArray<FRDGTextureRef>& OutBakedTintsTextures)
{
	OutBakedTintsTextures.Reset();

	if (bIsMobileMultiView || SceneDepthTexture == nullptr)
	{
		return;
	}

	// Only add the pass when at least one view has visible volumes (InitAmbientLightingVolumesForViews already accounts for the project and runtime toggles).
	bool bAnyViewHasVolumes = false;
	for (const FViewInfo& View : Views)
	{
		bAnyViewHasVolumes |= View.AmbientLightingVolumeViewData.GPUInstanceCount > 0;
	}
	// With r.AmbientLightingVolume.SingleVolumePerVoxel, the lighting passes sample the volumes directly, so nothing is baked.
	if (!bAnyViewHasVolumes || PlatformUsesAmbientLightingVolumeSingleVolumePerVoxel(Views[0].GetShaderPlatform()))
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, AmbientLightingVolumes, "AmbientLightingVolumes.MobileBakeTints");

	// One texture per view, like the distance field AO textures, so that views starting on an odd pixel never share a texel with their neighbor.
	const bool bBilinearUpsample = PlatformUsesAmbientLightingVolumeBilinearUpsample(Views[0].GetShaderPlatform());
	const uint32 DownsampleFactor = GetMobileAmbientLightingVolumeBakedTintsDownsampleFactor();
	const FIntPoint DownsampleFactor2D(DownsampleFactor, DownsampleFactor);

	// Views without volumes still write their view rect: with the dummy tile data they output the default tints, which is what the lighting expects.
	for (FViewInfo& View : Views)
	{
		RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);

		FRDGTextureRef BakedTintsTexture = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2D(FIntPoint::DivideAndRoundUp(Extent, DownsampleFactor2D), PF_R32G32_UINT, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable),
			TEXT("AmbientLightingVolume.MobileBakedTints"));
		OutBakedTintsTextures.Add(BakedTintsTexture);

		FAmbientLightingVolumeMobileBakeTintsPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeMobileBakeTintsPS::FParameters>();
		PassParameters->View				= View.ViewUniformBuffer;
		PassParameters->ALV					= View.AmbientLightingVolumeViewData.UniformBuffer;
		PassParameters->SceneDepthTexture	= SceneDepthTexture;
		PassParameters->DownsampleFactor	= DownsampleFactor;
		PassParameters->RenderTargets[0]	= FRenderTargetBinding(BakedTintsTexture, ERenderTargetLoadAction::ENoAction);
		// TODO: this could also leverage depth bounds test to skip far pixel before the pixel shader is even executed.

		// Covers every texel the upsample can fetch for this view.
		const FIntRect DownsampledViewRect(View.ViewRect.Min / DownsampleFactor2D, FIntPoint::DivideAndRoundUp(View.ViewRect.Max, DownsampleFactor2D));

		FAmbientLightingVolumeMobileBakeTintsPS::FPermutationDomain PermutationVector;
		PermutationVector.Set<FAmbientLightingVolumeMobileBakeTintsPS::FBilinearUpsample>(bBilinearUpsample);
		TShaderMapRef<FAmbientLightingVolumeMobileBakeTintsPS> PixelShader(View.ShaderMap, PermutationVector);

		FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("AmbientLightingVolume.MobileBakeTints"), PixelShader, PassParameters, DownsampledViewRect);
	}
}

FMobileAmbientLightingVolumeBakedTintsParameters GetMobileAmbientLightingVolumeBakedTintsParameters(FRDGBuilder& GraphBuilder, FRDGTextureRef BakedTintsTexture)
{
	FMobileAmbientLightingVolumeBakedTintsParameters Parameters;
	if (HasBeenProduced(BakedTintsTexture))
	{
		Parameters.AmbientLightingVolumeBakedTintsTexture = BakedTintsTexture;
		Parameters.AmbientLightingVolumeBakedTintsEnabled = 1;
	}
	else
	{
		Parameters.AmbientLightingVolumeBakedTintsTexture = GSystemTextures.GetDefaultTexture2D(GraphBuilder, PF_R32G32_UINT, 0u);
		Parameters.AmbientLightingVolumeBakedTintsEnabled = 0;
	}
	Parameters.AmbientLightingVolumeBakedTintsDownsampleFactor = GetMobileAmbientLightingVolumeBakedTintsDownsampleFactor();
	return Parameters;
}


/*=============================================================================
	Ambient lighting volume visualization rendering
=============================================================================*/

FScreenPassTexture RenderAmbientLightingVolumeTileCullingVisualizationPostProcess(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& ScreenPassSceneColor,
	const FScreenPassTexture& SceneDepth,
	const FScreenPassRenderTarget& OverrideOutput)
{
	FScreenPassRenderTarget OutputRT = OverrideOutput;

#if WITH_EDITOR

	if (!OutputRT.IsValid())
	{
		OutputRT = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, ScreenPassSceneColor, View.GetOverwriteLoadAction(), TEXT("VisualizeAmbientLightingVolumes"));
	}

	if (ScreenPassSceneColor.Texture != OutputRT.GetRenderTargetBinding().GetTexture())
	{
		// Copy the scene color because below we do not write and copy all the view pixel. We only stamp the atlas and its tiles on top.
		AddDrawTexturePass(
			GraphBuilder,
			View,
			ScreenPassSceneColor.Texture,
			OutputRT.GetRenderTargetBinding().GetTexture(),
			FIntPoint::ZeroValue,
			OutputRT.GetRenderTargetBinding().GetTexture()->Desc.Extent,
			FIntPoint::ZeroValue,
			OutputRT.GetRenderTargetBinding().GetTexture()->Desc.Extent);
	}

	check(View.Family);

	if (View.AmbientLightingVolumeViewData.GPUInstanceCount == 0)
	{
		return OutputRT;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, AmbientLightingVolumes, "AmbientLightingVolume.TileCullingVisualization");

	FRDGTextureRef SceneColorTexture = OutputRT.Texture;
	const int32 AmbientLightingVolumeTileDebugMode = GetAmbientLightingVolumeTileDebugMode(View.Family->EngineShowFlags);

	FAmbientLightingVolumeTileCullingVisualisePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeTileCullingVisualisePS::FParameters>();
	PassParameters->View = GetShaderBinding(View.ViewUniformBuffer);
	PassParameters->ALV = View.AmbientLightingVolumeViewData.UniformBuffer;
	PassParameters->AmbientLightingVolumeTileDebug = AmbientLightingVolumeTileDebugMode;
	PassParameters->RenderTargets[0] = FRenderTargetBinding(SceneColorTexture, ERenderTargetLoadAction::ELoad);

	FAmbientLightingVolumeTileCullingVisualisePS::FPermutationDomain PsPermutationVector;
	TShaderMapRef<FAmbientLightingVolumeTileCullingVisualisePS> PixelShader(View.ShaderMap, PsPermutationVector);

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("AmbientLightingVolume.VisualizeTileCulling"),
		PixelShader,
		PassParameters,
		View.ViewRect,
		TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha>::GetRHI());

	// Debug overlay text.
	AddDrawCanvasPass(GraphBuilder, {}, View, FScreenPassRenderTarget(SceneColorTexture, ERenderTargetLoadAction::ELoad),
		[&View](FCanvas& Canvas)
		{
			const float DPIScale = Canvas.GetDPIScale();
			Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

			Canvas.DrawShadowedString(50.0, 50.0, TEXT("AMBIENT LIGHTING VOLUME TILE CULLING DEBUG VIEW"), GEngine->GetLargeFont(), FLinearColor::White);

			const uint32 InstanceCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
			FString Text = FString::Printf(TEXT("= %u"), InstanceCount);
			Canvas.DrawShadowedString(50.0, 70.0, TEXT("Visible Instance Count"), GEngine->GetLargeFont(), FLinearColor::White);
			Canvas.DrawShadowedString(220.0, 70.0, *Text, GEngine->GetLargeFont(), FLinearColor::White);
		});

#endif

	return OutputRT;
}

FScreenPassTexture RenderAmbientLightingVolumeWorldCullingVisualizationPostProcess(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& ScreenPassSceneColor,
	const FScreenPassTexture& SceneDepth,
	const FScreenPassRenderTarget& OverrideOutput)
{
	FScreenPassRenderTarget OutputRT = OverrideOutput;

#if WITH_EDITOR

	if (!OutputRT.IsValid())
	{
		OutputRT = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, ScreenPassSceneColor, View.GetOverwriteLoadAction(), TEXT("VisualizeAmbientLightingVolumes"));
	}

	if (ScreenPassSceneColor.Texture != OutputRT.GetRenderTargetBinding().GetTexture())
	{
		// Copy the scene color because below we do not write and copy all the view pixel. We only stamp the atlas and its tiles on top.
		AddDrawTexturePass(
			GraphBuilder,
			View,
			ScreenPassSceneColor.Texture,
			OutputRT.GetRenderTargetBinding().GetTexture(),
			FIntPoint::ZeroValue,
			OutputRT.GetRenderTargetBinding().GetTexture()->Desc.Extent,
			FIntPoint::ZeroValue,
			OutputRT.GetRenderTargetBinding().GetTexture()->Desc.Extent);
	}

	check(View.Family);

	if (View.AmbientLightingVolumeViewData.GPUInstanceCount == 0)
	{
		return OutputRT;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, AmbientLightingVolumes, "AmbientLightingVolume.WorldCullingVisualization");

	FRDGTextureRef SceneColorTexture = OutputRT.Texture;
	const int32 AmbientLightingVolumeTileDebugMode = GetAmbientLightingVolumeTileDebugMode(View.Family->EngineShowFlags);

	FAmbientLightingVolumeWorldCullingVisualisePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeWorldCullingVisualisePS::FParameters>();
	PassParameters->View = GetShaderBinding(View.ViewUniformBuffer);
	PassParameters->ALV = View.AmbientLightingVolumeViewData.UniformBuffer;
	PassParameters->SceneDepthTexture = SceneDepth.Texture ? SceneDepth.Texture : GSystemTextures.GetDepthDummy(GraphBuilder);
	PassParameters->RenderTargets[0] = FRenderTargetBinding(SceneColorTexture, ERenderTargetLoadAction::ELoad);

	FAmbientLightingVolumeWorldCullingVisualisePS::FPermutationDomain PsPermutationVector;
	TShaderMapRef<FAmbientLightingVolumeWorldCullingVisualisePS> PixelShader(View.ShaderMap, PsPermutationVector);

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("AmbientLightingVolume.VisualizeWorldCulling"),
		PixelShader,
		PassParameters,
		View.ViewRect,
		TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha>::GetRHI());

	// Debug overlay text.
	AddDrawCanvasPass(GraphBuilder, {}, View, FScreenPassRenderTarget(SceneColorTexture, ERenderTargetLoadAction::ELoad),
		[&View](FCanvas& Canvas)
		{
			const float DPIScale = Canvas.GetDPIScale();
			Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

			Canvas.DrawShadowedString(50.0, 50.0, TEXT("AMBIENT LIGHTING VOLUME WORLD CULLING DEBUG VIEW"), GEngine->GetLargeFont(), FLinearColor::White);

			const uint32 InstanceCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
			FString Text = FString::Printf(TEXT("= %u"), InstanceCount);
			Canvas.DrawShadowedString(50.0, 70.0, TEXT("Visible Instance Count"), GEngine->GetLargeFont(), FLinearColor::White);
			Canvas.DrawShadowedString(220.0, 70.0, *Text, GEngine->GetLargeFont(), FLinearColor::White);
		});

#endif

	return OutputRT;
}

