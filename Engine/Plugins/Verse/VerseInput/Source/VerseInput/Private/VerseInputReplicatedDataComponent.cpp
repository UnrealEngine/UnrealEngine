// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseInputReplicatedDataComponent.h"
#include "Input.available_input_devices.gen.ipp"

#include "Algo/Accumulate.h"
#include "Algo/BinarySearch.h"
#include "Application/SlateApplicationBase.h"
#include "Assets/AssetTypes.h"
#include "CommonInputBaseTypes.h"
#include "CommonInputSubsystem.h"
#include "CommonInputTypeEnum.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystemInterface.h"
#include "EnhancedInputSubsystems.h"
#include "ExecutionEngine.h"
#include "GameFramework/InputDeviceSubsystem.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Input.input_method.gen.h"
#include "Input.screen_orientation.gen.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisModule.h"
#include "Misc/CoreDelegates.h"
#include "Net/UnrealNetwork.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Player/VersePlayer.h"
#include "SpatialMath/Vector3.h"
#include "UObject/Package.h"
#include "VerseEvent.h"
#include "VerseInputEvents.h"
#include "VerseInputLogging.h"
#include "VerseInputReplicatedInputEntry.h"
#include "VerseValue.h"
#include "WorldTickDriver.h"

namespace VerseInputCVars
{
	TAutoConsoleVariable<int32> CVar_InputMappingDefaultPriority(TEXT("VerseInput.InputMappingDefaultPriority"), 10000, TEXT("Default priority for Verse input mapping assets."));
	TAutoConsoleVariable<int32> CVar_InputComponentDefaultPriority(TEXT("VerseInput.InputComponentDefaultPriority"), 100, TEXT("Default priority for Verse input mapping assets."));
	TAutoConsoleVariable<float> CVar_ReplicationFrequency(TEXT("VerseInput.ReplicationFrequency"), 0.0f, TEXT("Maximum time until client Verse input batches are replicated to the server. A value of 0 or lower will send every frame."));
	TAutoConsoleVariable<bool> CVar_RemoveMappingsOnShutdownComp(TEXT("VerseInput.RemoveMappingsOnShutdownComp"), true, TEXT("If true, when the UVerseReplicatedInputDataComponent component is unregistered it will remove any verse-added IMCs"));
	TAutoConsoleVariable<bool> CVar_ReleaseAssetsOnPluginUnmount(TEXT("VerseInput.ReleaseAssetsOnPluginUnmount"), true, TEXT("If true, when a Verse plugin unmounts (such as on a Verse Push Changes) the component drops its references to that plugin's input assets so they can be garbage collected."));
	TAutoConsoleVariable<bool> CVar_AvailableInputDevicesFromPlatform(TEXT("VerseInput.Rollback.AvailableInputDevicesFromPlatform"), true,
		TEXT("If true, AvailableInputDevices is sourced from the platform: touch from the CommonInput capability settings, keyboard/mouse from that capability and, on consoles and mobile, whether one is attached (see VerseInput.Rollback.AvailableKeyboardMouseFromPresence), gamepad from IsGamepadAttached(). If false, all three are classified from the connected physical device list instead, which for touch never resolves and cannot report keyboard/mouse false."));
	TAutoConsoleVariable<bool> CVar_AvailableKeyboardMouseFromPresence(TEXT("VerseInput.Rollback.AvailableKeyboardMouseFromPresence"), true,
		TEXT("Consoles and mobile only. If true, AvailableInputDevices Keyboard and Mouse report whether one is attached, gated on the platform's CommonInput keyboard/mouse support. If false, both report that support, as before."));
	TAutoConsoleVariable<float> CVar_KeyboardMousePollSeconds(TEXT("VerseInput.KeyboardMousePollSeconds"), 10.0f,
		TEXT("Consoles and mobile only. How often to re-check keyboard/mouse attachment, since platforms raise no event when one connects or disconnects. A keyboard or mouse in use is picked up immediately through the input method change; the poll catches removal and attached but unused devices. 0 or less disables polling."));
	TAutoConsoleVariable<bool> CVar_RaiseInputsOnServerFrame(TEXT("VerseInput.RaiseInputsOnServerFrame"), true,
		TEXT("If true, the client stamps each replicated input with the server frame it acted on and the server raises the input on that frame. If false, the server raises every input when it arrives."));
	TAutoConsoleVariable<float> CVar_InputResendSeconds(TEXT("VerseInput.InputResendSeconds"), 0.5f,
		TEXT("The client resends each input in every send until the server acknowledges it, so that lost packets do not prevent the input arriving. This is how long after an input was queued the client keeps resending it. Started, Canceled and Completed inputs are kept until acknowledged, because losing one leaves the server's view of the input stuck. A value of 0 or lower sends each other input once."));
	TAutoConsoleVariable<int32> CVar_MaxInputsPerSend(TEXT("VerseInput.MaxInputsPerSend"), 8,
		TEXT("The most inputs one client send carries, so that a send fits one packet. A send larger than a packet makes Iris queue the sends behind it into one huge object that every lost fragment delays, so input reaches the server later and later on a lossy connection. Past it the client drops its oldest unacknowledged inputs, Started, Canceled and Completed last, and the server ignores the rest of a send."));
	TAutoConsoleVariable<int32> CVar_MaxPendingInputs(TEXT("VerseInput.MaxPendingInputs"), 256,
		TEXT("The most inputs the server holds for a future frame per player. Past it the oldest are raised at once."));
	TAutoConsoleVariable<bool> CVar_ForwardInputsToSimulatedProxies(TEXT("verse.input.simproxy.Forward"), true,
		TEXT("If true, the server forwards the Verse inputs it raises for a player to the clients that do not control the player, which raise them for their copy of the player's player_input and keep raising the last one while nothing new arrives (see verse.input.simproxy.ReleaseSeconds). If false, Verse input exists only on the server and the owning client."));
	TAutoConsoleVariable<float> CVar_SimulatedProxyHeartbeatSeconds(TEXT("verse.input.simproxy.HeartbeatSeconds"), 0.1f,
		TEXT("While the owning client keeps reporting a held input, the server forwards it again this long after it last forwarded it, even when unchanged, so the other clients know the input is still held. Nothing is forwarded for an input the owner stopped reporting, so a copy that goes stale past this releases it (verse.input.simproxy.ReleaseSeconds)."));
	TAutoConsoleVariable<int32> CVar_SimulatedProxyReleaseResends(TEXT("verse.input.simproxy.ReleaseResends"), 2,
		TEXT("How many times the server repeats the release of a forwarded input, one heartbeat apart, since the multicast that carries it is unreliable. A client ignores a release for an input it does not hold."));
	TAutoConsoleVariable<float> CVar_SimulatedProxyReleaseSeconds(TEXT("verse.input.simproxy.ReleaseSeconds"), 0.5f,
		TEXT("A held input that another client's copy keeps raising at its last value is released by that copy once nothing new has arrived for it for this long. Zero or less never releases by staleness."));
}

void FVerseInputFrameTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& CompletionGraphEvent)
{
	if (UVerseReplicatedInputDataComponent* Component = Target.Get())
	{
		Component->Server_RaiseInputsForFrame();
	}
}

FString FVerseInputFrameTickFunction::DiagnosticMessage()
{
	return GetFullNameSafe(Target.Get()) + TEXT("[UVerseReplicatedInputDataComponent::Server_RaiseInputsForFrame]");
}

namespace VerseInputReplicatedDataComponent_Internal
{
	// How often a client polls for the owning controller of a component that has none yet. Another player's component
	// never gets one there; the local player's own component gets it once the controller reference replicates.
	static constexpr float OwningControllerPollSeconds = 0.25f;

	// The frame about to be simulated, in the server timeline. INDEX_NONE when the feature is off, the world is paused,
	// or a client has not yet received the network physics tick offset.
	static int32 GetServerFrame(const APlayerController* Controller)
	{
		if (!VerseInputCVars::CVar_RaiseInputsOnServerFrame.GetValueOnGameThread())
		{
			return INDEX_NONE;
		}

		UWorld* World = Controller ? Controller->GetWorld() : nullptr;
		if (World == nullptr)
		{
			return INDEX_NONE;
		}

		if (World->IsPaused())
		{
			return INDEX_NONE;
		}

		if (World->GetNetMode() == NM_Client && !Controller->GetNetworkPhysicsTickOffsetAssigned())
		{
			return INDEX_NONE;
		}

		return UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
	}

	static FTickFunction* GetVersePrePhysicsTickFunction(UWorld* World)
	{
		UWorldExecutionSubsystem* Execution = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
		return Execution ? Execution->GetPrePhysicsTickFunction() : nullptr;
	}

	static int32 GetPendingInputFrame(const TPair<TObjectKey<UInputAction>, FVerseReplicatedInputEntry>& PendingInput)
	{
		return PendingInput.Value.ServerFrame;
	}

	// The server frame a client is about to simulate, from its own controller's tick offset. INDEX_NONE when unknown.
	static int32 GetLocalUpcomingServerFrame(const UWorld* World)
	{
		return World ? GetServerFrame(World->GetFirstPlayerController()) : INDEX_NONE;
	}

	// How long after a forwarded input the next one for the same action still belongs to the same held input: two
	// heartbeats, so one lost heartbeat does not split it. A later one is a new press, and an input not followed within
	// it is one the owner stopped reporting.
	static double GetSimulatedProxyHeldWindowSeconds()
	{
		return FMath::Max(2.0 * VerseInputCVars::CVar_SimulatedProxyHeartbeatSeconds.GetValueOnGameThread(), 0.25);
	}

	// How soon after the last raise of a phase the next one makes it a stream the owner reports frame after frame (a
	// held Down trigger, a moving axis), rather than a one-shot repeated (a Pressed trigger tapped at up to 10 Hz).
	static constexpr double SimulatedProxyStreamGapSeconds = 0.1;

	static const GenericApplication* GetPlatformApplication()
	{
		return FSlateApplicationBase::IsInitialized() ? FSlateApplicationBase::Get().GetPlatformApplication().Get() : nullptr;
	}

	static bool IsAnyGamepadConnected()
	{
		const GenericApplication* PlatformApplication = GetPlatformApplication();
		return PlatformApplication && PlatformApplication->IsGamepadAttached();
	}

#if !PLATFORM_DESKTOP
	static bool IsKeyboardAttached()
	{
		const GenericApplication* PlatformApplication = GetPlatformApplication();
		return PlatformApplication && PlatformApplication->IsKeyboardAttached();
	}

	static bool IsMouseAttached()
	{
		const GenericApplication* PlatformApplication = GetPlatformApplication();
		return PlatformApplication && PlatformApplication->IsMouseAttached();
	}
#endif

#if PLATFORM_DESKTOP
	static bool IsSimulatingMobileTouch(const UWorld* World)
	{
		if (!World)
		{
			return false;
		}

		if (World->IsPlayInMobilePreview())
		{
			return true;
		}

		// Editor mobile-simulation toggles set ULevelEditorPlaySettings::UseMouseForTouch, which makes the
		// mouse generate touch events for the whole session. They do not change the preview platform, so
		// IsPlayInMobilePreview() does not see them.
		const UGameViewportClient* ViewportClient = World->GetGameViewport();
		return ViewportClient && ViewportClient->GetUseMouseForTouch();
	}
#endif

	static Escreen_orientation ResolveScreenOrientation(const EDeviceScreenOrientation DeviceOrientation)
	{
		switch (DeviceOrientation)
		{
			case EDeviceScreenOrientation::Portrait:
			case EDeviceScreenOrientation::PortraitUpsideDown:
				return Escreen_orientation::Portrait;

			// Landscape values, plus Unknown on a device with no orientation sensor.
			default:
				return Escreen_orientation::Landscape;
		}
	}
}

UVerseReplicatedInputDataComponent::UVerseReplicatedInputDataComponent()
{
	SetIsReplicatedByDefault(true);
	bWantsInitializeComponent = true;
	bAutoActivate = true;

	constexpr bool bShouldTick = true;
	
	PrimaryComponentTick.bStartWithTickEnabled = bShouldTick;
	PrimaryComponentTick.bCanEverTick = bShouldTick;
	PrimaryComponentTick.bAllowTickOnDedicatedServer = bShouldTick;
	PrimaryComponentTick.bTickEvenWhenPaused = true;

	// Tick in post physics so that input is always evaluated before we attempt to replicate it
	PrimaryComponentTick.TickGroup = TG_PostPhysics;

	PrimaryComponentTick.TickInterval = VerseInputCVars::CVar_ReplicationFrequency.GetValueOnAnyThread();

	InputFrameTick.TickGroup = TG_PrePhysics;
	InputFrameTick.bCanEverTick = true;
	InputFrameTick.bStartWithTickEnabled = true;
	InputFrameTick.bAllowTickOnDedicatedServer = true;
}

FOnVersePlayerInputCreated UVerseReplicatedInputDataComponent::OnVersePlayerInputCreated;
FOnVerseInputRaised UVerseReplicatedInputDataComponent::ServerInputRaised;
FOnVerseInputRaised UVerseReplicatedInputDataComponent::ClientInputExecuted;

FOnVerseInputRaised& UVerseReplicatedInputDataComponent::OnServerInputRaised()
{
	return ServerInputRaised;
}

FOnVerseInputRaised& UVerseReplicatedInputDataComponent::OnClientInputExecuted()
{
	return ClientInputExecuted;
}

FOnVersePlayerInputCreated& UVerseReplicatedInputDataComponent::GetVersePlayerInputCreatedDelegate()
{
	return OnVersePlayerInputCreated;
}

APlayerController* UVerseReplicatedInputDataComponent::GetOwningPlayerController() const
{
	AActor* MyOwner = GetOwner();
	APlayerController* PC = Cast<APlayerController>(MyOwner);
	if (!PC)
	{
		const APlayerState* PlayerState = Cast<APlayerState>(MyOwner);
		PC = PlayerState ? PlayerState->GetPlayerController() : nullptr;
	}

	// A controller being destroyed no longer counts, so every caller agrees with RefreshOwningController.
	return IsValid(PC) ? PC : nullptr;
}

APlayerState* UVerseReplicatedInputDataComponent::GetOwningPlayerState() const
{
	AActor* MyOwner = GetOwner();
	if (APlayerState* PlayerState = Cast<APlayerState>(MyOwner))
	{
		return PlayerState;
	}

	const APlayerController* PC = Cast<APlayerController>(MyOwner);
	return PC ? PC->PlayerState.Get() : nullptr;
}

void UVerseReplicatedInputDataComponent::GetComponentsForController(const APlayerController* Controller, TArray<UVerseReplicatedInputDataComponent*>& OutComponents)
{
	if (!Controller)
	{
		return;
	}

	// GetComponents empties its output, so each actor's components are gathered separately.
	TArray<UVerseReplicatedInputDataComponent*> FoundComponents;
	Controller->GetComponents(FoundComponents);
	OutComponents.Append(FoundComponents);

	if (const APlayerState* PlayerState = Controller->PlayerState)
	{
		PlayerState->GetComponents(FoundComponents);
		OutComponents.Append(FoundComponents);
	}
}

