// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ComponentInterfaces.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "MeshEntityComponentImpl.h"
#include "PSOPrecacheFwd.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectPtr.h"

class FInstanceDataSceneProxy;
class FStaticMeshComponentHelper;
class UMaterialInterface;
class UPackedMesh;
class URuntimeVirtualTexture;
struct FPackedMeshBatch;
struct FMeshEntityComponentImpl_PackedMesh;

namespace Nanite
{
	class FNaniteResourcesHelper;
	struct FMaterialAudit;
}

/**
 * Scene registration for one FPackedMeshBatch: a component-less instanced primitive built from the batch's
 * baked transforms. Owned by FMeshEntityComponentImpl_PackedMesh, index-parallel with UPackedMesh::Batches, until the
 * implementation drops it; a dropped state something else can still reach is retired (see PackedMeshRetiredRenderStates.h).
 * Instance data is baked relative to the primitive transform, so the primitive recreates its proxy on move.
 */
struct FPackedMeshBatchRenderState : public FMeshEntityComponentImpl, public IStaticMeshComponent
{
	using Super = FMeshEntityComponentImpl;

	// Reaches CheckPSOPrecachingAndBoostPriority and GetRenderMatrix, which FMeshEntityComponentImpl keeps protected.
	friend FStaticMeshComponentHelper;

	// Reaches GetWorld and GetScene when PSO precaching or the Nanite override resolution runs the Nanite test on the batch itself.
	friend Nanite::FNaniteResourcesHelper;

	FPackedMeshBatchRenderState(verse::mesh_component& InOwner, FMeshEntityComponentImpl_PackedMesh& InOwnerImpl, int32 InBatchIndex);
	virtual ~FPackedMeshBatchRenderState() override;

	int32 GetBatchIndex() const { return BatchIndex; }
	UPackedMesh* GetPackedMesh() const;
	const FPackedMeshBatch* GetBatch() const;

	/**
	 * Rebuilds the per-slot material array from the packed mesh's unique materials and the component overrides. Returns true
	 * when a slot changed. Leaves the array as it is while the batch mesh compiles, which the compile completion or the
	 * next AddToWorld rebuilds.
	 */
	bool RefreshMaterials(TConstArrayView<TObjectPtr<UMaterialInterface>> ComponentOverrideMaterials);

	/**
	 * Recomputes the effective descriptor from the owning component and the batch. Returns true when any effective value
	 * changed. A retired state keeps the one it last resolved and returns false.
	 */
	bool RefreshEffectiveDescriptor();
	const FSoftISMComponentDescriptor& GetEffectiveDescriptor() const { return EffectiveDescriptor; }

	/**
	 * Re-gates the batch after r.DetailMode or the owning component's detail mode changed, both of which ShouldCreateRenderState
	 * only reads when the proxy is created. Marks the render state dirty when the batch's proxy no longer matches the gate.
	 */
	void RefreshDetailModeGate();

	/** Packed-mesh-space box around this batch's instances: the live mesh bounds when the mesh has any, the baked box otherwise. */
	FBox GetLocalBox() const;

	/**
	 * UInstancedStaticMeshComponent::GetTextureStreamingTransformScale's formula: the render transform's max axis scale
	 * times the batch's cached per-instance weighted average, or 1 outright when the batch has no instance to spread
	 * across its bounds, matching the ISM's own zero-instance case. Fed to the texture streaming manager in place of the
	 * component scale a real ISM would supply, since a batch's instances are baked relative to the primitive rather than
	 * owned by a component of their own.
	 */
	float GetTextureStreamingTransformScale() const;

	/** Public views onto members FMeshEntityComponentImpl keeps protected. */
	IPrimitiveComponent& AsPrimitive() { return *this; }
	FMeshEntityComponentBaseImpl& AsBaseImpl() { return *this; }
	const FMeshEntityComponentBaseImpl& AsBaseImpl() const { return *this; }

	/** True while the rendering thread may still write this state's scene data, which a queued scene removal does until it has run. Game thread only. */
	bool IsExposedToRenderingThread() const { return PrimitiveSceneData.AttachmentCounter.GetValue() != 0; }

