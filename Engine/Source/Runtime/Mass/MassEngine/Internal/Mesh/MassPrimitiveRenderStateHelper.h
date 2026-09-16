// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassRenderStateHelper.h"

#include "Components/ComponentInterfaces.h"
#include "Components/SceneComponent.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Engine/EngineTypes.h"
#include "HitProxies.h"
#include "PipelineStateCache.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "SceneTypes.h"

struct FPrimitiveSceneProxyDesc;
struct FPrimitiveSceneDesc;
struct FMassRenderPrimitiveFragment;
class URuntimeVirtualTexture;
enum EShaderPlatform : uint16;

#define UE_API MASSENGINE_API

/**
 * Helper to handle all the communication to the renderer from Mass for all type of primitives
 */
struct FMassPrimitiveRenderStateHelper : FMassRenderStateHelper, IPrimitiveComponent
{
public:
	using Super = FMassRenderStateHelper;

	UE_API FMassPrimitiveRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment);
	virtual ~FMassPrimitiveRenderStateHelper() override = default;

	TConstArrayView<URuntimeVirtualTexture*> GetRuntimeVirtualTextures() const;
	bool IsFirstPersonRelevant() const;

	FPrimitiveComponentId GetPrimitiveSceneId() const;
	virtual UObject const* AdditionalStatObject() const
	{
		return nullptr;
	}

	UE_API FMatrix GetRenderMatrix() const;

	// Used by FStaticMeshComponentHelper/FInstancedStaticMeshComponentHelper
	FTransform GetComponentTransform() const
	{
		return GetTransform();
	}

	// Primitive Fragments helpers
	UE_API const FMassRenderPrimitiveFragment& GetRenderPrimitiveFragment() const;
	UE_API FMassRenderPrimitiveFragment& GetMutableRenderPrimitiveFragment();

#if WITH_EDITOR
	UE_API virtual void NotifyRenderStateChanged();
	void UpdateSelection();
	void UpdateLevelInstanceEditingState();
#endif // WITH_EDITOR
	bool IsDrawnInGame() const;
	bool CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority NewPSOPrecachePriority = EPSOPrecachePriority::High);
	bool IsPSOPrecaching() const;
	/**
	 * Re-arms PSO precaching after a change that alters the collected PSOs
	 * (mesh, materials, or visual flags feeding the precache params).
	 * Clears the latch MarkPrecachePSOsRequired sets, so the next create pass collects and precaches again.
	 */
	UE_API virtual void InvalidatePSOPrecache() override;
	void SetCollisionEnabled(bool bInCollisionEnabled);
	UE_API virtual void UpdateVisibility() override;
	void UpdateTransform();

	EComponentMobility::Type GetMobility() const;

	//~ Begin IPrimitiveComponent interface
	UE_API virtual bool IsRenderStateDirty() const override;
	UE_API virtual bool IsRenderStateCreated() const override;
	UE_API virtual bool ShouldCreateRenderState() const override;
	UE_API virtual bool IsRegistered() const override;
	UE_API virtual bool IsUnreachable() const override;
	UE_API virtual bool IsStaticMobility() const override;
	UE_API virtual bool IsMipStreamingForced() const override;
	UE_API virtual UWorld* GetWorld() const override;
	UE_API virtual FSceneInterface* GetScene() const override;
	UE_API virtual FPrimitiveSceneProxy* GetSceneProxy() const override;
	UE_API virtual void MarkRenderStateDirty() override;
	UE_API virtual void DestroyRenderState() override;
	UE_API virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	UE_API virtual FString GetName() const override;
	UE_API virtual FString GetFullName() const override;
	UE_API virtual FTransform GetTransform() const override;
	UE_API virtual const FBoxSphereBounds& GetBounds() const override;
	UE_API virtual float GetLastRenderTimeOnScreen() const override;
	UE_API virtual void GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const override;
	UE_API virtual UObject* GetUObject() override;
	UE_API virtual const UObject* GetUObject() const override;
	UE_API virtual void PrecachePSOs() override;
	UE_API virtual UObject* GetOwner() const override;
	UE_API virtual FString GetOwnerName() const override;
	UE_API virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	UE_API virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override;
	UE_API virtual ULevel* GetComponentLevel() const override;
	UE_API virtual IPrimitiveComponent* GetLODParentPrimitive() const override;
	UE_API virtual float GetMinDrawDistance() const override;
	UE_API virtual float GetStreamingScale() const override;
	UE_API virtual void OnRenderAssetFirstLodChange(const UStreamableRenderAsset* RenderAsset, int32 FirstLodIndex) override;
	UE_API virtual UStreamableRenderAsset* GetStreamableNaniteAsset() const override;
	UE_API virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
#if WITH_EDITOR
	UE_API virtual HHitProxy* CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) override;
#endif // WITH_EDITOR
	UE_API virtual HHitProxy* CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) override;
	//~ End IPrimitiveComponent interface

	//~ Begin FMassRenderStateHelper interface
	UE_API virtual void DestroyRenderState(FMassDestroyRenderStateContext* Context) override;
	UE_API virtual void MarkPrecachePSOsRequired() override;
	//~End FMassRenderStateHelper interface

	//~ Begin Materials
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const = 0;
	virtual int32 GetNumMaterials() const = 0;
	UE_API FPrimitiveMaterialPropertyDescriptor GetUsedMaterialPropertyDesc(EShaderPlatform InShaderPlatform) const;
	//~ End Materials

protected:
	UE_API virtual void InitializeSceneProxyDescDynamicProperties();
	UE_API virtual void ResetSceneProxyDescUnsupportedProperties();
	virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc() = 0;
	virtual const FPrimitiveSceneProxyDesc& GetSceneProxyDesc() const = 0;
	virtual FPrimitiveSceneProxy* CreateSceneProxy(EMassSceneProxyCreationError* OutError) = 0;
	UE_API FPrimitiveSceneDesc BuildSceneDesc();

	friend class UMassCreateRenderSceneProxyProcessor;
private:
	bool UsePSOPrecacheFallbackMaterial() const;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
public:
	UE_API virtual void OnPrecacheFinished(int32 JobSetThatJustCompleted) override;

protected:
	void RequestRecreateRenderStateWhenPSOPrecacheFinished(const FGraphEventArray& PSOPrecacheCompileEvents);
	void SetupPrecachePSOParams(FPSOPrecacheParams& Params);
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) {}

	// Game-thread-only state: every writer (the create pass, the completion continuation, the invalidate)
	// runs on the game thread, which is what makes the plain int and the request array safe beside their atomic siblings.
	// Cached array of material PSO requests which can be used to boost the priority
	TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
	// Atomic int used to track the last PSO precache events
	std::atomic<int> LatestPSOPrecacheJobSetCompleted = 0;
	int32 LatestPSOPrecacheJobSet = 0;
	// Helper flag to check if PSOs have been precached already
	std::atomic<bool> bPSOPrecacheCalled = false;
	std::atomic<bool> bPSOPrecacheRequired = false;
	// PSOs requested priority
	std::atomic<EPSOPrecachePriority> PSOPrecacheRequestPriority = EPSOPrecachePriority::Medium;
	static_assert((int)EPSOPrecachePriority::Highest < 1 << 2);
#endif

protected:
	// Copied data from fragment as scene proxy descriptors take a view on this array
	FCustomPrimitiveData CustomPrimitiveData;

	// Runtime data
	FPrimitiveSceneDesc SceneDesc;
	FPrimitiveSceneInfoData PrimitiveSceneData{};
};

#undef UE_API