verse::player* UVerseReplicatedInputDataComponent::ResolveVersePlayer() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	if (APlayerController* PC = GetOwningPlayerController())
	{
		return verse::player::GetPlayerForController(World, PC);
	}

	// Another player's controller does not exist on a client, but its PlayerState's net id still finds the agent. Only on
	// a client: on the server the net id lookup creates an agent when it finds none.
	const APlayerState* PlayerState = GetNetMode() == NM_Client ? GetOwningPlayerState() : nullptr;
	if (PlayerState)
	{
		return verse::player::GetPlayerForNetId(World, PlayerState->GetUniqueId());
	}

	return nullptr;
}

void UVerseReplicatedInputDataComponent::AddMappingContextFromVerse_Implementation(UInputMappingContext* InputMapping, const int32 Priority/* = -1 */)
{
	ClientOnInputMappingAdded(InputMapping);
}

void UVerseReplicatedInputDataComponent::NotifyServerOfMappingContextAdd(UInputMappingContext* InputMapping, EMappingHold Hold)
{
	if (!InputMapping)
	{
		return;
	}

	int32& HolderCount = ServerActiveMappings.FindOrAdd(InputMapping);
	++HolderCount;
	if (Hold == EMappingHold::Legacy)
	{
		++ServerLegacyMappingHolds.FindOrAdd(InputMapping);
	}
	if (HolderCount != 1)
	{
		// Already active, so the client has it and listeners have heard it added.
		return;
	}

	// The client is told before listeners hear it, so anything a listener changes in response
	// reaches the client after this. Verse cannot set the priority: the IMC keeps the one it was
	// applied or last removed at, otherwise CVar_InputMappingDefaultPriority.
	AddMappingContextFromVerse(InputMapping);
	OnServerMappingContextAdded.Broadcast(InputMapping);
}

void UVerseReplicatedInputDataComponent::NotifyServerOfMappingContextRemove(UInputMappingContext* InputMapping, EMappingHold Hold)
{
	int32* HolderCount = InputMapping ? ServerActiveMappings.Find(InputMapping) : nullptr;
	if (!HolderCount)
	{
		// Not active, so there is nothing to release and nothing to tell anyone.
		return;
	}

	switch (Hold)
	{
	case EMappingHold::Handle:
		--(*HolderCount);
		break;
	case EMappingHold::Legacy:
		*HolderCount -= ServerLegacyMappingHolds.FindRef(InputMapping);
		ServerLegacyMappingHolds.Remove(InputMapping);
		break;
	}
	if (*HolderCount > 0)
	{
		// Still held, so the client keeps it and listeners must not hear it removed.
		return;
	}

	ServerActiveMappings.Remove(InputMapping);
	ServerLegacyMappingHolds.Remove(InputMapping);
	// Client first, then listeners, for the same reason as in NotifyServerOfMappingContextAdd.
	RemoveMappingContextFromVerse(InputMapping);
	OnServerMappingContextRemoved.Broadcast(InputMapping);
}

void UVerseReplicatedInputDataComponent::ClientOnInputMappingAdded(const UInputMappingContext* InputMapping)
{
	if (!InputMapping)
	{
		return;
	}

	InputMappings.AddUnique(InputMapping);

	// The RPC can arrive before the reference to the owning controller does. InitializeInputComponent applies
	// InputMappings once the controller is known.
	if (!HasInputLocallyAvailable())
	{
		return;
	}

	IEnhancedInputSubsystemInterface* Subsystem = ULocalPlayer::GetSubsystemFromController<UEnhancedInputLocalPlayerSubsystem>(GetOwningPlayerController());
	if (!Subsystem)
	{
		UE_LOGF(LogVerseInput, Warning, "[%ls] Cannot apply Verse mapping %ls: the player controller has no Enhanced Input subsystem", *GetNameSafe(GetOwner()), *GetNameSafe(InputMapping));
		return;
	}

	// Keep the priority of an IMC that is already applied or that Verse removed; anything else gets the default.
	int32 Priority = INDEX_NONE;
	if (!Subsystem->HasMappingContext(InputMapping, Priority))
	{
		const int32* RemovedPriority = RemovedInputMappingPriorities.Find(InputMapping);
		Priority = RemovedPriority ? *RemovedPriority : VerseInputCVars::CVar_InputMappingDefaultPriority.GetValueOnAnyThread();
	}
	RemovedInputMappingPriorities.Remove(InputMapping);

	Subsystem->AddMappingContext(InputMapping, Priority);
	UE_LOGF(LogVerseInput, Verbose, "[%ls] Applied Verse mapping %ls at priority %d", *GetNameSafe(GetOwner()), *GetNameSafe(InputMapping), Priority);
	OnVerseMappingContextAdded.Broadcast(InputMapping);
}

void UVerseReplicatedInputDataComponent::RemoveMappingContextFromVerse_Implementation(UInputMappingContext* InputMapping)
{
	if (!InputMapping)
	{
		return;
	}

	ClientOnInputMappingRemoved(InputMapping);
}

void UVerseReplicatedInputDataComponent::ClientOnInputMappingRemoved(const UInputMappingContext* InputMapping)
{
	if (!InputMapping)
	{
		return;
	}

	// Keep track of which mappings have been removed via Verse
	InputMappings.Remove(InputMapping);

	IEnhancedInputSubsystemInterface* Subsystem = GetLocalInputSubsystem();
	if (!Subsystem)
	{
		return;
	}

	int32 Priority = INDEX_NONE;
	if (Subsystem->HasMappingContext(InputMapping, Priority))
	{
		RemovedInputMappingPriorities.Add(InputMapping, Priority);
	}

	Subsystem->RemoveMappingContext(InputMapping);
	OnVerseMappingContextRemoved.Broadcast(InputMapping);
}

UVerseInputEventsBase* UVerseReplicatedInputDataComponent::GetInputEventsNative(const UInputAction* InputAction)
{
	if (!IsValid(InputAction))
	{
		UE_LOGF(LogVerseInput, Warning, "Attempting to get Verse input events for an invalid Input Action.");
		return nullptr;
	}
	
	const TObjectPtr<UObject>* InputEventsPtr = InputEventMap.Find(InputAction);
	return InputEventsPtr ? Cast<UVerseInputEventsBase>(InputEventsPtr->Get()) : nullptr;
}

UVerseInputEventsBase* UVerseReplicatedInputDataComponent::GetOrCreateInputEventsForClient(const UInputAction* InputAction)
{
	if (!IsValid(InputAction))
	{
		return nullptr;
	}

	if (TObjectPtr<UObject>* ExistingSlot = InputEventMap.Find(InputAction))
	{
		return Cast<UVerseInputEventsBase>(ExistingSlot->Get());
	}

	UVerseInputEventsBase* NewEvents = AllocateInputEvents_Client(InputAction);
	if (!NewEvents)
	{
		return nullptr;
	}

	NewEvents->SetAssociatedInputAction(InputAction);
	InputEventMap.Add(InputAction, TObjectPtr<UObject>(NewEvents));
	return NewEvents;
}

void UVerseReplicatedInputDataComponent::Client_HandleInputEvent(const FInputActionInstance& Instance)
{
	const FVector InputValue = Instance.GetValue().ConvertToType(EInputActionValueType::Axis3D).Get<FVector>();

	// Signal any local Verse subscribers immediately, before the server RPC round-trip. input_events
	// now carries <predicts>, so its events are dispatched here on the client too (the container is
	// materialized lazily via GetOrCreateInputEventsForClient). InputMappingActionTriggered no-ops
	// for any action that has no input_events entry on this side.
	InputMappingActionTriggered(
		Instance.GetSourceAction(),
		InputValue,
		Instance.GetTriggerEvent(),
		Instance.GetElapsedTime());

	/** A resimulated frame re-executes input the server already has: it is signalled again, never sent or recorded again. */
	if (UE::WorldTickDriver::IsResimulatingFrame(GetWorld()))
	{
		return;
	}

	ClientInputExecuted.Broadcast(*this, Instance.GetSourceAction(), InputValue, Instance.GetTriggerEvent(), Instance.GetElapsedTime());

	// Buffer the event for the server RPC.
	ClientAddAggregatedInput(
		Instance.GetSourceAction(),
		InputValue,
		Instance.GetTriggerEvent(),
		Instance.GetElapsedTime());
}

void UVerseReplicatedInputDataComponent::Client_SignalExternallyDeliveredInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime)
{
	/** Client only: on the server every input arrives through the RPC or the owner's own input stack. */
	const AActor* MyOwner = GetOwner();
	if (MyOwner == nullptr || !ensure(!MyOwner->HasAuthority()))
	{
		return;
	}

	InputMappingActionTriggered(InputAction, InputValue, TriggerEvent, ElapsedTime);
}

void UVerseReplicatedInputDataComponent::InputMappingActionTriggered(const UInputAction* InputAction, const FVector InputValue, ETriggerEvent TriggerEvent, float ElapsedTime)
{
	AActor* MyOwner = GetOwner();
	if (!MyOwner)
	{
		return;
	}

	// A release the owner reports only for the other clients' copies: nothing on the server listens to it.
	if (MyOwner->HasAuthority())
	{
		const ETriggerEvent* ForwardOnlyEvents = ServerForwardOnlyEvents.Find(InputAction);
		if (ForwardOnlyEvents && EnumHasAnyFlags(*ForwardOnlyEvents, TriggerEvent))
		{
			Server_QueueSimulatedProxyInput(InputAction, InputValue, TriggerEvent, ElapsedTime);
			return;
		}
	}

	verse::player* Player = ResolveVersePlayer();

	/** Whatever delivered the input, the RPC, the frame raise or the host's own input stack, the server applies it here. */
	if (MyOwner->HasAuthority())
	{
		ServerInputRaised.Broadcast(*this, InputAction, InputValue, TriggerEvent, ElapsedTime);
	}

	// Scene Graph subscribers see the event first; a consumed event never reaches the input_events
	// delegates. Server-only; the client-local predicts path is untouched.
	if (Player && MyOwner->HasAuthority())
	{
		if (DispatchSceneGraphInputEvent(Player, InputAction, InputValue, TriggerEvent, ElapsedTime))
		{
			return;
		}
	}

	// Whatever reaches the server's input_events for the player, the clients that do not control the player raise too.
	if (MyOwner->HasAuthority())
	{
		Server_QueueSimulatedProxyInput(InputAction, InputValue, TriggerEvent, ElapsedTime);
	}

	UVerseInputEventsBase* RegularEvents = GetInputEventsNative(InputAction);

	// The input_events listenable type is `tuple(player, t)` — non-null player required. On
	// NM_Client the verse::player entity may not be resolved yet; in that case we skip dispatch
	// rather than tripping the TNonNullPtr<verse::player> check, and the client falls back to the
	// server round-trip for this event.
	if (RegularEvents && Player)
	{
		switch (TriggerEvent)
		{
		case ETriggerEvent::Triggered:
			if (verse::subscribable_event_intrnl* Event = RegularEvents->GetActivationTriggeredEvent())
			{
				FVerseValue Result = MakeVerseValueForInput(Player, InputAction, InputValue);
				Event->Signal(Result);
			}
			break;

		case ETriggerEvent::Canceled:
			if (verse::subscribable_event_intrnl* Event = RegularEvents->GetActivationCanceledEvent())
			{
				FVerseValue Result = MakeVerseValueForInput(Player, InputAction, InputValue, ElapsedTime);
				Event->Signal(FVerseValue(Result));
			}
			break;

		case ETriggerEvent::Started:
			if (verse::subscribable_event_intrnl* Event = RegularEvents->GetDetectionBeginEvent())
			{
				FVerseValue Result = MakeVerseValueForInput(Player, InputAction, InputValue);
				Event->Signal(FVerseValue(Result));
			}
			break;

		case ETriggerEvent::Ongoing:
			if (verse::subscribable_event_intrnl* Event = RegularEvents->GetDetectionOngoingEvent())
			{
				FVerseValue Result = MakeVerseValueForInput(Player, InputAction, InputValue, ElapsedTime);
				Event->Signal(FVerseValue(Result));
			}
			break;

		case ETriggerEvent::Completed:
			if (verse::subscribable_event_intrnl* Event = RegularEvents->GetDetectionEndEvent())
			{
				verse::tuple<TNonNullPtr<verse::player>, double> Result(Player, ElapsedTime);
				Event->Signal(FVerseValue(Result));
			}
			break;

		default:
			break;
		}
	}
}

FVerseValue UVerseReplicatedInputDataComponent::MakeVerseValueForInput(verse::player* Player, const UInputAction* InputAction, const FVector& InputValue, const float ElapsedTime) const
{
	switch (InputAction->ValueType)
	{
	case EInputActionValueType::Boolean:
		if (ElapsedTime >= 0.0f)
		{
			verse::tuple<TNonNullPtr<verse::player>, bool, double> Result(Player, InputValue.X > 0.5f, ElapsedTime);
			return FVerseValue(Result);
		}
		else
		{
			verse::tuple<TNonNullPtr<verse::player>, bool> Result(Player, InputValue.X > 0.5f);
			return FVerseValue(Result);
		}

	case EInputActionValueType::Axis1D:
		if (ElapsedTime >= 0.0f)
		{
			verse::tuple<TNonNullPtr<verse::player>, double, double> Result(Player, InputValue.X, ElapsedTime);
			return FVerseValue(Result);
		}
		else
		{
			verse::tuple<TNonNullPtr<verse::player>, double> Result(Player, InputValue.X);
			return FVerseValue(Result);
		}

	// TODO: The spatial math API for Vector2 is still WIP, so just shove any vector2 values into the approved vector3 one for now
	//case EInputActionValueType::Axis2D:
		// if (ElapsedTime >= 0.0f)
		// {
		// 	verse::tuple<TNonNullPtr<verse::player>, verse::vector2, double> Result(Player, verse::SpatialMath::CreateVector2(InputValue.X, InputValue.Y), ElapsedTime);
		// 	return FVerseValue(Result);
		// }
		// else
		// {
		// 	verse::tuple<TNonNullPtr<verse::player>, verse::vector2> Result(Player, verse::SpatialMath::CreateVector2(InputValue.X, InputValue.Y));
		// 	return FVerseValue(Result);
		// }

	case EInputActionValueType::Axis2D:
	case EInputActionValueType::Axis3D:
		if (ElapsedTime >= 0.0f)
		{
			verse::tuple<TNonNullPtr<verse::player>, FVVector3, double> Result(Player, VerseSpatialMath::FromScalarFVector(InputValue), ElapsedTime);
			return FVerseValue(Result);
		}
		else
		{
			verse::tuple<TNonNullPtr<verse::player>, FVVector3> Result(Player, VerseSpatialMath::FromScalarFVector(InputValue));
			return FVerseValue(Result);
		}

	default:
		ensureMsgf(false, TEXT("Unknown InputAction type: %d"), EnumToUnderlyingType(InputAction->ValueType));
		return FVerseValue{FVerseValue::EConstruct::UninitializedValue};
	}
}

