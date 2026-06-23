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
#include "IEntityModifierInterface.h"
#include "VersePredictsUtils.h"
#include "Module/SystemReference.h"
#include "Verse.listenable.gen.h"
#include "EntitySkeletalAnimation.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

struct FStreamableHandle;
UE_API DECLARE_LOG_CATEGORY_EXTERN(LogEntitySkeletalAnimation, Log, All);

class UEntitySkeletonModifierStackImpl;
struct FEntityAnimSequenceImpl;
class FEntitySkeletalAnimationModule;
class IEntitySkeletonModifierImplInterface;
struct FUAFLayerStackElement;

namespace verse
{
class asset;
class animation_asset;
class modifier_stack;
class mesh_component;
}

USTRUCT()
struct FEntitySkeletalAnimationCurrentSeconds
{
	GENERATED_BODY()

	UPROPERTY()
	double Time = 0.0;

	UPROPERTY()
	uint32 Generation = MAX_uint32;
};

UCLASS(MinimalAPI, Abstract)
class UEntitySkeletalAnimationBase
	: public UEntityModifierBase
	, public IEntityTimerInterface
	, public IEntityModifierInterface
{
	GENERATED_BODY()

public:
	// IEntityTimerInterface interface
	virtual void OnTimerEvent(FName InEventName) override PURE_VIRTUAL(UEntitySkeletalAnimationBase::OnTimerEvent, )
	
	// IEntityModifierInterface interface
	virtual void CustomEvaluate(const FEntityModifierContext& InContext) override PURE_VIRTUAL(UEntitySkeletalAnimationBase::CustomEvaluate, )

	// UObject interface
	UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UE_API void SetUAFData(UE::UAF::FAnimGraphReference&& InGraphReference);

	UE::UAF::FWeakAnimGraphReference GetGraphReference() const
	{
		return UE::UAF::FWeakAnimGraphReference(GraphReference);
	}

	void ResetGraphReference()
	{
		GraphReference.Reset();
	}

protected:
	UFUNCTION()
	void OnRep_CurrentSeconds();

	// Cached UAF layer info for this animation
	TSharedPtr<FUAFLayerStackElement> UAFLayerStackElement;

	// UAF graph instance reference (possibly only pre-allocated)
	UE::UAF::FAnimGraphReference GraphReference;

	UPROPERTY(Transient, Replicated, ReplicatedUsing = OnRep_CurrentSeconds)
	FEntitySkeletalAnimationCurrentSeconds CurrentSeconds;

	UPROPERTY(Transient)
	uint32 ProcessedCurrentSecondsGeneration = MAX_uint32;

	UPROPERTY(Transient)
	uint8 bReplicatedCurrentSeconds : 1 = false;

	UPROPERTY(Transient)
	uint8 bPerformedInitialSetup : 1 = false;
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
	UE_API float GetPlayRate() const;
	UE_API float GetStartOffset() const;
	UE_API void RequestAssetLoad();
	UE_API virtual bool TryCreateModifier() override;
	UE_API virtual void OnDestroyModifier() override;
	UE_API virtual void OnTimerEvent(FName InEventName) override;
	UE_API virtual void CustomEvaluate(const FEntityModifierContext& InContext) override;
	void ProcessPlayPauseCurrentSeconds();

	// Verse functions
	FVerseValue Evaluate(FVerseValue const& InValue) { return InValue; }
	UE_API void Play();
	UE_API void Pause();
	UE_API void Stop();
	UE_API TOptional<TInterfaceInstance<verse::listenable>> PreFinishEvent(double Offset);
	UE_API double GetSeconds();
	UE_API void NativeConstructInternal();
	UE_API void SetProperty(verse::string const& PropertyName, FVerseValue const& NewValue);
	UE_API void OnRep_PlayCounter();

	// Verse fields
	TVal<TInterfaceInstance<verse::animation_asset>> InternalAsset{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> StopEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> PlayEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> PauseEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TInterfaceInstance<verse::listenable>> PreFinishEventInternal{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TPtr<TOptional<double>> PreFinishEventTimeInternal;
	TVal<double> BeginTime;
	TVal<double> EndTime;
	TPtr<bool> IsPlaying;
	TVal<bool> AutoPlay;
	TPtr<int64> PlayCounter;

	// Native fields
	TSharedPtr<FStreamableHandle> AssetLoadHandle;
	TWeakInterfacePtr<const IEntitySkeletonModifierImplInterface> WeakImpl = nullptr;
	FPredictedBool bPlaying{MakeWeakObjectPtr(this), [this] { OnRep_PlayCounter(); }};
	uint8 bRegisteredPreFinishEvent : 1 = false;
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