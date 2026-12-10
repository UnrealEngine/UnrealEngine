// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "Materials/MaterialRelevance.h"
#include "InstanceDataSceneProxy.h"

#define UE_API ENGINE_API

struct FDecalDesc;
struct FPrimitiveSceneDesc;
struct FPSOPrecacheVertexFactoryData;
class FLocalVertexFactory;
class FMaterialRenderProxy;
class FSceneInterface;
class FShaderType;
class FVertexFactoryType;
class UMaterialInterface;

/**
 * Per-instance payload extension of a decal primitive, mirrored by DecalPayloadLayout.ush. Decals leave the per-instance
 * custom data to their materials.
 */
namespace UE::Decal::Payload
{
	/** Colour, fp32. */
	inline constexpr int32 ColorFloat4 = 0;
	/** Spawn time, fade out delay and duration (2 halves), fade in delay and duration (2 halves), fade screen size. */
	inline constexpr int32 FadeFloat4 = 1;
	inline constexpr int32 NumFloat4s = 2;

	// Mobile uniform buffer path limit with static lighting.
	static_assert(NumFloat4s <= 6);
}

/**
 * Opacity = saturate(min(1 - (Time - SpawnTime - FadeOutStartDelay) / FadeOutDuration, (Time - SpawnTime - FadeInStartDelay) / FadeInDuration)),
 * a duration of 0 skips its term. The payload stores the delays and durations as halves.
 */
struct FDecalLifetimeFade
{
	/** World time in seconds. */
	float SpawnTime = 0.0f;
	float FadeOutStartDelay = 0.0f;
	float FadeOutDuration = 0.0f;
	float FadeInStartDelay = 0.0f;
	float FadeInDuration = 0.0f;

	/** Durations of 0 or less disable the matching fade. */
	static UE_API FDecalLifetimeFade Make(const float InAbsSpawnTime, const float InFadeDuration, const float InFadeStartDelay, const float InFadeInDuration, const float InFadeInStartDelay);

	/** From the constants of the deprecated FDeferredDecalProxy. */
	static UE_API FDecalLifetimeFade MakeFromNormalized(const float InInvFadeDuration, const float InFadeStartDelayNormalized, const float InInvFadeInDuration, const float InFadeInStartDelayNormalized);

	/** Moves the spawn time, keeping the opacity at every time. */
	UE_API void Rebase(const float InSpawnTime);

	/** Lifetime opacity at InWorldTimeSeconds, 1 when the time is 0 (captures without a tick). */
	UE_API float Evaluate(const float InWorldTimeSeconds) const;
};

/** One decal of a decal primitive: its transform relative to the primitive and its values. */
struct FDecalInstance
{
	/**
	 * Unit box [-1, 1] to primitive local space, including the decal size. Identity for the decal of a single-instance
	 * primitive, whose primitive transform includes the decal size.
	 */
	FMatrix44f LocalToPrimitive = FMatrix44f::Identity;
	FLinearColor Color = FLinearColor::White;
	FDecalLifetimeFade LifetimeFade;
	/** Screen size fade threshold, 0 disables the screen size fade. */
	float FadeScreenSize = 0.0f;

	/** OutPayload holds at least UE::Decal::Payload::NumFloat4s float4. */
	UE_API void WritePayload(TArrayView<FVector4f> OutPayload) const;

	/** Fewer than UE::Decal::Payload::NumFloat4s float4 give the defaults. */
	UE_API void ReadPayload(TConstArrayView<FVector4f> InPayload);

	/** Transform for a decal of DecalSize (half extent of the box, see UDecalComponent::DecalSize) at InDecalToPrimitive. */
	static UE_API FMatrix44f MakeLocalToPrimitive(const FTransform& InDecalToPrimitive, const FVector& InDecalSize);
};

/** The proxy description of a decal primitive, reports the decal material as its only used material. */
struct FDecalPrimitiveSceneProxyDesc : public FPrimitiveSceneProxyDesc
{
	/** Decals keep no custom primitive data (their values are in the per-instance payload extension), points at a shared empty one. */
	UE_API FDecalPrimitiveSceneProxyDesc();

	/** The material the decal renders with (FDecalSceneProxy::GetEffectiveDecalMaterial of the assigned one). */
	UMaterialInterface* DecalMaterial = nullptr;