void UVerseReplicatedInputDataComponent::ClientAddAggregatedInput(const UInputAction* InputAction, const FVector InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime)
{
	// With authority, Client_HandleInputEvent already raised this input for the server-side listeners; there is no server to send it to.
	const AActor* MyOwner = GetOwner();
	if (!MyOwner || MyOwner->HasAuthority())
	{
		return;
	}

	// Only the local player's own input goes to the server. Input raised here for another player came from the server.
	if (!IsLocallyControlled())
	{
		return;
	}

	const UWorld* World = GetWorld();
	const double QueueTimeSeconds = World ? World->GetTimeSeconds() : 0.0;

	// Add to the list to send to the server
	TArray<FVerseReplicatedInputEntry>& ExistingAggregatedInputs = ClientAggregatedInputMap.FindOrAdd(InputAction);

	// TODO FORT-884001: We only need to add to this map for replication if the Verse event has listeners in its script code
	// Otherwise we can save perf and just not replicate the input state for things which are unbound in Verse

	int32 ServerFrame = VerseInputReplicatedDataComponent_Internal::GetServerFrame(GetOwningPlayerController());
	if (ServerFrame != INDEX_NONE)
	{
		// A later input never carries an earlier frame, so a tick offset correction keeps the inputs in order.
		// A stamp more than the physics history behind the last one is sent unchanged.
		const int32 MaxCorrectionFrames = UPhysicsSettings::Get()->GetPhysicsHistoryCount();
		if (ServerFrame < LastStampedServerFrame && LastStampedServerFrame - ServerFrame <= MaxCorrectionFrames)
		{
			UE_LOGF(LogVerseInput, VeryVerbose, "[Client] Input restamped %ls stamp=%d last=%d", *GetNameSafe(InputAction), ServerFrame, LastStampedServerFrame);
			ServerFrame = LastStampedServerFrame;
		}
		LastStampedServerFrame = ServerFrame;
	}

	// Check the last input stored. If it is an unsent ongoing event with the same type and value, we can simply update it.
	if (!ExistingAggregatedInputs.IsEmpty() &&
		(ExistingAggregatedInputs.Last().SendIndex == 0) &&
		(TriggerEvent == ETriggerEvent::Ongoing) &&
		(ExistingAggregatedInputs.Last().TriggerEvent == TriggerEvent) &&
		(ExistingAggregatedInputs.Last().InputValue.Equals(InputValue, 0.01f)))
	{
		FVerseReplicatedInputEntry& LastEntry = ExistingAggregatedInputs.Last();
		LastEntry.ElapsedTime = ElapsedTime;
		LastEntry.ServerFrame = ServerFrame;
		LastEntry.ClientQueueTimeSeconds = QueueTimeSeconds;
	}
	else
	{
		FVerseReplicatedInputEntry NewEntry;
		NewEntry.TriggerEvent = TriggerEvent;
		NewEntry.ElapsedTime = ElapsedTime;
		NewEntry.InputValue = InputValue;
		NewEntry.ServerFrame = ServerFrame;
		NewEntry.ClientQueueTimeSeconds = QueueTimeSeconds;
		UE_LOGF(LogVerseInput, VeryVerbose, "[Client] Input stamped %ls stamp=%d event=%d", *GetNameSafe(InputAction), ServerFrame, static_cast<int32>(TriggerEvent));
		ExistingAggregatedInputs.Add(MoveTemp(NewEntry));
	}
}

bool UVerseReplicatedInputDataComponent::HasActiveSimulatedProxyInput() const
{
	if (!SimulatedProxyReceivedInputs.IsEmpty())
	{
		return true;
	}
	for (const TPair<TObjectKey<UInputAction>, FSimulatedProxyInput>& Pair : SimulatedProxyInputs)
	{
		if (Pair.Value.bStreaming)
		{
			return true;
		}
	}
	return false;
}

bool UVerseReplicatedInputDataComponent::IsOwnedByLocalPlayer() const
{
	const APlayerState* PlayerState = GetOwningPlayerState();
	const UWorld* World = GetWorld();
	if (!PlayerState || !World)
	{
		return false;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && PC->PlayerState == PlayerState)
		{
			return true;
		}
	}
	return false;
}

bool UVerseReplicatedInputDataComponent::IsSimulatedProxyCopy() const
{
	const AActor* MyOwner = GetOwner();
	if (!MyOwner || MyOwner->HasAuthority())
	{
		return false;
	}

	// A client has only its own player's controller, so a copy that leads to one is the local player's. Before the
	// PlayerState's owner has replicated, the local controller's PlayerState tells the same.
	if (GetOwningPlayerController() != nullptr || IsOwnedByLocalPlayer())
	{
		return false;
	}

	return GetOwningPlayerState() != nullptr;
}

bool UVerseReplicatedInputDataComponent::Server_ShouldForwardToSimulatedProxies() const
{
	// A multicast from the deprecated component on the PlayerController would reach only its owner, who raised the input itself.
	return VerseInputCVars::CVar_ForwardInputsToSimulatedProxies.GetValueOnGameThread()
		&& GetNetMode() != NM_Standalone
		&& Cast<APlayerState>(GetOwner()) != nullptr;
}

void UVerseReplicatedInputDataComponent::Server_QueueSimulatedProxyInput(const UInputAction* InputAction, const FVector& InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime)
{
	if (!Server_ShouldForwardToSimulatedProxies() || !IsValid(InputAction))
	{
		return;
	}

	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const double HeartbeatSeconds = FMath::Max(0.0f, VerseInputCVars::CVar_SimulatedProxyHeartbeatSeconds.GetValueOnGameThread());

	const bool bRelease = TriggerEvent == ETriggerEvent::Canceled || TriggerEvent == ETriggerEvent::Completed;
	const bool bEdgeEvent = TriggerEvent == ETriggerEvent::Started || bRelease;

	// The record follows every raise, forwarded or not: the server sees the owner's whole stream, and tells the proxies
	// what it knows rather than leaving them to guess from the forwards they happen to receive.
	FServerForwardedInput& Forwarded = ServerForwardedInputs.FindOrAdd(InputAction);
	const bool bNewRecord = Forwarded.TriggerEvent == ETriggerEvent::None;
	const bool bLastWasRelease = Forwarded.TriggerEvent == ETriggerEvent::Canceled || Forwarded.TriggerEvent == ETriggerEvent::Completed;
	const bool bContinuesActivation = !bNewRecord && !bLastWasRelease;

	// Streaming: the owner raised this phase again within a few frames of the last time (a Down trigger held, an axis
	// moved), as opposed to a one-shot (a Pressed trigger tapped, however quickly).
	if (TriggerEvent == ETriggerEvent::Started)
	{
		Forwarded.bBeganWithStarted = true;
		Forwarded.bStreaming = false;
		Forwarded.StreamRaiseCount = 0;
		Forwarded.LastRaisePhase = ETriggerEvent::None;
	}
	else if (!bRelease)
	{
		// The same phase again: a Hold trigger's Ongoing stream ending in one Triggered does not make that Triggered a stream.
		// Raises in one server frame count once: a batch may carry two client frames of a stream, or two taps resent together,
		// and only a raise in a later frame tells a stream from a repeated one-shot.
		// A zero value is a release edge (a Released trigger's Triggered), not a stream: a held Down trigger or a moving axis
		// never reports zero, and a quick tap's press and release edges must not pass for a stream.
		const bool bSameFrame = bContinuesActivation && Forwarded.LastRaisePhase == TriggerEvent && Forwarded.LastRaiseTimeSeconds == Now;
		if (InputValue.IsNearlyZero())
		{
			Forwarded.StreamRaiseCount = 0;
		}
		else if (!bSameFrame)
		{
			const bool bContinuesStream = bContinuesActivation && Forwarded.LastRaisePhase == TriggerEvent
				&& Now - Forwarded.LastRaiseTimeSeconds <= VerseInputReplicatedDataComponent_Internal::SimulatedProxyStreamGapSeconds;
			Forwarded.StreamRaiseCount = bContinuesStream ? Forwarded.StreamRaiseCount + 1 : 1;
		}
		Forwarded.bStreaming = Forwarded.StreamRaiseCount >= 2;
		Forwarded.LastRaisePhase = TriggerEvent;
		// Ongoing only ever follows Started, so an Ongoing that begins the record is an activation that began (the owner
		// just does not report Started), as the proxies take it, and a reset must release it.
		Forwarded.bBeganWithStarted = bContinuesActivation ? Forwarded.bBeganWithStarted : TriggerEvent == ETriggerEvent::Ongoing;
		Forwarded.LastRaiseTimeSeconds = Now;
	}
	// Held: what a reset or a lost owner must release, as against a lone one-shot that is simply forgotten.
	Forwarded.bHeld = Forwarded.bBeganWithStarted || (bContinuesActivation && Forwarded.bHeld) || Forwarded.bStreaming;

	// Edge events always go. A held input goes when its value or phase changes, when it turns out to be streaming, and
	// again at every heartbeat, so a proxy that hears nothing for longer than a heartbeat knows the input is stale.
	const bool bChanged = bNewRecord || Forwarded.TriggerEvent != TriggerEvent || !Forwarded.InputValue.Equals(InputValue, 0.01f);
	const bool bStreamingChanged = !bEdgeEvent && Forwarded.bStreaming != Forwarded.bForwardedStreaming;
	const bool bHeartbeatDue = bNewRecord || Now - Forwarded.TimeSeconds >= HeartbeatSeconds;
	if (!bEdgeEvent && !bChanged && !bStreamingChanged && !bHeartbeatDue)
	{
		return;
	}

	// A release stays recorded so the next heartbeats repeat it: the multicast is unreliable, and a proxy whose type
	// never releases by staleness has nothing else to end the input with. A proxy ignores a release it has no input for.
	// A new activation replaces a pending release and its repeats: a late repeat would end the new activation, and a
	// proxy that still holds the old one ends it itself when the new Started arrives.
	Forwarded.InputValue = InputValue;
	Forwarded.TriggerEvent = TriggerEvent;
	Forwarded.ElapsedTime = ElapsedTime;
	Forwarded.TimeSeconds = Now;
	Forwarded.SendIndex = ++ServerForwardSendIndex;
	Forwarded.bForwardedStreaming = Forwarded.bStreaming;
	Forwarded.ForwardFlags = Forwarded.bStreaming && !bEdgeEvent ? EVerseForwardedInputFlags::Streaming : EVerseForwardedInputFlags::None;
	Forwarded.ReleaseResendsLeft = bRelease ? FMath::Max(0, VerseInputCVars::CVar_SimulatedProxyReleaseResends.GetValueOnGameThread()) : 0;

	Server_QueueSimulatedProxyInputEntry(InputAction, InputValue, TriggerEvent, ElapsedTime, Forwarded.SendIndex, Forwarded.ForwardFlags);

	// The next component tick sends it, at most a frame later, whatever cadence VerseInput.ReplicationFrequency gives the tick otherwise.
	UpdateTickInterval();
}

void UVerseReplicatedInputDataComponent::Server_QueueSimulatedProxyInputEntry(const UInputAction* InputAction, const FVector& InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime, const uint64 SendIndex, const EVerseForwardedInputFlags Flags)
{
	FVerseReplicatedActionInputs* ActionInputs = ServerQueuedSimulatedProxyInputs.FindByPredicate([InputAction](const FVerseReplicatedActionInputs& Queued)
	{
		return Queued.InputAction == InputAction;
	});
	if (!ActionInputs)
	{
		ActionInputs = &ServerQueuedSimulatedProxyInputs.AddDefaulted_GetRef();
		ActionInputs->InputAction = InputAction;
	}

	// SendIndex orders the forwards for a proxy, and a repeated release keeps the index of the first, so a proxy applies it once.
	FVerseReplicatedInputEntry& Entry = ActionInputs->Inputs.AddDefaulted_GetRef();
	Entry.InputValue = InputValue;
	Entry.TriggerEvent = TriggerEvent;
	Entry.ElapsedTime = ElapsedTime;
	Entry.ServerFrame = VerseInputReplicatedDataComponent_Internal::GetServerFrame(GetOwningPlayerController());
	Entry.SendIndex = SendIndex;
	Entry.ForwardFlags = static_cast<uint8>(Flags);
}

void UVerseReplicatedInputDataComponent::Server_SendSimulatedProxyInputs()
{
	// Forwarding turned off at runtime: what was recorded before is dropped, releases included, and nothing more is sent.
	if (!Server_ShouldForwardToSimulatedProxies())
	{
		ServerForwardedInputs.Reset();
		ServerQueuedSimulatedProxyInputs.Reset();
		return;
	}

	// Repeats each recent release at the heartbeat, then forgets the input. Silence is never taken for a release: which
	// phases the owner reports while an input is held is up to the trigger (a Hold trigger reports Ongoing, then
	// Triggered once, then nothing), so a held input stays recorded until its release, a new Started, a reset, or the
	// owner's controller going away. The proxies release a streaming input that goes stale on their own.
	if (!ServerForwardedInputs.IsEmpty())
	{
		const UWorld* World = GetWorld();
		const double Now = World ? World->GetTimeSeconds() : 0.0;
		const double HeartbeatSeconds = FMath::Max(0.0f, VerseInputCVars::CVar_SimulatedProxyHeartbeatSeconds.GetValueOnGameThread());
		for (TMap<TObjectKey<UInputAction>, FServerForwardedInput>::TIterator It(ServerForwardedInputs); It; ++It)
		{
			FServerForwardedInput& Forwarded = It.Value();
			if (Forwarded.TriggerEvent != ETriggerEvent::Completed && Forwarded.TriggerEvent != ETriggerEvent::Canceled)
			{
				continue;
			}
			if (Forwarded.ReleaseResendsLeft <= 0)
			{
				It.RemoveCurrent();
				continue;
			}
			if (Now - Forwarded.TimeSeconds < HeartbeatSeconds)
			{
				continue;
			}
			if (const UInputAction* InputAction = It.Key().ResolveObjectPtr())
			{
				Server_QueueSimulatedProxyInputEntry(InputAction, Forwarded.InputValue, Forwarded.TriggerEvent, Forwarded.ElapsedTime, Forwarded.SendIndex, Forwarded.ForwardFlags);
			}
			Forwarded.TimeSeconds = Now;
			--Forwarded.ReleaseResendsLeft;
		}
	}

	if (ServerQueuedSimulatedProxyInputs.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogVerseInput, VeryVerbose, "[Server] Forwarding %d input actions of %ls to the simulated proxies", ServerQueuedSimulatedProxyInputs.Num(), *GetNameSafe(GetOwner()));
	MulticastSimulatedProxyInputs(ServerQueuedSimulatedProxyInputs);
	ServerQueuedSimulatedProxyInputs.Reset();

	// Without Iris, a multicast waits in the actor channel for the actor's next replication, and an engine PlayerState
	// replicates once a second. Forcing the update sends it this frame, as for the binding data.
	GetOwner()->ForceNetUpdate();
}

