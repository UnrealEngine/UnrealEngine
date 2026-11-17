// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DeferredDecalSceneProxyDesc.h"
#include "Math/Transform.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/Optional.h"

class FDeferredDecalProxy;
class FSceneInterface;
struct FMassDecalFragment;
struct FMassDecalInstanceFragment;
struct FMassDecalUpdateContext;

#define UE_API MASSENGINE_API

/**
 * The render state of one decal entity: the FMassRenderStateHelper operations over an FDeferredDecalProxy, with no UDecalComponent and no actor.
 * Derives straight from FMassRenderStateHelper: like lights, decals build from a plain desc and have no primitive component.
 * Every FSceneInterface decal call goes through FMassDecalUpdateContext or FMassDestroyRenderStateContext.
 *
 * FSceneInterface::BatchUpdateDecals updates transform, bounds, fade screen size, sort order and color in place.
 * The material and the draw flags are construction-only, and the batch only partly re-arms the fade.
 * So a change to those, or to the spawn time, rebuilds the proxy when the proxy can observe it.
 *
 * In an Internal header so engine tests and tools can read the desc and the proxy pointer.
 */
struct FMassDecalRenderStateHelper : public FMassRenderStateHelper
{
	using Super = FMassRenderStateHelper;

	UE_API FMassDecalRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager);

	virtual ~FMassDecalRenderStateHelper() override = default;

	//~ Begin FMassRenderStateHelper interface
	/** Whether the decal gets render state, from the cached gate. */
	virtual bool ShouldCreateRenderState() const override
	{
		return bShouldCreateRenderState;
	}

	virtual bool IsRenderStateCreated() const override
	{
		return SceneProxy != nullptr;
	}

	/** Not RenderStateDirty: that is the primitive sweep, and the decal's own rebuild request is DecalRenderStateInvalidated. */
	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform | EMassRenderStateChange::DecalVisualProperty | EMassRenderStateChange::DecalRenderStateInvalidated;
	}

	UE_API virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const override;
	//~ End FMassRenderStateHelper interface

	/**
	 * Recomputes the cached gate from the authored fragment and returns it.
	 * Cached so the create pass never reads the cold const shared fragment for a decal that draws nothing.
	 */
	UE_API bool RefreshShouldCreateRenderState(const FMassDecalFragment& DecalFragment);

	const FDeferredDecalSceneProxyDesc& GetDecalSceneProxyDesc() const
	{
		return Desc;
	}

	/**
	 * Exposed so debug tooling can spot a rebuild as a changed pointer.
	 * An unchanged pointer proves nothing on its own: a rebuilt proxy can land at the address the old one freed.
	 */
	const FDeferredDecalProxy* GetDecalSceneProxy() const
	{
		return SceneProxy;
	}

protected:
	//~ Begin FMassRenderStateHelper interface
	/**
	 * Builds the proxy and queues its addition through the context's decal batch when the world has a render scene.
	 * Done either way, so the decal leaves the create query.
	 */
	UE_API virtual EMassRenderStateCreateResult CreateRenderStateAfterGate(FMassCreateRenderStateContext& Context) override;

	/**
	 * DecalRenderStateInvalidated refreshes the gate and rebuilds.
	 * Transform and DecalVisualProperty update the live proxy in place.
	 * A DecalVisualProperty change that flips the gate or touches a field the proxy cannot take in place rebuilds instead.
	 */
	UE_API virtual EMassRenderStateApplyResult ApplyChangesInPlace(EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) override;

	/**
	 * Queues the proxy for removal through Context, or removes it from the scene right away without one.
	 * The scene owns the proxy from the moment it was added, so nothing is deleted here.
	 */
	UE_API virtual void ReleaseRenderState(FMassDestroyRenderStateContext* Context) override;
	//~ End FMassRenderStateHelper interface

private:
	/** The authored decal fragments of the entity, read by handle. */
	struct FAuthoredFragments
	{
		const FMassDecalFragment& Decal;

		const FMassDecalInstanceFragment& Instance;

		const FTransform& Transform;
	};

	/**
	 * Unset when the authored fragments are gone.
	 * A component-only removal strips them at once and this render state through a deferred command.
	 * A signal raised before the removal can land in between.
	 */
	TOptional<FAuthoredFragments> TryReadAuthoredFragments() const;

	/** Fills the desc from the authored fragments, builds the proxy from it and queues its AddToSceneAndUpdate. */
	void CreateDecalRenderState(const FAuthoredFragments& Authored, FMassDecalUpdateContext* Context);

	/**
	 * Writes the whole desc from the authored fragments.
	 * @param bShouldFade whether the proxy arms its lifetime fade, false for a non-PIE editor world as UDecalComponent does.
	 */
	void InitializeDesc(const FAuthoredFragments& Authored, bool bShouldFade);

	/** Whether the authored decal differs from the live proxy in a field the proxy only takes at construction. */
	bool NeedsRebuild(const FAuthoredFragments& Authored) const;

	/** Rewrites the desc's transform and bounds, which is all a move changes. */
	void RefreshDescTransform(const FAuthoredFragments& Authored);

	/** Rewrites the desc fields a visual property change can hand the live proxy: fade screen size, sort order and color. */
	void RefreshDescVisualProperties(const FAuthoredFragments& Authored);

	/**
	 * Refreshes the desc for Changes and sends it to the live proxy.
	 * A visual property change refreshes the transform too, since DecalSize scales it.
	 */
	void UpdateDecalRenderState(const FAuthoredFragments& Authored, EMassRenderStateChange Changes, FMassDecalUpdateContext* Context);

	/**
	 * What the live proxy was given, while one exists: written whole at creation, then only the fields an in-place update changes.
	 * Every BatchUpdateDecals entry is built from it, so an entry can only repeat what the proxy holds.
	 * Left as it was after a destroy, until the next creation rewrites it.
	 */
	FDeferredDecalSceneProxyDesc Desc{};

	/**
	 * The live proxy, null until the create pass adds it and again after a destroy.
	 * Owned by the scene once added: the RemoveFromSceneAndDelete operation deletes it, so it is never deleted here.
	 */
	FDeferredDecalProxy* SceneProxy = nullptr;

	bool bShouldCreateRenderState = false;
};

#undef UE_API
