// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsPlayerInputListenerSubsystem.h"

#include "Algo/StableSort.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "HAL/IConsoleManager.h"
#include "HAL/InputThread.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/CoreMisc.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeTryLock.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "EnhancedPlayerInputAsyncMirror.h"
#include "PhysicsAsyncInputConsumer.h"
#include "PhysicsAsyncInputLog.h"
#include "PhysicsAsyncInputSettings.h"
#include "PhysicsAsyncInputSimCallback.h"
#include "PhysicsAsyncInputThreadState.h"
#include "Stats/Stats.h"
#include "UObject/ObjectPtr.h"

namespace PhysicsAsyncInputCVars
{
	static bool bEnablePhysicsThreadInput = true;
	static FAutoConsoleVariableRef CVarEnablePhysicsThreadInput(
		TEXT("PhysicsAsyncInput.Enable"),
		bEnablePhysicsThreadInput,
		TEXT("When true, input components pushed onto the Physics Player Input Listener subsystem are evaluated on the physics thread"));

	static bool bRestrictMirrorToListenedActions = true;
	static FAutoConsoleVariableRef CVarRestrictMirrorToListenedActions(
		TEXT("PhysicsAsyncInput.RestrictMirrorToListenedActions"),
		bRestrictMirrorToListenedActions,
		TEXT("When true, the physics-thread player input only keeps the key mappings of actions bound on its pushed input components (plus their chord dependencies), instead of every mapping of the authoritative player"));

	static bool bForwardSimulatedKeys = true;
	static FAutoConsoleVariableRef CVarForwardSimulatedKeys(
		TEXT("PhysicsAsyncInput.ForwardSimulatedKeys"),
		bForwardSimulatedKeys,
		TEXT("When true, simulated key events a registered player input receives on the game thread (synthetic touch keys, key injection) are forwarded to its physics-thread player input"));
}

UPhysicsPlayerInputListenerSubsystem* UPhysicsPlayerInputListenerSubsystem::Get(const UWorld* World)
{
	return World ? World->GetSubsystem<UPhysicsPlayerInputListenerSubsystem>() : nullptr;
}

bool UPhysicsPlayerInputListenerSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	// Input consumers are meaningless without a local player pumping real devices.
	return !IsRunningCommandlet() && !IsRunningDedicatedServer();
}

bool UPhysicsPlayerInputListenerSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UPhysicsPlayerInputListenerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	ThreadState = MakeShared<FPhysicsAsyncInputThreadState>();

	// Ensures that the FKey details are loaded on the game thread.
	FInputKeyManager::Get();

	PlayerInputFlushedHandle = UPlayerInput::OnPlayerInputFlushed.AddUObject(
		this, &UPhysicsPlayerInputListenerSubsystem::HandleAuthoritativePlayerInputFlushed);
}

void UPhysicsPlayerInputListenerSubsystem::Deinitialize()
{
	UPlayerInput::OnPlayerInputFlushed.Remove(PlayerInputFlushedHandle);
	PlayerInputFlushedHandle.Reset();

	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		if (UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get())
		{
			Source->ControlMappingsRebuiltDelegate.RemoveDynamic(this, &UPhysicsPlayerInputListenerSubsystem::HandleAuthoritativeMappingsRebuilt);
		}
		RemoveGameThreadForwarding(Registration);
	}

	DeactivatePhysicsRoute(/*bBlockOnInFlightEvaluation*/ true);

	if (ThreadState.IsValid())
	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		Registrations.Empty();
	}
	ThreadState.Reset();

	Super::Deinitialize();
}

void UPhysicsPlayerInputListenerSubsystem::HandleAuthoritativePlayerInputFlushed(UPlayerInput& FlushedPlayerInput)
{
	// Notify any async consumers input has been flushed by the player
	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		const UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get();
		if (Source == nullptr || Source->GetPlayerInput() != &FlushedPlayerInput)
		{
			continue;
		}

		FGenericPlatformInputEvent FlushEvent;
		FlushEvent.EventTimestamp = FPlatformTime::Cycles64();
		FlushEvent.Payload.Emplace<FInputEventFlush>(FInputEventFlush{ EInputFlushReason::PlayerInputFlushed });

		if (Registration.PlatformConsumer.IsValid())
		{
			FGenericPlatformInputEvent EventCopy = FlushEvent;
			Registration.PlatformConsumer->EnqueueEvent(MoveTemp(EventCopy));
		}
		if (Registration.GameConsumer.IsValid())
		{
			FGenericPlatformInputEvent EventCopy = FlushEvent;
			Registration.GameConsumer->EnqueueEvent(MoveTemp(EventCopy));
		}
	}
}

void UPhysicsPlayerInputListenerSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	
	ReconcileRoute();
}

void UPhysicsPlayerInputListenerSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	// Consumers parked by UnregisterConsumers release here, a tick later, so any input-thread
	// fan-out that pinned them has unwound and the final reference release is a game-thread one.
	RetiredConsumers.Reset();

	const bool bGamePaused = World->IsPaused();
	ThreadState->bGamePaused.store(bGamePaused, std::memory_order_relaxed);

	ReconcileRoute();

	UpdateRegistrations();

	if (!bPhysicsRouteActive)
	{
		UpdateGameThreadForwarding();
	}

	// Discard any input received during pause and no physics being active.
	if (bGamePaused && bPhysicsRouteActive)
	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		for (FPhysicsInputRegistration& Registration : Registrations)
		{
			if (Registration.PlatformConsumer.IsValid())
			{
				Registration.PlatformConsumer->DiscardQueuedInput();
			}
			if (Registration.GameConsumer.IsValid())
			{
				Registration.GameConsumer->DiscardQueuedInput();
			}
			if (Registration.Mirror != nullptr)
			{
				Registration.Mirror->DiscardSimulatedKeyEvents();
			}
			if (Registration.PlayerInput)
			{
				Registration.PlayerInput->FlushPressedKeys();
			}
		}
	}

	// Judged here, after every BeginPlay, rather than at registration or route activation:
	// level-scoped setup like a placed actor forcing input.UseInputThread on in its BeginPlay runs
	// in between and would make an earlier check a false positive.
	if (!PhysicsAsyncInputCVars::bEnablePhysicsThreadInput || FInputThread::IsRunning())
	{
		// Re-arm the diagnostics: pending bind-time checks predate the disable or the thread start.
		bWarnedMissingInputThread = false;
		PendingStarvationChecks.Reset();
	}
	else
	{
		for (const FString& BindingContextName : PendingStarvationChecks)
		{
			UE_LOGF(LogPhysicsAsyncInput, Error,
				"'%ls' was registered with the physics input listener while the input thread is not running - it rides the game-thread route until the thread is up. "
				"Enable input.UseInputThread for physics-thread evaluation, or set PhysicsAsyncInput.Enable 0 to silence this.",
				*BindingContextName);
		}
		PendingStarvationChecks.Reset();

		if (!bWarnedMissingInputThread)
		{
			UE_LOGF(LogPhysicsAsyncInput, Warning,
				"PhysicsAsyncInput.Enable is set but the input thread is not running - pushed components ride the game-thread route until it is. Enable input.UseInputThread for physics-thread evaluation.");
			bWarnedMissingInputThread = true;
		}
	}
}

bool UPhysicsPlayerInputListenerSubsystem::IsTickableWhenPaused() const
{
	return true;
}

TStatId UPhysicsPlayerInputListenerSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPhysicsPlayerInputListenerSubsystem, STATGROUP_Tickables);
}

void UPhysicsPlayerInputListenerSubsystem::QueueInputThreadStarvationCheck(const UObject* BindingContext)
{
	if (PhysicsAsyncInputCVars::bEnablePhysicsThreadInput)
	{
		PendingStarvationChecks.Add(GetNameSafe(BindingContext));
	}
}

FPhysicsInputRegistration* UPhysicsPlayerInputListenerSubsystem::FindRegistration(const UEnhancedInputLocalPlayerSubsystem* Subsystem)
{
	return Registrations.FindByPredicate(
		[Subsystem](const FPhysicsInputRegistration& Registration)
		{
			return Registration.Source.Get() == Subsystem;
		});
}

FPhysicsInputRegistration* UPhysicsPlayerInputListenerSubsystem::ResolveTargetRegistration(UEnhancedInputLocalPlayerSubsystem* ForPlayer)
{
	if (ForPlayer != nullptr)
	{
		return FindRegistration(ForPlayer);
	}
	return Registrations.IsEmpty() ? nullptr : &Registrations[0];
}