void UVerseReplicatedInputDataComponent::Server_ReleaseSimulatedProxyInputs()
{
	if (ServerForwardedInputs.IsEmpty() || !Server_ShouldForwardToSimulatedProxies())
	{
		ServerForwardedInputs.Reset();
		return;
	}

	// Held inputs are released; a lone one-shot has nothing to end and is forgotten.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	for (TMap<TObjectKey<UInputAction>, FServerForwardedInput>::TIterator It(ServerForwardedInputs); It; ++It)
	{
		FServerForwardedInput& Forwarded = It.Value();
		if (Forwarded.TriggerEvent == ETriggerEvent::Completed || Forwarded.TriggerEvent == ETriggerEvent::Canceled)
		{
			continue;
		}
		const UInputAction* InputAction = It.Key().ResolveObjectPtr();
		if (Forwarded.bHeld && InputAction)
		{
			Server_ForwardRelease(InputAction, Forwarded, Now);
		}
		else
		{
			It.RemoveCurrent();
		}
	}

	Server_SendSimulatedProxyInputs();

	// The releases' repeats go out at the heartbeat, not at the paced tick.
	UpdateTickInterval();
}

void UVerseReplicatedInputDataComponent::Server_ForwardRelease(const UInputAction* InputAction, FServerForwardedInput& Forwarded, const double Now)
{
	// A release the server makes up: the server's own Verse raises nothing for it, so the proxies drop the input silently
	// rather than raise an EndDetect the server never did. It carries the held duration all the same.
	Forwarded.ElapsedTime += static_cast<float>(FMath::Max(0.0, Now - Forwarded.TimeSeconds));
	Forwarded.InputValue = FVector::ZeroVector;
	Forwarded.TriggerEvent = ETriggerEvent::Completed;
	Forwarded.TimeSeconds = Now;
	Forwarded.SendIndex = ++ServerForwardSendIndex;
	Forwarded.ForwardFlags = EVerseForwardedInputFlags::SilentRelease;
	Forwarded.ReleaseResendsLeft = FMath::Max(0, VerseInputCVars::CVar_SimulatedProxyReleaseResends.GetValueOnGameThread());
	Server_QueueSimulatedProxyInputEntry(InputAction, FVector::ZeroVector, ETriggerEvent::Completed, Forwarded.ElapsedTime, Forwarded.SendIndex, Forwarded.ForwardFlags);
}

void UVerseReplicatedInputDataComponent::MulticastSimulatedProxyInputs_Implementation(const TArray<FVerseReplicatedActionInputs>& ActionInputs)
{
	// A multicast also runs where it was sent from, and reaches the owning client, which raised these inputs itself.
	if (!IsSimulatedProxyCopy())
	{
		return;
	}

	// Raised from the component tick, not here: an RPC runs under a script frame, so a Verse runtime error raised while
	// a <predicts> handler runs, such as the call budget running out during a hitch, would unwind as a script exception
	// and count against the client's predicts circuit breaker. The owning client raises its own input from a native
	// tick, where the same error is only logged; the proxy copy does the same.
	SimulatedProxyReceivedInputs.Append(ActionInputs);

	// From the poll interval to every frame, so this frame's tick raises them.
	UpdateTickInterval();
}

void UVerseReplicatedInputDataComponent::SimulatedProxy_ApplyReceivedInputs()
{
	if (SimulatedProxyReceivedInputs.IsEmpty())
	{
		return;
	}

	// Moved out first: the Verse code a raise runs cannot touch the array, but a raise must not see the next RPC's inputs.
	TArray<FVerseReplicatedActionInputs> Received = MoveTemp(SimulatedProxyReceivedInputs);
	SimulatedProxyReceivedInputs.Reset();

	for (const FVerseReplicatedActionInputs& ActionInput : Received)
	{
		const UInputAction* InputAction = ActionInput.InputAction;
		if (!IsValid(InputAction))
		{
			continue;
		}
		for (const FVerseReplicatedInputEntry& Input : ActionInput.Inputs)
		{
			SimulatedProxy_ApplyInput(InputAction, Input);
		}
	}
}

void UVerseReplicatedInputDataComponent::SimulatedProxy_ApplyInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input)
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;

	// Forwards arrive in order; a repeated release carries the index of the first and is applied once.
	FSimulatedProxyForwardMark& Mark = SimulatedProxyForwardMarks.FindOrAdd(InputAction);
	if (Input.SendIndex != 0)
	{
		if (Input.SendIndex <= Mark.LastAppliedSendIndex)
		{
			return;
		}
		Mark.LastAppliedSendIndex = Input.SendIndex;
	}

	const EVerseForwardedInputFlags Flags = static_cast<EVerseForwardedInputFlags>(Input.ForwardFlags);

	if (Input.TriggerEvent == ETriggerEvent::Completed || Input.TriggerEvent == ETriggerEvent::Canceled)
	{
		// A real release is raised as the server raised it, whether it ends an activation this copy saw or one it never saw
		// (only the release is bound, or the start was lost). It is swallowed when this copy already ended the activation
		// itself, so that Verse sees one end, and when the server made it up (a reset, a lost owner), since the server's
		// own Verse raised nothing for it either.
		const bool bRaise = !Mark.bEndedByProxy && !EnumHasAnyFlags(Flags, EVerseForwardedInputFlags::SilentRelease);
		SimulatedProxyInputs.Remove(InputAction);
		Mark.bEndedByProxy = false;
		if (!bRaise)
		{
			return;
		}
	}
	else
	{
		// Any input of the owner's after this copy ended the activation itself means the activation is alive again (the
		// stream came back, or its release edge arrived), so the owner's release that follows is raised.
		Mark.bEndedByProxy = false;

		// A new activation while one is held means its release was lost. End the held one first, so that Verse sees one
		// activation end before the next begins; a lone Triggered one-shot never began, and is forgotten instead.
		if (Input.TriggerEvent == ETriggerEvent::Started)
		{
			if (const FSimulatedProxyInput* Previous = SimulatedProxyInputs.Find(InputAction))
			{
				const float PreviousElapsedTime = Previous->ElapsedTime + static_cast<float>(Now - Previous->ReceivedTimeSeconds);
				const bool bPreviousBeganWithStarted = Previous->bBeganWithStarted;
				SimulatedProxyInputs.Remove(InputAction);
				if (bPreviousBeganWithStarted)
				{
					++SimulatedProxyRaisedInputCount;
					InputMappingActionTriggered(InputAction, FVector::ZeroVector, ETriggerEvent::Completed, PreviousElapsedTime);
				}
			}
		}

		// Ongoing only ever follows Started, so one that arrives for an activation this copy has not seen had its Started
		// lost; raise the Started first. A Triggered without one may be a Triggered-only binding, and stays as it is.
		const bool bNewActivation = !SimulatedProxyInputs.Contains(InputAction);
		if (bNewActivation && Input.TriggerEvent == ETriggerEvent::Ongoing)
		{
			FSimulatedProxyInput& Begun = SimulatedProxyInputs.Add(InputAction);
			Begun.TriggerEvent = ETriggerEvent::Started;
			Begun.InputValue = Input.InputValue;
			Begun.ReceivedTimeSeconds = Now;
			Begun.bBeganWithStarted = true;
			++SimulatedProxyRaisedInputCount;
			InputMappingActionTriggered(InputAction, Input.InputValue, ETriggerEvent::Started, 0.0f);
		}

		// Whether the input is a held, streaming one is the server's word (EVerseForwardedInputFlags::Streaming): it sees the
		// owner's whole stream, this copy only the forwards. HeldEventCount just counts the repeats received within the
		// held window, for inspection.
		FSimulatedProxyInput& Held = SimulatedProxyInputs.FindOrAdd(InputAction);
		const bool bContinuesHeldInput = Held.TriggerEvent != ETriggerEvent::None
			&& Now - Held.ReceivedTimeSeconds <= VerseInputReplicatedDataComponent_Internal::GetSimulatedProxyHeldWindowSeconds();
		// bBeganWithStarted is the activation's, until a release or a new Started: a gap in the stream does not unsay it.
		if (Input.TriggerEvent == ETriggerEvent::Started)
		{
			Held.HeldEventCount = 0;
			Held.bBeganWithStarted = true;
			Held.bStreaming = false;
		}
		else
		{
			Held.HeldEventCount = bContinuesHeldInput ? Held.HeldEventCount + 1 : 1;
			Held.bStreaming = EnumHasAnyFlags(Flags, EVerseForwardedInputFlags::Streaming);
		}
		Held.InputValue = Input.InputValue;
		Held.TriggerEvent = Input.TriggerEvent;
		Held.ElapsedTime = Input.ElapsedTime;
		Held.ReceivedTimeSeconds = Now;
		Held.LastRaisedValue = Input.InputValue;
		Held.LastRaisedServerFrame = VerseInputReplicatedDataComponent_Internal::GetLocalUpcomingServerFrame(World);
		Held.bReceivedThisFrame = true;
	}

	UE_LOGF(LogVerseInput, VeryVerbose, "[SimulatedProxy] %ls raised %ls event=%d stamp=%d held=%d", *GetPathName(), *GetNameSafe(InputAction), static_cast<int32>(Input.TriggerEvent), Input.ServerFrame, SimulatedProxyInputs.Num());
	++SimulatedProxyRaisedInputCount;
	InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
}

void UVerseReplicatedInputDataComponent::SimulatedProxy_ExtrapolateInputs()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();

	// Paced to the server frame once the client is known to see it advance: the owner's input reaches the server once
	// per server frame, so a held input is raised here once per server frame too, not once per client frame. Without
	// a server frame (the feature off, a world that does not step it), every client frame raises.
	const int32 ServerFrame = VerseInputReplicatedDataComponent_Internal::GetLocalUpcomingServerFrame(World);
	if (ServerFrame != INDEX_NONE)
	{
		bSimulatedProxyServerFrameAdvances |= SimulatedProxyLastServerFrame != INDEX_NONE && ServerFrame != SimulatedProxyLastServerFrame;
		SimulatedProxyLastServerFrame = ServerFrame;
	}
	const bool bPacedToServerFrame = ServerFrame != INDEX_NONE && bSimulatedProxyServerFrameAdvances;

	// Decided over the whole map first and raised after, so that the Verse code a raise runs cannot disturb the iteration.
	struct FRaise
	{
		const UInputAction* InputAction = nullptr;
		FVector InputValue = FVector::ZeroVector;
		ETriggerEvent TriggerEvent = ETriggerEvent::None;
		float ElapsedTime = 0.0f;
	};
	TArray<FRaise, TInlineAllocator<8>> Raises;

	for (TMap<TObjectKey<UInputAction>, FSimulatedProxyInput>::TIterator It(SimulatedProxyInputs); It; ++It)
	{
		FSimulatedProxyInput& Held = It.Value();
		if (Held.bReceivedThisFrame)
		{
			Held.bReceivedThisFrame = false;
			continue;
		}

		const UInputAction* InputAction = It.Key().ResolveObjectPtr();
		if (!InputAction)
		{
			It.RemoveCurrent();
			continue;
		}

		const float StaleSeconds = static_cast<float>(Now - Held.ReceivedTimeSeconds);

		// Only a held input, one the server saw the owner stream, is extrapolated. An activation that began with a Started
		// and streams nothing waits for its release; a lone Triggered is a one-shot, forgotten once a repeat can no longer
		// continue it.
		if (!Held.bStreaming)
		{
			// Forgotten, not ended: nothing is raised, so a real release that still arrives for it is raised.
			if (!Held.bBeganWithStarted && StaleSeconds > VerseInputReplicatedDataComponent_Internal::GetSimulatedProxyHeldWindowSeconds())
			{
				It.RemoveCurrent();
			}
			continue;
		}

		// The last received value is raised as it is; the server corrects it when the next input arrives.
		const float ElapsedTime = Held.ElapsedTime + StaleSeconds;

		const float ReleaseSeconds = VerseInputCVars::CVar_SimulatedProxyReleaseSeconds.GetValueOnGameThread();
		if (ReleaseSeconds > 0.0f && StaleSeconds > ReleaseSeconds)
		{
			UE_LOGF(LogVerseInput, Verbose, "[SimulatedProxy] Input released %ls after %.3fs without input (verse.input.simproxy.ReleaseSeconds)", *GetNameSafe(InputAction), StaleSeconds);
			// Ended as the owner's release would end it; the owner's own release, when it arrives, is then swallowed.
			Raises.Add({ InputAction, FVector::ZeroVector, ETriggerEvent::Completed, ElapsedTime });
			SimulatedProxyForwardMarks.FindOrAdd(InputAction).bEndedByProxy = true;
			It.RemoveCurrent();
			continue;
		}

		// Once per server frame. The frame after the last received input is not skipped: that would drop one raise in three
		// of a heartbeat-paced stream, and a release edge is told apart by its zero value on the server instead.
		if (bPacedToServerFrame && Held.LastRaisedServerFrame == ServerFrame)
		{
			continue;
		}

		// Started is followed by Ongoing while the input is held, never by another Started.
		const ETriggerEvent TriggerEvent = Held.TriggerEvent == ETriggerEvent::Started ? ETriggerEvent::Ongoing : Held.TriggerEvent;
		Held.LastRaisedValue = Held.InputValue;
		Held.LastRaisedServerFrame = ServerFrame;
		Raises.Add({ InputAction, Held.InputValue, TriggerEvent, ElapsedTime });
	}

	for (const FRaise& Raise : Raises)
	{
		++SimulatedProxyRaisedInputCount;
		InputMappingActionTriggered(Raise.InputAction, Raise.InputValue, Raise.TriggerEvent, Raise.ElapsedTime);
	}
}

