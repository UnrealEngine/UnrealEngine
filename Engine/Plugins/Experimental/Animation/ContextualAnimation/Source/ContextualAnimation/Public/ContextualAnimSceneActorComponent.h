// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorComponents/IKRigInterface.h"
#include "Components/ActorComponent.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimOverrideInterface.h"

#include "ContextualAnimSceneActorComponent.generated.h"

#define UE_API CONTEXTUALANIMATION_API

class AActor;
class FPrimitiveSceneProxy;
class UAnimInstance;
class UAnimMontage;
class UAnimSequenceBase;
struct FStreamableHandle;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FContextualAnimSceneActorCompDelegate, class UContextualAnimSceneActorComponent*, SceneActorComponent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FContextualAnimPlayMontageNotifyBeginDelegate, class UContextualAnimSceneActorComponent*, SceneActorComponent, FName, NotifyName);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FContextualAnimOnMontageBlendingOutDelegate, class UContextualAnimSceneActorComponent*, SceneComponent, UAnimMontage* const, BlendingOutMontage, bool, bInterrupted);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FContextualAnimOnMontageReachedEndDelegate, class UContextualAnimSceneActorComponent*, SceneComponent, UAnimMontage* const, Montage, int32, LoopCounter);

USTRUCT(BlueprintType)
struct FContextualAnimWarpTarget
{
	GENERATED_BODY()

	FContextualAnimWarpTarget() = default;
	FContextualAnimWarpTarget(const FName InRole, const FName InWarpTargetName, const FTransform& InTargetTransform)
		: Role(InRole)
		, TargetName(InWarpTargetName)
		, TargetLocation(InTargetTransform.GetLocation())
		, TargetRotation(InTargetTransform.GetRotation())
	{
	}

	UPROPERTY(EditAnywhere, Category = "Default")
	FName Role = NAME_None;

	UPROPERTY(EditAnywhere, Category = "Default")
	FName TargetName = NAME_None;

	UPROPERTY(EditAnywhere, Category = "Default")
	FVector TargetLocation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Default")
	FQuat TargetRotation = FQuat::Identity;
};

/** Base struct for replicated data with a rep counter */
USTRUCT()
struct FContextualAnimRepData
{
	GENERATED_BODY()

	/** Auto increment counter to ensure replication even if the data is the same */
	UPROPERTY()
	uint8 RepCounter = 0;

	void IncrementRepCounter();
	bool IsValid() const { return RepCounter != 0; }
};

/** Used to replicate start/stop contextual anim events */
USTRUCT()
struct FContextualAnimRepBindingsData : public FContextualAnimRepData
{
	GENERATED_BODY()

	UPROPERTY()
	FContextualAnimSceneBindings Bindings;

	UPROPERTY()
	TArray<FContextualAnimWarpPoint> WarpPoints;

	UPROPERTY()
	TArray<FContextualAnimWarpTarget> ExternalWarpTargets;

	UPROPERTY()
	float StartTime = 0.f;

	void Reset()
	{
		RepCounter = 0;
		Bindings.Reset();
		WarpPoints.Reset();
		ExternalWarpTargets.Reset();
		StartTime = 0.f;
	}
};

/** Used to replicate a late join event */
USTRUCT()
struct FContextualAnimRepLateJoinData : public FContextualAnimRepData
{
	GENERATED_BODY()

	/** Actor that is joining the interaction */
	UPROPERTY()
	TWeakObjectPtr<AActor> Actor = nullptr;

	/** Role in the interaction the actor is gonna play */
	UPROPERTY()
	FName Role = NAME_None;

	UPROPERTY()
	TArray<FContextualAnimWarpPoint> WarpPoints;

	UPROPERTY()
	TArray<FContextualAnimWarpTarget> ExternalWarpTargets;

	void Reset()
	{
		RepCounter = 0;
		Actor = nullptr;
		Role = NAME_None;
		WarpPoints.Reset();
		ExternalWarpTargets.Reset();
	}
};

/** Used to transition events */
USTRUCT()
struct FContextualAnimRepTransitionData : public FContextualAnimRepData
{
	GENERATED_BODY()

	UPROPERTY()
	uint8 Id = 0;

