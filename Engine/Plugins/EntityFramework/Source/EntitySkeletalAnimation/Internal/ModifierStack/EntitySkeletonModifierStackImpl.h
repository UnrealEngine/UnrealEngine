// Copyright Epic Games, Inc. All Rights Reserved.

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

	// UEntityModifierStackImpl interface
	virtual void OnAddedToWorld() override;
	virtual void OnRemoveFromWorld() override;
	
	// Reconcile per-modifier systems against the current stack.
	void ReconcileModifierSystems();

	// Called to allow us to reason about modifier relevancy (both evaluation and network relevancy) - we run a recursion over the 
	// connected modifier references so we can tell if any of them are relevant to this stack
	void ReconcileModifierRelevancy();

	// Reset modifier systems on teardown
	void ResetModifierSystems();

	// IEntityModifierRelevancyTarget interface
	virtual uint32 GetGeneration() const override;
	virtual void BumpGeneration() override;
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

	// Cached modifiers held in the stack for use in unhooking relevancy
	TArray<TWeakObjectPtr<UObject>> CachedRelevantModifiers;
	
	// Structure generation last applied to the UAF layer stack.
	uint32 LastAppliedGeneration = 0;

	// Flag to disable ReconcileModifierSystems behavior - used when tearing-down so we dont end up recreating UAF systems
	bool bReconcileEnabled = true;
};