void UVerseReplicatedInputDataComponent::ClientSendAggregatedInput()
{
	// This should only ever get called on the client
	ensure(HasInputLocallyAvailable());

	// Drops the inputs the server acknowledged, and the sent ones past the resend window unless they are edge events.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const double ResendSeconds = FMath::Max(0.0f, VerseInputCVars::CVar_InputResendSeconds.GetValueOnGameThread());
	for (TMap<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>::TIterator It = ClientAggregatedInputMap.CreateIterator(); It; ++It)
	{
		It.Value().RemoveAll([this, Now, ResendSeconds](const FVerseReplicatedInputEntry& Entry)
		{
			if (Entry.SendIndex == 0)
			{
				return false;
			}
			if (Entry.SendIndex <= ClientSyncedSendIndex)
			{
				return true;
			}
			return !Entry.IsEdgeEvent() && Now - Entry.ClientQueueTimeSeconds > ResendSeconds;
		});
		if (It.Value().IsEmpty())
		{
			It.RemoveCurrent();
		}
	}

	ClientTrimInputsToBudget(FMath::Max(1, VerseInputCVars::CVar_MaxInputsPerSend.GetValueOnGameThread()));

	if (ClientAggregatedInputMap.IsEmpty())
	{
		return;
	}

	++ClientSendCounter;

	UE_LOGF(LogVerseInput, Verbose, "[Client] Sending %d input actions to the server, synced SendIndex=%llu", ClientAggregatedInputMap.Num(), ClientSyncedSendIndex);

	// One RPC carries every action's new inputs and resends those the server has not acknowledged
	TArray<FVerseReplicatedActionInputs> ActionInputs;
	ActionInputs.Reserve(ClientAggregatedInputMap.Num());
	for (TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
	{
		for (FVerseReplicatedInputEntry& Entry : Pair.Value)
		{
			Entry.SendIndex = Entry.SendIndex == 0 ? ClientSendCounter : Entry.SendIndex;
		}
		UE_LOGF(LogVerseInput, VeryVerbose, "[Client] Input action references %d events", Pair.Value.Num());
		FVerseReplicatedActionInputs& ActionInput = ActionInputs.AddDefaulted_GetRef();
		ActionInput.InputAction = Pair.Key.ResolveObjectPtr();
		ActionInput.Inputs = Pair.Value;
	}
	NotifyServerOfNewInputs(ActionInputs);
}

void UVerseReplicatedInputDataComponent::ClientTrimInputsToBudget(const int32 MaxInputs)
{
	int32 Total = 0;
	for (const TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
	{
		Total += Pair.Value.Num();
	}
	if (Total <= MaxInputs)
	{
		return;
	}

	// Expected in normal play: a held action adds a Triggered input every client frame, and they stay until acknowledged.
	int32 ToDrop = Total - MaxInputs;
	UE_LOGF(LogVerseInput, Verbose, "[Client] %d inputs queued, dropping the oldest %d to send at most %d", Total, ToDrop, MaxInputs);

	// Ordinary inputs go first, edge inputs only when they alone exceed the budget. Each pass drops the oldest by
	// queue time: the time of the ToDrop-th oldest is the cutoff, and the count stops ties from dropping more.
	for (const bool bEdgePass : { false, true })
	{
		if (ToDrop <= 0)
		{
			break;
		}

		TArray<double> QueueTimes;
		for (const TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
		{
			for (const FVerseReplicatedInputEntry& Entry : Pair.Value)
			{
				if (Entry.IsEdgeEvent() == bEdgePass)
				{
					QueueTimes.Add(Entry.ClientQueueTimeSeconds);
				}
			}
		}
		if (QueueTimes.IsEmpty())
		{
			continue;
		}
		QueueTimes.Sort();

		const double Cutoff = QueueTimes[FMath::Min(ToDrop, QueueTimes.Num()) - 1];
		for (TMap<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>::TIterator It = ClientAggregatedInputMap.CreateIterator(); It; ++It)
		{
			It.Value().RemoveAll([&ToDrop, bEdgePass, Cutoff](const FVerseReplicatedInputEntry& Entry)
			{
				if (ToDrop > 0 && Entry.IsEdgeEvent() == bEdgePass && Entry.ClientQueueTimeSeconds <= Cutoff)
				{
					--ToDrop;
					return true;
				}
				return false;
			});
			if (It.Value().IsEmpty())
			{
				It.RemoveCurrent();
			}
		}
	}
}

void UVerseReplicatedInputDataComponent::ClientAcknowledgeInputs_Implementation(const uint64 SendIndex)
{
	// The server is ahead of this client's counter only when the client component was recreated while the server's
	// survived. Every send below the server's index would be skipped as a repeat, so the client adopts the index.
	if (SendIndex > ClientSendCounter)
	{
		UE_LOGF(LogVerseInput, Warning, "[Client] Acknowledged SendIndex=%llu is ahead of the send counter %llu; adopting it", SendIndex, ClientSendCounter);
		ClientSendCounter = SendIndex;
	}

	// Acknowledgments are unreliable, so a stale one can arrive after a newer one.
	ClientSyncedSendIndex = FMath::Max(ClientSyncedSendIndex, SendIndex);
}

void UVerseReplicatedInputDataComponent::Server_HandleInputActionEventBindingChange(const UInputAction* ActionWithNewEvents)
{
	ActionsPendingBindingUpdate.Add(ActionWithNewEvents);
}

void UVerseReplicatedInputDataComponent::Server_ProcessPendingInputActionBindingChanges()
{
	const int32 PreviousBindingReplicationKey = InputActionBindingData.ArrayReplicationKey;
	ON_SCOPE_EXIT
	{
		// The owning actor can update rarely (an engine PlayerState updates once a second), and the client cannot receive
		// input for an action until its binding arrives.
		if (InputActionBindingData.ArrayReplicationKey != PreviousBindingReplicationKey)
		{
			GetOwner()->ForceNetUpdate();
		}
	};

	
	// We need to re-evaluate every input action with a binding because the verse code may have
	// CANCELLED the listening because the events return a subscribable event handler.
	TSet<TObjectPtr<const UInputAction>> ActionsToEvaluate;
	ActionsToEvaluate.Reserve(InputEventMap.Num());

	for (const TPair<TObjectPtr<const UInputAction>, TObjectPtr<UObject>>& Pair : InputEventMap)
	{
		ActionsToEvaluate.Add(Pair.Key);
	}

	// Get which events are subscribed to for each of these input actions, and replicate that data
	// so that we can bind to those events on the client.
	// Defensive: also pick up any action with a stale replicated entry but no live events
	// container (e.g. if the events object was GC'd and pruned from the maps). Without this,
	// the entry would never get cleared.
	for (const FVerseReplicatedInputBindingData& Binding : InputActionBindingData.GetBindings())
	{
		if (Binding.BoundAction)
		{
			ActionsToEvaluate.Add(Binding.BoundAction);
		}
	}

	// Scene Graph subscribers observe the full input lifecycle rather than one input_events
	// container, so every action of every active mapping is bound for all five trigger events.
	const bool bHasSceneGraphSubscribers = HasAnySceneGraphInputSubscribers();
	TSet<TObjectPtr<const UInputAction>> ActiveMappingActions;
	if (bHasSceneGraphSubscribers)
	{
		for (const TPair<TObjectPtr<const UInputMappingContext>, int32>& ActiveMapping : ServerActiveMappings)
		{
			const UInputMappingContext* IMC = ActiveMapping.Key;
			if (!IMC)
			{
				continue;
			}

			for (const FEnhancedActionKeyMapping& Mapping : IMC->GetMappings())
			{
				if (const UInputAction* Action = Mapping.Action)
				{
					ActiveMappingActions.Add(Action);
					ActionsToEvaluate.Add(Action);
				}
			}
		}
	}

	const bool bForwardReleases = Server_ShouldForwardToSimulatedProxies();
	ServerForwardOnlyEvents.Reset();

	for (const UInputAction* Action : ActionsToEvaluate)
	{
		if (!Action)
		{
			continue;
		}

		ETriggerEvent SubscribedEvents = ETriggerEvent::None;

		if (const TObjectPtr<UObject>* EventData = InputEventMap.Find(Action))
		{
			if (const UVerseInputEventsBase* InputEvents = Cast<UVerseInputEventsBase>(*EventData))
			{
				SubscribedEvents |= InputEvents->GetTriggerEventMask();
			}
		}

		// Scene Graph subscribers need the full lifecycle for any action in an active mapping.
		if (bHasSceneGraphSubscribers && ActiveMappingActions.Contains(Action))
		{
			SubscribedEvents |= (ETriggerEvent::Started | ETriggerEvent::Ongoing | ETriggerEvent::Triggered | ETriggerEvent::Canceled | ETriggerEvent::Completed);
		}

		// Nothing listens to this action any more, so its replicated binding goes and the client unbinds it.
		if (SubscribedEvents == ETriggerEvent::None)
		{
			InputActionBindingData.SetTriggerEventsForAction(Action, ETriggerEvent::None);

			// The unbound owner can no longer report the release of an input it holds, so the server ends it on the other
			// clients, as a reset does.
			if (bForwardReleases)
			{
				FServerForwardedInput* Forwarded = ServerForwardedInputs.Find(Action);
				if (Forwarded && Forwarded->bHeld && Forwarded->TriggerEvent != ETriggerEvent::Completed && Forwarded->TriggerEvent != ETriggerEvent::Canceled)
				{
					const UWorld* World = GetWorld();
					Server_ForwardRelease(Action, *Forwarded, World ? World->GetTimeSeconds() : 0.0);
					UpdateTickInterval();
				}
			}
			continue;
		}

		// The other clients' copies only learn that a held input ended from a forwarded release; without one they keep
		// raising it until verse.input.simproxy.ReleaseSeconds. So while forwarding is on, the owner reports the release of
		// every action Verse listens to, even when nothing subscribes to it; the server only forwards those.
		if (bForwardReleases)
		{
			const ETriggerEvent ForwardOnlyEvents = (ETriggerEvent::Canceled | ETriggerEvent::Completed) & ~SubscribedEvents;
			if (ForwardOnlyEvents != ETriggerEvent::None)
			{
				ServerForwardOnlyEvents.Add(Action, ForwardOnlyEvents);
				SubscribedEvents |= ForwardOnlyEvents;
			}
		}

		// This will handle marking the array values as dirty
		InputActionBindingData.SetTriggerEventsForAction(Action, SubscribedEvents);
	}

	// Now that we have marked InputActionBindingData as dirty if needed, the client will be notified via the Pre- / Post-
	// replication functions and be able to handle the bindings to the actual UInputComponent appropriately. The server's work
	// is done here!
	
	// Clear out the pending update set
	ActionsPendingBindingUpdate.Empty();
}

void UVerseReplicatedInputDataComponent::Client_NotifyRemoveBindingsToAction(const UInputAction* InputAction)
{
	// A trigger event of none because we have removed it!
	Client_HandleInputActionBindingChange(InputAction, ETriggerEvent::None);
}

void UVerseReplicatedInputDataComponent::Client_NotifyBindingsChangedToAction(const UInputAction* InputAction, const ETriggerEvent TriggerEvents)
{
	Client_HandleInputActionBindingChange(InputAction, TriggerEvents);
}

TArray<UInputAction*> UVerseReplicatedInputDataComponent::Client_GetInputActionsBoundInVerse() const
{
	TArray<TObjectPtr<const UInputAction>> OutArray;
	ClientInputActionBindingHandles.GetKeys(OutArray);

	return TArray<UInputAction*> { OutArray };
}

void UVerseReplicatedInputDataComponent::Client_HandleInputActionBindingChange(const UInputAction* Action, const ETriggerEvent UpdatedEvents)
{
	// Without an input component the owning controller is not known yet; InitializeInputComponent applies the bindings.
	if (!Action || !InputComponent)
	{
		return;
	}

	FVerseInputBoundInputActionData& BindingData = ClientInputActionBindingHandles.FindOrAdd(Action);

	// For each bit in the ETriggerEvent, see if we need to bind/unbind it as necessary
	for (int32 i = 0; i < 5; ++i)
	{
		ensure(BindingData.BoundHandles.IsValidIndex(i));

		const ETriggerEvent CurrentTrigger = static_cast<ETriggerEvent>(1 << i);
		
		// Sanity check to ensure that the cast to event trigger works, and also to catch 
		ensure(
			CurrentTrigger == ETriggerEvent::Triggered ||
			CurrentTrigger == ETriggerEvent::Started ||
			CurrentTrigger == ETriggerEvent::Ongoing ||
			CurrentTrigger == ETriggerEvent::Canceled ||
			CurrentTrigger == ETriggerEvent::Completed);

		const bool bUpdatedEventsRequiresThisTrigger = EnumHasAllFlags(UpdatedEvents, CurrentTrigger);
		
		// All valid UInputComponent bindings are non-zero
		const bool bHasValidBindingForEvent = BindingData.BoundHandles[i] != 0;
		
		// If we require this trigger....
		if (bUpdatedEventsRequiresThisTrigger)
		{
			// Bind to it if we haven't already.
			if (!bHasValidBindingForEvent)
			{
				// Bind to this trigger for the given action
				const FEnhancedInputActionEventBinding& InputBindingHandle = InputComponent->BindAction(
					Action,
					CurrentTrigger,
					this,
					&UVerseReplicatedInputDataComponent::Client_HandleInputEvent);

				// And keep track of the handle that we have used
				BindingData.BoundHandles[i] = InputBindingHandle.GetHandle();	
			}
		}
		// Otherwise we do not need this trigger and it should be unbound
		else
		{
			// Unbind it if it was previously set
			if (bHasValidBindingForEvent)
			{
				InputComponent->RemoveBindingByHandle(BindingData.BoundHandles[i]);
			}

			// enforce that all unbound handles are 0 as a sanity check
			BindingData.BoundHandles[i] = 0u;
		}
	}

	UE_LOGF(LogVerseInput, Verbose, "[%ls] Bound %ls to Verse for trigger events %d", *GetNameSafe(GetOwner()), *GetNameSafe(Action), static_cast<int32>(UpdatedEvents));

	// If there are no longer any events bound to this input action, we can remove any of them from our map entirely
	if (UpdatedEvents == ETriggerEvent::None)
	{
		// All the values in the BoundHandles array should have been unbound in the loop above 		
		ensureMsgf(Algo::Accumulate(BindingData.BoundHandles, 0u) == 0u, TEXT("Not all bound handles have been removed!"));
		
		ClientInputActionBindingHandles.Remove(Action);
	}

	// Notify any listeners who may be interested in this (i.e. UI code that may want to update to reflect the new bindings)
	OnVerseInputActionsBoundInVerseChanged.Broadcast();
}

void UVerseReplicatedInputDataComponent::Client_OnInputTypeChanged(const ECommonInputType NewInputType)
{
	if (NewInputType == ECommonInputType::Count)
	{
		return;
	}

	Einput_method VerseInputMethod;
	switch (NewInputType)
	{
		case ECommonInputType::Gamepad:
			VerseInputMethod = Einput_method::Gamepad;
			break;
		case ECommonInputType::Touch:
			VerseInputMethod = Einput_method::Touch;
			break;
		case ECommonInputType::MouseAndKeyboard:
			VerseInputMethod = Einput_method::KeyboardAndMouse;
			break;
		default:
			UE_LOGF(LogVerseInput, Error, "Client_OnInputTypeChanged - Unhandled ECommonInputType value %d", static_cast<int32>(NewInputType));
			VerseInputMethod = Einput_method::KeyboardAndMouse;
			break;
	}

	ServerSetPreferredInputMethod(static_cast<uint8>(VerseInputMethod));

	// A newly connected keyboard or mouse raises no connection event, but using it changes the input method.
	bAvailableInputDevicesDirty = true;
}

bool UVerseReplicatedInputDataComponent::ServerSetPreferredInputMethod_Validate(uint8 NewMethod)
{
	switch (static_cast<Einput_method>(NewMethod))
	{
		case Einput_method::KeyboardAndMouse:
		case Einput_method::Gamepad:
		case Einput_method::Touch:
			return true;
		default:
			return false;
	}
}

void UVerseReplicatedInputDataComponent::ServerSetPreferredInputMethod_Implementation(uint8 NewMethod)
{
	Server_OnPreferredInputMethodReceived(NewMethod);
}

void UVerseReplicatedInputDataComponent::Client_RefreshAvailableInputDevices()
{
	if (!HasInputLocallyAvailable())
	{
		return;
	}

	FVerseAvailableInputDevices Devices;

	// Report from the platform
	if (VerseInputCVars::CVar_AvailableInputDevicesFromPlatform.GetValueOnGameThread())
	{
		if (const UCommonInputPlatformSettings* PlatformSettings = UCommonInputPlatformSettings::Get())
		{  	
			Devices.Touch = PlatformSettings->SupportsInputType(ECommonInputType::Touch);
#if PLATFORM_DESKTOP
			// Desktop platforms report touch support so a touchscreen laptop can drive the UI, but touch
			// only counts as a way to play on mobile.
			Devices.Touch = Devices.Touch && VerseInputReplicatedDataComponent_Internal::IsSimulatingMobileTouch(GetWorld());
#endif

			const bool bSupportsKeyboardAndMouse = PlatformSettings->SupportsInputType(ECommonInputType::MouseAndKeyboard);
#if PLATFORM_DESKTOP
			// Desktop presence checks over-report (built-in keyboards and touchpads, devices that expose a keyboard or
			// mouse interface, virtual devices) or aren't implemented (Mac; Linux keyboard), so the capability stands.
			Devices.Keyboard = bSupportsKeyboardAndMouse;
			Devices.Mouse = bSupportsKeyboardAndMouse;
#else
			// Report presence, gated on capability
			const bool bUsePresence = VerseInputCVars::CVar_AvailableKeyboardMouseFromPresence.GetValueOnGameThread();
			Devices.Keyboard = bSupportsKeyboardAndMouse && (!bUsePresence || VerseInputReplicatedDataComponent_Internal::IsKeyboardAttached());
			Devices.Mouse = bSupportsKeyboardAndMouse && (!bUsePresence || VerseInputReplicatedDataComponent_Internal::IsMouseAttached());
#endif
		}

		// Gamepads genuinely come and go, so ask the platform directly
		Devices.Gamepad = VerseInputReplicatedDataComponent_Internal::IsAnyGamepadConnected();
	}
	else if (const UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
	{
		TArray<FInputDeviceId> ConnectedDevices;
		IPlatformInputDeviceMapper::Get().GetAllConnectedInputDevices(ConnectedDevices);

		for (const FInputDeviceId& DeviceId : ConnectedDevices)
		{
			switch (DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId).PrimaryDeviceType)
			{
				// KBM is modeled as a single capability — both flags move together.
				case EHardwareDevicePrimaryType::KeyboardAndMouse:
					Devices.Keyboard = true;
					Devices.Mouse    = true;
					break;
				case EHardwareDevicePrimaryType::Gamepad:
					Devices.Gamepad = true;
					break;
				case EHardwareDevicePrimaryType::Touch:
					Devices.Touch = true;
					break;
				default:
					// Unresolved (Unspecified) or unmodeled hardware (MotionTracking, RacingWheel,
					// FlightStick, Camera, Instrument, CustomTypeA..D). Expected — not an error.
					break;
			}
		}
	}

	if (Devices == LastReportedDevices)
	{
		return;
	}

	LastReportedDevices = Devices;

	UE_LOGF(LogVerseInput, Verbose, "Refreshed input devices: Gamepad=%d Kbd=%d Mouse=%d Touch=%d",
		Devices.Gamepad, Devices.Keyboard, Devices.Mouse, Devices.Touch);

	ServerSetAvailableInputDevices(Devices);
}

void UVerseReplicatedInputDataComponent::Client_OnInputDeviceConnectionChanged(EInputDeviceConnectionState, FPlatformUserId, FInputDeviceId)
{
	// Do not sample the device set here. This delegate is broadcast mid-transition - a platform reports the
	// connection change before it finishes updating the state that IsGamepadAttached() reads - so a value read
	// now can still describe the departing device. Sample next tick, once every handler has run.
	bAvailableInputDevicesDirty = true;
}

void UVerseReplicatedInputDataComponent::ServerSetAvailableInputDevices_Implementation(const FVerseAvailableInputDevices& NewDevices)
{
	Server_OnAvailableInputDevicesReceived(NewDevices);
}

void UVerseReplicatedInputDataComponent::Server_ProcessSupportsPortraitRequest()
{
	bool bSupportsPortrait = false;
	if (!Server_TryReadSupportsPortrait(bSupportsPortrait))
	{
		return;
	}

	if (bSupportsPortrait == bLastPushedSupportsPortrait)
	{
		return;
	}

	bLastPushedSupportsPortrait = bSupportsPortrait;

	UE_LOGF(LogVerseInput, Verbose, "[%ls] Pushing portrait support: %d", *GetNameSafe(GetOwner()), bSupportsPortrait);

	ClientSetSupportsPortrait(bSupportsPortrait);
}

void UVerseReplicatedInputDataComponent::ClientSetSupportsPortrait_Implementation(const bool bNewSupportsPortrait)
{
	Client_ApplySupportsPortrait(bNewSupportsPortrait);
}

bool UVerseReplicatedInputDataComponent::IsLocallyControlled() const
{
	const APlayerController* PC = GetOwningPlayerController();
	return PC && PC->IsLocalController();
}

bool UVerseReplicatedInputDataComponent::HasLocalOrientationControl() const
{
	return IsLocallyControlled();
}

void UVerseReplicatedInputDataComponent::Client_ApplySupportsPortrait(const bool bNewSupportsPortrait)
{
	if (!HasLocalOrientationControl())
	{
		// The RPC can arrive before the reference to the owning controller does. InitializeInputComponent applies it.
		if (!GetOwningPlayerController())
		{
			PendingSupportsPortrait = bNewSupportsPortrait;
		}
		return;
	}

	// TODO: route through UFortScreenOrientationManager (needs a bridge, since this engine plugin cannot depend on FortniteGame); the allowed orientation is one process-global slot that other writers (minigame orientation component, UI-state widgets) can clobber, and nothing re-applies this request.
	FPlatformMisc::SetAllowedDeviceOrientation(
		bNewSupportsPortrait ? EDeviceScreenOrientation::FullSensor : EDeviceScreenOrientation::LandscapeSensor);

	// The platform may raise no notification, in particular when the device is already in an allowed orientation.
	Client_RefreshScreenOrientation();
}

void UVerseReplicatedInputDataComponent::Client_OnScreenOrientationChanged(int32 /*NewDeviceOrientation*/)
{
	// Ignore the payload and re-read through FPlatformMisc, so there is one conversion path rather than two.
	Client_RefreshScreenOrientation();
}

void UVerseReplicatedInputDataComponent::Client_RefreshScreenOrientation()
{
	if (!HasLocalOrientationControl())
	{
		return;
	}

	const Escreen_orientation ResolvedOrientation =
		VerseInputReplicatedDataComponent_Internal::ResolveScreenOrientation(FPlatformMisc::GetDeviceOrientation());

	if (ResolvedOrientation == LastReportedOrientation)
	{
		return;
	}

	LastReportedOrientation = ResolvedOrientation;

	UE_LOGF(LogVerseInput, Verbose, "[%ls] Reporting screen orientation: %d", *GetNameSafe(GetOwner()), static_cast<int32>(ResolvedOrientation));

	ServerSetScreenOrientation(static_cast<uint8>(ResolvedOrientation));
}

bool UVerseReplicatedInputDataComponent::ServerSetScreenOrientation_Validate(const uint8 NewOrientation)
{
	switch (static_cast<Escreen_orientation>(NewOrientation))
	{
		case Escreen_orientation::Landscape:
		case Escreen_orientation::Portrait:
			return true;

		default:
			return false;
	}
}

void UVerseReplicatedInputDataComponent::ServerSetScreenOrientation_Implementation(const uint8 NewOrientation)
{
	const Escreen_orientation NewScreenOrientation = static_cast<Escreen_orientation>(NewOrientation);

	// The server decides what is new: each accepted report dispatches creator Verse code.
	if (NewScreenOrientation == LastAcceptedReportedOrientation)
	{
		return;
	}

	LastAcceptedReportedOrientation = NewScreenOrientation;

	Server_OnScreenOrientationReceived(NewOrientation);
}

void UVerseReplicatedInputDataComponent::NotifyServerOfNewInputs_Implementation(const TArray<FVerseReplicatedActionInputs>& ActionInputs)
{
	const int32 ServerFrame = VerseInputReplicatedDataComponent_Internal::GetServerFrame(GetOwningPlayerController());
	// A component registered with VerseInput.RaiseInputsOnServerFrame off has no tick to raise a held input.
	const bool bCanHoldInput = InputFrameTick.IsTickFunctionRegistered();

	// A client never sends more than this; the rest of a send that does is a modified client or a mismatched setting.
	const int32 MaxInputsPerSend = FMath::Max(1, VerseInputCVars::CVar_MaxInputsPerSend.GetValueOnGameThread());
	int32 InputBudget = MaxInputsPerSend;

	const uint64 PreviousSendIndex = ServerSendIndex;
	for (const FVerseReplicatedActionInputs& ActionInput : ActionInputs)
	{
		for (int32 Index = 0; Index < ActionInput.Inputs.Num() && Index < InputBudget; ++Index)
		{
			ServerSendIndex = FMath::Max(ServerSendIndex, ActionInput.Inputs[Index].SendIndex);
		}
		InputBudget -= ActionInput.Inputs.Num();
	}
	UE_CLOGF(InputBudget < 0, LogVerseInput, Warning, "[Server] Send of %d inputs from %ls exceeds VerseInput.MaxInputsPerSend %d; ignoring the rest", MaxInputsPerSend - InputBudget, *GetNameSafe(GetOwner()), MaxInputsPerSend);
	InputBudget = MaxInputsPerSend;

	const uint64 CurrentSendIndex = ServerSendIndex;
	for (const FVerseReplicatedActionInputs& ActionInput : ActionInputs)
	{
		const UInputAction* InputAction = ActionInput.InputAction;
		for (const FVerseReplicatedInputEntry& Input : ActionInput.Inputs)
		{
			if (--InputBudget < 0)
			{
				break;
			}

			// A send repeats the client's recent inputs. Each is accepted the first time it arrives.
			if (Input.SendIndex <= PreviousSendIndex)
			{
				continue;
			}
			UE_CLOGF(Input.SendIndex < CurrentSendIndex, LogVerseInput, VeryVerbose, "[Server] Input recovered %ls SendIndex=%llu current=%llu stamp=%d", *GetNameSafe(InputAction), Input.SendIndex, CurrentSendIndex, Input.ServerFrame);

			// An input stamped for a frame this server has not reached waits for it. One stamped for a
			// frame already run, or carrying no frame, is raised now.
			if (ServerFrame != INDEX_NONE && bCanHoldInput && Input.ServerFrame >= ServerFrame)
			{
				UE_LOGF(LogVerseInput, VeryVerbose, "[Server] Input pending %ls stamp=%d current=%d", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame);

				// A stamp is held no further ahead of the server than the physics history covers.
				FVerseReplicatedInputEntry Pending = Input;
				const int32 LatestAllowedFrame = ServerFrame + UPhysicsSettings::Get()->GetPhysicsHistoryCount();
				if (Pending.ServerFrame > LatestAllowedFrame)
				{
					UE_LOGF(LogVerseInput, Warning, "[Server] Input clamped %ls stamp=%d current=%d", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame);
					Pending.ServerFrame = LatestAllowedFrame;
				}

				// Kept in stamp order, and after the inputs already stamped for that frame.
				const int32 Slot = Algo::UpperBoundBy(PendingInputs, Pending.ServerFrame, &VerseInputReplicatedDataComponent_Internal::GetPendingInputFrame);
				PendingInputs.EmplaceAt(Slot, TObjectKey<UInputAction>(InputAction), MoveTemp(Pending));
				continue;
			}

			UE_LOGF(LogVerseInput, VeryVerbose, "[Server] Input raised on arrival %ls stamp=%d current=%d", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame);
			InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
		}
	}

	// A player cannot queue up more held inputs than this; the oldest are raised late rather than kept.
	const int32 MaxPendingInputs = FMath::Max(1, VerseInputCVars::CVar_MaxPendingInputs.GetValueOnGameThread());
	if (PendingInputs.Num() > MaxPendingInputs)
	{
		const int32 Excess = PendingInputs.Num() - MaxPendingInputs;
		UE_LOGF(LogVerseInput, Warning, "[Server] %d inputs pending for %ls exceed VerseInput.MaxPendingInputs %d; raising the oldest %d now", PendingInputs.Num(), *GetNameSafe(GetOwner()), MaxPendingInputs, Excess);
		for (int32 Index = 0; Index < Excess; ++Index)
		{
			const FVerseReplicatedInputEntry& Input = PendingInputs[Index].Value;
			if (const UInputAction* InputAction = PendingInputs[Index].Key.ResolveObjectPtr())
			{
				InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
			}
		}
		PendingInputs.RemoveAt(0, Excess, EAllowShrinking::No);
	}

	// Acknowledged even when nothing was new: a send of only repeats means the client missed an earlier acknowledgment.
	if (ServerSendIndex != 0)
	{
		ClientAcknowledgeInputs(ServerSendIndex);
	}
}

void UVerseReplicatedInputDataComponent::Server_RaiseInputsForFrame()
{
	const int32 ServerFrame = VerseInputReplicatedDataComponent_Internal::GetServerFrame(GetOwningPlayerController());

	// Every input at or behind the current frame is due. With no frame set, all of them are.
	const int32 DueCount = ServerFrame != INDEX_NONE
		? Algo::UpperBoundBy(PendingInputs, ServerFrame, &VerseInputReplicatedDataComponent_Internal::GetPendingInputFrame)
		: PendingInputs.Num();

	for (int32 Index = 0; Index < DueCount; ++Index)
	{
		const FVerseReplicatedInputEntry& Input = PendingInputs[Index].Value;
		if (const UInputAction* InputAction = PendingInputs[Index].Key.ResolveObjectPtr())
		{
			UE_LOGF(LogVerseInput, VeryVerbose, "[Server] Input raised %ls stamp=%d current=%d", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame);
			InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
		}
		else
		{
			UE_LOGF(LogVerseInput, Warning, "[Server] Input dropped stamp=%d current=%d", Input.ServerFrame, ServerFrame);
		}
	}

	if (DueCount > 0)
	{
		PendingInputs.RemoveAt(0, DueCount, EAllowShrinking::No);
	}
}

void UVerseReplicatedInputDataComponent::InitializeComponent()
{
	Super::InitializeComponent();

	UE_LOGF(LogVerseInput, Verbose, "[%ls] Verse input component initialized, owning controller %ls", *GetNameSafe(GetOwner()), *GetNameSafe(GetOwningPlayerController()));

	RefreshOwningController();

	// RefreshOwningController only sets up a changed controller; this covers initializing again with the same one.
	if (OwningController.IsValid())
	{
		InitializeInputComponent();
	}

	// The component outlives a Verse Push Changes, which unmounts the project's plugin and then needs its assets collected.
	if (!VersePluginDismountedHandle.IsValid() && ISolarisModule::IsAvailable())
	{
		VersePluginDismountedHandle = ISolarisModule::Get().OnVersePluginDismounted().AddUObject(this, &UVerseReplicatedInputDataComponent::OnVersePluginDismounted);
	}
}

void UVerseReplicatedInputDataComponent::UninitializeComponent()
{
	if (VersePluginDismountedHandle.IsValid())
	{
		if (ISolarisModule::IsAvailable())
		{
			ISolarisModule::Get().OnVersePluginDismounted().Remove(VersePluginDismountedHandle);
		}
		VersePluginDismountedHandle.Reset();
	}

	ShutdownInputComponent();

	Super::UninitializeComponent();
}

void UVerseReplicatedInputDataComponent::RefreshOwningController()
{
	APlayerController* PC = GetOwningPlayerController();

	// A controller that is being destroyed still counts as the previous one, so its setup is released.
	if (PC == OwningController.Get(/*bEvenIfPendingKill*/ true))
	{
		return;
	}

	RemoveControllerTickDependencies();
	Client_ReleaseLocalInput();

	// The previous controller's client is gone with it, so no release of its own will end what the simulated proxies hold.
	if (bHasHadOwningController && GetOwner()->HasAuthority())
	{
		Server_ReleaseSimulatedProxyInputs();
	}

	OwningController = PC;
	if (!PC)
	{
		return;
	}

	AddControllerTickDependencies();

	const bool bReplacesController = bHasHadOwningController;
	bHasHadOwningController = true;

	OnVersePlayerInputCreated.Broadcast(PC, this);

	// After the broadcast, so that listeners bound for the new controller hear the mappings it re-sends.
	if (bReplacesController && GetOwner()->HasAuthority())
	{
		Server_ResetForNewOwningController();
	}

	InitializeInputComponent();
}

void UVerseReplicatedInputDataComponent::Server_ResetForNewOwningController()
{
	// A PlayerState that outlives its controller gets a new one on reconnect, which is a new client connection. Its
	// component counts sends from zero and has none of the mappings, which reached the previous client as one-shot RPCs.
	// Bindings are replicated state and reach it without help.
	// LastAcceptedReportedOrientation is kept: it matches the orientation Verse still holds, so the new client's first
	// report raises a change event only when the orientation actually changed.
	ServerSendIndex = 0;
	PendingInputs.Empty();

	// Pushed even when unchanged: a client reconnecting in the same process may still have the previous allowance.
	bool bSupportsPortrait = false;
	if (Server_TryReadSupportsPortrait(bSupportsPortrait))
	{
		bLastPushedSupportsPortrait = bSupportsPortrait;
		ClientSetSupportsPortrait(bSupportsPortrait);
	}

	for (const TPair<TObjectPtr<const UInputMappingContext>, int32>& ActiveMapping : ServerActiveMappings)
	{
		if (const UInputMappingContext* Mapping = ActiveMapping.Key)
		{
			// The RPC only sends a reference to the asset.
			AddMappingContextFromVerse(const_cast<UInputMappingContext*>(Mapping));

			// Server-side listeners for the new controller react to active mappings, such as a touch mapping, as if added now.
			OnServerMappingContextAdded.Broadcast(Mapping);
		}
	}
}

void UVerseReplicatedInputDataComponent::UpdateTickInterval()
{
	// On a client, a component with no owning controller only polls for one (see OwningControllerPollSeconds), unless it
	// is extrapolating another player's held input, which it raises every frame. On the server, VerseInput.ReplicationFrequency
	// paces the tick except while there is input to forward to the simulated proxies, which goes out the frame it is raised.
	const bool bHasAuthority = GetOwner()->HasAuthority();
	const bool bRaisingForSimulatedProxy = !bHasAuthority && HasActiveSimulatedProxyInput();
	const bool bPollingForController = !OwningController.IsValid() && !bHasAuthority && !bRaisingForSimulatedProxy;
	bool bForwardingToSimulatedProxies = bHasAuthority && !ServerQueuedSimulatedProxyInputs.IsEmpty();
	if (bHasAuthority && !bForwardingToSimulatedProxies)
	{
		for (const TPair<TObjectKey<UInputAction>, FServerForwardedInput>& Pair : ServerForwardedInputs)
		{
			if (Pair.Value.ReleaseResendsLeft > 0)
			{
				bForwardingToSimulatedProxies = true;
				break;
			}
		}
	}
	float DesiredInterval = VerseInputCVars::CVar_ReplicationFrequency.GetValueOnGameThread();
	if (bPollingForController)
	{
		DesiredInterval = VerseInputReplicatedDataComponent_Internal::OwningControllerPollSeconds;
	}
	else if (bRaisingForSimulatedProxy || bForwardingToSimulatedProxies)
	{
		DesiredInterval = 0.0f;
	}

#if !PLATFORM_DESKTOP
	// Tick at least as often as the keyboard/mouse poll, so a longer ReplicationFrequency can't stretch it.
	if (IsLocallyControlled() && VerseInputCVars::CVar_AvailableKeyboardMouseFromPresence.GetValueOnGameThread())
	{
		const float PollSeconds = VerseInputCVars::CVar_KeyboardMousePollSeconds.GetValueOnGameThread();
		if (PollSeconds > 0.0f && DesiredInterval > PollSeconds)
		{
			if (GetComponentTickInterval() != PollSeconds)
			{
				UE_LOGF(LogVerseInput, Warning, "[%ls] Ticking every %.2fs instead of %.2fs so the keyboard/mouse poll (VerseInput.KeyboardMousePollSeconds) keeps its interval.",
					*GetNameSafe(GetOwner()), PollSeconds, DesiredInterval);
			}
			DesiredInterval = PollSeconds;
		}
	}
#endif

	if (GetComponentTickInterval() != DesiredInterval)
	{
		// With the cooldown too, so a copy that just started holding an input does not wait out the rest of its poll.
		SetComponentTickIntervalAndCooldown(DesiredInterval);
	}
}

void UVerseReplicatedInputDataComponent::RegisterComponentTickFunctions(bool bRegister)
{
	Super::RegisterComponentTickFunctions(bRegister);

	const bool bRaiseInputsOnServerFrame = VerseInputCVars::CVar_RaiseInputsOnServerFrame.GetValueOnGameThread();

	if (bRegister)
	{
		AActor* MyOwner = GetOwner();
		if (bRaiseInputsOnServerFrame && MyOwner && MyOwner->HasAuthority() && SetupActorComponentTickFunction(&InputFrameTick))
		{
			InputFrameTick.Target = this;
			if (FTickFunction* PrePhysicsTick = VerseInputReplicatedDataComponent_Internal::GetVersePrePhysicsTickFunction(GetWorld()))
			{
				// The Verse PrePhysics phase reads the inputs raised here.
				PrePhysicsTick->AddPrerequisite(this, InputFrameTick);
			}
		}

		AddControllerTickDependencies();
	}
	else
	{
		RemoveControllerTickDependencies();

		if (InputFrameTick.IsTickFunctionRegistered())
		{
			if (FTickFunction* PrePhysicsTick = VerseInputReplicatedDataComponent_Internal::GetVersePrePhysicsTickFunction(GetWorld()))
			{
				PrePhysicsTick->RemovePrerequisite(this, InputFrameTick);
			}
			InputFrameTick.UnRegisterTickFunction();
		}

		// In case of seamless travel, server frames belong to the world the component leaves, so no stamp, queued input
		// or unacknowledged input carries over. The send counters stay paired with the server's, which also survives.
		LastStampedServerFrame = INDEX_NONE;
		PendingInputs.Empty();
		ClientAggregatedInputMap.Reset();
		ClientSyncedSendIndex = ClientSendCounter;
		ServerForwardedInputs.Reset();
		ServerQueuedSimulatedProxyInputs.Reset();
		SimulatedProxyReceivedInputs.Reset();
		SimulatedProxyInputs.Reset();
		SimulatedProxyForwardMarks.Reset();
	}
}

void UVerseReplicatedInputDataComponent::OnRegister()
{
	Super::OnRegister();

	// Set owner of the binding data so that we can be notified of when bindings change
	InputActionBindingData.SetOwner(this);
}

void UVerseReplicatedInputDataComponent::TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	RefreshOwningController();
	UpdateTickInterval();

	// The client needs to notify the server of any pending changes
	if (HasInputLocallyAvailable())
	{
		Client_ProcessTick();
	}

	// Another player's copy raises the inputs the server forwarded this frame, and keeps raising the held ones.
	if (IsSimulatedProxyCopy())
	{
		SimulatedProxy_ApplyReceivedInputs();
		SimulatedProxy_ExtrapolateInputs();
	}
	else if (!SimulatedProxyReceivedInputs.IsEmpty() || !SimulatedProxyInputs.IsEmpty())
	{
		// A copy that received forwards before it turned out to be the local player's own drops them: that player's input
		// was raised here already, and the queue would otherwise keep the tick at every frame.
		SimulatedProxyReceivedInputs.Reset();
		SimulatedProxyInputs.Reset();
		SimulatedProxyForwardMarks.Reset();
	}

	// On the server, we need to process those new pending changes and bindings in verse code
	if (GetOwner()->HasAuthority())
	{
		Server_ProcessPendingInputActionBindingChanges();
		Server_ProcessSupportsPortraitRequest();
		// After the frame's inputs were raised: on arrival, and by the input frame tick, which this tick follows.
		Server_SendSimulatedProxyInputs();
	}
}

void UVerseReplicatedInputDataComponent::Server_ProcessTick()
{
	// Ensure that we are only ticking on the server for now
	ensure(GetNetMode() < NM_Client);

	Server_ProcessPendingInputActionBindingChanges();
}

void UVerseReplicatedInputDataComponent::Client_ProcessTick()
{
#if !PLATFORM_DESKTOP
	// Platforms currently raise no event when a keyboard or mouse connects or disconnects, so re-check on an interval.
	const float PollSeconds = VerseInputCVars::CVar_KeyboardMousePollSeconds.GetValueOnGameThread();
	// The poll reads this machine's devices, so only a locally controlled player's component may run it.
	if (PollSeconds > 0.0f && VerseInputCVars::CVar_AvailableKeyboardMouseFromPresence.GetValueOnGameThread() && IsLocallyControlled())
	{
		const double Now = FPlatformTime::Seconds();
		if (Now >= NextKeyboardMousePollTime)
		{
			NextKeyboardMousePollTime = Now + PollSeconds;
			bAvailableInputDevicesDirty = true;
		}
	}
#endif

	if (bAvailableInputDevicesDirty)
	{
		bAvailableInputDevicesDirty = false;
		Client_RefreshAvailableInputDevices();
	}

	ClientSendAggregatedInput();
}

void UVerseReplicatedInputDataComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	
	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	// Only the owning client binds input. Every other client has a copy of the component but never reads the bindings.
	Params.Condition = COND_OwnerOnly;
	DOREPLIFETIME_WITH_PARAMS_FAST(UVerseReplicatedInputDataComponent, InputActionBindingData, Params);
}

void UVerseReplicatedInputDataComponent::InitializeInputComponent()
{
	// If we have already made a component, then we don't need to do anything
	if (InputComponent)
	{
		return;
	}

	// Input delegates are only actually be processed on the client, no need to make this on the server
	if (!HasInputLocallyAvailable())
	{
		return;
	}

	APlayerController* PC = GetOwningPlayerController();
	check(PC);
	
	// Grab the input component class that we should use from the project settings
	// Note: In the future, we could make a specific subclass for the Verse input component if we would like to
	// better encapsulate any specific "bind" functions that it may have
	const UClass* InputClass = PC->InputComponent ? PC->InputComponent->GetClass() : UInputSettings::GetDefaultInputComponentClass();
	
	// Verse input will only support enhanced input.
	check(InputClass->IsChildOf(UEnhancedInputComponent::StaticClass()));
	
	InputComponent = NewObject<UEnhancedInputComponent>(this, InputClass, TEXT("VerseReplicatedInputComponent"), RF_Transient);
	InputComponent->RegisterComponent();
	
	InputComponent->Priority = VerseInputCVars::CVar_InputComponentDefaultPriority.GetValueOnAnyThread();

	PC->PushInputComponent(InputComponent);
	LocalInputController = PC;
	LocalInputPlayer = PC->GetLocalPlayer();

	if (UCommonInputSubsystem* Subsystem = UCommonInputSubsystem::Get(PC->GetLocalPlayer()))
	{
		Subsystem->OnInputMethodChangedNative.AddUObject(this, &UVerseReplicatedInputDataComponent::Client_OnInputTypeChanged);
		Client_OnInputTypeChanged(Subsystem->GetCurrentInputType());
	}

	// Re-fire device detection whenever the platform reports a device connection change.
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddUObject(this,
		&UVerseReplicatedInputDataComponent::Client_OnInputDeviceConnectionChanged);

	Client_RefreshAvailableInputDevices();

	// Only bind where a Verse surface could observe the report, and only for the local player.
	if (HasVerseScreenOrientationSurface() && HasLocalOrientationControl())
	{
		ScreenOrientationChangedHandle =
			FCoreDelegates::ApplicationReceivedScreenOrientationChangedNotificationDelegate.AddUObject(this,
				&UVerseReplicatedInputDataComponent::Client_OnScreenOrientationChanged);

		Client_RefreshScreenOrientation();
	}

	if (PendingSupportsPortrait.IsSet())
	{
		const bool bSupportsPortrait = PendingSupportsPortrait.GetValue();
		PendingSupportsPortrait.Reset();
		Client_ApplySupportsPortrait(bSupportsPortrait);
	}

	// Mappings and bindings that replicated before the owning controller was known found no Enhanced Input subsystem or
	// input component, so they are applied now. Bindings are not applied with authority: they reach a client only.
	const TArray<TObjectPtr<const UInputMappingContext>> MappingsToApply = InputMappings;
	for (const TObjectPtr<const UInputMappingContext>& Mapping : MappingsToApply)
	{
		ClientOnInputMappingAdded(Mapping);
	}

	if (!GetOwner()->HasAuthority())
	{
		for (const FVerseReplicatedInputBindingData& Binding : InputActionBindingData.GetBindings())
		{
			Client_HandleInputActionBindingChange(Binding.BoundAction, static_cast<ETriggerEvent>(Binding.BoundEventTypesInt));
		}
	}
}

void UVerseReplicatedInputDataComponent::AddControllerTickDependencies()
{
	APlayerController* PC = OwningController.Get();
	if (!PC)
	{
		return;
	}

	// The input timing below assumes the controller raises input before physics. A controller ticking in a later group
	// delays the inputs it raises, and with them the server inputs that InputFrameTick raises before it.
	ensureMsgf(PC->PrimaryActorTick.TickGroup == TG_PrePhysics,
		TEXT("Verse input expects player controller %s to tick in TG_PrePhysics, but it ticks in %s. Its input reaches Verse and physics late."),
		*GetNameSafe(PC),
		*UEnum::GetValueAsString(PC->PrimaryActorTick.TickGroup.GetValue()));

	// The player controller raises its inputs in its tick, so ticking after it sends them in the frame they happen.
	PrimaryComponentTick.AddPrerequisite(PC, PC->PrimaryActorTick);

	if (InputFrameTick.IsTickFunctionRegistered())
	{
		// On the client the inputs are raised inside the player controller tick, and AController::AddPawnTickDependency
		// makes the pawn and its movement component tick after it. Raising the server's inputs before that same tick
		// gives the movement code the same view of the frame's inputs on both sides.
		PC->PrimaryActorTick.AddPrerequisite(this, InputFrameTick);
	}

	FTickFunction* PrePhysicsTick = VerseInputReplicatedDataComponent_Internal::GetVersePrePhysicsTickFunction(GetWorld());
	if (PrePhysicsTick && HasInputLocallyAvailable() && VerseInputCVars::CVar_RaiseInputsOnServerFrame.GetValueOnGameThread())
	{
		// The Verse PrePhysics phase reads the inputs the player controller raises in its tick.
		PrePhysicsTick->AddPrerequisite(PC, PC->PrimaryActorTick);
	}
}

void UVerseReplicatedInputDataComponent::RemoveControllerTickDependencies()
{
	if (APlayerController* PC = OwningController.Get(/*bEvenIfPendingKill*/ true))
	{
		PrimaryComponentTick.RemovePrerequisite(PC, PC->PrimaryActorTick);
		PC->PrimaryActorTick.RemovePrerequisite(this, InputFrameTick);

		if (FTickFunction* PrePhysicsTick = VerseInputReplicatedDataComponent_Internal::GetVersePrePhysicsTickFunction(GetWorld()))
		{
			PrePhysicsTick->RemovePrerequisite(PC, PC->PrimaryActorTick);
		}
	}
}

UEnhancedInputLocalPlayerSubsystem* UVerseReplicatedInputDataComponent::GetLocalInputSubsystem() const
{
	// The local player outlives the controllers it is given, so Verse mappings can still be removed from its subsystem
	// after the controller is gone.
	const APlayerController* PC = GetOwningPlayerController();
	ULocalPlayer* LocalPlayer = PC ? PC->GetLocalPlayer() : LocalInputPlayer.Get();
	return ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);
}

