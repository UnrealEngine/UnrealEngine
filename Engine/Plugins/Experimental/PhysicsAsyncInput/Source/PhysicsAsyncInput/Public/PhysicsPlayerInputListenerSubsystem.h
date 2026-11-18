// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EnhancedPlayerInput.h"
#include "InputActionValue.h"
#include "Misc/CoreMiscDefines.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

#include "PhysicsPlayerInputListenerSubsystem.generated.h"

class APlayerController;
class FPhysicsAsyncInputConsumer;
class FPhysicsAsyncInputSimCallback;
class IEnhancedPlayerInputAsyncMirror;
class UEnhancedInputComponent;
class UEnhancedInputLocalPlayerSubsystem;
class UEnhancedPlayerInput;
class UInputAction;
class UInputComponent;
class UPlayerInput;
struct FPhysicsAsyncInputThreadState;

/**
 * Contains data for registering a single ULocalPlayer to be a listener of input on the physics thread
 * with the subsystem. 
 */
USTRUCT()
struct FPhysicsInputRegistration
{
	GENERATED_BODY()

	/** The authoritative Enhanced Input subsystem this registration mirrors. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> Source;

	/**
	 * The mirrored player input, evaluated on the physics thread. Instantiated from
	 * UPhysicsAsyncInputSettings::PhysicsPlayerInputClass so games can supply their own
	 * UEnhancedPlayerInput subclass.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UEnhancedPlayerInput> PlayerInput;

	/** PlayerInput's EnhancedPlayerInputAsyncMirror interface, cached at creation; PlayerInput is the rooting reference. */
	IEnhancedPlayerInputAsyncMirror* Mirror = nullptr;

	/**
	 * Components pushed via PushInputComponent.
	 * Weak: owners control lifetime and must pop before destroying a component; the subsystem prunes stale entries.
	 */
	UPROPERTY(Transient)
	TArray<TWeakObjectPtr<UEnhancedInputComponent>> ComponentStack;

	/** Pump consumers for this player's Platform (KBM) and Game (gamepad) lanes; live while the physics route is on. */
	TSharedPtr<FPhysicsAsyncInputConsumer> PlatformConsumer;
	TSharedPtr<FPhysicsAsyncInputConsumer> GameConsumer;

	/**
	 * Snapshot of ComponentStack the physics thread evaluates; rebuilt on the game thread under the
	 * evaluation lock. Strong on purpose: ComponentStack is weak, so this UPROPERTY is what keeps a
	 * snapshotted component GC-reachable between the game-thread prune and the physics-thread
	 * evaluation.
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInputComponent>> StackSnapshot;

	/** The registered player's platform user, used to route device events between registrations. */
	FPlatformUserId PlatformUser = PLATFORMUSERID_NONE;

	/** Player controller currently carrying this registration's components (game-thread fallback route). */
	TWeakObjectPtr<APlayerController> ForwardedToController;

	/**
	 * Source's continuous injections as of the last sync (shallow copies). Holding the source's own
	 * modifier/trigger instances is how the sync tells a restarted injection (new instances, mirror
	 * re-duplicates them) from a value update (mirror keeps its trigger state).
	 */
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputAction>, FInjectedInput> MirroredInjections;

	/** The source player input whose simulated key events Mirror is receiving, if any. */
	TWeakObjectPtr<UEnhancedPlayerInput> SimulatedKeySource;

	/** Set when the authoritative subsystem rebuilt its mappings; consumed by the next tick's mirror pass. */
	bool bMirrorPending = false;

	/** Whether the last mirror was pruned to the stack's listened actions (PhysicsAsyncInput.RestrictMirrorToListenedActions at the time). */
	bool bMirrorRestricted = false;
};

