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
	TEXT("Maximum number of ambient lighting volumes to account for per view (and per tile for consistency)."),
	ECVF_RenderThreadSafe);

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
	TEXT("Resolution of the world culling texture driving the granularity we cull the ambient lighting volumes."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarAmbientLightingVolumeWorldCullingMaxInstanceCount(
	TEXT("r.AmbientLightingVolume.WorldCullingMaxInstanceCount"), 16,
	TEXT("Maximum number of ambient lighting volumes to store after per texel after culling. The remaining ones are dropped based on distance and priority."),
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
	// We do not allow more than 255 instances since culled indices might be stored as u8 values.
	return FMath::Max(1u, FMath::Min(255u, (uint32)CVarAmbientLightingVolumeTileMaxInstanceCount.GetValueOnRenderThread()));
}

static int32 GetAmbientLightingVolumeTileDebugMode(const FEngineShowFlags& EngineShowFlags)
{
	return EngineShowFlags.VisualizeAmbientLightingVolumes ? 2 : FMath::Clamp(CVarAmbientLightingVolumeTileDebug.GetValueOnRenderThread(), 0, 2);
}

static bool GetAmbientLightingVolumeWorldCullingUseAsync()
{
	return GSupportsEfficientAsyncCompute && CVarAmbientLightingVolumeWorldCullingUseAsync.GetValueOnRenderThread() > 0;
}

static uint32 GetAmbientLightingVolumeWorldCullingSize()
{
	return FMath::Max(8u, FMath::Min(512u, (uint32)CVarAmbientLightingVolumeWorldCullingSize.GetValueOnRenderThread()));
}

static uint32 GetAmbientLightingVolumeWorldCullingMaxInstanceCount()
{
	// We do not allow more than 255 instances since culled indices might be stored as u8 values.
	return FMath::Max(1u, FMath::Min(255u, (uint32)CVarAmbientLightingVolumeWorldCullingMaxInstanceCount.GetValueOnRenderThread()));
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

static bool ShouldAddALVsWorldCullingPass(FViewInfo& View)
{
	return PlatformSupportsAmbientLightingVolumesOnLumen(View.GetShaderPlatform()) && View.AmbientLightingVolumeViewData.GPUInstanceCount > 0;
}


bool PlatformSupportsDiffuseFromCapture(FStaticShaderPlatform Platform)
{
	static FShaderPlatformCachedIniValue<bool> DiffuseFromCaptureIniValue(TEXT("r.ReflectionCapture.DiffuseFromCapture"));
	return ProjectSupportsAmbientLightingVolumes(Platform) && DiffuseFromCaptureIniValue.Get(Platform);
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
		&& !SceneViewFamily.EngineShowFlags.VisualizeAmbientLightingVolumes)	// When this is set, the debug is rendered using the post process chain.
	{
		const FEngineShowFlags& EngineShowFlags = SceneViewFamily.EngineShowFlags;
		return GetAmbientLightingVolumeTileDebugMode(EngineShowFlags) > 0;
	}
	return false;
}

DECLARE_GPU_STAT(AmbientLightingVolumes);

static const uint32 SizeOfUintVec4_ALV = sizeof(FUintVector4);
static const uint32 UintVec4CountInAmbientLightingVolumeGPUInstanceData = sizeof(FAmbientLightingVolumeGPUInstanceData) / SizeOfUintVec4_ALV;

void SetDummyAmbientLightingVolumeForView(FRDGBuilder& GraphBuilder, FViewInfo& View)
{
	// The size of the structure must be a multiple of FUintVector4.
	static_assert(sizeof(FAmbientLightingVolumeGPUInstanceData) == UintVec4CountInAmbientLightingVolumeGPUInstanceData * SizeOfUintVec4_ALV);

	View.AmbientLightingVolumeViewData.GPUInstanceCount = 0;

	static FAmbientLightingVolumeGPUInstanceData DummyData;
	View.AmbientLightingVolumeViewData.GPUInstanceDataBuffer = CreateVertexBuffer(GraphBuilder, TEXT("DUMMYAmbientLightingVolumeGPUInstanceDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(SizeOfUintVec4_ALV, UintVec4CountInAmbientLightingVolumeGPUInstanceData), &DummyData, sizeof(FAmbientLightingVolumeGPUInstanceData) * 1, ERDGInitialDataFlags::NoCopy);
	View.AmbientLightingVolumeViewData.GPUInstanceDataBufferSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.GPUInstanceDataBuffer, PF_A32B32G32R32F);

	static FVector4f DummyCullingData(EForceInit::ForceInitToZero);
	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer = CreateVertexBuffer(GraphBuilder, TEXT("DUMMYAmbientLightingVolumeGPUInstanceCullingDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), 1), &DummyCullingData, sizeof(FVector4f) * 1, ERDGInitialDataFlags::NoCopy);
	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer, PF_A32B32G32R32F);

	View.AmbientLightingVolumeViewData.TileCullingDataTextureArray		= GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder);
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV	= GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray);
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV	= nullptr;

	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTileCullingDataTextureResolution = FUintVector2(1, 1);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeInstanceCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTilePixelSize = GetAmbientLightingVolumeTilePixelSize();
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeInstances = View.AmbientLightingVolumeViewData.GPUInstanceDataBufferSRV;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTileCullingDataTexture = View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV;

	View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray = GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder);
	View.AmbientLightingVolumeViewData.WorldCullingDataTextureArraySRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray);
	View.AmbientLightingVolumeViewData.WorldCullingDataTextureArrayUAV = nullptr;

	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingDataTextureResolution = FUintVector2(1, 1);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingDataTextureResolutionInv = FVector2f(1.0f, 1.0f);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTranslatedWorldCullingAABBMin = FVector3f::Zero();
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTranslatedWorldCullingAABBMax = FVector3f::One();
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingMaxInstanceCount = 0;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingDataTexture = View.AmbientLightingVolumeViewData.WorldCullingDataTextureArraySRV;

	View.AmbientLightingVolumeViewData.UniformBuffer = GraphBuilder.CreateUniformBuffer(&View.AmbientLightingVolumeViewData.UniformParametersStruct);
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

		const bool bNeedsReflectionRegistryRefresh = bShapeChanged || bTransitionDistanceChanged;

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
			if (ReflectionSceneData.CubemapArraySlotsUsed.IsValidIndex(State->CubemapIndex))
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
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FAmbientLightingVolumeCommonParameters, ALV)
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

