// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassStaticMeshRenderStateHelper.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "InstanceDataSceneProxy.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/Element.h"

struct FMassEntityManager;
struct FMassRenderISMFragment;

namespace UE::MassEngine::Mesh
{
	/**
	 * Chunk memory size of the archetypes holding ISM group entities.
	 * A group entity stands for a whole instance batch, so its archetype holds tens of entities where an instance archetype holds thousands.
	 * Entities land in a chunk only when their shared fragment values match, so every distinct value set costs at least one chunk.
	 */
	constexpr int32 ISMGroupArchetypeChunkMemorySize = 8 * 1024;

	/** The composition of an ISM group entity, with the material override and editor visualization variants. */
	FMassElementBitSet MakeISMGroupComposition(bool bWithMaterialOverrides, bool bWithEditorMesh);

	/**
	 * The archetype of the ISM group entities of the given variant, created on first use.
	 * FMassEntityManager::CreateArchetype is find-or-add on the composition and only warns on a chunk size mismatch,
	 * so every producer of group entities goes through here to get the same archetype with the same chunk size.
	 */
	FMassArchetypeHandle CreateISMGroupArchetype(FMassEntityManager& EntityManager, bool bWithMaterialOverrides, bool bWithEditorMesh);
}

/**
 * Subclass of FInstanceDataSceneProxy that exposes the protected InstanceSceneDataBuffers member,
 * so the Mass ISM dirty path can mutate it in place via BeginWriteAccess/EndWriteAccess instead of tearing down the whole SceneProxy on every transform change.
 * Mirrors the access pattern that UInstancedStaticMeshComponent uses via FISMCInstanceDataSceneProxy::Update.
 */
class FMassMutableInstanceDataSceneProxy : public FInstanceDataSceneProxy
{
public:
	using Super = FInstanceDataSceneProxy;

	FMassMutableInstanceDataSceneProxy() = default;

	explicit FMassMutableInstanceDataSceneProxy(FInstanceSceneDataBuffers&& InBuffers)
		: Super(MoveTemp(InBuffers))
	{}

	/**
	 * Non-const accessor for the protected base-class buffer.
	 * Used by FMassISMRenderStateHelper to reopen the buffer via BeginWriteAccess after the SceneProxy is live,
	 * refresh transforms and editor data in place, and then notify the renderer via FScene::UpdatePrimitiveInstances.
	 * Callable from the game thread before the proxy reaches the scene (BuildInstanceData), or from the render thread once it has (UpdateInstances),
	 * never from any other thread.
	 *
	 * Two base-class opt-outs are inherited unchanged and both matter here.
	 * GetUpdateTaskInfo stays null, which per the base contract means the buffer accessor must self-synchronize;
	 * that is honored by doing every post-publish mutation inside ENQUEUE_RENDER_COMMAND.
	 * GetInstanceIdIndexMap also stays null, so nothing can resolve a stable FPrimitiveInstanceId through this proxy.
	 * That is deliberate: Mass addresses instances by their PerInstanceSMData slot index, already the GPU ordinal,
	 * and keeps dead slots tombstoned so those ordinals never shift.
	 */
	FInstanceSceneDataBuffers& GetMutableInstanceSceneDataBuffers()
	{
		return InstanceSceneDataBuffers;
	}
};

/**
 * Helper to handle all the communication to the renderer from Mass for an instanced static mesh
 */
struct FMassISMRenderStateHelper : FMassBaseStaticMeshRenderStateHelper
{
public:
	using Super = FMassBaseStaticMeshRenderStateHelper;

	FMassISMRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment, const FMassOverrideMaterialsFragment* OverrideMaterialsFragment, const FMassRenderISMFragment& RenderStaticMeshFragment);
	virtual ~FMassISMRenderStateHelper() override = default;

	/** Source type of the helper's primitive state stream entity: this class. */
	virtual int32 GetEntitySourceTypeId() const override;

	/**
	 * In-place refresh of the live SceneProxy's per-instance buffer from the current PerInstanceSMData (and, in editor builds, PerInstanceHitProxy) on FMassRenderISMFragment.
	 * Skips the destroy/recreate-the-proxy cycle that UMassDirtyRenderISMInstanceProcessor used to trigger on every TransformChanged signal -
	 * destroying and recreating produces a one-frame gap on the GPU that manifests as flicker, especially under render-thread queue pressure.
	 * Refreshes the whole group buffer, so callers are expected to batch to one call per group per pass.
	 * Does not recompute the group's bounds: callers that moved or removed instances must refresh those on the primitive fragment first.
	 * Caller is expected to be on the game thread.
	 * No-op if the SceneProxy or DataProxy haven't been created yet (let CreateRenderState bring them up first).
	 */
	void UpdateInstances();

	//~ Begin FMassRenderStateHelper interface
	/**
	 * The group entity itself accepts a move (UE::MassEngine::Mesh::SetISMGroupTransform) and the sweep.
	 * Its instances reach it through UMassDirtyRenderISMInstanceProcessor instead.
	 */
	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform | EMassRenderStateChange::RenderStateDirty;
	}
	//~ End FMassRenderStateHelper interface

	//~ Begin FMassMeshRenderStateHelper interface
	virtual UMaterialInterface* GetOverlayMaterial() const override;
	//~ End FMassMeshRenderStateHelper interface

protected:
	//~ Begin FMassPrimitiveRenderStateHelper interface
	/**
	 * A group move rebuilds the bounds and re-uploads the instance buffer.
	 * The slots are stored relative to the group, and the GPU buffer bakes the group's LocalToWorld into them.
	 * Everything else authored on a group arrives through its instances, via UMassDirtyRenderISMInstanceProcessor.
	 */
	virtual void RefreshFromFragments(EMassRenderStateChange Changes, const FMassEntityView& EntityView, const FTransform& RenderTransform
		, FMassRenderPrimitiveFragment& RenderPrimitiveFragment) override;

	/**
	 * NothingToPresent for a group with no live instances, ahead of the precache wait.
	 * Such a group must not create render state, a zombie rendering nothing, so the create pass destroys the group entity instead.
	 * The tombstone paths queue that destroy themselves, and the command dedupes.
	 * A group an external producer populates empty has no pending destroy, so this check is what destroys it.
	 */
	virtual EMassRenderStatePreCreateResult PreCreateRenderState() override;

	/**
	 * Rebuilds the group bounds right before each proxy build attempt,
	 * coalescing every instance move and removal since the last proxy into one walk of the group per attempt.
	 * Authored bounds skip the walk: their local bounds are kept and their world bounds are placed at the group's render transform.
	 */
	virtual EMassRenderStateCreateResult CreatePrimitiveRenderState(FMassCreateRenderStateContext& Context) override;
	virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc() override;
	virtual const FPrimitiveSceneProxyDesc& GetSceneProxyDesc() const override;
	virtual void ResetSceneProxyDescUnsupportedProperties() override;
	//~ End FMassPrimitiveRenderStateHelper interface

	//~ Begin FMassBaseStaticMeshRenderStateHelper interface
	virtual FStaticMeshSceneProxyDesc& GetStaticMeshSceneProxyDesc() override;
	virtual const FStaticMeshSceneProxyDesc& GetStaticMeshSceneProxyDesc() const override;
	virtual FPrimitiveSceneProxy* CreateStaticMeshSceneProxy(const Nanite::FMaterialAudit& NaniteMaterials, bool bCreateNanite) override;
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) override;
#endif
	//~ End FMassBaseStaticMeshRenderStateHelper interface

	TSharedPtr<FMassMutableInstanceDataSceneProxy>& BuildInstanceData();

	const FMassRenderISMFragment& GetRenderISMFragment() const;
	FMassRenderISMFragment& GetMutableRenderISMFragment();

protected:

	virtual void InitializeSceneProxyDescDynamicProperties() override;

	/**
	 * Typed to the mutable subclass so UpdateInstances can reopen the buffer for writes.
	 * Assigned to FInstanceDataSceneProxy slots elsewhere through implicit derived-to-base TSharedPtr conversion.
	 */
	TSharedPtr<FMassMutableInstanceDataSceneProxy> DataProxy{};

	friend class FInstancedStaticMeshComponentHelper;
};
