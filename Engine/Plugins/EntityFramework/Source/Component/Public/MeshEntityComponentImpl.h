// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "RenderCommandFence.h"
#include "SceneTypes.h"
#include "UpdateConnector.h"
#include "Components/PrimitiveComponent.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentBaseImpl.h"

#define UE_API COMPONENT_API

enum EShaderPlatform : uint16;

namespace verse
{
class entity;
class mesh_component;
}

template<class C, typename... I>
class TMeshEntityComponentInterface;
class IInterface_AsyncCompilation;
class UBodySetup;
class URuntimeVirtualTexture;
class FSceneInterface;
enum class EPSOPrecachePriority : uint8;

struct FMeshEntityComponentImpl : public FMeshEntityComponentBaseImpl, public IPrimitiveComponent
{
	UE_MESH_ENTITY_COMPONENT_IMPL_TYPE(FMeshEntityComponentImpl, FMeshEntityComponentBaseImpl)

	using FMeshEntityComponentBaseImpl::FMeshEntityComponentBaseImpl;

	UE_API virtual void AddToWorld() override;
	UE_API virtual void RemoveFromWorld() override;
	UE_API virtual void BeginSimulation() override;
	UE_API virtual void EndSimulation() override;
	UE_API virtual void ResetSceneProxyDescUnsupportedProperties();
	UE_API virtual void InitializeSceneProxyDescDynamicProperties();

	virtual UMaterialInterface* GetMaterial(int32 InIndex) const PURE_VIRTUAL(FMeshEntityComponentImpl::GetMaterial, return nullptr; );
	virtual FBoxSphereBounds ComputeBounds(const FTransform& LocalToWorld) const PURE_VIRTUAL(FMeshEntityComponentImpl::ComputeBounds, return FBoxSphereBounds(); );
	virtual FBoxSphereBounds ComputeLocalBounds() const { return ComputeBounds(FTransform::Identity); }
	UE_API virtual void UpdateRenderProxy(float DeltaTime);
	UE_API virtual void UpdateRenderProxyTransform(float DeltaTime);
	UE_API virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc();

	UE_API virtual void FlushCustomPrimitiveDataToScene() override;

	/** Visual override of the render transform. Does not affect Verse transform GetTransform(). Composed only into the render matrix / scene proxy. */
	UE_API void SetRenderTransformOverride(const FTransform& InWorld);
	UE_API void ClearRenderTransformOverride();

	/** Additive render-only offset over the live or overridden transform, a world translation and a rotation about the drawn pose, for smoothing a simulation correction out of view; does not affect GetTransform(). */
	UE_API void SetRenderOffset(const FVector& InTranslation, const FQuat& InRotation);
	UE_API void ClearRenderOffset();

	/** True while the drawn pose differs from the transform, through an override or an offset. */
	bool HasRenderPoseOverride() const
	{
		return RenderTransformOverride.IsSet() || RenderOffset.IsSet();
	}
	const FUpdateConnector& GetRenderProxyUpdateConnector() const { return RenderProxyUpdate; }

	UE_API virtual void RegisterRenderProxyUpdate();
	UE_API virtual void UnregisterRenderProxyUpdate();
	UE_API void SignalRenderProxyUpdate();
	UE_API virtual void RecreateRenderState();
	UE_API void BuildSceneDesc();
	UE_API virtual bool IsAddedToWorld() override;
	UE_API virtual FBoxSphereBounds GetLocalBounds() const override;

#if WITH_EDITOR
	UE_API virtual void SetRenderAsSelected(bool bSelected) override;
	UE_API virtual void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	UE_API virtual void SetHiddenInEditor(bool bHidden) override;
	UE_API virtual bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR

	UE_API virtual void OnVisualPropertyChanged() override;