static void AmbientLightingVolumeViewTiledCullingPass(FViewInfo& View, FRDGBuilder& GraphBuilder)
{
	check(View.AmbientLightingVolumeViewData.GPUInstanceCount > 0);
	FIntVector TileCullingDataTextureSize = View.AmbientLightingVolumeViewData.TileCullingDataTextureArray->Desc.GetSize();

	FAmbientLightingVolumeTiledCullingCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeTiledCullingCS::FParameters>();
	PassParameters->View												= View.ViewUniformBuffer;
	PassParameters->ALV													= View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon;
	// This is the pass writing the tile data texture, so drop the read only view of it the common parameters carry for every other pass.
	PassParameters->ALV.AmbientLightingVolumeTileCullingDataTexture			= nullptr;
	PassParameters->ALV.AmbientLightingVolumeWorldCullingDataTexture	= nullptr;

	PassParameters->AmbientLightingVolumeCullingDataBuffer				= View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV;
	PassParameters->AmbientLightingVolumeTileCullingDataTextureUAV				= View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV;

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

	float TileCoveredResolutionX = View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTilePixelSize * View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTileCullingDataTextureResolution.X;
	float TileCoveredResolutionY = View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTilePixelSize * View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTileCullingDataTextureResolution.Y;
	PassParameters->ViewToTileSpaceRatio = FVector2f(TileCoveredResolutionX * View.CachedViewUniformShaderParameters->ViewSizeAndInvSize.Z, TileCoveredResolutionY * View.CachedViewUniformShaderParameters->ViewSizeAndInvSize.W);

	TileCullingDataTextureSize.Z = 1;
	const FIntVector NumGroups = FIntVector::DivideAndRoundUp(TileCullingDataTextureSize, FAmbientLightingVolumeTiledCullingCS::GroupSize);

	ERDGPassFlags PassFlag = GetAmbientLightingVolumeTileCullingUseAsync() ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;
	TShaderMapRef<FAmbientLightingVolumeTiledCullingCS> ComputeShader(View.ShaderMap);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("AmbientLightingVolume.TiledCulling"), PassFlag, ComputeShader, PassParameters, NumGroups);
}


