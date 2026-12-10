// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseInputReplicatedDataComponent.h"
#include "Input.available_input_devices.gen.ipp"

#include "Algo/Accumulate.h"
#include "Application/SlateApplicationBase.h"
#include "Assets/AssetTypes.h"
#include "CadencePlayerInput.h"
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
#include "Framework/Application/SlateApplication.h"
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
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "Player/VersePlayer.h"
#include "SpatialMath/Vector3.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "VerseEvent.h"
#include "VerseInputEvents.h"
#include "VerseInputLogging.h"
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
	TAutoConsoleVariable<bool> CVar_RemoveInputMappingRemovesUnheldMappings(TEXT("VerseInput.Rollback.RemoveInputMappingRemovesUnheldMappings"), true,
		TEXT("If true, RemoveInputMapping also removes a mapping Verse did not add, such as one the game applies by default."));
}

namespace VerseInputReplicatedDataComponent_Internal
{
	// How often a client polls for the owning controller of a component that has none yet. Another player's component
	// never gets one there; the local player's own component gets it once the controller reference replicates.
	static constexpr float OwningControllerPollSeconds = 0.25f;

	static FTickFunction* GetVersePrePhysicsTickFunction(UWorld* World)
	{
		UWorldExecutionSubsystem* Execution = World ? World->GetSubsystem<UWorldExecutionSubsystem>() : nullptr;
		return Execution ? Execution->GetPrePhysicsTickFunction() : nullptr;
	}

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
		if (ViewportClient && ViewportClient->GetUseMouseForTouch())
		{
			return true;
		}