	UPROPERTY()
	bool bStopEveryone = false;

	UPROPERTY()
	bool bPredictedByOwner = false;

	UPROPERTY()
	FContextualAnimSceneBindings Bindings;

	UPROPERTY()
	TArray<FContextualAnimWarpPoint> WarpPoints;

	UPROPERTY()
	TArray<FContextualAnimWarpTarget> ExternalWarpTargets;

	void Reset()
	{
		RepCounter = 0;
		Id = 0;
		bStopEveryone = false;
		bPredictedByOwner = false;
		Bindings.Reset();
		WarpPoints.Reset();
		ExternalWarpTargets.Reset();
	}
};

UCLASS(MinimalAPI, meta = (BlueprintSpawnableComponent))
class UContextualAnimSceneActorComponent : public UActorComponent, public IIKGoalCreatorInterface
{
	GENERATED_BODY()

public:

	/** Event that happens when the actor owner of this component joins an scene */
	UPROPERTY(BlueprintAssignable, Category = "Events")
	FContextualAnimSceneActorCompDelegate OnJoinedSceneDelegate;

	/** Event that happens when the actor owner of this component leave an scene */
	UPROPERTY(BlueprintAssignable, Category = "Events")
	FContextualAnimSceneActorCompDelegate OnLeftSceneDelegate;

	UPROPERTY(BlueprintAssignable, Category = "Events")
	FContextualAnimPlayMontageNotifyBeginDelegate OnPlayMontageNotifyBeginDelegate;

	UPROPERTY(BlueprintAssignable, Category = "Events")
	FContextualAnimOnMontageBlendingOutDelegate OnMontageBlendingOutDelegate;

	/** Delegate called when the currently playing montage reaches the end but does not blends out */
	UPROPERTY(BlueprintAssignable, Category = "Events")
	FContextualAnimOnMontageReachedEndDelegate OnMontageReachedEndDelegate;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Config")
	TObjectPtr<class UContextualAnimSceneAsset> SceneAsset;

	/** Optional offset from the actor transform. Can be used to modify the final world space transform used for alignment. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Config")
	FTransform AlignmentOffset;

	UE_API UContextualAnimSceneActorComponent(const FObjectInitializer& ObjectInitializer);

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	UE_API virtual void GetLifetimeReplicatedProps(TArray< FLifetimeProperty >& OutLifetimeProps) const override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UE_API virtual void AddIKGoals_Implementation(TMap<FName, FIKRigGoal>& OutGoals) override;

	UFUNCTION(BlueprintPure, Category = "Contextual Anim|Scene Actor Component")
	const FContextualAnimSceneBindings& GetBindings() const { return Bindings; };

	UFUNCTION(BlueprintPure, Category = "Contextual Anim|Scene Actor Component")
	UE_API bool IsInActiveScene() const;

	/** Called when the actor owner of this component joins an scene */
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API void OnJoinedScene(const FContextualAnimSceneBindings& InBindings);

	/** Called from the scene instance when the actor owner of this component leave an scene */
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API void OnLeftScene();

	UFUNCTION(BlueprintPure, Category = "Contextual Anim|Scene Actor Component")
	const TArray<FContextualAnimIKTarget>& GetIKTargets() const { return IKTargets; }

	UFUNCTION(BlueprintPure, Category = "Contextual Anim|Scene Actor Component")
	UE_API const FContextualAnimIKTarget& GetIKTargetByGoalName(FName GoalName) const;

	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API bool StartContextualAnimScene(const FContextualAnimSceneBindings& InBindings);
	
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API bool LateJoinContextualAnimScene(AActor* Actor, FName Role);
	
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API bool TransitionContextualAnimScene(FName SectionName);
	
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API bool TransitionContextualAnimSceneToSpecificSet(FName SectionName, int32 AnimSetIdx);

	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API bool TransitionSingleActor(int32 SectionIdx, int32 AnimSetIdx);

