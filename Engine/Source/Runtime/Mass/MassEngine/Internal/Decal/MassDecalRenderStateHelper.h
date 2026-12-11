// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Decals/DecalDesc.h"
#include "Math/Transform.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"

class FDecalPrimitive;
class FSceneInterface;
struct FMassDecalFragment;
struct FMassDecalInstanceFragment;
struct FMassDecalUpdateContext;

#define UE_API MASSENGINE_API

/**
 * The render state of one decal entity: the FMassRenderStateHelper operations over a single-instance FDecalPrimitive, with no UDecalComponent and no actor.
 * Derives straight from FMassRenderStateHelper: like lights, decals build from a plain desc and have no UPrimitiveComponent.
 * In the editor the primitive gets an IPrimitiveComponent, so material changes reach it, and its MarkRenderStateDirty invalidates the render state.
 * Creation adds the primitive to the scene directly, updates go through FMassDecalUpdateContext and removals through FMassDestroyRenderStateContext.
 *
 * FDecalPrimitive::UpdateTransform and UpdateInstances update transform, bounds, fade screen size and color in place.
 * The material, the sort order, the draw flags and the sign of the transform determinant are taken at creation.
 * The fade is armed at creation too. That is a choice: UpdateInstances could replace the lifetime fade in place.
 * So a change to those, or to the spawn time, rebuilds the proxy when the proxy can observe it.
 *
 * In an Internal header so engine tests and tools can read the desc and the proxy pointer.
 */
struct FMassDecalRenderStateHelper : public FMassRenderStateHelper
{
	using Super = FMassRenderStateHelper;

	UE_API FMassDecalRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager);

	UE_API virtual ~FMassDecalRenderStateHelper() override;

	//~ Begin FMassRenderStateHelper interface
	/** Whether the decal gets render state, from the cached gate. */
	virtual bool ShouldCreateRenderState() const override
	{
		return bShouldCreateRenderState;
	}

	virtual bool IsRenderStateCreated() const override
	{
		return Primitive != nullptr;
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

	const FDecalDesc& GetDecalDesc() const
	{
		return Desc;
	}

	/**
	 * Exposed so debug tooling can spot a rebuild as a changed pointer.
	 * An unchanged pointer proves nothing on its own: a rebuilt proxy can land at the address the old one freed.
	 */
	const FDecalPrimitive* GetDecalPrimitive() const
	{
		return Primitive;
	}

protected:
	//~ Begin FMassRenderStateHelper interface
	/**
	 * Builds the primitive and adds it to the scene when the world has a render scene.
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
#if WITH_EDITOR
	UE_API virtual void OnRenderingAvailable() override;
#endif // WITH_EDITOR
	//~ End FMassRenderStateHelper interface

private:
#if WITH_EDITOR
	class FPrimitiveComponent;
#endif // WITH_EDITOR

	/** The authored decal fragments of the entity and its render pose, read by handle. */
	struct FAuthoredFragments
	{
		const FMassDecalFragment& Decal;

		const FMassDecalInstanceFragment& Instance;

		/** The entity's render pose, composed when read. */
		FTransform Transform;
	};

	/**
	 * Unset when the authored fragments are gone.
	 * A component-only removal strips them at once and this render state through a deferred command.
	 * A signal raised before the removal can land in between.
	 */
	TOptional<FAuthoredFragments> TryReadAuthoredFragments() const;

	/** Fills the desc from the authored fragments and adds the primitive built from it. */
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

	/** Rewrites the desc fields a visual property change can hand the live proxy: fade screen size and color. */
	void RefreshDescVisualProperties(const FAuthoredFragments& Authored);

	/**
	 * Refreshes the desc for Changes and sends it to the live proxy.
	 * A visual property change refreshes the transform too, since DecalSize scales it.
	 */
	void UpdateDecalRenderState(const FAuthoredFragments& Authored, EMassRenderStateChange Changes, FMassDecalUpdateContext* Context);

	/**
	 * What the live proxy was given, while one exists: written whole at creation, then only the fields an in-place update changes.
	 * Left as it was after a destroy, until the next creation rewrites it.
	 */
	FDecalDesc Desc{};

	/**
	 * The live primitive, null until the create pass builds it and again after a destroy.
	 * The destroy context removes it, and the render thread deletes it, so it is never deleted here.
	 */
	FDecalPrimitive* Primitive = nullptr;

#if WITH_EDITOR
	/**
	 * The IPrimitiveComponent of the primitive, which lets the editor's material change propagation reach it as it reaches the
	 * Mass mesh primitives. The scene keeps the pointer until the removal of the primitive is applied, and the helper outlives
	 * that (FMassRenderStateHelperReleaseQueue).
	 */
	TUniquePtr<FPrimitiveComponent> PrimitiveComponent;
#endif // WITH_EDITOR

	bool bShouldCreateRenderState = false;
};

#undef UE_API
