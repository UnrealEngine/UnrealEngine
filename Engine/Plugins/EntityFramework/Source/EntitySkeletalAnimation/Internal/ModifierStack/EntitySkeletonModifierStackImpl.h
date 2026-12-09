// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IEntityModifierRelevancyTarget.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackImpl.h"
#include "EntityModifiers/Private/EntityModifierStackImpl.h"
#include "Module/SystemReference.h"
#include "Module/UAFWeakSystemReference.h"
#include "UAF/UAFAssetData.h"
#include "UObject/ObjectKey.h"
#include "EntitySkeletonModifierStackImpl.generated.h"

namespace verse
{
class skeletal_animation;
}

namespace UE::UAF
{
struct FEntitySkeletalAnimationStackTrait;
struct FModuleTaskContext;
}

struct FMeshEntityComponentImpl_Skinned;
class FEntitySkeletalAnimationModule;
class UEntitySkeletalAnimationTimelineProcessor;
struct FEntitySkeletonModifierImpl;
struct FUAFLayerStackElement;

// Orchestrates a modifier-stack as per-modifier UAF systems chained in stack order, with the top entry driving the
// mesh. Each system is owned by its modifier's own Mass entity, so its lifetime follows the modifier across reorders;
// this class owns only the membership/order diff and delegates create/teardown/chaining to each modifier's impl.
//
// An easing entry does not inline its target: the target runs as a managed sub-entry on its own fragment, and the
// easing entry's blend host reads that system's output by reference and ticks after it.
UCLASS(MinimalAPI)
class UEntitySkeletonModifierStackImpl : public UEntityModifierStackImpl, public IEntityModifierRelevancyTarget
{
	GENERATED_BODY()

public:
	// The top (mesh-driving) entry's system, or an invalid reference when the stack is empty.
	FUAFWeakSystemReference GetRenderOutputSystemRef() const;

	// Access the cached mesh impl
	FMeshEntityComponentImpl_Skinned* GetMeshImpl() const
	{
		return MeshImpl;
	}

private:
	// UVerseModifierStackImpl interface
	virtual void OnModifierAdded(const FVerseModifierStackEntry& InEntry) override;
	virtual void OnModifierRemoved(const FVerseModifierStackEntry& InEntry) override;
	virtual void OnModifiersChanged() override;
	virtual void OnStructureChanged() override;

	// UEntityModifierStackImpl interface
	virtual void OnAddedToWorld() override;
	virtual void OnRemoveFromWorld() override;
	
	// Reconcile per-modifier systems against the current stack.
	void ReconcileModifierSystems();

	// Diff the set of modifiers reachable from this stack against the set from the previous reconcile, and deliver the
	// resulting OnRelevantWith / OnRemoveRelevantWith transitions. Membership is the source of truth for relevancy.
	void ReconcileModifierRelevancy();

	// Reset modifier systems on teardown
	void ResetModifierSystems();

	// IEntityModifierRelevancyTarget interface
	virtual void InvalidateStructure() override;
	virtual void ReconcilePendingStructure() override;
	virtual TObjectPtr<UObject> GetNetRelevantObject() const override;
	virtual TObjectPtr<UStruct> GetStructType() const override;

	friend FMeshEntityComponentImpl_Skinned;
	friend FEntitySkeletalAnimationModule;
	friend UE::UAF::FEntitySkeletalAnimationStackTrait;
	friend UEntitySkeletalAnimationTimelineProcessor;

	// Cached ptr to the mesh impl, injected while the modifier stack is added to world.
	FMeshEntityComponentImpl_Skinned* MeshImpl = nullptr;

	// Cached modifiers held in the stack for use in unhooking dependencies
	TArray<TWeakObjectPtr<UObject>> CachedSubsequentModifiers;

	// The set of modifiers that were members of this stack at the last reconcile. Diffed against the current
	// membership to decide which modifiers gain and lose relevancy.
	TArray<TWeakObjectPtr<UObject>> CachedRelevantModifiers;

	// Set while this stack's structure has been invalidated and a reconcile is queued on
	// UEntityModifierRelevancySubsystem. Cleared on entry to ReconcilePendingStructure, so an invalidation raised during
	// a reconcile (a modifier finishing its creation inside the pass) re-queues for the next drain instead of being
	// swallowed or recursing.
	bool bReconcilePending = false;

	// Gates ReconcileModifierSystems. Cleared by OnRemoveFromWorld and set again by OnAddedToWorld, so it stays false for
	// the whole time this stack is out of the world - reconciling then would recreate UAF systems whose render
	// primitives nothing removes before the FScene is destroyed.
	bool bReconcileEnabled = true;
};