	/**
	 * True while PSO precaching may still call back into this state: a precache deferred to the commit of an enclosing
	 * transaction has not run yet, or its completion task may still run. Such a task only calls back while the owning
	 * component is valid, so none can once bOwnerDestroyed, which tells that the component is gone for good. Builds that do
	 * not precache PSOs only ever report the deferred precache. Game thread only.
	 */
	bool MayReceivePSOPrecacheCompletion(bool bOwnerDestroyed) const;

	/** Marks or clears the deferred precache PrecachePSOs tracks. Exposed for specs, since the editor never defers it. */
	void SetPSOPrecacheDispatchPending(bool bPending) { bPSOPrecacheDispatchPending = bPending; }

	/**
	 * Called when the owning implementation drops this state while something else can still reach it. The state then waits
	 * to be freed, possibly past its implementation and component, both of which the object cache's mesh rebuild fan-out
	 * would reach through it, so it leaves the object cache here and lets go of its implementation.
	 */
	void Retire();

#if WITH_EDITOR
	/**
	 * Listens for builds of the part mesh for as long as the batch is out of the world, and to the mesh it has now. The mesh
	 * rebuild fan-out only reaches the batches that are in the world, so a synchronous build of the part would otherwise
	 * leave a disabled or detail-gated component with the bounds and bodies of the previous build. Called whenever the
	 * batch enters or leaves the world, and when its part mesh is replaced.
	 */
	void UpdateUnregisteredBuildListener();
#endif

	// FMeshEntityComponentImpl interface
	virtual void AddToWorld() override;
	virtual void RemoveFromWorld() override;
	virtual void InitializeSceneProxyDescDynamicProperties() override;
	/**
	 * The material a slot draws with: its ResolvedMaterials entry, else the part mesh's, replaced by its Nanite override where
	 * the batch draws with Nanite, as a static mesh component resolves it. Physical materials keep coming from the base slot
	 * material, which FPackedMeshBatchPhysicsState resolves on its own.
	 */
	virtual UMaterialInterface* GetMaterial(int32 InIndex) const override;
	virtual FBoxSphereBounds ComputeBounds(const FTransform& LocalToWorld) const override;
	virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc() override { return SceneProxyDesc; }
	virtual int32 GetNumMaterials() const override;
	virtual int32 GetMaterialSlotIndex(FName InMaterialSlotName) const override { return INDEX_NONE; }
	virtual void SetParameterFromProperty(const FProperty* InProperty) override {}
	virtual UBodySetup* GetBodySetup() const override { return nullptr; }
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual void OnOwnerBeginDestroy() override;
	/** Tracks the precache the base defers to the commit of an enclosing transaction, which runs on this state without checking it is still alive. */
	virtual void PrecachePSOs() override;
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual void SetupPrecachePSOParams(FPSOPrecacheParams& Params) override;
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) override;
#endif

	/**
	 * Parameters shared by every PSO precache request of this batch. Read from the proxy description, which holds the
	 * batch's effective flags, instead of the component-wide getters the base class reads. Compiled in every build, unlike
	 * the precache pass that calls it, so the editor can inspect the requests.
	 */
	void SetupBatchPSOPrecacheParams(FPSOPrecacheParams& OutParams);

	/**
	 * One request per slot material (its Nanite override where the batch draws with Nanite, see GetMaterial) and one for the
	 * overlay, all with the vertex factory the batch's proxy draws with. Compiled in every build.
	 */
	void CollectBatchPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams);

	// IPrimitiveComponent interface
	virtual bool ShouldCreateRenderState() const override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState() override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
	virtual UStreamableRenderAsset* GetStreamableNaniteAsset() const override;
	virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
	virtual IPrimitiveComponent* GetPrimitiveComponentInterface() override { return this; }

	// IStaticMeshComponent interface
#if WITH_EDITOR
	/**
	 * A synchronous mesh build (an import, or any build given an error list) never calls PostStaticMeshCompilation, so
	 * the batch's materials and bodies are refreshed here. An asynchronous build is still compiling at this point and
	 * refreshes them in PostStaticMeshCompilation instead.
	 */
	virtual void OnMeshRebuild(bool bRenderDataChanged) override;
	/** The batch leaves navigation while its part compiles, as a static mesh component does; PostStaticMeshCompilation brings it back. */
	virtual void PreStaticMeshCompilation() override;
	virtual void PostStaticMeshCompilation() override;