	TConstArrayView<TObjectPtr<UMaterialInterface>> GetOverrideMaterials() const;

#if MESH_DRAW_COMMAND_STATS
	UE_API void SetMeshDrawCommandStatsCategory(FName InCategory);
	UE_API FName GetMeshDrawCommandStatsCategory() const;
#endif // MESH_DRAW_COMMAND_STATS

protected:
	UE_API TNotNull<UWorld*> GetWorldChecked() const;
	UE_API verse::entity* GetEntity() const;
	UE_API UObject* GetUEAsset() const;
	UE_API IInterface_AsyncCompilation* GetAsyncCompilationInterface() const;
	UE_API FMatrix GetRenderMatrix() const;
	UE_API FTransform GetRenderTransform() const;
	UE_API bool GetVisibleInGame() const;
	UE_API bool GetVisibleInEditor() const;
	UE_API const FPrimitiveSceneProxyDesc& GetSceneProxyDesc() const;
	UE_API bool IsFirstPersonRelevant() const;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	UE_API void OnPrecacheFinished(int32 JobSetThatJustCompleted);
	UE_API void RequestRecreateRenderStateWhenPSOPrecacheFinished(const FGraphEventArray& PSOPrecacheCompileEvents);
	UE_API virtual void SetupPrecachePSOParams(FPSOPrecacheParams& Params);
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) {}
#endif

	UE_API bool IsPSOPrecaching() const;
	UE_API bool UsePSOPrecacheFallbackMaterial() const;
	UE_API bool CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority NewPSOPrecachePriority = EPSOPrecachePriority::High);

	// FMeshEntityComponentBaseImpl interface
	UE_API virtual void OnOwnerBeginDestroy() override;
	UE_API virtual bool IsReadyForOwnerFinishDestroy() const override;
	UE_API virtual void OnOwnerFinishDestroy() override;
	UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	// IPrimitiveComponent support
	UE_API virtual bool IsRenderStateCreated() const override;
	UE_API virtual bool IsRenderStateDirty() const override;
	virtual bool ShouldCreateRenderState() const override PURE_VIRTUAL(FMeshEntityComponentImpl::ShouldCreateRenderState, return false; );
	UE_API virtual bool IsRegistered() const override;
	UE_API virtual bool IsUnreachable() const override;
	UE_API virtual bool IsStaticMobility() const override;
	UE_API virtual bool IsMipStreamingForced() const override;
	UE_API virtual UWorld* GetWorld() const override;
	UE_API virtual FSceneInterface* GetScene() const override;
	UE_API virtual FPrimitiveComponentId GetPrimitiveSceneId() const override;
	UE_API virtual FPrimitiveSceneProxy* GetSceneProxy() const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override PURE_VIRTUAL(FMeshEntityComponentImpl::GetUsedMaterials, );
	UE_API virtual void GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const override;
	UE_API virtual UObject* GetUObject() override;
	UE_API virtual const UObject* GetUObject() const override;
	UE_API virtual void MarkRenderStateDirty() override;
	UE_API virtual void OnRenderAssetFirstLodChange(const UStreamableRenderAsset* RenderAsset, int32 FirstLodIndex) override;
	UE_API virtual void DestroyRenderState() override;
	UE_API virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	UE_API virtual FString GetName() const override;
	UE_API virtual FString GetFullName() const override;
	UE_API virtual void PrecachePSOs() override;
	UE_API virtual FTransform GetTransform() const override;
	UE_API virtual const FBoxSphereBounds& GetBounds() const override;
	UE_API virtual float GetLastRenderTimeOnScreen() const override;
	UE_API virtual UObject* GetOwner() const override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override PURE_VIRTUAL(FMeshEntityComponentImpl::CreateSceneProxy, return nullptr; );
	UE_API virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override;
	UE_API virtual ULevel* GetComponentLevel() const override;
	UE_API virtual IPrimitiveComponent* GetLODParentPrimitive() const override;
	UE_API virtual float GetMinDrawDistance() const override;
	UE_API virtual float GetStreamingScale() const override;
	UE_API virtual UStreamableRenderAsset* GetStreamableNaniteAsset() const override;
	UE_API virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
	UE_API virtual FString GetOwnerName() const override;
#if WITH_EDITOR
	UE_API virtual HHitProxy* CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) override;
#endif
	UE_API virtual HHitProxy* CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) override;
	UE_API void ConditionalNotifyStreamingPrimitiveUpdated_Concurrent() const;


	friend class FComponentModule;
	friend class verse::mesh_component;

	// Client-only render override (see SetRenderTransformOverride). Unset -> render uses GetTransform().
	TOptional<FTransform> RenderTransformOverride;

	/** Client-only additive render offset (see SetRenderOffset); unset means none. */
	TOptional<TPair<FVector, FQuat>> RenderOffset;

	FUpdateConnector RenderProxyUpdate;
	FUpdateConnector RenderProxyTransformUpdate;
	FUpdateConnector UpdateRenderProxySignal;

	FPrimitiveSceneInfoData	PrimitiveSceneData;
	FPrimitiveSceneDesc PrimitiveSceneDesc;
	FRenderCommandFence RenderCommandFence;

	mutable FRenderAssetOwnerStreamingState StreamingState;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	// Cached array of material PSO requests which can be used to boost the priority
	TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
	// Atomic int used to track the last PSO precache events
	std::atomic<int> LatestPSOPrecacheJobSetCompleted = 0;
	int32 LatestPSOPrecacheJobSet = 0;
	// Helper flag to check if PSOs have been precached already
	std::atomic<bool> bPSOPrecacheCalled = false;
	// PSOs requested priority
	std::atomic<EPSOPrecachePriority> PSOPrecacheRequestPriority = EPSOPrecachePriority::Medium;
	static_assert((int)EPSOPrecachePriority::Highest < 1 << 2);
#endif

	TArray<TObjectPtr<UMaterialInterface>> OverrideMaterials;

	enum class  ProxyCreationState : uint8
	{
		None, // Constructed/Initialized
		Pending, // AddedToWorld & proxy creation is pending
		Creating, // Actively creating the proxy
		Created	 // Proxy is now created
	};

	ProxyCreationState ProxyState = ProxyCreationState::None;

	// dirty states
	uint8 bRenderStateDirty : 1 = false;
	uint8 bRenderTransformDirty : 1 = false;
#if WITH_EDITOR	
	//@todo-ec: move into an editor-only only component to regroup all such functionality. See also
	// the TODO in MeshEntityComponent.h regarding SetRenderAsSelected.
	uint8 bRenderAsSelected  : 1 = false;
	uint8 bLevelInstanceEditingState : 1 = false;
#endif

#if MESH_DRAW_COMMAND_STATS
	FName MeshDrawCommandStatsCategory;
#endif
};

#undef UE_API