void UPhysicsPlayerInputListenerSubsystem::RegisterEnhancedInputSubsystem(UEnhancedInputLocalPlayerSubsystem* Subsystem)
{
	check(IsInGameThread());

	if (Subsystem == nullptr || FindRegistration(Subsystem) != nullptr)
	{
		return;
	}

	QueueInputThreadStarvationCheck(Subsystem);

	const ULocalPlayer* LocalPlayer = Subsystem->GetLocalPlayer<ULocalPlayer>();

	FPhysicsInputRegistration NewRegistration;
	NewRegistration.Source = Subsystem;
	NewRegistration.PlatformUser = LocalPlayer ? LocalPlayer->GetPlatformUserId() : PLATFORMUSERID_NONE;

	UClass* MirrorClass = GetDefault<UPhysicsAsyncInputSettings>()->GetPhysicsPlayerInputClass();
	NewRegistration.PlayerInput = NewObject<UEnhancedPlayerInput>(this, MirrorClass);
	NewRegistration.Mirror = CastChecked<IEnhancedPlayerInputAsyncMirror>(NewRegistration.PlayerInput);

	Subsystem->ControlMappingsRebuiltDelegate.AddUniqueDynamic(this, &UPhysicsPlayerInputListenerSubsystem::HandleAuthoritativeMappingsRebuilt);

	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		FPhysicsInputRegistration& Registration = Registrations.Add_GetRef(MoveTemp(NewRegistration));

		// Initial mirror so input flows without waiting for the source's next rebuild.
		MirrorRegistration(Registration, *Subsystem);
		SyncContinuousInjections(Registration);

		if (bPhysicsRouteActive)
		{
			RegisterConsumers(Registration);
		}
	}

	UE_LOGF(LogPhysicsAsyncInput, Log, "Registered %ls with the physics input listener (%d registration(s)).", *GetNameSafe(Subsystem), Registrations.Num());

	// The first registration is what arms the route (activation is registration-gated).
	ReconcileRoute();

	// Late-arriving registrations can change who the engine considers primary relative to the
	// consumers latched at earlier activations (e.g. the fallback path ran with no first player).
	RefreshPrimaryConsumerRouting();
}

void UPhysicsPlayerInputListenerSubsystem::UnregisterEnhancedInputSubsystem(UEnhancedInputLocalPlayerSubsystem* Subsystem)
{
	check(IsInGameThread());

	const int32 RegistrationIndex = Registrations.IndexOfByPredicate(
		[Subsystem](const FPhysicsInputRegistration& Registration)
		{
			return Registration.Source.Get() == Subsystem;
		});
	if (RegistrationIndex == INDEX_NONE)
	{
		return;
	}

	if (Subsystem != nullptr)
	{
		Subsystem->ControlMappingsRebuiltDelegate.RemoveDynamic(this, &UPhysicsPlayerInputListenerSubsystem::HandleAuthoritativeMappingsRebuilt);
	}

	RemoveGameThreadForwarding(Registrations[RegistrationIndex]);
	UnregisterConsumers(Registrations[RegistrationIndex]);

	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		Registrations.RemoveAt(RegistrationIndex);
	}

	RefreshPrimaryConsumerRouting();

	// The last unregistration disarms the route (activation is registration-gated).
	ReconcileRoute();
}

void UPhysicsPlayerInputListenerSubsystem::PushInputComponent(UEnhancedInputComponent* Component, UEnhancedInputLocalPlayerSubsystem* ForPlayer)
{
	check(IsInGameThread());

	if (Component == nullptr)
	{
		return;
	}

	FPhysicsInputRegistration* Registration = ResolveTargetRegistration(ForPlayer);
	if (Registration == nullptr)
	{
		UE_LOGF(LogPhysicsAsyncInput, Error, "PushInputComponent('%ls') with no matching registration - call RegisterEnhancedInputSubsystem first.", *GetNameSafe(Component));
		return;
	}

	if (Registration->ComponentStack.Contains(Component))
	{
		return;
	}

	QueueInputThreadStarvationCheck(Component);

	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		Registration->ComponentStack.Add(Component);
		RebuildStackSnapshot(*Registration);

		// The mirror may be restricted to what the stack listens to, so a stack change re-mirrors right away
		// rather than on the next tick: the component's input must not miss the steps in between. Not gated
		// on the restriction CVar: a mirror restricted while it was on must still widen after it is turned off.
		if (UEnhancedInputLocalPlayerSubsystem* Source = Registration->Source.Get())
		{
			MirrorRegistration(*Registration, *Source);
		}
	}

	// Game-thread fallback: the component also has to ride the controller stack right away.
	if (!bPhysicsRouteActive)
	{
		if (APlayerController* ForwardedController = Registration->ForwardedToController.Get())
		{
			ForwardedController->PushInputComponent(Component);
		}
	}
}

void UPhysicsPlayerInputListenerSubsystem::PopInputComponent(UEnhancedInputComponent* Component)
{
	check(IsInGameThread());

	if (Component == nullptr)
	{
		return;
	}

	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		if (Registration.ComponentStack.Remove(Component) > 0)
		{
			{
				FScopeLock Lock(&ThreadState->EvaluationLock);
				RebuildStackSnapshot(Registration);

				if (UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get())
				{
					MirrorRegistration(Registration, *Source);
				}
			}

			if (!bPhysicsRouteActive)
			{
				if (APlayerController* ForwardedController = Registration.ForwardedToController.Get())
				{
					ForwardedController->PopInputComponent(Component);
				}
			}

			Component->ClearBindingValues();
			return;
		}
	}
}

