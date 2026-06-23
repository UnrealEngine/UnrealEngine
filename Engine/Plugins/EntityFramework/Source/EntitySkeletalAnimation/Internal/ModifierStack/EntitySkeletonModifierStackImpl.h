// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IEntityModifierEvaluateRelevancySource.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackImpl.h"
#include "EntityModifiers/Private/EntityModifierStackImpl.h"
#include "Module/SystemReference.h"
#include "UAF/UAFAssetData.h"
#include "EntitySkeletonModifierStackImpl.generated.h"

namespace verse
{
class skeletal_animation;
}

namespace UE::UAF
{
struct FEntitySkeletalAnimationStackTrait;
}

class UMeshEntityComponentImpl_Skinned;
class FEntitySkeletalAnimationModule;
struct FUAFGraphFactoryAsset;
class UEntitySkeletalAnimationTimelineProcessor;
struct FEntitySkeletonModifierImpl;
struct FUAFLayerStackElement;

UCLASS(MinimalAPI)
class UEntitySkeletonModifierStackImpl : public UEntityModifierStackImpl, public IEntityModifierEvaluateRelevancySource
{
	GENERATED_BODY()

public:
	FUAFWeakSystemReference GetSystemReference() const;

private:
	// UVerseModifierStackImpl interface
	virtual void OnModifierAdded(const FVerseModifierStackEntry& InEntry) override;
	virtual void OnModifierRemoved(const FVerseModifierStackEntry& InEntry) override;
	virtual void OnModifiersChanged() override;

	// UEntityModifierStackImpl interface
	virtual void OnAddedToWorld() override;
	virtual void OnRemoveFromWorld() override;

	// IEntityModifierEvaluateRelevancySource interface
	virtual uint32 GetGeneration() const override;
	virtual TObjectPtr<UObject> GetSourceObject() const override;

	void EvaluateStack(TFunctionRef<void(TInterfaceInstance<verse::modifier>)> InVisitorFunc) const;

	// Evaluate the stack's relevancy on the server
	void EvaluateStackForRelevancy();

	// Perform a mock-evaluation to gather relevant UAF graphs
	void EvaluateStackForUAF(bool bForce = false);

	friend UMeshEntityComponentImpl_Skinned;
	friend FEntitySkeletalAnimationModule;
	friend UE::UAF::FEntitySkeletalAnimationStackTrait;
	friend UEntitySkeletalAnimationTimelineProcessor;

	UE::UAF::FSystemReference SystemReference;

	// Cached ptr to the mesh impl, injected while the modifier stack is added to world.
	UPROPERTY(Transient)
	TObjectPtr<UMeshEntityComponentImpl_Skinned> MeshImpl;

	// Structure generation last applied to the UAF layer stack.
	uint32 LastAppliedGeneration = 0;

	// Hash of elements last applied, so a readiness transition with no structural change (e.g. an
	// asset finishing its async load) still triggers a refresh.
	FSHAHash LastAppliedElementHash;
};

// UAF 'factory asset' for modifier_stack(skeleton) implementation
USTRUCT(DisplayName="modifier_stack(skeleton)", meta=(Hidden))
struct FUAFGraphFactoryAsset_EntitySkeletonModifierStack : public FUAFGraphFactoryAsset
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_EntitySkeletonModifierStack() = default;
	FUAFGraphFactoryAsset_EntitySkeletonModifierStack(TNonNullPtr<const verse::modifier_stack> InStack) 
		: Stack(InStack) 
	{}

	virtual bool Validate() const override { return Stack != nullptr; }

	UPROPERTY()
	TObjectPtr<const UObject> Stack;
};