		// Client builds fake touch through Slate instead (e.g. UEFN Mobile Session, -faketouches, -simmobile).
		// Read the raw flag: IsFakingTouchEvents() drops out while CommonInput holds faking off for gamepad or KBM.
		return FSlateApplication::IsInitialized() && FSlateApplication::Get().GetIsFakeTouch();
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
		// RemoveInputMapping still turns off a mapping Verse did not add, such as one the game applies by default.
		// Server listeners only hear about mappings Verse made active, so they are not told.
		if (InputMapping && Hold == EMappingHold::Legacy && VerseInputCVars::CVar_RemoveInputMappingRemovesUnheldMappings.GetValueOnGameThread())
		{
			RemoveMappingContextFromVerse(InputMapping);
		}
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

UVerseInputEventsBase* UVerseReplicatedInputDataComponent::FindCurrentInputEvents(const UInputAction* InputAction)
{
	const TObjectPtr<UObject>* InputEventsPtr = InputAction ? InputEventMap.Find(InputAction) : nullptr;
	return InputEventsPtr ? Cast<UVerseInputEventsBase>(InputEventsPtr->Get()) : nullptr;
}

void UVerseReplicatedInputDataComponent::Server_UpdateCurrentInputEvents()
{
	TArray<FVerseCurrentInputEvents> Current;
	Current.Reserve(InputEventMap.Num());
	for (const TPair<TObjectPtr<const UInputAction>, TObjectPtr<UObject>>& Pair : InputEventMap)
	{
		const UVerseInputEventsBase* Events = Cast<UVerseInputEventsBase>(Pair.Value.Get());
		if (Pair.Key && Events && Events->GetSerial() != 0)
		{
			FVerseCurrentInputEvents& Entry = Current.AddDefaulted_GetRef();
			Entry.Action = FSoftObjectPath(Pair.Key.Get());
			Entry.Serial = Events->GetSerial();
		}
	}

	// The map has no order of its own, and a list that did not change must compare equal.
	Current.Sort([](const FVerseCurrentInputEvents& Left, const FVerseCurrentInputEvents& Right)
	{
		return Left.Serial < Right.Serial;
	});
	if (Current == CurrentInputEvents)
	{
		return;
	}

	CurrentInputEvents = MoveTemp(Current);
	MARK_PROPERTY_DIRTY_FROM_NAME(UVerseReplicatedInputDataComponent, CurrentInputEvents, this);

	// The owning actor can update rarely, and until the list arrives a client raises input through the previous input_events.
	if (AActor* Owner = GetOwner())
	{
		Owner->ForceNetUpdate();
	}
}

void UVerseReplicatedInputDataComponent::OnRep_CurrentInputEvents()
{
	ClientInputEventsSerialByAction.Reset();
}

uint32 UVerseReplicatedInputDataComponent::FindCurrentInputEventsSerial(const UInputAction* InputAction)
{
	if (!InputAction)
	{
		return 0;
	}

	if (const uint32* CachedSerial = ClientInputEventsSerialByAction.Find(InputAction))
	{
		return *CachedSerial;
	}

	const FSoftObjectPath ActionPath(InputAction);
	uint32 Serial = 0;
	if (ActionPath.IsValid())
	{
		for (const FVerseCurrentInputEvents& Current : CurrentInputEvents)
		{
			if (Current.Action == ActionPath)
			{
				Serial = Current.Serial;
				break;
			}
		}
	}
	ClientInputEventsSerialByAction.Add(InputAction, Serial);
	return Serial;
}

namespace VerseInputReplicatedDataComponent_Internal
{
	/** Rounds what every trigger and listener of a Verse-bound action reads on the owning client (VerseInput.QuantizeInput). A Boolean's value
	 *  is left as evaluated: its Verse value is X > 0.5, and Cadence's levels read the raw value. */
	FCadenceInputActionProcessor MakeQuantizeProcessor(const UInputAction& Action)
	{
		FCadenceInputActionProcessor Processor;
		if (Action.ValueType != EInputActionValueType::Boolean)
		{
			Processor.ProcessValue = [](const UInputAction&, const FInputActionValue& Value)
			{
				return FInputActionValue(Value.GetValueType(), UCadenceInputReplicationComponent::QuantizeInputValue(Value.Get<FVector>()));
			};
		}
		Processor.ProcessElapsedTime = [](const UInputAction&, float ElapsedTime)
		{
			return UCadenceInputReplicationComponent::QuantizeHoldTime(ElapsedTime);
		};
		return Processor;
	}
}

UCadencePlayerInput* UVerseReplicatedInputDataComponent::GetLocalCadencePlayerInput() const
{
	const APlayerController* PC = LocalInputController.Get();
	return PC ? Cast<UCadencePlayerInput>(PC->PlayerInput) : nullptr;
}

void UVerseReplicatedInputDataComponent::Client_ClearActionProcessorIfUnbound(UCadencePlayerInput& PlayerInput, const UInputAction* Action) const
{
	TArray<UVerseReplicatedInputDataComponent*> PlayerComponents;
	GetComponentsForController(LocalInputController.Get(), PlayerComponents);
	for (const UVerseReplicatedInputDataComponent* Other : PlayerComponents)
	{
		if (Other != this && Other->ClientInputActionBindingHandles.Contains(Action) && Other->GetLocalCadencePlayerInput() == &PlayerInput)
		{
			return;
		}
	}
	PlayerInput.ClearActionProcessor(Action);
}

void UVerseReplicatedInputDataComponent::Client_HandleInputEvent(const FInputActionInstance& Instance)
{
	const FVector InputValue = Instance.GetValue().ConvertToType(EInputActionValueType::Axis3D).Get<FVector>();

	// Signal any local Verse subscribers immediately, before the server RPC round-trip. input_events
	// carries <predicts>, so its events are dispatched here on the client too, through the client's copy
	// of the server's current input_events. InputMappingActionTriggered no-ops for any action the
	// client has no usable copy for.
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

	UVerseInputEventsBase* RegularEvents = FindCurrentInputEvents(InputAction);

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

	// The client reconciles its native bindings with InputActionBindingData when the array replicates.
	ActionsPendingBindingUpdate.Empty();
}

void UVerseReplicatedInputDataComponent::ReconcileInputBindings()
{
	// Desired bindings reach a client by replication; nothing binds native input with authority.
	const AActor* Owner = GetOwner();
	if (!InputComponent || !Owner || Owner->HasAuthority())
	{
		return;
	}

	TSet<const UInputAction*> ActionsToRemove;
	ActionsToRemove.Reserve(ClientInputActionBindingHandles.Num());
	for (const TPair<TObjectPtr<const UInputAction>, FVerseInputBoundInputActionData>& Binding : ClientInputActionBindingHandles)
	{
		ActionsToRemove.Add(Binding.Key.Get());
	}

	bool bChanged = false;
	for (const FVerseReplicatedInputBindingData& Binding : InputActionBindingData.GetBindings())
	{
		if (const UInputAction* Action = Binding.BoundAction.Get())
		{
			ActionsToRemove.Remove(Action);
			bChanged |= Client_HandleInputActionBindingChange(Action, static_cast<ETriggerEvent>(Binding.BoundEventTypesInt));
		}
	}
	for (const UInputAction* Action : ActionsToRemove)
	{
		bChanged |= Client_HandleInputActionBindingChange(Action, ETriggerEvent::None);
	}

	if (bChanged)
	{
		OnVerseInputActionsBoundInVerseChanged.Broadcast();
	}
}

TArray<UInputAction*> UVerseReplicatedInputDataComponent::Client_GetInputActionsBoundInVerse() const
{
	TArray<TObjectPtr<const UInputAction>> OutArray;
	ClientInputActionBindingHandles.GetKeys(OutArray);

	return TArray<UInputAction*> { OutArray };
}

bool UVerseReplicatedInputDataComponent::Client_HandleInputActionBindingChange(const UInputAction* Action, const ETriggerEvent UpdatedEvents)
{
	// Without an input component the owning controller is not known yet; InitializeInputComponent applies the bindings.
	if (!Action || !InputComponent)
	{
		return false;
	}

	const bool bWasBound = ClientInputActionBindingHandles.Contains(Action);
	FVerseInputBoundInputActionData& BindingData = ClientInputActionBindingHandles.FindOrAdd(Action);
	bool bChanged = false;

	for (int32 TriggerIndex = 0; TriggerIndex < 5; ++TriggerIndex)
	{
		ensure(BindingData.BoundHandles.IsValidIndex(TriggerIndex));

		const ETriggerEvent CurrentTrigger = static_cast<ETriggerEvent>(1 << TriggerIndex);
		
		// Sanity check to ensure that the cast to event trigger works, and also to catch 
		ensure(
			CurrentTrigger == ETriggerEvent::Triggered ||
			CurrentTrigger == ETriggerEvent::Started ||
			CurrentTrigger == ETriggerEvent::Ongoing ||
			CurrentTrigger == ETriggerEvent::Canceled ||
			CurrentTrigger == ETriggerEvent::Completed);

		uint32& Handle = BindingData.BoundHandles[TriggerIndex];
		const bool bShouldBind = EnumHasAllFlags(UpdatedEvents, CurrentTrigger);
		if (bShouldBind == (Handle != 0))
		{
			continue;
		}

		if (bShouldBind)
		{
			Handle = InputComponent->BindAction(Action, CurrentTrigger, this,
				&UVerseReplicatedInputDataComponent::Client_HandleInputEvent).GetHandle();
		}
		else
		{
			InputComponent->RemoveBindingByHandle(Handle);
			Handle = 0;
		}
		bChanged = true;
	}

	UE_LOGF(LogVerseInput, Verbose, "[%ls] Bound %ls to Verse for trigger events %d", *GetNameSafe(GetOwner()), *GetNameSafe(Action), static_cast<int32>(UpdatedEvents));

	// If there are no longer any events bound to this input action, we can remove any of them from our map entirely
	if (UpdatedEvents == ETriggerEvent::None)
	{
		// All the values in the BoundHandles array should have been unbound in the loop above 		
		ensureMsgf(Algo::Accumulate(BindingData.BoundHandles, 0u) == 0u, TEXT("Not all bound handles have been removed!"));
		
		ClientInputActionBindingHandles.Remove(Action);
		if (UCadencePlayerInput* PlayerInput = GetLocalCadencePlayerInput())
		{
			Client_ClearActionProcessorIfUnbound(*PlayerInput, Action);
		}
	}
	else if (!bWasBound)
	{
		if (UCadencePlayerInput* PlayerInput = GetLocalCadencePlayerInput())
		{
			PlayerInput->SetActionProcessor(Action, VerseInputReplicatedDataComponent_Internal::MakeQuantizeProcessor(*Action));
		}
	}

	return bChanged;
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
	bool bForwardingToSimulatedProxies = bHasAuthority && (!ServerQueuedSimulatedProxyInputs.IsEmpty() || !ServerRepeatedForwards.IsEmpty());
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
	if (bRegister)
	{
		// Registers the input frame tick.
		Super::RegisterComponentTickFunctions(bRegister);

		if (InputFrameTick.IsTickFunctionRegistered())
		{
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
		}

		// Unregisters the input frame tick and drops the replication state.
		Super::RegisterComponentTickFunctions(bRegister);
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
	// Every client: another player's copy of the component raises that player's forwarded input.
	DOREPLIFETIME_WITH_PARAMS_FAST(UVerseReplicatedInputDataComponent, CurrentInputEvents, Params);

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

	// Mappings and bindings received before the owning controller was known could not be applied then.
	const TArray<TObjectPtr<const UInputMappingContext>> MappingsToApply = InputMappings;
	for (const TObjectPtr<const UInputMappingContext>& Mapping : MappingsToApply)
	{
		ClientOnInputMappingAdded(Mapping);
	}

	ReconcileInputBindings();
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
	if (PrePhysicsTick && HasInputLocallyAvailable() && ShouldRaiseInputsOnServerFrame())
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
	
	InputEventMap.Empty();
	Server_UpdateCurrentInputEvents();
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

	AActor* Owner = GetOwner();
	const bool bHasAuthority = Owner && Owner->HasAuthority();

	// Server: the current input_events of the released actions.
	for (TMap<TObjectPtr<const UInputAction>, TObjectPtr<UObject>>::TIterator It = InputEventMap.CreateIterator(); It; ++It)
	{
		if (IsAssetUnderMountedPath(It.Key(), MountedAssetPath))
		{
			It.RemoveCurrent();
		}
	}
	if (bHasAuthority)
	{
		Server_UpdateCurrentInputEvents();
	}

	// Client: the released actions the serial cache keeps loaded. The list names them by path and stays as it is.
	for (TMap<TObjectPtr<const UInputAction>, uint32>::TIterator It = ClientInputEventsSerialByAction.CreateIterator(); It; ++It)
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
	if (bHasAuthority && InputActionBindingData.ArrayReplicationKey != PreviousBindingReplicationKey)
	{
		Owner->ForceNetUpdate();
	}
	ReconcileInputBindings();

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
	ServerRepeatedForwards.RemoveAll([MountedAssetPath](const FServerRepeatedForward& Repeat)
	{
		return IsAssetUnderMountedPath(Repeat.InputAction.ResolveObjectPtr(), MountedAssetPath);
	});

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
	// Native handles follow the desired binding array, which may already contain state newer than this RPC.
	ClientAggregatedInputMap.Reset();
	Client_RemoveInputMappingContexts();

	if (GetNetMode() != NM_DedicatedServer)
	{
		OnVerseInputStateReset.Broadcast();
	}
}

void UVerseReplicatedInputDataComponent::Client_ResetInputBindings()
{
	UE_LOGF(LogVerseInput, Log, "[%ls] Client_ResetInputBindings: clearing %d native action bindings; %d desired bindings retained",
		*GetNameSafe(GetOwner()),
		ClientInputActionBindingHandles.Num(),
		InputActionBindingData.GetBindings().Num());

	// Clear out the client side of input event bindings
	ClientAggregatedInputMap.Reset();

	if (UCadencePlayerInput* PlayerInput = GetLocalCadencePlayerInput())
	{
		for (const TPair<TObjectPtr<const UInputAction>, FVerseInputBoundInputActionData>& Bound : ClientInputActionBindingHandles)
		{
			Client_ClearActionProcessorIfUnbound(*PlayerInput, Bound.Key);
		}
	}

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