void UPhysicsPlayerInputListenerSubsystem::StartContinuousInputInjectionForAction(const UInputAction* Action, FInputActionValue RawValue, UEnhancedInputLocalPlayerSubsystem* ForPlayer)
{
	check(IsInGameThread());

	FPhysicsInputRegistration* Registration = ResolveTargetRegistration(ForPlayer);
	UEnhancedInputLocalPlayerSubsystem* Source = Registration ? Registration->Source.Get() : nullptr;
	if (Source == nullptr)
	{
		return;
	}

	// The source stays the single owner of the injection so the game-thread route sees it as well.
	Source->StartContinuousInputInjectionForAction(Action, RawValue, {}, {});

	FScopeLock Lock(&ThreadState->EvaluationLock);
	SyncContinuousInjections(*Registration);
}

void UPhysicsPlayerInputListenerSubsystem::StopContinuousInputInjectionForAction(const UInputAction* Action, UEnhancedInputLocalPlayerSubsystem* ForPlayer)
{
	check(IsInGameThread());

	FPhysicsInputRegistration* Registration = ResolveTargetRegistration(ForPlayer);
	UEnhancedInputLocalPlayerSubsystem* Source = Registration ? Registration->Source.Get() : nullptr;
	if (Source == nullptr)
	{
		return;
	}

	Source->StopContinuousInputInjectionForAction(Action);

	FScopeLock Lock(&ThreadState->EvaluationLock);
	SyncContinuousInjections(*Registration);
}

uint64 UPhysicsPlayerInputListenerSubsystem::GetLastPressEventCycles() const
{
	uint64 LatestCycles = 0;
	for (const FPhysicsInputRegistration& Registration : Registrations)
	{
		if (Registration.PlatformConsumer.IsValid())
		{
			LatestCycles = FMath::Max(LatestCycles, Registration.PlatformConsumer->GetLastPressEventCycles());
		}
		if (Registration.GameConsumer.IsValid())
		{
			LatestCycles = FMath::Max(LatestCycles, Registration.GameConsumer->GetLastPressEventCycles());
		}
	}
	return LatestCycles;
}

void UPhysicsPlayerInputListenerSubsystem::HandleAuthoritativeMappingsRebuilt()
{
	// The delegate carries no payload, so every registration re-mirrors; mirrors are cheap and rare.
	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		Registration.bMirrorPending = true;
	}

	UE_LOGF(LogPhysicsAsyncInput, Log, "Authoritative mappings rebuilt; %d registration(s) marked for re-mirror.", Registrations.Num());
}

void UPhysicsPlayerInputListenerSubsystem::UpdateRegistrations()
{
	for (int32 RegistrationIndex = Registrations.Num() - 1; RegistrationIndex >= 0; --RegistrationIndex)
	{
		FPhysicsInputRegistration& Registration = Registrations[RegistrationIndex];

		UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get();
		if (Source == nullptr)
		{
			// The local player is gone (logout/seamless-travel edge); drop its registration.
			RemoveGameThreadForwarding(Registration);
			UnregisterConsumers(Registration);
			{
				FScopeLock Lock(&ThreadState->EvaluationLock);
				Registrations.RemoveAt(RegistrationIndex);
			}
			RefreshPrimaryConsumerRouting();
			continue;
		}

		// Keep the routing user current: the device filter forwards nothing on a stale or
		// unresolved user, and a local player's platform user can be assigned after registration.
		const ULocalPlayer* LocalPlayer = Source->GetLocalPlayer<ULocalPlayer>();
		const FPlatformUserId CurrentPlatformUser = LocalPlayer ? LocalPlayer->GetPlatformUserId() : PLATFORMUSERID_NONE;
		if (Registration.PlatformUser != CurrentPlatformUser)
		{
			Registration.PlatformUser = CurrentPlatformUser;
			RefreshPrimaryConsumerRouting();
		}

		// Prune components whose owners died without popping (contract violation, but don't crash).
		Registration.ComponentStack.RemoveAll([](const TWeakObjectPtr<UEnhancedInputComponent>& Component) { return !Component.IsValid(); });

		{
			FScopeLock Lock(&ThreadState->EvaluationLock);

			// Rebuilt every tick, not only on membership change: the game-thread route re-sorts the
			// controller stack each frame, so live Priority changes must reorder this lane the same
			// way (and the strong snapshot must drop pruned components promptly).
			RebuildStackSnapshot(Registration);

			// A runtime toggle of the restriction CVar has to re-mirror too: off -> on prunes, on -> off
			// restores the full mapping set, neither of which another event may ever trigger.
			if (Registration.bMirrorPending || Registration.bMirrorRestricted != PhysicsAsyncInputCVars::bRestrictMirrorToListenedActions)
			{
				Registration.bMirrorPending = false;
				MirrorRegistration(Registration, *Source);
			}

			// Polled rather than event-driven: the subsystem has no injection-changed hook, and UI
			// injectors (touch widgets) update values every frame anyway.
			SyncContinuousInjections(Registration);

			UpdateSimulatedKeyForwarding(Registration);
		}
	}
}

