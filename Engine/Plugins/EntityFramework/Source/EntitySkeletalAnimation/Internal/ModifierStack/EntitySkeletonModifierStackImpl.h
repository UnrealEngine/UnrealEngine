// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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

UCLASS(MinimalAPI)
class UEntitySkeletonModifierStackImpl : public UEntityModifierStackImpl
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

	void UpdateStackMirror() const;
	void OnTimelineFinished(TInterfaceInstance<verse::modifier> InModifier) const;

	// Call OnAdded for each initial entry
	void OnInitialEntriesAdded();

	// Call OnRemoved for each initial entry
	void OnInitialEntriesRemoved();

	friend UMeshEntityComponentImpl_Skinned;
	friend FEntitySkeletalAnimationModule;
	friend UE::UAF::FEntitySkeletalAnimationStackTrait;
	friend UEntitySkeletalAnimationTimelineProcessor;

	UE::UAF::FSystemReference SystemReference;

	// Cached ptr to the mesh impl, injected while the modifier stack is added to world.
	UPROPERTY(Transient)
	TObjectPtr<UMeshEntityComponentImpl_Skinned> MeshImpl;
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