#endif
	virtual UStaticMesh* GetStaticMesh() const override;

	/** Builds the instance data and the proxy itself. Called back by FStaticMeshComponentHelper::CreateSceneProxy once every mesh and LOD precondition holds. */
	FPrimitiveSceneProxy* CreateStaticMeshSceneProxy(const Nanite::FMaterialAudit& NaniteMaterials, bool bCreateNanite);

	//~ Mesh and Nanite queries FStaticMeshComponentHelper::CreateSceneProxy expects on the component type.
	bool ShouldCreateNaniteProxy(Nanite::FMaterialAudit* OutNaniteMaterials) const;
	bool HasValidNaniteData() const;
	bool GetForceNaniteForMasked() const;
	bool GetOverrideMinLOD() const;
	int32 GetMinLOD() const;
#if WITH_EDITORONLY_DATA
	bool IsDisplayNaniteFallbackMesh() const;
#endif

	//~ Further queries FNaniteResourcesHelper::ShouldCreateNaniteProxy expects on the component type, read from the proxy description.
	bool IsDisallowNanite() const;
	bool IsForceDisableNanite() const;
	bool IsForceNaniteForMasked() const;
	UMaterialInterface* GetNaniteAuditMaterial(int32 MaterialIndex) const;

	//~ Queries FStaticMeshComponentHelper::GetMaterial and GetUsedMaterials expect on the component type.

	/**
	 * Whether a slot resolves to its material's Nanite override, which it does where the batch draws with Nanite and
	 * r.Nanite.MaterialOverrides is on. The Nanite test runs on the batch rather than on the description, which only gets the
	 * world the test reads once the proxy is built, since PSO precaching resolves the slots before that. With
	 * bDoingMaterialAudit, the audit that test runs is asking, so only the console variable is read.
	 */
	bool UseNaniteOverrideMaterials(bool bDoingMaterialAudit) const;

	/**
	 * ResolvedMaterials. Hides FMeshEntityComponentImpl::GetOverrideMaterials, whose array a batch never fills, so that
	 * FStaticMeshComponentHelper resolves the batch's slots from its own per-slot overrides.
	 */
	TConstArrayView<TObjectPtr<UMaterialInterface>> GetOverrideMaterials() const;

	//~ Queries FStaticMeshComponentHelper::CollectPSOPrecacheDataImpl expects on the component type, read from the proxy description.
	bool IsReverseCulling() const;
	int32 GetForcedLodModel() const;
	int32 GetWorldPositionOffsetDisableDistance() const;
	float GetNanitePixelProgrammableDistance() const;
	bool EvaluateWorldPositionOffsetInRayTracing() const;

	/**
	 * One null entry per mesh slot: a batch bakes no per-slot overlay, so every slot draws the batch overlay, the same way a
	 * mesh component whose slots set none draws its global overlay. Shared by GetUsedMaterials and PSO precaching.
	 */
	void GetMaterialSlotsOverlayMaterial(TArray<TObjectPtr<UMaterialInterface>>& OutMaterialSlotOverlayMaterials) const;

	/** The overlay the proxy draws on every slot. Read from the batch, since the description only holds it once the proxy is built. */
	UMaterialInterface* GetOverlayMaterial() const;

private:
	void BuildInstanceData();

	/** Whether r.DetailMode admits the batch's effective detail mode. */
	bool IsAllowedByDetailMode() const;

	/**
	 * The part of the proxy description that needs no world: mesh, materials and the effective descriptor. Returns false,
	 * leaving the description untouched, when the batch has no mesh.
	 */
	bool InitializeSceneProxyDescBatchProperties();

	/**
	 * Readies the proxy description for PSO precaching, which runs before the batch is ever added to a world and so before
	 * the proxy is built. Returns false when there is nothing to precache yet: no mesh, or a mesh still compiling.
	 */
	bool PrepareSceneProxyDescForPSOPrecache();

	/**
	 * Recomputes LiveLocalBounds from the mesh's current bounds and the baked instance transforms, unless
	 * bLiveBoundsDirty is already clear: neither input changes between one mesh change (a compile landing, or an
	 * editor rebuild) and the next, so a render state recreated for an unrelated reason (visibility, material, detail
	 * mode) reuses the box instead of walking every instance again. Keeps the previous box, and stays marked dirty,
	 * while the mesh compiles. Returns true only when the box was actually recomputed; false when it was left standing,
	 * whether because it was already known unchanged or because the mesh is still compiling.
	 */
	bool RefreshLiveBounds();