void UPhysicsPlayerInputListenerSubsystem::RebuildStackSnapshot(FPhysicsInputRegistration& Registration)
{
	Registration.StackSnapshot.Reset();
	for (const TWeakObjectPtr<UEnhancedInputComponent>& Component : Registration.ComponentStack)
	{
		if (UEnhancedInputComponent* LiveComponent = Component.Get())
		{
			Registration.StackSnapshot.Add(LiveComponent);
		}
	}

	// Ascending Priority to match APlayerController::BuildInputStack, so toggling the route CVar
	// doesn't change consumption/ordering semantics for the same components.
	Algo::StableSort(Registration.StackSnapshot,
		[](const TObjectPtr<UInputComponent>& A, const TObjectPtr<UInputComponent>& B)
		{
			return A->Priority < B->Priority;
		});
}

void UPhysicsPlayerInputListenerSubsystem::MirrorRegistration(FPhysicsInputRegistration& Registration, UEnhancedInputLocalPlayerSubsystem& Source)
{
	Registration.Mirror->MirrorFromAuthoritative(Source.GetPlayerInput(), Source.GetUserSettings());

	Registration.bMirrorRestricted = PhysicsAsyncInputCVars::bRestrictMirrorToListenedActions;
	if (!Registration.bMirrorRestricted)
	{
		return;
	}

	// Bindings are added before a component is pushed (the usage contract), so the stack's bindings
	// are the complete listener set for this lane.
	TSet<TObjectPtr<const UInputAction>> ListenedActions;
	for (const TWeakObjectPtr<UEnhancedInputComponent>& Component : Registration.ComponentStack)
	{
		const UEnhancedInputComponent* LiveComponent = Component.Get();
		if (LiveComponent == nullptr)
		{
			continue;
		}

		for (const TUniquePtr<FEnhancedInputActionEventBinding>& Binding : LiveComponent->GetActionEventBindings())
		{
			if (Binding.IsValid() && Binding->GetAction() != nullptr)
			{
				ListenedActions.Add(Binding->GetAction());
			}
		}
		for (const FEnhancedInputActionValueBinding& Binding : LiveComponent->GetAllActionValueBindings())
		{
			if (Binding.GetAction() != nullptr)
			{
				ListenedActions.Add(Binding.GetAction());
			}
		}
	}

	Registration.Mirror->RestrictMirroredMappingsToActions(ListenedActions);
}

void UPhysicsPlayerInputListenerSubsystem::SyncContinuousInjections(FPhysicsInputRegistration& Registration)
{
	const UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get();
	if (Source == nullptr || Registration.Mirror == nullptr)
	{
		return;
	}

	const TMap<TObjectPtr<const UInputAction>, FInjectedInput>& SourceInjections = Source->GetActiveContinuousInputInjections();

	for (auto It = Registration.MirroredInjections.CreateIterator(); It; ++It)
	{
		if (!SourceInjections.Contains(It.Key()))
		{
			Registration.Mirror->StopContinuousInjection(It.Key());
			It.RemoveCurrent();
		}
	}

	for (const TPair<TObjectPtr<const UInputAction>, FInjectedInput>& SourcePair : SourceInjections)
	{
		const UInputAction* Action = SourcePair.Key;
		if (Action == nullptr)
		{
			continue;
		}

		const FInjectedInput& SourceInjection = SourcePair.Value;
		FInjectedInput* MirroredInjection = Registration.MirroredInjections.Find(Action);

		// A stop + restart between two syncs leaves the action present both times, but the source
		// re-instanced its modifiers/triggers; the mirror must reset its trigger state the same way.
		if (MirroredInjection == nullptr
			|| MirroredInjection->Modifiers != SourceInjection.Modifiers
			|| MirroredInjection->Triggers != SourceInjection.Triggers)
		{
			Registration.Mirror->StartContinuousInjection(Action, SourceInjection.RawValue, ObjectPtrDecay(SourceInjection.Modifiers), ObjectPtrDecay(SourceInjection.Triggers));
			Registration.MirroredInjections.Add(Action, SourceInjection);
		}
		else
		{
			Registration.Mirror->UpdateContinuousInjectionValue(Action, SourceInjection.RawValue);
		}
	}
}

