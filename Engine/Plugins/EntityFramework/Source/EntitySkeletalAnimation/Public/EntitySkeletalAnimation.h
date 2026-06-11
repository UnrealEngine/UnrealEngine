// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IEntityTimerInterface.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "IVerseModifierImplInterface.h"
#include "Mass/EntityHandle.h"
#include "SceneGraph.skeletal_animation.gen.h"
#include "VerseModifier.h"
#include "Graph/AnimGraphReference.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Cancelable.h"
#include "EntityModifierBase.h"
#include "EntitySkeletalAnimation.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

struct FStreamableHandle;
UE_API DECLARE_LOG_CATEGORY_EXTERN(LogEntitySkeletalAnimation, Log, All);

class UEntitySkeletonModifierStackImpl;
struct FEntityAnimSequenceImpl;
class FEntitySkeletalAnimationModule;
class IEntitySkeletonModifierImplInterface;

namespace verse
{
class asset;
class animation_asset;
class modifier_stack;
class mesh_component;
}

UCLASS(Abstract)
class UEntitySkeletalAnimationBase
	: public UEntityModifierBase
	, public IEntityTimerInterface
{
	GENERATED_BODY()

public:
	// IEntityTimerInterface interface
	virtual TOptional<double> GetLifetime() const override PURE_VIRTUAL(UEntitySkeletalAnimationBase::GetLifetime, return TOptional<double>(); )
	virtual void OnTimerCompleted() override PURE_VIRTUAL(UEntitySkeletalAnimationBase::OnTimerCompleted, )

	// UObject interface
	UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	// UAF graph instance reference (possibly only pre-allocated)
	UE::UAF::FAnimGraphReference GraphReference;
};

namespace verse
{

namespace SkeletalAnimation
{
	// Helper function that determines whether animation output is observable for the specified modifier_stack
	UE_API bool IsOutputObservable(TNonNullPtr<verse::modifier_stack> InModifierStack);
}

class skeletal_animation : public UEntitySkeletalAnimationBase
{
	SKELETAL_ANIMATION_DEF();

private:
	friend FEntitySkeletalAnimationModule;
	friend UEntitySkeletonModifierStackImpl;

	// Register all implementations to be used with the specified asset class.
	static void RegisterTypes();

	// Unregister all implementations
	static void UnregisterTypes();

public:
	// Called from verse when a property has been set
	UE_API void SetProperty(verse::string const& PropertyName, FVerseValue const& NewValue, bool bMarkDirty); // const;
	
	// Get an impl for the supplied modifier
	static const IEntitySkeletonModifierImplInterface* GetImplForModifier(TInterfaceInstance<verse::modifier> InModifier);

	enum EAssetError
	{
		None,
		UnloadedAsset
	};

	// Native functions
	TValueOrError<UObject*, EAssetError> GetUEAsset() const;
	UE_API TNonNullPtr<asset> GetAsset() const;
	float GetPlayRate() const;
	float GetStartOffset() const;
	void RequestAssetLoad();
	virtual void OnBindToStack() override;
	virtual void OnModifierAdded() override;
	virtual void OnModifierRemoved() override;
	virtual void OnUnbindFromStack() override;
	virtual bool RequestResourcesReady() override;
	virtual TOptional<double> GetLifetime() const override;
	virtual void OnTimerCompleted() override;
	virtual void OnBindToWorld() override;
	virtual void OnUnbindFromWorld() override;

	// Verse functions
	FVerseValue Evaluate(FVerseValue const& InValue) { return InValue; } // const;
	UE_API void NativeConstructInternal();

	// Verse fields
	TVal<TInterfaceInstance<verse::animation_asset>> InternalAsset{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

	// Native fields
	TSharedPtr<FStreamableHandle> AssetLoadHandle;
	TWeakInterfacePtr<const IEntitySkeletonModifierImplInterface> WeakImpl = nullptr;
};

namespace SceneGraph
{
	/**
	 * Create a modifier stack for skeletal animations
	 * We must do this like this because at present:
	 * - We cannot introspect parameterized type information at runtime to determine if a modifier stack is a modifier_stack(skeleton)
	 * - We need to create the stack with the correct outer
	 */
	UE_API TNonNullPtr<modifier_stack> MakeSkeletonModifierStack();
}

}

#undef UE_API