#if WITH_EDITOR
	/** Listens to the builds of WantedMesh, or of none when null, instead of the mesh listened to so far. */
	void ListenToPartBuilds(UStaticMesh* WantedMesh);

	/**
	 * Picks up a finished synchronous build of the part while the batch is out of the world; see UpdateUnregisteredBuildListener.
	 * Also takes the finished box after a synchronous build that reached a batch in the world whose detail mode keeps the build
	 * from creating its render state; OnMeshRebuild listens for that one build.
	 */
	void OnUnregisteredPartBuilt(UStaticMesh* BuiltMesh);

	FDelegateHandle UnregisteredBuildListener;

	// Resolved even when marked as garbage to remove the listener: a part mesh marked as garbage still holds the binding,
	// and can still broadcast if it is revived (an undone delete).
	TWeakObjectPtr<UStaticMesh> UnregisteredBuildMesh;
#endif

	/**
	 * Recomputes CachedTextureStreamingInstanceScale from the batch's baked instance transforms, weighted by each
	 * instance's own axis scale for surface coverage exactly like UInstancedStaticMeshComponent::GetTextureStreamingTransformScale.
	 * Computed once, on construction: the baked transforms stay fixed for the lifetime of a state, since a refresh from parts
	 * keeps them and a rebuild changes the BuildId, which recreates every state. The render transform's own scale is read
	 * live by the getter instead.
	 */
	void RefreshTextureStreamingInstanceScale();

	FInstancedStaticMeshSceneProxyDesc SceneProxyDesc;
	FSoftISMComponentDescriptor EffectiveDescriptor;

	/** SceneProxyDesc.OverrideMaterials holds a copy of this array; every change has to be pushed to it with SetOverrideMaterials. */
	TArray<TObjectPtr<UMaterialInterface>> ResolvedMaterials;

	/**
	 * Materials RefreshMaterials replaced while the render state was created. The proxy built from them keeps drawing them
	 * until the render state is recreated, and nothing else may keep them alive meanwhile. Reported to garbage collection
	 * until DestroyRenderState takes that proxy out of the scene.
	 */
	TArray<TObjectPtr<UMaterialInterface>> ReplacedLiveMaterials;

	/** SceneProxyDesc.RuntimeVirtualTextures is a view onto this array; any reallocation has to re-point it. */
	TArray<URuntimeVirtualTexture*> RuntimeVirtualTexturePointers;

	/**
	 * The implementation that created this state, or nullptr once Retire() ran: a retired state can outlive it, since a
	 * re-initialize that replaces or drops the implementation frees it (DestroyImplSafely) while the deferred PSO precache
	 * still pending from before the retire has yet to run at commit. That precache then keeps the effective descriptor this
	 * state last resolved (see RefreshEffectiveDescriptor). It still reaches the component through GetMeshComponent, which
	 * is safe only because garbage collection never runs inside a transaction.
	 */
	FMeshEntityComponentImpl_PackedMesh* OwnerImpl = nullptr;

	/**
	 * Bounds derived from the mesh as it is now rather than as it was at bake time, so a part whose geometry changed is
	 * culled correctly without a rebake. Invalid until the mesh reports bounds, in which case the baked box is used.
	 */
	FBox LiveLocalBounds = FBox(ForceInit);

	/** Set on construction and by every event that can change the mesh's bounds or the baked instance transforms; cleared once RefreshLiveBounds has answered for them. */
	bool bLiveBoundsDirty = true;

	/**
	 * Weighted average max axis scale of the baked instance transforms; 1 when the batch has no instance. See
	 * RefreshTextureStreamingInstanceScale. Game thread only, both to write and to read: the constructor (the only
	 * writer) runs there, and so does every path that can call GetStreamingRenderAssetInfo (the only reader) for a
	 * primitive with no UPrimitiveComponent and a scene proxy that does not implement its own streamable-asset
	 * gathering, since the streaming manager's only way to reach such a primitive is a game-thread-only fallback path.
	 */
	float CachedTextureStreamingInstanceScale = 1.0f;

	int32 BatchIndex = INDEX_NONE;
	SIZE_T InstanceBufferBytes = 0;

	/** Set from PrecachePSOs until the commit that runs the precache it deferred; outside a transaction that is at once. */
	bool bPSOPrecacheDispatchPending = false;
};