/*=============================================================================
	Ambient lighting volume world culling
=============================================================================*/

class FAmbientLightingVolumeWorldCullingCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeWorldCullingCS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeWorldCullingCS, FGlobalShader);

public:
	const static uint32 GroupSize = 8;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FAmbientLightingVolumeCommonParameters, ALV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, AmbientLightingVolumeCullingDataBuffer)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<uint>, AmbientLightingVolumeWorldCullingDataTextureUAV)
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
	FIntVector WorldCullingDataTextureSize = View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray->Desc.GetSize();

	FAmbientLightingVolumeWorldCullingCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeWorldCullingCS	::FParameters>();
	PassParameters->View												= View.ViewUniformBuffer;
	PassParameters->ALV													= View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon;
	// This is the pass writing the tile data texture, so drop the read only view of it the common parameters carry for every other pass.
	PassParameters->ALV.AmbientLightingVolumeTileCullingDataTexture		= nullptr;
	PassParameters->ALV.AmbientLightingVolumeWorldCullingDataTexture	= nullptr;

	PassParameters->AmbientLightingVolumeCullingDataBuffer				= View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV;
	PassParameters->AmbientLightingVolumeWorldCullingDataTextureUAV		= View.AmbientLightingVolumeViewData.WorldCullingDataTextureArrayUAV;

	WorldCullingDataTextureSize.Z = 1;
	const FIntVector NumGroups = FIntVector::DivideAndRoundUp(WorldCullingDataTextureSize, FAmbientLightingVolumeWorldCullingCS::GroupSize);

	ERDGPassFlags PassFlag = GetAmbientLightingVolumeWorldCullingUseAsync() ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;
	TShaderMapRef<FAmbientLightingVolumeWorldCullingCS> ComputeShader(View.ShaderMap);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("AmbientLightingVolume.WorldCulling"), PassFlag, ComputeShader, PassParameters, NumGroups);
}


/*=============================================================================
	Ambient lighting volume visualization shader
=============================================================================*/

class FAmbientLightingVolumeVisualisePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FAmbientLightingVolumeVisualisePS);
	SHADER_USE_PARAMETER_STRUCT(FAmbientLightingVolumeVisualisePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FAmbientLightingVolumeUniformParameters, ALV)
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
		OutEnvironment.SetDefine(TEXT("ALV_TILED_PS"), 1);
	}
};
IMPLEMENT_GLOBAL_SHADER(FAmbientLightingVolumeVisualisePS, "/Engine/Private/AmbientLightingVolumes/AmbientLightingVolumeVis.usf", "AmbientLightingVolumeVisualisePS", SF_Pixel);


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

	/**
	 * The proxy caches the packed priority (PackVolumeSortPriority stores MaxAbsVolumeSortPriority - Priority), which
	 * inverts the ordering, so unpack back to the value authored on the component before displaying or coloring by it.
	 */
	static int32 GetAuthoredPriority(const FAmbientLightingVolumeSceneProxy* Proxy)
	{
		return FAmbientLightingVolumeRenderData::MaxAbsVolumeSortPriority - int32(Proxy->VolumeSortPriority);
	}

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
			const int32 Priority = GetAuthoredPriority(Proxy);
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

		FLinearColor Color = AmbientLightingVolumeDebug::GetPriorityRampColor(AmbientLightingVolumeDebug::GetAuthoredPriority(Proxy), MinPriority, MaxPriority);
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

	AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("AmbientLightingVolume.PriorityLegend"), View, Output,
		[MinPriority, MaxPriority, SubmittedCount, TotalCount](FCanvas& Canvas)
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
			const int32 OffsetFromViewBottom = 90;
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
		});
#endif // UE_ENABLE_DEBUG_DRAWING
}