void UPhysicsPlayerInputListenerSubsystem::UpdateSimulatedKeyForwarding(FPhysicsInputRegistration& Registration)
{
	UEnhancedPlayerInput* DesiredSource = nullptr;
	if (bPhysicsRouteActive && PhysicsAsyncInputCVars::bForwardSimulatedKeys && Registration.PlatformConsumer.IsValid())
	{
		if (const UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get())
		{
			DesiredSource = Source->GetPlayerInput();
		}
	}

	if (Registration.Mirror == nullptr || Registration.SimulatedKeySource.Get() == DesiredSource)
	{
		return;
	}

	StopSimulatedKeyForwarding(Registration);
	if (DesiredSource != nullptr)
	{
		Registration.Mirror->StartForwardingSimulatedKeys(DesiredSource);
		Registration.SimulatedKeySource = DesiredSource;
	}
}

void UPhysicsPlayerInputListenerSubsystem::StopSimulatedKeyForwarding(FPhysicsInputRegistration& Registration)
{
	if (Registration.Mirror != nullptr)
	{
		Registration.Mirror->StopForwardingSimulatedKeys(Registration.SimulatedKeySource.Get());
	}
	Registration.SimulatedKeySource.Reset();
}

void UPhysicsPlayerInputListenerSubsystem::ReconcileRoute()
{
	const UWorld* World = GetWorld();

	// Route viability is the actual pipeline state, not just the CVar: without a running input
	// thread the pump proxy is never installed and the consumers receive nothing (keyboard/mouse
	// AND gamepad), so pushed components would be evaluated nowhere - including when an unrelated
	// hotfix flips input.UseInputThread off. Falling back keeps them on the always-working
	// game-thread route; the Tick diagnostics still name the why. Registrations gate activation so
	// idle worlds (and dedicated-server PIE worlds, which never register a local player) don't pay
	// a sim callback and a per-step lock for nothing.
	const bool bWantPhysicsRoute = PhysicsAsyncInputCVars::bEnablePhysicsThreadInput
		&& FInputThread::IsRunning()
		&& !Registrations.IsEmpty()
		&& World != nullptr && World->GetNetMode() != NM_DedicatedServer;

	if (bWantPhysicsRoute && !bPhysicsRouteActive)
	{
		for (FPhysicsInputRegistration& Registration : Registrations)
		{
			RemoveGameThreadForwarding(Registration);
		}
		ActivatePhysicsRoute();
	}
	else if (!bWantPhysicsRoute && bPhysicsRouteActive)
	{
		DeactivatePhysicsRoute(/*bBlockOnInFlightEvaluation*/ false);
	}
}

bool UPhysicsPlayerInputListenerSubsystem::ActivatePhysicsRoute()
{
	UWorld* World = GetWorld();
	FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
	Chaos::FPhysicsSolver* Solver = PhysScene ? PhysScene->GetSolver() : nullptr;
	if (Solver == nullptr)
	{
		if (!bWarnedMissingSolver)
		{
			UE_LOGF(LogPhysicsAsyncInput, Warning, "PhysicsAsyncInput.Enable is set but %ls has no physics solver; will retry.", *GetNameSafe(World));
			bWarnedMissingSolver = true;
		}
		return false;
	}
	bWarnedMissingSolver = false;

	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		for (FPhysicsInputRegistration& Registration : Registrations)
		{
			RegisterConsumers(Registration);
		}
		ThreadState->OwnerSubsystem = this;
		ThreadState->bPhysicsEvaluationActive.store(true, std::memory_order_release);
	}

	// Safe to publish the state after creation: the registration only reaches the physics thread
	// with the next solver advance, later this frame.
	SimCallback = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsAsyncInputSimCallback>();
	SimCallback->SetThreadState(ThreadState);

	bPhysicsRouteActive = true;
	UE_LOGF(LogPhysicsAsyncInput, Log, "Physics-thread input route activated for %ls.", *GetNameSafe(World));
	return true;
}