	/**
	 * The material assigned to the decal, reported as used (GetUsedMaterials) so that an edit of it refreshes the decal,
	 * also when the decal does not render with it yet. The proxy desc lists DecalMaterial as well when it differs, the
	 * proxy may only draw with listed materials. Decal owners report the assigned material only.
	 */
	UMaterialInterface* AssignedDecalMaterial = nullptr;

	/** The decal of a single-instance primitive (Instances empty and NumGPUInstances 0). Filled by InitProxyDesc. */
	FDecalInstance SingleInstance;

	/**
	 * CPU-built instances of a multi-instance primitive, in draw order: instances of one primitive draw in index order,
	 * later instances on top. Read during the proxy construction only. Static after that, update them in place with
	 * FDecalSceneProxy::UpdateInstances.
	 */
	TConstArrayView<FDecalInstance> Instances;

	/**
	 * Number of GPU-only instances (Instances must be empty). The owner writes them from compute with
	 * FSceneInterface::UpdatePrimitiveInstancesFromCompute, in the layout of UE::Decal::Payload, and hides unused
	 * slots with the instance hidden flag. The count is the capacity, changing it re-adds the primitive.
	 */
	int32 NumGPUInstances = 0;

	/**
	 * Primitive component whose hidden and show-only list entries also apply to this decal primitive, for owners that
	 * draw decals from a primitive of their own next to their component's (Niagara emitters). Unset for the others.
	 */
	FPrimitiveComponentId VisibilityOwnerComponentId;

	UE_API virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
};

/**
 * Render thread primitive for projected (deferred) decals.
 *
 * Each decal is one instance of the primitive: one instance for a UDecalComponent, many for batched owners (CPU-built
 * instances, or GPU-only instances written by compute). The decal is a unit box [-1, 1] mesh whose instance transform
 * includes the decal size. It is drawn by the mesh decal mesh processor in the mesh decal passes with cached mesh draw
 * commands, the per-decal data lives in GPUScene: instance transforms and the per-instance payload extension (colour,
 * fades, see UE::Decal::Payload). Instances of one primitive draw in instance order. The renderer tracks these primitives
 * in the decal scene extension.
 */
class FDecalSceneProxy : public FPrimitiveSceneProxy
{
public:
	UE_API FDecalSceneProxy(const FDecalPrimitiveSceneProxyDesc& InProxyDesc, const FDecalDesc& InDecalDesc);
	UE_API virtual ~FDecalSceneProxy();

	/**
	 * Fills the primitive proxy description shared by every decal owner, SingleInstance from the decal values of InDecalDesc.
	 * The caller sets the owner fields (Component, Owner, Scene, World, ComponentId, PrimitiveComponentInterface), and
	 * Instances or NumGPUInstances for a multi-instance primitive.
	 */
	static UE_API void InitProxyDesc(const FDecalDesc& InDecalDesc, FDecalPrimitiveSceneProxyDesc& OutProxyDesc);

	/**
	 * Game thread: replaces CPU-built instances [InFirstInstance, InFirstInstance + InInstances.Num()) of a decal primitive
	 * in place (transform relative to the primitive and values) and updates GPUScene. The instance count cannot change,
	 * re-add the primitive for that. Does nothing for GPU-only instances.
	 */
	static UE_API void UpdateInstances(FSceneInterface& InScene, FPrimitiveSceneDesc& InPrimitiveSceneDesc, const int32 InFirstInstance, TArray<FDecalInstance>&& InInstances);

	/** Primitive local bounds of a set of decal instances. */
	static UE_API FBoxSphereBounds GetInstancesLocalBounds(TConstArrayView<FDecalInstance> InInstances);

	/** The decal material after validation (falls back to the default decal material). */
	static UE_API UMaterialInterface* GetEffectiveDecalMaterial(UMaterialInterface* InMaterial);

	/** Local bounds of every decal primitive, the unit box. */
	static UE_API FBoxSphereBounds GetUnitBoxLocalBounds();