/*=============================================================================
	GPU instance buffer creation + culling dispatch
=============================================================================*/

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

	auto AsUint32 = [](float X)
	{
		union { float F; uint32 U; } FU = { X };
		return FU.U;
	};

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

		FAmbientLightingVolumeGPUInstanceData* It = &UnsortedInstanceData[FinalCount];

		const FVector3f VolumeTranslatedWorldPosition(View.ViewMatrices.GetPreViewTranslation() + Proxy->VolumeTransform.GetTranslation());

		FVector XAxis = Proxy->VolumeTransform.GetUnitAxis(EAxis::X);
		FVector YAxis = Proxy->VolumeTransform.GetUnitAxis(EAxis::Y);
		FVector ZAxis = Proxy->VolumeTransform.GetUnitAxis(EAxis::Z);
		FVector Scales = Proxy->VolumeTransform.GetScale3D().GetAbs();

		// Data0.xyz = XAxis.xyz, Data0.w = VolumeTranslatedWorldPosition.x
		It->Data0[0] = AsUint32(XAxis.X);
		It->Data0[1] = AsUint32(XAxis.Y);
		It->Data0[2] = AsUint32(XAxis.Z);
		It->Data0[3] = AsUint32(VolumeTranslatedWorldPosition.X);

		// Data1.xyz = YAxis.xyz, Data1.w = VolumeTranslatedWorldPosition.y
		It->Data1[0] = AsUint32(YAxis.X);
		It->Data1[1] = AsUint32(YAxis.Y);
		It->Data1[2] = AsUint32(YAxis.Z);
		It->Data1[3] = AsUint32(VolumeTranslatedWorldPosition.Y);

		// Data2.xyz = ZAxis.xyz, Data2.w = VolumeTranslatedWorldPosition.z
		It->Data2[0] = AsUint32(ZAxis.X);
		It->Data2[1] = AsUint32(ZAxis.Y);
		It->Data2[2] = AsUint32(ZAxis.Z);
		It->Data2[3] = AsUint32(VolumeTranslatedWorldPosition.Z);

		// Data3.xyz = Scales, Data3.w = SoftTransitionDistance
		It->Data3[0] = AsUint32(Scales.X);
		It->Data3[1] = AsUint32(Scales.Y);
		It->Data3[2] = AsUint32(Scales.Z);
		It->Data3[3] = AsUint32(Proxy->SoftTransitionDistance);

		// Data4.xyz = Tint RGB, Data4.w = Volume shape
		It->Data4[0] = AsUint32(Proxy->DiffuseTint.R);
		It->Data4[1] = AsUint32(Proxy->DiffuseTint.G);
		It->Data4[2] = AsUint32(Proxy->DiffuseTint.B);

		ensure(uint32(Proxy->VolumeShape) == 0 || uint32(Proxy->VolumeShape) == 1); // Only two shapes supported for now, but we can pack more bits in there if we need to.
		ensure(uint32(Proxy->BlendMode) == 0 || uint32(Proxy->BlendMode) == 1);		// Only two shapes supported for now, but we can pack more bits in there if we need to.
		It->Data4[3] = uint32(Proxy->VolumeShape) | ((Proxy->BlendMode == uint8(EAmbientLightingVolumeBlendMode::AlphaBlend) ? 2u : 0u)); // 30bits remaining for future use, if this is changed, please check GetMaximumScale().

		// Data5.xyz = SpecularTint RGB, Data5.w = unused
		It->Data5[0] = AsUint32(Proxy->SpecularTint.R);
		It->Data5[1] = AsUint32(Proxy->SpecularTint.G);
		It->Data5[2] = AsUint32(Proxy->SpecularTint.B);
		It->Data5[3] = 0;

		// Cache the translated world space center so we can compute the per-view distance for sorting below.
		UnsortedCenterTranslatedWorldPos[FinalCount] = VolumeTranslatedWorldPosition;

#if UE_ENABLE_DEBUG_DRAWING
		if (OutDebugSubmittedMask)
		{
			UnsortedSceneIndices[int32(FinalCount)] = VolumeIndex;
		}