void UPhysicsPlayerInputListenerSubsystem::DeactivatePhysicsRoute(const bool bBlockOnInFlightEvaluation)
{
	if (ThreadState.IsValid())
	{
		// An in-flight evaluation holds the lock across every user-bound delegate it runs; blocking
		// the game thread on that is a stall, and a deadlock if a handler waits on game-thread
		// state. Route flips defer to the next tick's reconcile instead; teardown has no next tick
		// and must block.
		FScopeTryLock TryLock(&ThreadState->EvaluationLock);
		TOptional<FScopeLock> BlockingLock;
		if (!TryLock.IsLocked())
		{
			if (!bBlockOnInFlightEvaluation)
			{
				return;
			}
			BlockingLock.Emplace(&ThreadState->EvaluationLock);
		}

		const bool bGamePaused = ThreadState->bGamePaused.load(std::memory_order_relaxed);
		for (FPhysicsInputRegistration& Registration : Registrations)
		{
			if (Registration.PlayerInput)
			{
				Registration.PlayerInput->FlushPressedKeys();
				Registration.PlayerInput->Tick(SMALL_NUMBER);
				Registration.PlayerInput->ProcessInputStack(ObjectPtrDecay(Registration.StackSnapshot), SMALL_NUMBER, bGamePaused);
			}
		}

		ThreadState->bPhysicsEvaluationActive.store(false, std::memory_order_release);
		ThreadState->OwnerSubsystem = nullptr;
	}

	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		UnregisterConsumers(Registration);
	}

	if (SimCallback != nullptr)
	{
		// The solver owns the callback; if it is already gone (world teardown) it freed it.
		UWorld* World = GetWorld();
		FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
		if (Chaos::FPhysicsSolver* Solver = PhysScene ? PhysScene->GetSolver() : nullptr)
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(SimCallback);
		}
		SimCallback = nullptr;
	}

	if (bPhysicsRouteActive)
	{
		bPhysicsRouteActive = false;
		UE_LOGF(LogPhysicsAsyncInput, Log, "Physics-thread input route deactivated for %ls.", *GetNameSafe(GetWorld()));
	}
}

bool UPhysicsPlayerInputListenerSubsystem::IsPrimaryRegistration(const FPhysicsInputRegistration& Registration) const
{
	if (const ULocalPlayer* FirstGamePlayer = GEngine ? GEngine->GetFirstGamePlayer(GetWorld()) : nullptr)
	{
		return Registration.PlatformUser.IsValid() && Registration.PlatformUser == FirstGamePlayer->GetPlatformUserId();
	}

	// No first player to compare against, fall back to the first registration.
	return !Registrations.IsEmpty() && &Registrations[0] == &Registration;
}

void UPhysicsPlayerInputListenerSubsystem::RefreshPrimaryConsumerRouting()
{
	// The filter fields are read by the physics-thread drain, so writes hold the evaluation lock
	// like every other consumer mutation.
	FScopeLock Lock(&ThreadState->EvaluationLock);

	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		const bool bIsPrimary = IsPrimaryRegistration(Registration);
		for (const TSharedPtr<FPhysicsAsyncInputConsumer>& Consumer : { Registration.PlatformConsumer, Registration.GameConsumer })
		{
			if (Consumer.IsValid())
			{
				Consumer->SetUserFilter(Registration.PlatformUser, bIsPrimary);
			}
		}
	}
}

void UPhysicsPlayerInputListenerSubsystem::RegisterConsumers(FPhysicsInputRegistration& Registration)
{
	if (Registration.PlatformConsumer.IsValid() || Registration.PlayerInput == nullptr)
	{
		return;
	}

	// Fresh consumers per activation so a previous activation's undrained backlog can't replay.
	// User-less keyboard/mouse events go to the primary local player's registration only; device
	// events route by their platform user.
	const bool bIsPrimary = IsPrimaryRegistration(Registration);
	const int32 UserIndex = Registration.PlatformUser.GetInternalId();

	Registration.PlatformConsumer = MakeShared<FPhysicsAsyncInputConsumer>(FString::Printf(TEXT("PhysicsAsyncInputConsumer_Platform_User%d"), UserIndex), /*bInCoalesceAnalogAxis*/ false);
	Registration.GameConsumer = MakeShared<FPhysicsAsyncInputConsumer>(FString::Printf(TEXT("PhysicsAsyncInputConsumer_Game_User%d"), UserIndex), /*bInCoalesceAnalogAxis*/ true);

	for (const TSharedPtr<FPhysicsAsyncInputConsumer>& Consumer : { Registration.PlatformConsumer, Registration.GameConsumer })
	{
		Consumer->SetTargetPlayerInput(Registration.PlayerInput);
		Consumer->SetUserFilter(Registration.PlatformUser, /*bInAcceptUserlessEvents*/ bIsPrimary);
	}

	FGenericPlatformInputPump::Get().RegisterConsumer(Registration.PlatformConsumer.ToSharedRef(), EInputEventChannel::Platform, EInputConsumerRouting::DirectToGameplay);
	FGenericPlatformInputPump::Get().RegisterConsumer(Registration.GameConsumer.ToSharedRef(), EInputEventChannel::Game, EInputConsumerRouting::DirectToGameplay);
}

