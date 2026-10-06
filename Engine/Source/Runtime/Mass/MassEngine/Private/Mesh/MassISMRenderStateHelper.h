// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassStaticMeshRenderStateHelper.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "InstanceDataSceneProxy.h"

struct FMassRenderISMFragment;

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
	 * A group with no live instances must not build a proxy -
	 * it would be a zombie rendering nothing -
	 * so it asks the create pass to destroy the group entity instead.
	 * The tombstone paths already queue that destroy themselves (the command dedupes),
	 * but a group populated empty by an external producer has no pending destroy
	 * and would otherwise re-match the create query forever.
	 * Rebuilds the group bounds right before a proxy build,
	 * coalescing every instance move and removal since the last proxy into a single walk of the group.
	 */
	virtual EMassRenderStateCreateResult TryCreateRenderState(FMassCreateRenderStateContext& Context) override;
	/**
	 * The group entity itself accepts a move and the sweep, though nothing writes a group's transform today.
	 * Its instances reach it through UMassDirtyRenderISMInstanceProcessor.
	 */
	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform | EMassRenderStateChange::RenderStateDirty;
	}
	//~ End FMassRenderStateHelper interface

protected:
	//~ Begin FMassPrimitiveRenderStateHelper interface
	/**
	 * Nothing authored on the group entity moves through signals:
	 * its instances refresh it through UMassDirtyRenderISMInstanceProcessor.
	 */
	virtual void RefreshFromFragments(EMassRenderStateChange Changes) override
	{
	}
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
	TArray<float> InstanceRandomIDs;

	friend class FInstancedStaticMeshComponentHelper;
};