#endif // UE_ENABLE_DEBUG_DRAWING

		FAmbientLightingVolumeSortKey* SortKey	= &SortKeys[FinalCount];
		SortKey->AmbientLightVolume.Index			= FinalCount;
		SortKey->AmbientLightVolume.Distance		= 0;	// Filled up right before sorting according to a view
		SortKey->AmbientLightVolume.Priority		= Proxy->VolumeSortPriority;

		FinalCount++;
	}

	if (FinalCount == 0)
	{
		SetDummyAmbientLightingVolumeForView(GraphBuilder, View);
		return;
	}

	// Shrink the array to only what is needed in order for the sort to correctly work on only what is needed.
	SortKeys.SetNum(FinalCount, EAllowShrinking::No);

	// 1. Sort all the volumes by priority then distance (analogous to FLocalFogVolumeSortKey sorting).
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
	const uint32 DiscardedOffset = (uint32)FMath::Max(0, int32(FinalCount) - int32(AmbientLightingVolumeTileMaxInstanceCount));
	FinalCount = FMath::Min(FinalCount, AmbientLightingVolumeTileMaxInstanceCount);

	FBox3d TranslatedWorldAABB(EForceInit::ForceInit);

	// 2. Build the final GPU buffers in sorted order.
	FAmbientLightingVolumeGPUInstanceData* InstanceData = (FAmbientLightingVolumeGPUInstanceData*)GraphBuilder.Alloc(sizeof(FAmbientLightingVolumeGPUInstanceData) * FinalCount, 16);
	FVector4f* TranslatedWorldCullingData = (FVector4f*)GraphBuilder.Alloc(sizeof(FVector4f) * FinalCount, 16);
	for (uint32 i = 0; i < FinalCount; ++i)
	{
		const FAmbientLightingVolumeSortKey SortedKey = SortKeys[i + DiscardedOffset];
		const int32 CompactedIndex = int32(SortedKey.AmbientLightVolume.Index);
		InstanceData[i] = UnsortedInstanceData[CompactedIndex];

		// Culling data is a bounding sphere (center in translated world space, radius = maximum axis scale).
		const FVector3f& TranslatedWorldCenter = UnsortedCenterTranslatedWorldPos[CompactedIndex];
		const float SphereRadius = InstanceData[i].GetMaximumScale();
		TranslatedWorldCullingData[i] = FVector4f(TranslatedWorldCenter, SphereRadius);

		TranslatedWorldAABB += FBox3d(TranslatedWorldCenter - FVector3f(SphereRadius), TranslatedWorldCenter + FVector3f(SphereRadius));

#if UE_ENABLE_DEBUG_DRAWING
		if (OutDebugSubmittedMask)
		{
			const int32 SceneIndex = UnsortedSceneIndices[CompactedIndex];
			(*OutDebugSubmittedMask)[SceneIndex] = true;
		}
#endif // UE_ENABLE_DEBUG_DRAWING
	}

	// We want a non scaled square world culling volume for the sphere equation to work. So use the extent as the maximum of the XY plane axes.
	float MaximumExtent = FMath::Max(FMath::Max(TranslatedWorldAABB.GetSize().X, TranslatedWorldAABB.GetSize().Y), SMALL_NUMBER);
	TranslatedWorldAABB.Max.X = TranslatedWorldAABB.Min.X + MaximumExtent;
	TranslatedWorldAABB.Max.Y = TranslatedWorldAABB.Min.Y + MaximumExtent;

	const uint32 AllBytes = sizeof(FAmbientLightingVolumeGPUInstanceData) * FinalCount;

	View.AmbientLightingVolumeViewData.GPUInstanceCount = FinalCount;
	View.AmbientLightingVolumeViewData.TranslatedWorldAABB = TranslatedWorldAABB;
	View.AmbientLightingVolumeViewData.GPUInstanceDataBuffer = CreateVertexBuffer(
		GraphBuilder, TEXT("AmbientLightingVolume.GPUInstanceDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(SizeOfUintVec4_ALV, FinalCount * UintVec4CountInAmbientLightingVolumeGPUInstanceData),
		InstanceData, AllBytes, ERDGInitialDataFlags::NoCopy);
	View.AmbientLightingVolumeViewData.GPUInstanceDataBufferSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.GPUInstanceDataBuffer, PF_A32B32G32R32F);

	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer = CreateVertexBuffer(
		GraphBuilder, TEXT("AmbientLightingVolume.GPUInstanceCullingDataBuffer"),
		FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), FinalCount),
		TranslatedWorldCullingData, FinalCount * sizeof(FVector4f), ERDGInitialDataFlags::NoCopy);
	View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBufferSRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.GPUInstanceCullingDataBuffer, PF_A32B32G32R32F);

	// Create the texture that will contain the tiled culled result: count in the first slice, indices in remaining slices.
	const uint32 AmbientLightingVolumeTilePixelSize = GetAmbientLightingVolumeTilePixelSize();

	const FIntPoint TileCullingDataTextureResolutionUnsafe	= FIntPoint::DivideAndRoundUp(View.ViewRect.Size(), FIntPoint(AmbientLightingVolumeTilePixelSize, AmbientLightingVolumeTilePixelSize));
	const FIntPoint TileCullingDataTextureResolution		= FIntPoint(FMath::Max(1, TileCullingDataTextureResolutionUnsafe.X), FMath::Max(1, TileCullingDataTextureResolutionUnsafe.Y));
	const uint32 TileCullingDataTextureSliceCount			= AmbientLightingVolumeTileMaxInstanceCount + 1; // +1 because the first slice is the culled instance count

	EPixelFormat TileDataFormat = PF_R8_UINT;
	if (!UE::PixelFormat::HasCapabilities(TileDataFormat, EPixelFormatCapabilities::UAV))
	{
		// Some mobile platforms do not support UAV onto R8. A 32bit format is required.
		TileDataFormat = PF_R8G8B8A8_UINT;
		check(UE::PixelFormat::HasCapabilities(TileDataFormat, EPixelFormatCapabilities::UAV));
	}

	FRDGTextureDesc TileCullingDataTexture2DArrayDesc(FRDGTextureDesc::Create2DArray(TileCullingDataTextureResolution, TileDataFormat, FClearValueBinding(EClearBinding::ENoneBound), 
		TexCreate_ShaderResource | TexCreate_UAV | TexCreate_ReduceMemoryWithTilingMode | TexCreate_3DTiling, TileCullingDataTextureSliceCount));

	View.AmbientLightingVolumeViewData.TileCullingDataTextureArray		= GraphBuilder.CreateTexture(TileCullingDataTexture2DArrayDesc, TEXT("AmbientLightingVolume.TiledCullingDataTexture"));
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV	= GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray));
	View.AmbientLightingVolumeViewData.TileCullingDataTextureArrayUAV	= GraphBuilder.CreateUAV(FRDGTextureUAVDesc(View.AmbientLightingVolumeViewData.TileCullingDataTextureArray));

	const uint32 AmbientLightingVolumeWorldCullingSize = FMath::Max(1u, GetAmbientLightingVolumeWorldCullingSize());
	const FIntPoint WorldCullingDataTextureResolution = FIntPoint(AmbientLightingVolumeWorldCullingSize, AmbientLightingVolumeWorldCullingSize);
	const uint32 AmbientLightingVolumeWorldCullingMaxInstanceCount = GetAmbientLightingVolumeWorldCullingMaxInstanceCount();
	const uint32 AmbientLightingVolumeWorldCullingMaxSliceCount = AmbientLightingVolumeWorldCullingMaxInstanceCount + 1; // +1 because the first slice is the culled instance count
	FRDGTextureDesc WorldCullingDataTexture2DArrayDesc(FRDGTextureDesc::Create2DArray(WorldCullingDataTextureResolution, TileDataFormat, FClearValueBinding(EClearBinding::ENoneBound), 
		TexCreate_ShaderResource | TexCreate_UAV | TexCreate_ReduceMemoryWithTilingMode | TexCreate_3DTiling, AmbientLightingVolumeWorldCullingMaxSliceCount));

	if (ShouldAddALVsWorldCullingPass(View))
	{
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray = GraphBuilder.CreateTexture(WorldCullingDataTexture2DArrayDesc, TEXT("AmbientLightingVolume.WorldCullingDataTexture"));
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureArraySRV = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray));
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureArrayUAV = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray));
	}
	else
	{
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray = GSystemTextures.GetZeroUIntArrayDummy(GraphBuilder);
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureArraySRV = GraphBuilder.CreateSRV(View.AmbientLightingVolumeViewData.WorldCullingDataTextureArray);
		View.AmbientLightingVolumeViewData.WorldCullingDataTextureArrayUAV = nullptr;
	}

	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTileCullingDataTextureResolution = FUintVector2(TileCullingDataTextureResolution.X, TileCullingDataTextureResolution.Y);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeInstanceCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTilePixelSize = AmbientLightingVolumeTilePixelSize;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeInstances = View.AmbientLightingVolumeViewData.GPUInstanceDataBufferSRV;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingDataTextureResolution = FUintVector2(WorldCullingDataTextureResolution.X, WorldCullingDataTextureResolution.Y);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingDataTextureResolutionInv = FVector2f(1.0f / float(WorldCullingDataTextureResolution.X), 1.0f / float(WorldCullingDataTextureResolution.Y));
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTranslatedWorldCullingAABBMin = FVector3f(TranslatedWorldAABB.Min);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTranslatedWorldCullingAABBMax = FVector3f(TranslatedWorldAABB.Max);
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingMaxInstanceCount = AmbientLightingVolumeWorldCullingMaxInstanceCount;

	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeTileCullingDataTexture = View.AmbientLightingVolumeViewData.TileCullingDataTextureArraySRV;
	View.AmbientLightingVolumeViewData.UniformParametersStruct.AmbientLightingVolumeCommon.AmbientLightingVolumeWorldCullingDataTexture = View.AmbientLightingVolumeViewData.WorldCullingDataTextureArraySRV;

	View.AmbientLightingVolumeViewData.UniformBuffer = GraphBuilder.CreateUniformBuffer(&View.AmbientLightingVolumeViewData.UniformParametersStruct);
}

