// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IEntityTimerInterface.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "IVerseModifierImplInterface.h"
#include "Mass/EntityHandle.h"
#include "SceneGraph.skeletal_animation.gen.h"
#include "VerseModifier.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Cancelable.h"
#include "EntityModifierBase.h"
#include "VersePredictsUtils.h"
#include "Module/SystemReference.h"
#include "Module/UAFWeakSystemReference.h"
#include "Listenable.h"
#include "EntitySkeletalAnimation.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

struct FStreamableHandle;
class UWorld;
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
{
	GENERATED_BODY()

public:
	// IEntityTimerInterface interface
	virtual void OnTimerEvent(FName InEventName) override PURE_VIRTUAL(UEntitySkeletalAnimationBase::OnTimerEvent, )

	// UObject interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// This modifier is the anim context object for UAF systems it hosts; animation utilities (e.g. the
	// EntityFrameworkPoseSearch transform provider) resolve the animating mesh's world transform through it
	UE_API const FTransform& GetAnimContextTransform() const;

	// Set at UAF system creation so GetAnimContextTransform can reach the animating mesh
	UE_API void SetAnimContextMeshComponent(verse::mesh_component* InMeshComponent);

protected:
	TWeakObjectPtr<verse::mesh_component> AnimContextMeshComponent;

	// GetAnimContextTransform returns a reference; refreshed from the mesh component on each call
	mutable FTransform CachedAnimContextTransform = FTransform::Identity;

	UFUNCTION()
	void OnRep_CurrentSeconds();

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

	// Same as above for a world, for meshes that have no modifier_stack. False for a null world.
	UE_API bool IsOutputObservable(const UWorld* InWorld);
}

class skeletal_animation : public UEntitySkeletalAnimationBase
{
	SKELETAL_ANIMATION_DEF();

private:
	friend FEntitySkeletalAnimationModule;
	friend UEntitySkeletonModifierStackImpl;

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
	// Returns the UAF system this animation runs. Invalid until the modifier creates it.
	UE_API FUAFWeakSystemReference GetUAFSystem() const;
	UE_API float GetPlayRate() const;
	UE_API float GetStartOffset() const;
	UE_API bool RequestAssetLoad();
	UE_API virtual bool TryCreateModifier() override;
	UE_API virtual void OnDestroyModifier() override;
	UE_API virtual void OnTimerEvent(FName InEventName) override;
	UE_API const IEntitySkeletonModifierImplInterface* CacheModifierImpl(TObjectPtr<UStruct> InStructType) const override;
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
	UE_API void OnRep_InternalAsset();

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