	//~ Begin FPrimitiveSceneProxy Interface
	UE_API virtual SIZE_T GetTypeHash() const override;
	UE_API virtual void CreateRenderThreadResources(FRHICommandListBase& RHICmdList) override;
	UE_API virtual void OnTransformChanged(FRHICommandListBase& RHICmdList) override;
	UE_API virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override;
	UE_API virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	UE_API virtual bool CanBeOccluded() const override;
	UE_API virtual uint32 GetMemoryFootprint() const override;
	UE_API virtual void GetStreamableRenderAssetInfo(const FBoxSphereBounds& InPrimitiveBounds, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const override;
	virtual bool CanApplyStreamableRenderAssetScaleFactor() const override { return true; }
	UE_API virtual HHitProxy* CreateHitProxies(UPrimitiveComponent* Component, TArray<TRefCountPtr<HHitProxy>>& OutHitProxies) override;
	UE_API virtual HHitProxy* CreateHitProxies(IPrimitiveComponent* ComponentInterface, TArray<TRefCountPtr<HHitProxy>>& OutHitProxies) override;
	//~ End FPrimitiveSceneProxy Interface

	UMaterialInterface* GetDecalMaterial() const { return DecalMaterial; }
	UE_API const FMaterialRenderProxy* GetDecalMaterialRenderProxy() const;

	/** User sort order, larger values draw later (on top). */
	int32 GetSortOrder() const { return SortOrder; }

	/** Number of decal instances, the capacity for GPU-only instances (render thread). */
	UE_API int32 GetNumDecalInstances() const;

	/** True when the instances are written by the owner from compute and have no CPU copy. */
	bool HasGPUOnlyInstances() const { return bGPUOnlyInstances; }

	/** True when the primitive has more than one decal instance, or GPU-only instances. */
	bool IsMultiInstance() const { return bMultiInstance; }

	/** Component whose hidden and show-only list entries apply to this primitive too, see FDecalPrimitiveSceneProxyDesc. */
	FPrimitiveComponentId GetVisibilityOwnerComponentId() const { return VisibilityOwnerComponentId; }

	/** Replaces CPU-built instances in place, the caller then updates the primitive instances in the scene (render thread). */
	UE_API void SetDecalInstances_RenderThread(const int32 InFirstInstance, TConstArrayView<FDecalInstance> InInstances);

	/** The shared unit box vertex factory used by all decal primitives of a feature level (render thread). */
	static UE_API const FLocalVertexFactory* GetBoxVertexFactory(ERHIFeatureLevel::Type InFeatureLevel);

	/**
	 * Vertex factory data to precache the PSOs of decal primitives with. Carries the vertex declaration of the box on
	 * platforms without manual vertex fetch, so the precached PSOs match the draws (any thread).
	 */
	static UE_API FPSOPrecacheVertexFactoryData GetBoxPSOPrecacheVertexFactoryData();

	/** The vertex factory type of the decal box. Shader types that draw the box compile for this type only (any thread). */
	static UE_API const FVertexFactoryType* GetBoxVertexFactoryType();

	/** Returns a registered shader type. A function, so that registering does not create the shader type during static initialization. */
	using FGetBoxShaderType = const FShaderType* (*)();

	/**
	 * Registers a shader type that draws the decal box. The box vertex factory compiles for the registered shader types
	 * only, so that it adds no other mesh material shaders to decal materials. Call during static initialization.
	 */
	static UE_API void RegisterBoxShaderType(FGetBoxShaderType InGetShaderType);

	/** Removes a registered shader type, for the module that registered it to call when it unloads. */
	static UE_API void UnregisterBoxShaderType(FGetBoxShaderType InGetShaderType);

private:
	/** Recomputes the instance to relative world transforms of CPU-built instances after a primitive transform change. */
	void UpdateInstanceTransforms();

	UMaterialInterface* DecalMaterial = nullptr;
	FMaterialRelevance MaterialRelevance;
	int32 SortOrder = 0;

	/** GPUScene instance data: transforms relative to the primitive and the decal payload extension of every instance. */
	FInstanceSceneDataBuffers InstanceSceneData;

	/** Unit box to primitive transforms of CPU-built multi-instance primitives (empty for single-instance primitives). */
	TArray<FMatrix44f> InstanceLocalToPrimitive;

	/**
	 * Largest decal box face size (local Y and Z axis scale) relative to the primitive, for texture streaming.
	 * Read when the primitive registers its streamable assets, the streamer multiplies it by the primitive scale.
	 */
	float MaxInstanceFaceScale = 1.0f;

	FPrimitiveComponentId VisibilityOwnerComponentId;
	bool bGPUOnlyInstances = false;
	bool bMultiInstance = false;
};

#undef UE_API