	UE_API bool StartContextualAnimScene(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);
	UE_API bool LateJoinContextualAnimScene(AActor* Actor, FName Role, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);
	UE_API bool TransitionContextualAnimScene(FName SectionName, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);
	UE_API bool TransitionContextualAnimScene(FName SectionName, int32 AnimSetIdx, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);
	UE_API bool TransitionSingleActor(int32 SectionIdx, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);
	UE_API bool TransitionSingleActor(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API void EarlyOutContextualAnimScene(bool bStopEveryone = false);

	/** Called by early-out notifies to temporarily allow move input during the early-out window. */
	UE_API void OnEarlyOutWindowEntered();

	/** Called by early-out notifies when the window ends to re-block move input if needed. */
	UE_API void OnEarlyOutWindowExited();

	UE_API bool IsOwnerLocallyControlled() const;

	/**
	 * Preload this component's SceneAsset soft animations so a subsequent interaction can start without waiting for the animations load.
	 * Pair with ReleasePreloadedAnims when the animations are not needed anymore to trigger the unload.
	 * See: UContextualAnimPreloadSphereComponent.
	 */
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API void RequestPreloadAnims();

	/**
	 * Drops one preload request made by RequestPreloadAnims. When the last request is released, 
	 * the preloaded animations are free for GC to collect (unload) after a short grace period (a.ContextualAnim.PreloadReleaseDelaySeconds; 0 = immediate).
	 * See: UContextualAnimPreloadSphereComponent.
	 */
	UFUNCTION(BlueprintCallable, Category = "Contextual Anim|Scene Actor Component")
	UE_API void ReleasePreloadedAnims();

	UFUNCTION()
	UE_API void OnIgnoredActorEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason);

protected:

	/** Cache of the owner's AnimInstance for easy access. Only valid while an interaction is active */
	UPROPERTY(Transient)
	TWeakObjectPtr<UAnimInstance> OwnerAnimInstance = nullptr;

	/** 
	 * Replicated copy of the bindings so we can start the action on simulated proxies 
	 * This gets replicated only from the initiator of the action and then set on all the other members of the interaction
	 */
	UPROPERTY(Transient, ReplicatedUsing = OnRep_Bindings)
	FContextualAnimRepBindingsData RepBindings;

	UPROPERTY(Transient, ReplicatedUsing = OnRep_LateJoinData)
	FContextualAnimRepLateJoinData RepLateJoinData;

	UPROPERTY(Transient, ReplicatedUsing = OnRep_TransitionData)
	FContextualAnimRepTransitionData RepTransitionData;

	UPROPERTY(Transient, ReplicatedUsing = OnRep_RepTransitionSingleActor)
	FContextualAnimRepTransitionData RepTransitionSingleActorData;

	/**
	 * Bindings for the interaction we are currently playing.
	 * Used to update IK, keep montage in sync, disable/enable collision between actors etc
	 */
	UPROPERTY(Transient)
	FContextualAnimSceneBindings Bindings;

	/** List of IKTarget for this frame */
	UPROPERTY(Transient)
	TArray<FContextualAnimIKTarget> IKTargets;

	/** 
	 * Motion warping doesn't remove warp targets when a warping window ends, so we keep track of the warp targets added during the interaction 
	 * and remove them at the end of it to prevent issues caused by dangling warp targets after an interaction.
	 */
	UPROPERTY(Transient)
	TArray<FName> WarpTargetNamesCache;

	struct FCharacterRotationProperties
	{
		bool bAllowPhysicsRotationDuringAnimRootMotion = false;
		bool bUseControllerDesiredRotation = false;
		bool bOrientRotationToMovement = false;
	};

	struct FCharacterProperties
	{
		bool bIgnoreClientMovementErrorChecksAndCorrection = false;
		bool bClientIgnoreMovementCorrections = false;
		bool bReplicatingMovement = false;
		bool bSimulatePhysics = false;
		TOptional<FCharacterRotationProperties> RotationProperties;
		TOptional<EMovementMode> MovementMode;
		uint8 CustomMovementMode = 0;
		TArray<TTuple<ECollisionChannel, ECollisionResponse>> CollisionResponses;
		TOptional<struct FCollisionResponseContainer> CollisionProfileResponses;
	};
	FCharacterProperties CharacterPropertiesBackup;