void InitAmbientLightingVolumesForViews(
	const FScene* Scene,
	TArray<FViewInfo>& Views,
	const FSceneViewFamily& SceneViewFamily,
	FRDGBuilder& GraphBuilder)
{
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
				AmbientLightingVolumeViewTiledCullingPass(View, GraphBuilder);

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
	Ambient lighting volume visualization rendering
=============================================================================*/

FScreenPassTexture RenderAmbientLightingVolumeVisualizationPostProcess(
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

	RDG_EVENT_SCOPE_STAT(GraphBuilder, AmbientLightingVolumes, "AmbientLightingVolume.Visualization");

	FRDGTextureRef SceneColorTexture = OutputRT.Texture;
	const int32 AmbientLightingVolumeTileDebugMode = GetAmbientLightingVolumeTileDebugMode(View.Family->EngineShowFlags);

	FAmbientLightingVolumeVisualisePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FAmbientLightingVolumeVisualisePS::FParameters>();
	PassParameters->View = GetShaderBinding(View.ViewUniformBuffer);
	PassParameters->ALV = View.AmbientLightingVolumeViewData.UniformParametersStruct;
	PassParameters->AmbientLightingVolumeTileDebug = AmbientLightingVolumeTileDebugMode;
	PassParameters->RenderTargets[0] = FRenderTargetBinding(SceneColorTexture, ERenderTargetLoadAction::ELoad);

	FAmbientLightingVolumeVisualisePS::FPermutationDomain PsPermutationVector;
	TShaderMapRef<FAmbientLightingVolumeVisualisePS> PixelShader(View.ShaderMap, PsPermutationVector);

	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("AmbientLightingVolume.Visualize"),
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

			Canvas.DrawShadowedString(50.0, 50.0, TEXT("AMBIENT LIGHTING VOLUME DEBUG VIEW"), GEngine->GetLargeFont(), FLinearColor::White);

			const uint32 InstanceCount = View.AmbientLightingVolumeViewData.GPUInstanceCount;
			FString Text = FString::Printf(TEXT("= %u"), InstanceCount);
			Canvas.DrawShadowedString(50.0, 70.0, TEXT("Visible Instance Count"), GEngine->GetLargeFont(), FLinearColor::White);
			Canvas.DrawShadowedString(220.0, 70.0, *Text, GEngine->GetLargeFont(), FLinearColor::White);
		});

#endif

	return OutputRT;
}