void UVerseReplicatedInputDataComponent::Server_RequestResetVerseInputState()
{
	// You should only call this function on the server.
	AActor* Owner = GetOwner();
	if (!Owner || !ensure(Owner->HasAuthority()))
	{
		return;
	}
	
	// Clear out the server side of input event bindings
	InputEventMap.Empty();
	ActionsPendingBindingUpdate.Empty();
	PendingInputs.Empty();

	// The client's bindings go too, so no Completed of its own will end an input the other clients hold.
	Server_ReleaseSimulatedProxyInputs();

	// The client drops every Verse-added mapping below, so the server record must follow.
	TArray<TObjectPtr<const UInputMappingContext>> ReleasedMappings;
	ServerActiveMappings.GetKeys(ReleasedMappings);
	ServerActiveMappings.Empty();
	ServerLegacyMappingHolds.Empty();
	ResetSceneGraphInputState();

	// This is a replicated property and should notify the client appropriately
	InputActionBindingData.RemoveAllEntries();
	Owner->ForceNetUpdate();

	// Notify the client that we need to remove IMCs and unbind delegates
	ResetVerseInputState();

	// Listeners hear each active mapping removed only after the client is told, so a mapping a
	// listener adds back reaches the client after the reset instead of being wiped by it.
	for (const UInputMappingContext* ReleasedMapping : ReleasedMappings)
	{
		if (ReleasedMapping)
		{
			OnServerMappingContextRemoved.Broadcast(ReleasedMapping);
		}
	}
}