	/**
	 * Tracks whether this component is blocking move input on the PlayerController.
	 * The PC uses a stack-based counter so we must track our state to avoid mismatched push/pop.
	 */
	enum class EMoveInputBlockState : uint8
	{
		None,               // Not blocking
		Blocking,           // Actively blocking (PC stack incremented)
		TemporarilyAllowed  // In early-out window (PC stack decremented back, will re-block on window end)
	};
	EMoveInputBlockState MoveInputBlockState = EMoveInputBlockState::None;

	FTimerHandle IgnoreMoveInputSafetyTimerHandle;

	UE_API void UpdateIKTargets();

	/** 
	 * Event called right before owner's mesh ticks the pose when we are in a scene instance and IK Targets are required. 
	 * Used to update IK Targets before animation need them 
	 */
	UFUNCTION()
	UE_API virtual void OnTickPose(class USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion);

	UFUNCTION()
	UE_API virtual void OnRep_Bindings();

	UFUNCTION()
	UE_API void OnRep_LateJoinData();

	UFUNCTION()
	UE_API void OnRep_RepTransitionSingleActor();

	UFUNCTION()
	UE_API void OnRep_TransitionData();

	UE_API void SetIgnoreCollisionWithActor(AActor& Actor, bool bValue) const;
	UE_API void SetIgnoreCollisionWithOtherActors(bool bValue) const;
	
	UE_API virtual void SetCollisionState(const FContextualAnimSceneBinding& Binding);
	UE_API virtual void RestoreCollisionState(const FContextualAnimSceneBinding& Binding);

	UE_API void SetMovementState(const FContextualAnimSceneBinding& Binding, const FContextualAnimTrack& AnimTrack);
	UE_API void RestoreMovementState(const FContextualAnimSceneBinding& Binding);

	UE_API void SetInputState(const FContextualAnimSceneBinding& Binding);
	UE_API void RestoreInputState(const FContextualAnimSceneBinding& Binding);

	/** Called to block/unblock movement input during scenes. */
	UE_API virtual void SetIgnoreMoveInput(bool bIgnore);

	void ForceRestoreIgnoreMoveInput();
	void ResetIgnoreMoveInputSafetyTimer(float Time);

	UFUNCTION()
	UE_API void OnMontageBlendingOut(UAnimMontage* Montage, bool bInterrupted);

	UFUNCTION()
	UE_API void OnPlayMontageNotifyBegin(FName NotifyName, const FBranchingPointNotifyPayload& BranchingPointNotifyPayload);

	// @TODO: These two functions are going to replace OnJoinedScene and OnLeftScene
	// main different is that these new functions are taking care of animation playback too

	UE_API void JoinScene(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint> WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets, float StartTime = 0.f);

	UE_API virtual void OnJoinScene(const FContextualAnimSceneBinding& Binding);

	UE_API void LeaveScene();

	UE_API virtual bool CanLeaveScene(const FContextualAnimSceneBinding& Binding);

	// Called just before the scene leaving happens (which calls OnLeaveScene)
	UE_API virtual void OnPreLeaveScene(const FContextualAnimSceneBinding& Binding);