/**
 * The physics player input subsystem provides an alternate way to enable input processing
 * for a UEnhancedInputComponent such that the delegates will execute on the physics thread.
 *
 * This can be desirable for games which are physics sandbox heavy. This system can reduce input
 * latency and allow you to have a fix polling rate for input which you can match to your fixed
 * tick rate of your physics simulation.
 *
 * Here is a summary of how the system works:
 * - You register an Enhanced Input local player subsystem to this in your game code.
 * - Push an input component to the stack here. This component should not have any game thread bindings
 *   or be on the Player Controller's "normal" input stack.
 * - An async input thread consumer is created for each local player you register, which will forward
 *   its input events to the associated input object on the physics thread.
 * - Before each sim step the enhanced input delegates will fire (see FPhysicsAsyncInputSimCallback)
 * - You utilize the normal Enhanced Input local player subsystem to add/remove mapping contexts, set input modes,
 *   etc. Each time you rebuild control mappings, the game thread will sync with physics thread and mirror any mappings
 *   so that they are processed correctly.
 * - Continuous input injections (StartContinuousInputInjectionForAction etc.) on the registered subsystem are
 *   mirrored every tick too, so touch controls and other injected input reach physics-thread bindings.
 * - Simulated key events (FInputKeyEventArgs::IsSimulatedInput, e.g. synthetic touch-button keys sent through
 *   APlayerController::InputKey) on the registered subsystem's player input are forwarded to the mirror, since
 *   they never pass through the platform input pump. PhysicsAsyncInput.ForwardSimulatedKeys turns this off.
 *
 * Note: This requires that the input thread be enabled (input.UseInputThread 1) to function.
 */
UCLASS(MinimalAPI, Experimental, DisplayName = "Physics Player Input Listener Subsystem (Experimental)")
class UPhysicsPlayerInputListenerSubsystem final : public UTickableWorldSubsystem
{
	GENERATED_BODY()
	
	friend struct FPhysicsAsyncInputThreadState;

public:
	PHYSICSASYNCINPUT_API static UPhysicsPlayerInputListenerSubsystem* Get(const UWorld* World);

	//~ Begin USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem interface

	//~ Begin UWorldSubsystem interface
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	//~ End UWorldSubsystem interface

	//~ Begin UTickableWorldSubsystem interface
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickableWhenPaused() const override;
	virtual TStatId GetStatId() const override;
	//~ End UTickableWorldSubsystem interface

	/**
	 * Start mirroring a local player's Enhanced Input subsystem for physics-thread evaluation.
	 *
	 * Register each local player to support splitscreen.
	 *
	 * Call this on the Game thread.
	 */
	// TODO_BH: We should break this out into an interface in enhanced input so that other threads
	// can more easily implement this kind of system too (like rendering, for predictive camera movement)
	PHYSICSASYNCINPUT_API void RegisterEnhancedInputSubsystem(UEnhancedInputLocalPlayerSubsystem* Subsystem);

	/**
	 * Stop mirroring the given subsystem and drop its pushed components.
	 *
	 * Call this on the Game thread.
	 */
	PHYSICSASYNCINPUT_API void UnregisterEnhancedInputSubsystem(UEnhancedInputLocalPlayerSubsystem* Subsystem);

	/**
	 * Push a caller-owned input component onto the physics input stack.
	 *
	 * You should NOT push an input component to both the "normal" Player Controller input stack and this one. 
	 *
	 * Call on the Game thread.
	 */
	PHYSICSASYNCINPUT_API void PushInputComponent(UEnhancedInputComponent* Component, UEnhancedInputLocalPlayerSubsystem* ForPlayer = nullptr);

	/**
	 * Remove a previously pushed input component
	 *
	 * Game thread.
	 */
	PHYSICSASYNCINPUT_API void PopInputComponent(UEnhancedInputComponent* Component);
	
	/**
	 * Continuous injections made on a registered Enhanced Input subsystem are mirrored to the physics
	 * thread automatically, so callers can inject through that subsystem as usual. These forward to it
	 * and mirror immediately, saving the wait for the next tick's sync.
	 *
	 * Game thread.
	 */
	PHYSICSASYNCINPUT_API void StartContinuousInputInjectionForAction(const UInputAction* Action, FInputActionValue RawValue, UEnhancedInputLocalPlayerSubsystem* ForPlayer = nullptr);
	PHYSICSASYNCINPUT_API void StopContinuousInputInjectionForAction(const UInputAction* Action, UEnhancedInputLocalPlayerSubsystem* ForPlayer = nullptr);

	/** True while pushed components are evaluated on the physics thread (PhysicsAsyncInput.Enable route live). */
	bool IsPhysicsThreadRouteActive() const
	{
		return bPhysicsRouteActive;
	}

	PHYSICSASYNCINPUT_API uint64 GetLastPressEventCycles() const;

	/**
	 * The number of physics-thread input evaluations that have started. An evaluation increments it before any handler fires,
	 * so a handler can record which evaluation made a write. A physics step skips its evaluation while garbage collection
	 * holds its lock, during resimulation, and while the physics route is inactive, so the count does not advance on every
	 * step. Call from any thread.
	 */
	uint64 GetPhysicsThreadEvaluationCount() const
	{
		return PhysicsThreadEvaluationCount.load(std::memory_order_relaxed);
	}

protected:
	//~ Begin UWorldSubsystem interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End UWorldSubsystem interface

private:

	void QueueInputThreadStarvationCheck(const UObject* BindingContext);

	FPhysicsInputRegistration* FindRegistration(const UEnhancedInputLocalPlayerSubsystem* Subsystem);

	/** The registration Push/injection target: explicit subsystem, or the first registration when null. */
	FPhysicsInputRegistration* ResolveTargetRegistration(UEnhancedInputLocalPlayerSubsystem* ForPlayer);

	/** Moves between the physics-thread and game-thread routes when route viability disagrees with the live state. */
	void ReconcileRoute();
	bool ActivatePhysicsRoute();

	/**
	 * bBlockOnInFlightEvaluation false returns without deactivating when a physics-thread
	 * evaluation holds the lock (ReconcileRoute retries next tick); teardown passes true.
	 */
	void DeactivatePhysicsRoute(bool bBlockOnInFlightEvaluation);

	/** Creates and pump-registers a registration's consumers (physics route on). */
	void RegisterConsumers(FPhysicsInputRegistration& Registration);
	void UnregisterConsumers(FPhysicsInputRegistration& Registration);
	
	bool IsPrimaryRegistration(const FPhysicsInputRegistration& Registration) const;
	
	void RefreshPrimaryConsumerRouting();

	/** Re-mirrors pending registrations and prunes dead sources/components. Game-thread tick upkeep. */
	void UpdateRegistrations();

	/** Keeps pushed components on their player controller's stack while the physics route is off. */
	void UpdateGameThreadForwarding();
	void RemoveGameThreadForwarding(FPhysicsInputRegistration& Registration);

	/** Rebuilds the raw component stack the physics thread evaluates. Caller holds the evaluation lock. */
	void RebuildStackSnapshot(FPhysicsInputRegistration& Registration);

	/**
	 * Re-mirrors the registration's player input from its source and restricts it to the actions its
	 * pushed components listen to. Caller holds the evaluation lock and has checked Source is alive.
	 */
	void MirrorRegistration(FPhysicsInputRegistration& Registration, UEnhancedInputLocalPlayerSubsystem& Source);

	/** Brings the mirror's continuous injections in line with its source subsystem's. Caller holds the evaluation lock. */
	void SyncContinuousInjections(FPhysicsInputRegistration& Registration);

	/**
	 * Points the mirror's simulated key forwarding at the source's current player input while the physics
	 * route is on, and stops it otherwise. Caller holds the evaluation lock.
	 */
	void UpdateSimulatedKeyForwarding(FPhysicsInputRegistration& Registration);
	void StopSimulatedKeyForwarding(FPhysicsInputRegistration& Registration);

	/** Bound to every registered subsystem's ControlMappingsRebuiltDelegate (marks all registrations pending). */
	UFUNCTION()
	void HandleAuthoritativeMappingsRebuilt();

	/**
	 * Notifies registered PT consumers of a player input flush so they can also flush.
	 */
	void HandleAuthoritativePlayerInputFlushed(UPlayerInput& FlushedPlayerInput);

	/** Body of the physics-thread evaluation; runs under the thread state's evaluation lock. */
	void EvaluateInput_PhysicsThread(float DeltaSeconds);

	UPROPERTY(Transient)
	TArray<FPhysicsInputRegistration> Registrations;

	/** Shared with the sim callback; holds the evaluation lock and the physics-route live flag. */
	TSharedPtr<FPhysicsAsyncInputThreadState> ThreadState;

	/**
	 * Array of consumers to delete on next tick.
	 */
	TArray<TSharedPtr<FPhysicsAsyncInputConsumer>> RetiredConsumers;
	
	FPhysicsAsyncInputSimCallback* SimCallback = nullptr;
	
	FDelegateHandle PlayerInputFlushedHandle;

	bool bPhysicsRouteActive = false;

	/** Only EvaluateInput_PhysicsThread writes it, under the evaluation lock. */
	std::atomic<uint64> PhysicsThreadEvaluationCount { 0 };

	/** Contexts registered/pushed since the last tick, pending the deferred starvation check. */
	TArray<FString> PendingStarvationChecks;
	
	bool bWarnedMissingInputThread = false;
	bool bWarnedMissingSolver = false;
};