void UPhysicsPlayerInputListenerSubsystem::UnregisterConsumers(FPhysicsInputRegistration& Registration)
{
	if (Registration.PlatformConsumer.IsValid())
	{
		FGenericPlatformInputPump::Get().UnregisterConsumer(Registration.PlatformConsumer.ToSharedRef());
	}
	if (Registration.GameConsumer.IsValid())
	{
		FGenericPlatformInputPump::Get().UnregisterConsumer(Registration.GameConsumer.ToSharedRef());
	}
	
	auto RetireConsumer = [this](TSharedPtr<FPhysicsAsyncInputConsumer>& Consumer)
	{
		if (Consumer.IsValid())
		{
			Consumer->DiscardQueuedInput();
			Consumer->SetTargetPlayerInput(nullptr);
			RetiredConsumers.Add(MoveTemp(Consumer));
		}
	};

	if (ThreadState.IsValid())
	{
		FScopeLock Lock(&ThreadState->EvaluationLock);
		StopSimulatedKeyForwarding(Registration);
		RetireConsumer(Registration.PlatformConsumer);
		RetireConsumer(Registration.GameConsumer);
	}
	else
	{
		// Only reachable through a double-Deinitialize; stay null-safe like our callers.
		StopSimulatedKeyForwarding(Registration);
		RetireConsumer(Registration.PlatformConsumer);
		RetireConsumer(Registration.GameConsumer);
	}
}

void UPhysicsPlayerInputListenerSubsystem::UpdateGameThreadForwarding()
{
	UWorld* World = GetWorld();

	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		const UEnhancedInputLocalPlayerSubsystem* Source = Registration.Source.Get();
		const ULocalPlayer* LocalPlayer = Source ? Source->GetLocalPlayer<ULocalPlayer>() : nullptr;
		APlayerController* DesiredController = LocalPlayer ? LocalPlayer->GetPlayerController(World) : nullptr;

		if (Registration.ForwardedToController.Get() != DesiredController)
		{
			RemoveGameThreadForwarding(Registration);
		}

		if (DesiredController == nullptr || Registration.ForwardedToController.IsValid())
		{
			continue;
		}

		// The controller's player input evaluates the authoritative contexts against every
		// component on its stack, so pushing them is the whole game-thread fallback.
		for (const TWeakObjectPtr<UEnhancedInputComponent>& Component : Registration.ComponentStack)
		{
			if (UEnhancedInputComponent* LiveComponent = Component.Get())
			{
				DesiredController->PushInputComponent(LiveComponent);
			}
		}
		Registration.ForwardedToController = DesiredController;
	}
}

void UPhysicsPlayerInputListenerSubsystem::RemoveGameThreadForwarding(FPhysicsInputRegistration& Registration)
{
	if (APlayerController* ForwardedController = Registration.ForwardedToController.Get())
	{
		for (const TWeakObjectPtr<UEnhancedInputComponent>& Component : Registration.ComponentStack)
		{
			if (UEnhancedInputComponent* LiveComponent = Component.Get())
			{
				ForwardedController->PopInputComponent(LiveComponent);
			}
		}
	}
	Registration.ForwardedToController.Reset();
}

void UPhysicsPlayerInputListenerSubsystem::EvaluateInput_PhysicsThread(float DeltaSeconds)
{
	// Physics thread, under ThreadState->EvaluationLock. Every UObject touched here is rooted by
	// this subsystem's UPROPERTYs and never mutated by game-thread evaluation.
	UE::Input::FScopedAllowOffGameThreadInputEvaluation AllowOffGameThreadEvaluation;

	const bool bGamePaused = ThreadState->bGamePaused.load(std::memory_order_relaxed);

	PhysicsThreadEvaluationCount.fetch_add(1, std::memory_order_relaxed);

	for (FPhysicsInputRegistration& Registration : Registrations)
	{
		if (Registration.PlayerInput == nullptr || Registration.Mirror == nullptr || !Registration.PlatformConsumer.IsValid() || !Registration.GameConsumer.IsValid())
		{
			continue;
		}

		Registration.PlatformConsumer->DrainToPlayerInput(DeltaSeconds);
		Registration.GameConsumer->DrainToPlayerInput(DeltaSeconds);

		// After both drains, so a flush the consumers replay cannot clear a simulated press that
		// followed it on the game thread.
		Registration.Mirror->ApplySimulatedKeyEvents();

		Registration.Mirror->ApplyContinuousInjections();
		Registration.PlayerInput->Tick(DeltaSeconds);
		Registration.PlayerInput->ProcessInputStack(ObjectPtrDecay(Registration.StackSnapshot), DeltaSeconds, bGamePaused);
	}
}