	UE_API virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding);

	UE_API void LateJoinScene(const FContextualAnimSceneBindings& InBindings, int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UE_API virtual void OnLateJoinScene(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx);

	UFUNCTION(Server, Reliable)
	UE_API void ServerStartContextualAnimScene(const FContextualAnimSceneBindings& InBindings);

	/** Server RPC for predicted scene start. Sends warp points and override provider from the client so the server can validate, store the provider for future transitions, and replicate without recomputing. */
	UFUNCTION(Server, Reliable)
	UE_API void ServerStartContextualAnimScene_WithPrediction(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets, float IdealStartTime, const TScriptInterface<IContextualAnimOverrideInterface>& OverrideProvider);

	/** Client RPC to undo a predicted scene start if the server rejects it. */
	UFUNCTION(Client, Reliable)
	UE_API void ClientUndoPredictedContextualAnimScene();

	/** Client RPC to revert a rejected predicted scene transition (all actors), snapping them back to the server's authoritative bindings. */
	UFUNCTION(Client, Reliable)
	UE_API void ClientRevertPredictedTransition(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	/** Client RPC to revert a rejected predicted single-actor transition, snapping the owner back to the server's authoritative binding. */
	UFUNCTION(Client, Reliable)
	UE_API void ClientRevertPredictedSingleActorTransition(const FContextualAnimSceneBindings& InBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	/** Server RPC for predicted scene transition. The server resolves overrides via its stored OverrideProvider (received during scene start). */
	UFUNCTION(Server, Reliable)
	UE_API void ServerTransitionContextualAnimScene_WithPrediction(FName SectionName, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	/** Server RPC for predicted single-actor transition. The server resolves overrides via its stored OverrideProvider (received during scene start). */
	UFUNCTION(Server, Reliable)
	UE_API void ServerTransitionSingleActor_WithPrediction(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UFUNCTION(Server, Reliable)
	UE_API void ServerEarlyOutContextualAnimScene(bool bStopEveryone);

	/** 
	 * Extra condition that subclasses can override before playing the animation. 
	 * If returns false, animation will not play, it will get cached instead and is up to the user to call TryPlayAnimation again
	 */
	UE_API virtual bool CanPlayAnimationNow(const FContextualAnimSceneBinding& Binding) const;

	/** Plays the animation for this actor if CanPlayAnimationNow returns true and every other actor's animation is loaded (so everyone can start at the same time) */
	UE_API void TryPlayAnimation();

	UE_API virtual void AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UE_API void HandleTransitionSelf(const FContextualAnimSceneBindings& NewBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UE_API void HandleTransitionEveryone(int32 NewSectionIdx, int32 NewAnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UE_API void HandleTransitionEveryone(const FContextualAnimSceneBindings& NewBindings, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	UE_API virtual void OnTransitionScene(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx);

	UE_API virtual void OnTransitionSingleActor(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx);

	UE_API virtual void OtherActorLeftScene(AActor& Actor);

	/** 
	 * Finds ideal start time for the interaction based on the distance from the actor to the warp target in the animation and the actual distance in game. 
	 * Effectively skipping the portion of the 'approach-motion' the actor doesn't need.
     * Returns 0 if the actor is far enough to play the full animation from the beginning.
	 */
	float FindIdealStartTime(const FContextualAnimSceneBindings& InBindings, const FContextualAnimSceneBinding& Binding, const TArray<FContextualAnimWarpPoint>& WarpPoints) const;

private:

	/** Updates the movement mode on the binding's character if the AnimTrack requires it. */
	void UpdateMovementModeFromTrack(const FContextualAnimSceneBinding& Binding, const FContextualAnimTrack& AnimTrack);

	/** Plays a montage for this actor. */
	void PlayAnimation_Internal(UAnimSequenceBase& Animation, float StartTime, float PlayRate = 1.f);

	/** Stops the current montage on this actor. */
	void StopAnimation_Internal();

	/** Syncs this actor's montage with the sync leader */
	bool SyncMontageWithLeader();

	/**
	 * Requests playback of the binding's animation. Async-loads it first if needed, then plays it once ready.
	 */
	void RequestPlayAnimation(const FContextualAnimSceneBinding& Binding, float StartTime, bool bSyncPlaybackTime, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	/** Plays the binding's animation (or stops the current one), montage sync, and warp target setup. */
	void PlayAnimationAndUpdateWarpTargets(const FContextualAnimSceneBinding& Binding, float StartTime, bool bSyncPlaybackTime, bool bInApplyCatchUpPlayRate, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets);

	void RequestAsyncAnimLoad(const FContextualAnimSceneBinding& Binding);
	void OnAsyncAnimLoaded(uint32 Generation);
	void FinishAsyncAnimLoad(uint32 Generation);

	/** Returns true if the animations for every other actor in the interaction are already loaded. */
	bool AreOtherActorsAnimLoaded() const;

	/** Timer functions for preventing a failed anim load from blocking playback forever. */
	void SetWaitForOtherActorsAnimLoadSafetyTimer();
	void ClearWaitForOtherActorsAnimLoadSafetyTimer();
	void OnWaitForOtherActorsAnimLoadTimeout();

	/**
	 * If SceneAsset's LoadBehavior is AsyncPrefetchStartingSet or AsyncPrefetchAllSets, it async-loads this actor's animations 
	 * for the starting set or all sets across every section so they are likely to be loaded when the transition happens.
	 */
	void PrefetchAnimsFromAllSectionsIfNeeded(const FContextualAnimSceneBinding& Binding);

	/** Preload every soft animation the SceneAsset can play into PreloadedAnimsHandle. */
	void PreloadSceneAssetAnims();

	/** Grace-timer callback for releasing PreloadedAnimsHandle if no preload requests remain. */
	void OnPreloadReleaseTimer();

	/** Leaves the scene for all actors in the current bindings, not just the owner. Other participants leave first, then the owner. */
	void LeaveSceneWithAllActors();

	/**
	 * Calculates an adjusted play rate for the server to compensate for network latency during predicted scenes.
	 * Returns 1.0 if disabled or ping is unavailable.
	 */
	float CalculatePredictionCatchUpPlayRate(float RemainingAnimDuration) const;

	/**
	 * Server validation for client-provided bindings. 
	 * Returns true only if every binding's animation matches what the (trusted) SceneAsset plus the given override provider authoritatively produce. 
	 */
	bool ValidateClientBindingAnimations(const FContextualAnimSceneBindings& InBindings, const TScriptInterface<IContextualAnimOverrideInterface>& OverrideProvider) const;

	/**
	 * Server validation for client-provided warp points. 
	 * Returns true only if every warp point is one the (trusted) SceneAsset defines for the given section 
	 * and is within a.ContextualAnim.MaxWarpPointValidationDistance of the value the server recomputes from the actors' authoritative positions.
	 */
	bool ValidateClientWarpPoints(const FContextualAnimSceneBindings& InBindings, int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& ClientWarpPoints) const;

	/** True when play rate catch up should be applied by the server. */
	bool bApplyCatchUpPlayRate = false;

	TArray<TWeakObjectPtr<const UAnimMontage>, TInlineAllocator<5>> AnimsPlayed;
	int32 LoopCounter = 0;

	struct FPendingAnimPlay
	{
		bool bSet = false;
		float StartTime = 0.f;
		bool bSyncPlaybackTime = false;
		bool bApplyCatchUpPlayRate = false;
		TArray<FContextualAnimWarpPoint> WarpPoints;
		TArray<FContextualAnimWarpTarget> ExternalWarpTargets;
	};
	FPendingAnimPlay PendingPlay;

	/** External warp targets of the currently playing section. Cached so a rejected predicted transition can be reverted with them. */
	TArray<FContextualAnimWarpTarget> ActiveExternalWarpTargets;

	/** Warp points of the currently playing section. Cached so a rejected predicted transition can be reverted with them. */
	TArray<FContextualAnimWarpPoint> ActiveWarpPoints;

	/** Handle to prevent GC from collecting the async-loaded animation currently playing. Reassigned on every play. */
	TSharedPtr<FStreamableHandle> AnimLoadHandle;

	/** Handle to prevent GC from collecting the async-loaded animations from all sections. Held for the whole scene, reset in LeaveScene. */
	TSharedPtr<FStreamableHandle> AnimPrefetchHandle;

	/** Counter to ensure FinishAsyncAnimLoad only process the expected async load */
	uint32 AnimLoadGeneration = 0;

	/** Whether an async load request is on the fly */
	bool bAsyncAnimLoadPending = false;

	/** True while this actor is waiting to establish montage sync with the leader. Used to retry during tick pose. */
	bool bSyncWithLeaderPending = false;

	/** Set when the wait for other actors' animation loads times out, so we don't wait forever. */
	bool bWaitForOtherActorsAnimLoadTimedOut = false;
	FTimerHandle WaitForOtherActorsAnimLoadSafetyTimerHandle;

	// Request-based preload (RequestPreloadAnims/ReleasePreloadedAnims).
	int32 PreloadRefCount = 0;
	TSharedPtr<FStreamableHandle> PreloadedAnimsHandle;
	FTimerHandle PreloadReleaseTimerHandle;

	// Async-load profiling.
	double AnimLoadStartSeconds = 0.0;
	double AnimLoadTimeMs = 0.0;
	bool bAsyncAnimAlreadyLoaded = false;
	FTimerHandle AnimLoadDebugTimerHandle;
};

#undef UE_API
