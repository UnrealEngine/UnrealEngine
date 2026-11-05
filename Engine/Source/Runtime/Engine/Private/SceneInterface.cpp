// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "SceneData.h"
#include "SceneTypes.h"
#include "SceneUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/World.h"
#include "FXSystem.h"
#include "PrimitiveUniformShaderParametersBuilder.h"

static thread_local FSceneInterface::IPrimitiveTransformUpdater* PrimitiveTransformUpdaterInstanceTLS = nullptr;

FSceneInterface::IPrimitiveTransformUpdater* FSceneInterface::IPrimitiveTransformUpdater::SetInstanceTLS(IPrimitiveTransformUpdater* Instance)
{
	IPrimitiveTransformUpdater* PreviousInstance = PrimitiveTransformUpdaterInstanceTLS;
	PrimitiveTransformUpdaterInstanceTLS = Instance;
	return PreviousInstance;
}

FSceneInterface::IPrimitiveTransformUpdater* FSceneInterface::IPrimitiveTransformUpdater::GetInstanceTLS()
{
	return PrimitiveTransformUpdaterInstanceTLS;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FSceneInterface::FSceneInterface(ERHIFeatureLevel::Type InFeatureLevel)
	: FeatureLevel(InFeatureLevel)
	, ShaderPlatform(GShaderPlatformForFeatureLevel[InFeatureLevel])
{
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FSceneInterface::FSceneInterface(EShaderPlatform InShaderPlatform)
	: FeatureLevel(GetMaxSupportedFeatureLevel(InShaderPlatform))
	, ShaderPlatform(InShaderPlatform)
{
}

void FSceneInterface::UpdateAllPrimitiveSceneInfos(FRHICommandListImmediate& RHICmdList)
{
	FRDGBuilder GraphBuilder(RHICmdList, FRDGEventName(TEXT("UpdateAllPrimitiveSceneInfos")));
	// Declared after the builder so its wait for the update's tasks runs before the builder's allocations go away.
	SceneData::FSyncScope SceneDataSyncScope(SceneData::FDependencyManager::GetGlobal());
	UpdateAllPrimitiveSceneInfos(GraphBuilder);
	GraphBuilder.Execute();
}


EShadingPath FSceneInterface::GetShadingPath(ERHIFeatureLevel::Type InFeatureLevel)
{
	return GetFeatureLevelShadingPath(InFeatureLevel);
}

void FSceneInterface::InitializeScenePrimitiveDataEngineImpl(const FScenePrimitiveDataEngine* InScenePrimitiveDataEngineImpl)
{
	check(ScenePrimitiveDataEngineImpl == nullptr);
	check(InScenePrimitiveDataEngineImpl != nullptr);
	ScenePrimitiveDataEngineImpl = InScenePrimitiveDataEngineImpl;
}
//----------------------------------------------------------------------//
// FNullScene
//----------------------------------------------------------------------//

/**
 * No-op scene, allocated wherever there is nothing to render. Compiled in every target so a new
 * FSceneInterface pure virtual cannot be added without updating it.
 */
class FNullScene final : public FSceneInterface
{
public:
public:
	FNullScene(UWorld* InWorld, bool bCreateFXSystem);

	virtual void AddPrimitive(UPrimitiveComponent* Primitive) override {}
	virtual void RemovePrimitive(UPrimitiveComponent* Primitive) override {}
	virtual void ReleasePrimitive(UPrimitiveComponent* Primitive) override {}
	virtual void BatchAddPrimitives(TArrayView<UPrimitiveComponent*> InPrimitives) override {}
	virtual void BatchRemovePrimitives(TArrayView<UPrimitiveComponent*> InPrimitives) override {}
	virtual void BatchReleasePrimitives(TArrayView<UPrimitiveComponent*> InPrimitives) override {}
	virtual void UpdateAllPrimitiveSceneInfos(FRDGBuilder& GraphBuilder, EUpdateAllPrimitiveSceneInfosAsyncOps = EUpdateAllPrimitiveSceneInfosAsyncOps::None) override {}
	virtual FPrimitiveSceneInfo* GetPrimitiveSceneInfo(int32 PrimiteIndex) const final { return nullptr; }
	virtual FPrimitiveSceneInfo* GetPrimitiveSceneInfo(FPrimitiveComponentId PrimitiveId) const final { return nullptr; }
	virtual FPrimitiveSceneInfo* GetPrimitiveSceneInfo(const SceneData::FPrimitiveId& ScenePrimitiveId) const final { return nullptr; }

	/** Updates the transform of a primitive which has already been added to the scene. */
	virtual void UpdatePrimitiveTransform(UPrimitiveComponent* Primitive) override {}
	virtual void UpdatePrimitiveInstances(UPrimitiveComponent* Primitive) override {}
	virtual void UpdatePrimitiveInstancesFromCompute(FPrimitiveSceneDesc* Primitive, FGPUSceneWriteDelegate&& DataWriterGPU) override {}
	virtual void UpdatePrimitiveOcclusionBoundsSlack(UPrimitiveComponent* Primitive, float NewSlack) override {}
	virtual void UpdatePrimitiveDrawDistance(UPrimitiveComponent* Primitive, float MinDrawDistance, float MaxDrawDistance, float VirtualTextureMaxDrawDistance) override {}
	virtual void UpdateInstanceCullDistance(UPrimitiveComponent* Primitive, float StartCullDistance, float EndCullDistance) override {}
	virtual void UpdatePrimitiveAttachment(UPrimitiveComponent* Primitive) override {}
	virtual void UpdateCustomPrimitiveData(UPrimitiveComponent* Primitive) override {}

	virtual void AddLight(ULightComponent* Light) override {}
	virtual void RemoveLight(ULightComponent* Light) override {}
	virtual void AddInvisibleLight(ULightComponent* Light) override {}
	virtual void BatchAddLights(TArrayView<FLightSceneDesc> InLights) override {}
	virtual void BatchAddInvisibleLights(TArrayView<FLightSceneDesc> InLights) override {}
	virtual void BatchRemoveLights(TArrayView<FLightSceneDesc> InLights) override {}
	virtual void SetSkyLight(FSkyLightSceneProxy* Light) override {}
	virtual void DisableSkyLight(FSkyLightSceneProxy* Light) override {}
	virtual bool HasSkyLightRequiringLightingBuild() const override { return false; }
	virtual bool HasAtmosphereLightRequiringLightingBuild() const override { return false; }

	virtual void AddDecal(UDecalComponent*) override {}
	virtual void RemoveDecal(UDecalComponent*) override {}
	virtual void UpdateDecalTransform(UDecalComponent* Decal) override {}
	virtual void UpdateDecalFadeOutTime(UDecalComponent* Decal) override {};
	virtual void UpdateDecalFadeInTime(UDecalComponent* Decal) override {};
	virtual void BatchUpdateDecals(TArray<FDeferredDecalUpdateParams>&& UpdateParams) override {}
	virtual void GetPrimitiveUniformShaderParameters_RenderThread(const FPrimitiveSceneInfo* PrimitiveSceneInfo, bool& bHasPrecomputedVolumetricLightmap, FMatrix& PreviousLocalToWorld, int32& SingleCaptureIndex, bool& OutputVelocity) const override;
	virtual void BuildPrimitiveUniformShaderParameters_RenderThread(const FPrimitiveSceneInfo* PrimitiveSceneInfo, FPrimitiveUniformShaderParametersBuilder& Builder) const override;

	/** Updates the transform of a light which has already been added to the scene. */
	virtual void UpdateLightTransform(ULightComponent* Light) override {}
	virtual void UpdateLightColorAndBrightness(ULightComponent* Light) override {}

	virtual void UpdateLightProxy(ULightComponent* Light, TFunction<void(FLightSceneProxy*)>&& Func) override {}

	virtual void AddExponentialHeightFog(uint64 Id, const FExponentialHeightFogDynamicState& State) override {}
	virtual void RemoveExponentialHeightFog(uint64 Id) override {}
	virtual bool HasAnyExponentialHeightFog() const override { return false; }

	virtual void AddLocalFogVolume(class FLocalFogVolumeSceneProxy* FogProxy) override {}
	virtual void RemoveLocalFogVolume(class FLocalFogVolumeSceneProxy* FogProxy) override {}
	virtual bool HasAnyLocalFogVolume() const override { return false; }

	virtual void AddAmbientLightingVolume(class FAmbientLightingVolumeSceneProxy* VolumeProxy) override {}
	virtual void RemoveAmbientLightingVolume(class FAmbientLightingVolumeSceneProxy* VolumeProxy) override {}
	virtual void UpdateAmbientLightingVolumeTransform(class FAmbientLightingVolumeSceneProxy* VolumeProxy, const FMatrix& Transform) override {}
	virtual void UpdateAmbientLightingVolumeData(class FAmbientLightingVolumeSceneProxy* VolumeProxy, const struct FAmbientLightingVolumeRenderData& NewData) override {}
	virtual bool HasAnyAmbientLightingVolume() const override { return false; }

	virtual void AddSkyAtmosphere(FSkyAtmosphereSceneProxy* SkyAtmosphereSceneProxy, bool bStaticLightingBuilt) override {}
	virtual void RemoveSkyAtmosphere(FSkyAtmosphereSceneProxy* SkyAtmosphereSceneProxy) override {}
	virtual FSkyAtmosphereRenderSceneInfo* GetSkyAtmosphereSceneInfo() override { return nullptr; }
	virtual const FSkyAtmosphereRenderSceneInfo* GetSkyAtmosphereSceneInfo() const override { return nullptr; }

	virtual void AddSparseVolumeTextureViewer(FSparseVolumeTextureViewerSceneProxy* SVTV) override {}
	virtual void RemoveSparseVolumeTextureViewer(FSparseVolumeTextureViewerSceneProxy* SVTV) override {}

	virtual IAnimBankTransformProvider* GetAnimBankTransformProvider() override { return nullptr; }
	virtual IAnimRuntimeTransformProvider* GetAnimRuntimeTransformProvider() override { return nullptr; }
	virtual IAnimSequenceTransformProvider* GetAnimSequenceTransformProvider() override { return nullptr; }
	virtual ISkinningSceneExtension* GetSkinningSceneExtension() override { return nullptr; }

	virtual void AddHairStrands(FHairStrandsInstance* Proxy) override {}
	virtual void RemoveHairStrands(FHairStrandsInstance* Proxy) override {}
	virtual void GetLightIESAtlasSlot(const FLightSceneProxy* Proxy, FLightRenderParameters* Out) override {}
	virtual void GetRectLightAtlasSlot(const FRectLightSceneProxy* Proxy, FLightRenderParameters* Out) override {}

	virtual void SetPhysicsField(FPhysicsFieldSceneProxy* PhysicsFieldSceneProxy) override {}
	virtual void ResetPhysicsField() override {}
	virtual void ShowPhysicsField() override {}
	virtual void UpdatePhysicsField(FRDGBuilder& GraphBuilder, FViewInfo& View) override {}

	virtual void AddVolumetricCloud(FVolumetricCloudSceneProxy* VolumetricCloudSceneProxy) override {}
	virtual void RemoveVolumetricCloud(FVolumetricCloudSceneProxy* VolumetricCloudSceneProxy) override {}
	virtual FVolumetricCloudRenderSceneInfo* GetVolumetricCloudSceneInfo() override { return NULL; }
	virtual const FVolumetricCloudRenderSceneInfo* GetVolumetricCloudSceneInfo() const override { return NULL; }

	virtual void AddWindSource(class UWindDirectionalSourceComponent* WindComponent) override {}
	virtual void RemoveWindSource(class UWindDirectionalSourceComponent* WindComponent) override {}
	virtual void UpdateWindSource(class UWindDirectionalSourceComponent* WindComponent) override {}
	virtual const TArray<class FWindSourceSceneProxy*>& GetWindSources_RenderThread() const override;
	virtual void GetWindParameters(const FVector& Position, FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const override;
	virtual void GetWindParameters_GameThread(const FVector& Position, FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const override;
	virtual void GetDirectionalWindParameters(FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const override;
	virtual void AddSpeedTreeWind(class FVertexFactory* VertexFactory, const class UStaticMesh* StaticMesh) override {}
	virtual void RemoveSpeedTreeWind_RenderThread(class FVertexFactory* VertexFactory, const class UStaticMesh* StaticMesh) override {}
	virtual void UpdateSpeedTreeWind(double CurrentTime) override {}
	virtual FRHIUniformBuffer* GetSpeedTreeUniformBuffer(const FVertexFactory* VertexFactory) const override { return nullptr; }

	virtual void Release() override
	{
		// Server scenes are not tracked by the Renderer module; ReleaseScene expects Release to own the teardown.
		// Deletion is deferred to a render command so it stays ordered wrt  previously enqueued commands.
		FNullScene* Scene = this;
		ENQUEUE_RENDER_COMMAND(FReleaseNullScene)(
			[Scene](FRHICommandListImmediate& RHICmdList)
			{
				delete Scene;
			});
	}

	/**
	 * Retrieves the lights interacting with the passed in primitive and adds them to the out array.
	 *
	 * @param	Primitive				Primitive to retrieve interacting lights for
	 * @param	RelevantLights	[out]	Array of lights interacting with primitive
	 */
	virtual void GetRelevantLights( UPrimitiveComponent* Primitive, TArray<const ULightComponent*>* RelevantLights ) const override {}

	virtual int32 GetRelevantLightCount(UPrimitiveComponent* Primitive) const override
	{
		return 0;
	}

	// Accessors.
	virtual class UWorld* GetWorld() const override
	{
		return World;
	}

	virtual FScene* GetRenderScene() override
	{
		return nullptr;
	}

	virtual const FScene* GetRenderScene() const override
	{
		return nullptr;
	}

	/**
	 * Sets the FX system associated with the scene.
	 */
	virtual void SetFXSystem( class FFXSystemInterface* InFXSystem ) override
	{
		FXSystem = InFXSystem;
	}

	/**
	 * Get the FX system associated with the scene.
	 */
	virtual class FFXSystemInterface* GetFXSystem() override
	{
		return FXSystem;
	}

	virtual bool HasAnyLights() const override { return false; }

	virtual void AddPrimitive(FPrimitiveSceneDesc* Primitive) override {};
	virtual void RemovePrimitive(FPrimitiveSceneDesc* Primitive) override {};
	virtual void ReleasePrimitive(FPrimitiveSceneDesc* Primitive) override {};
	virtual void UpdatePrimitiveTransform(FPrimitiveSceneDesc* Primitive) override {};

	virtual void BatchAddPrimitives(TArrayView<FPrimitiveSceneDesc*> InPrimitives) override {};
	virtual void BatchRemovePrimitives(TArrayView<FPrimitiveSceneDesc*> InPrimitives) override {};
	virtual void BatchReleasePrimitives(TArrayView<FPrimitiveSceneDesc*> InPrimitives) override {};

	virtual void BatchRemovePrimitives(TArray<FPrimitiveSceneProxy*>&& InPrimitives) override {};

	virtual void UpdateCustomPrimitiveData(FPrimitiveSceneDesc* Primitive, const FCustomPrimitiveData&) override {}
	virtual void UpdatePrimitiveInstances(FPrimitiveSceneDesc* Primitive) override {};

	virtual void UpdatePrimitivesIsDrawn_RenderThread(TArrayView<FPrimitiveSceneProxy*> PrimitiveSceneProxies, bool bIsDrawn) override {}

private:
	UWorld* World;
	class FFXSystemInterface* FXSystem;
};

FNullScene::FNullScene(UWorld* InWorld, bool bCreateFXSystem)
	: FSceneInterface(GMaxRHIShaderPlatform)
	, World(InWorld)
	, FXSystem(nullptr)
{
	World->Scene = this;

	if (bCreateFXSystem)
	{
		World->CreateFXSystem();
	}
	else
	{
		World->FXSystem = nullptr;
		SetFXSystem(nullptr);
	}
}

void FNullScene::GetPrimitiveUniformShaderParameters_RenderThread(const FPrimitiveSceneInfo* PrimitiveSceneInfo, bool& bHasPrecomputedVolumetricLightmap, FMatrix& PreviousLocalToWorld, int32& SingleCaptureIndex, bool& OutputVelocity) const
{
	PreviousLocalToWorld = FMatrix::Identity;
	SingleCaptureIndex = 0;
	bHasPrecomputedVolumetricLightmap = OutputVelocity = false;
}

void FNullScene::BuildPrimitiveUniformShaderParameters_RenderThread(const FPrimitiveSceneInfo* PrimitiveSceneInfo, FPrimitiveUniformShaderParametersBuilder& Builder) const
{
	Builder.Defaults();
}

const TArray<FWindSourceSceneProxy*>& FNullScene::GetWindSources_RenderThread() const
{
	static TArray<FWindSourceSceneProxy*> NullWindSources;
	return NullWindSources;
}

void FNullScene::GetWindParameters(const FVector& Position, FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const
{
	OutDirection = FVector(1.0f, 0.0f, 0.0f);
	OutSpeed = 0.0f;
	OutMinGustAmt = 0.0f;
	OutMaxGustAmt = 0.0f;
}

void FNullScene::GetWindParameters_GameThread(const FVector& Position, FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const
{
	OutDirection = FVector(1.0f, 0.0f, 0.0f);
	OutSpeed = 0.0f;
	OutMinGustAmt = 0.0f;
	OutMaxGustAmt = 0.0f;
}

void FNullScene::GetDirectionalWindParameters(FVector& OutDirection, float& OutSpeed, float& OutMinGustAmt, float& OutMaxGustAmt) const
{
	OutDirection = FVector(1.0f, 0.0f, 0.0f);
	OutSpeed = 0.0f;
	OutMinGustAmt = 0.0f;
	OutMaxGustAmt = 0.0f;
}

FSceneInterface* CreateNullScene(UWorld* World, bool bCreateFXSystem)
{
	return new FNullScene(World, bCreateFXSystem);
}