bool UVerseReplicatedInputDataComponent::IsAssetUnderMountedPath(const UObject* Asset, FStringView MountedAssetPath)
{
	if (!Asset || MountedAssetPath.IsEmpty())
	{
		return false;
	}

	const FString PackageName = Asset->GetPackage()->GetName();
	if (!FStringView(PackageName).StartsWith(MountedAssetPath, ESearchCase::IgnoreCase))
	{
		return false;
	}

	// A path given without its trailing slash must still end at a folder boundary.
	return MountedAssetPath.EndsWith(TEXT('/'))
		|| PackageName.Len() == MountedAssetPath.Len()
		|| PackageName[MountedAssetPath.Len()] == TEXT('/');
}

void UVerseReplicatedInputDataComponent::OnVersePluginDismounted(const IPlugin& Plugin)
{
	// Read when the plugin unmounts, so the cvar can be changed at runtime.
	if (VerseInputCVars::CVar_ReleaseAssetsOnPluginUnmount.GetValueOnAnyThread())
	{
		ReleaseAssetsUnder(Plugin.GetMountedAssetPath());
	}
}

void UVerseReplicatedInputDataComponent::ReleaseAssetsUnder(FStringView MountedAssetPath)
{
	if (MountedAssetPath.IsEmpty())
	{
		return;
	}

	// Server: mapping holds. The client is not told; it releases its own copy when it sees the same unmount.
	TArray<const UInputMappingContext*> ReleasedActiveMappings;
	for (TMap<TObjectPtr<const UInputMappingContext>, int32>::TIterator It = ServerActiveMappings.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(It.Key(), MountedAssetPath))
		{
			ReleasedActiveMappings.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	for (TMap<TObjectPtr<const UInputMappingContext>, int32>::TIterator It = ServerLegacyMappingHolds.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(It.Key(), MountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}
	ReleaseSceneGraphAssetsUnder(MountedAssetPath);

	// Input events, on the server and the client's predicted copies.
	for (TMap<TObjectPtr<const UInputAction>, TObjectPtr<UObject>>::TIterator It = InputEventMap.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(It.Key(), MountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}
	for (TSet<TObjectPtr<const UInputAction>>::TIterator It = ActionsPendingBindingUpdate.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(*It, MountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}

	// Binding data is replicated: the server's removal reaches the client, and a client drops its own copy too.
	TArray<const UInputAction*, TInlineAllocator<8>> ReleasedBindingActions;
	for (const FVerseReplicatedInputBindingData& Binding : InputActionBindingData.GetBindings())
	{
		if (IsAssetUnderMountedPath(Binding.BoundAction, MountedAssetPath))
		{
			ReleasedBindingActions.Add(Binding.BoundAction);
		}
	}
	const int32 PreviousBindingReplicationKey = InputActionBindingData.ArrayReplicationKey;
	for (const UInputAction* Action : ReleasedBindingActions)
	{
		InputActionBindingData.SetTriggerEventsForAction(Action, ETriggerEvent::None);
	}
	AActor* Owner = GetOwner();
	if (Owner && Owner->HasAuthority() && InputActionBindingData.ArrayReplicationKey != PreviousBindingReplicationKey)
	{
		Owner->ForceNetUpdate();
	}

	// Client: the bindings on the input component, then the mappings applied to Enhanced Input, which holds them too.
	TArray<const UInputAction*, TInlineAllocator<8>> ReleasedBoundActions;
	for (const TPair<TObjectPtr<const UInputAction>, FVerseInputBoundInputActionData>& Pair : ClientInputActionBindingHandles)
	{
		if (IsAssetUnderMountedPath(Pair.Key, MountedAssetPath))
		{
			ReleasedBoundActions.Add(Pair.Key);
		}
	}
	for (const UInputAction* Action : ReleasedBoundActions)
	{
		if (InputComponent)
		{
			for (const uint32 Handle : ClientInputActionBindingHandles.FindChecked(Action).BoundHandles)
			{
				if (Handle != 0u)
				{
					InputComponent->RemoveBindingByHandle(Handle);
				}
			}
		}
		ClientInputActionBindingHandles.Remove(Action);
	}
	if (!ReleasedBoundActions.IsEmpty())
	{
		OnVerseInputActionsBoundInVerseChanged.Broadcast();
	}

	for (TMap<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>::TIterator It = ClientAggregatedInputMap.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(It.Key().ResolveObjectPtr(), MountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}

	// Forwarded inputs not yet sent (server) or raised (simulated proxy copy); both hold their actions until the next tick.
	const auto IsUnderPath = [MountedAssetPath](const FVerseReplicatedActionInputs& ActionInputs)
	{
		return IsAssetUnderMountedPath(ActionInputs.InputAction, MountedAssetPath);
	};
	ServerQueuedSimulatedProxyInputs.RemoveAll(IsUnderPath);
	SimulatedProxyReceivedInputs.RemoveAll(IsUnderPath);

	// Forwarding state is keyed weakly but resolved again later: a repeated release would queue the action again, and a
	// held input on a simulated proxy copy would keep raising it.
	const auto RemoveActionsUnderPath = [MountedAssetPath](auto& ActionMap)
	{
		for (auto It = ActionMap.CreateIterator(); It; ++It)
		{
			if (IsAssetUnderMountedPath(It.Key().ResolveObjectPtr(), MountedAssetPath))
			{
				It.RemoveCurrent();
			}
		}
	};
	RemoveActionsUnderPath(ServerForwardedInputs);
	RemoveActionsUnderPath(ServerForwardOnlyEvents);
	RemoveActionsUnderPath(SimulatedProxyInputs);
	RemoveActionsUnderPath(SimulatedProxyForwardMarks);

	// Server: inputs held for a later frame would be raised, and forwarded again, once their frame comes.
	PendingInputs.RemoveAll([MountedAssetPath](const TPair<TObjectKey<UInputAction>, FVerseReplicatedInputEntry>& Pending)
	{
		return IsAssetUnderMountedPath(Pending.Key.ResolveObjectPtr(), MountedAssetPath);
	});

	// Iterate a copy since ClientOnInputMappingRemoved modifies InputMappings.
	const TArray<TObjectPtr<const UInputMappingContext>> AppliedMappings = InputMappings;
	for (const TObjectPtr<const UInputMappingContext>& Mapping : AppliedMappings)
	{
		if (IsAssetUnderMountedPath(Mapping, MountedAssetPath))
		{
			ClientOnInputMappingRemoved(Mapping);
		}
	}
	// After the removals above, which remember the priority of each mapping they take out.
	for (TMap<TObjectPtr<const UInputMappingContext>, int32>::TIterator It = RemovedInputMappingPriorities.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(It.Key(), MountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}

	// Last, once nothing here holds the released mappings, as Server_RequestResetVerseInputState does.
	for (const UInputMappingContext* ReleasedMapping : ReleasedActiveMappings)
	{
		OnServerMappingContextRemoved.Broadcast(ReleasedMapping);
	}
}

void UVerseReplicatedInputDataComponent::ResetVerseInputState_Implementation()
{
	// We want to clear our bindings and remove any IMC's that got pushed via verse.
	Client_ResetInputBindings();	
	Client_RemoveInputMappingContexts();
}

void UVerseReplicatedInputDataComponent::Client_ResetInputBindings()
{
	UE_LOGF(LogVerseInput, Log, "[%ls] Client_ResetInputBindings: Emptying InputActionBindingData of %d bindings and clearing %d Input action bindings",
		*GetNameSafe(GetOwner()),
		InputActionBindingData.GetBindings().Num(),
		ClientInputActionBindingHandles.Num());

	// Clear out the client side of input event bindings
	ClientAggregatedInputMap.Reset();

	// This is what holds all of our bindings to the UInputComponent. We can just clear it out
	// and do a 'bulk' remove below because all the bindings are to this UObject instead
	// of unbinding each event handle individually
	ClientInputActionBindingHandles.Empty();

	// Remove any bound listeners from our input component
	if (InputComponent)
	{
		InputComponent->ClearBindingsForObject(this);
		InputComponent->ClearActionBindings();	
	}
}

void UVerseReplicatedInputDataComponent::Client_RemoveInputMappingContexts()
{
	UE_LOGF(LogVerseInput, Log, "[%ls] RemoveInputMappingContexts: removing %d Verse-added Input Mapping Contexts",
		*GetNameSafe(GetOwner()),
		InputMappings.Num());

	// Also runs before the owning controller is known, so that InputMappings does not keep mappings for
	// InitializeInputComponent to apply after the server removed them.
	if (GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	
	// Iterate a copy since ClientOnInputMappingRemoved modifies InputMappings
	const TArray<TObjectPtr<const UInputMappingContext>> MappingsToRemove = InputMappings;
	for (const TObjectPtr<const UInputMappingContext>& Mapping : MappingsToRemove)
	{
		// This will remove the IMC from the EI subsystem and remove it from the InputMappings array
		ClientOnInputMappingRemoved(Mapping);
	}

	ensureMsgf(InputMappings.IsEmpty(), TEXT("Failed to empty the Verse added input mappings!"));
}

void UVerseReplicatedInputDataComponent::ShutdownInputComponent()
{
	// Removes any verse-added IMC assets from the subsystem, because the EI subsystem may still be active for our
	// player after this component is removed.
	if (VerseInputCVars::CVar_RemoveMappingsOnShutdownComp.GetValueOnAnyThread())
	{
		Client_RemoveInputMappingContexts();
	}

	Client_ReleaseLocalInput();
}

void UVerseReplicatedInputDataComponent::Client_ReleaseLocalInput()
{
	if (UCommonInputSubsystem* Subsystem = UCommonInputSubsystem::Get(LocalInputPlayer.Get()))
	{
		Subsystem->OnInputMethodChangedNative.RemoveAll(this);
	}

	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().RemoveAll(this);

	if (ScreenOrientationChangedHandle.IsValid())
	{
		FCoreDelegates::ApplicationReceivedScreenOrientationChangedNotificationDelegate.Remove(ScreenOrientationChangedHandle);
		ScreenOrientationChangedHandle.Reset();
	}

	// Clears out any bindings to our input component
	Client_ResetInputBindings();

	if (!InputComponent)
	{
		return;
	}

	if (APlayerController* PC = LocalInputController.Get())
	{
		PC->PopInputComponent(InputComponent);
	}
	else if (const UWorld* CurrentWorld = GetWorld())
	{
		// If we don't have a valid player controller on shutdown, ensure that we get removed
		// from all the current player controllers in the world
		for (FConstPlayerControllerIterator Iterator = CurrentWorld->GetPlayerControllerIterator(); Iterator; ++Iterator)
		{
			if (APlayerController* PCItr = Iterator->Get())
			{
				PCItr->PopInputComponent(InputComponent);
			}
		}
	}
	LocalInputController.Reset();

	// Actually delete the component
	InputComponent->MarkAsGarbage();
	InputComponent = nullptr;
}

bool UVerseReplicatedInputDataComponent::HasInputLocallyAvailable() const
{
	return GetNetMode() != NM_DedicatedServer && GetOwningPlayerController() != nullptr;
}
