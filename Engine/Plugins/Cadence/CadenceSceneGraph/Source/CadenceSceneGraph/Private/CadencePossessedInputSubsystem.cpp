// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadencePossessedInputSubsystem.h"
#include "CadenceSceneGraphMemory.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "InputAction.h"
#include "IVersePredictsModule.h"
#include "Player/VersePlayer.h"
#include "PossessableComponent.h"
#include "SpatialMath/Vector3.h"
#include "UObject/UObjectHash.h"
#include "VerseEvent.h"
#include "VerseInputEventsBase.h"
#include "VerseValue.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadencePossessedInputSubsystem)

namespace UE::CadenceSceneGraph::Private
{
	/** The input_events payload VerseInput builds for its own events: (player, value) or (player, value, elapsed). */
	static FVerseValue MakeVerseValueForInput(verse::player* Player, const UInputAction* InputAction, const FVector& InputValue, const float ElapsedTime = -1.0f)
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

	/** Signal the event of Events that TriggerEvent maps to, as VerseInput does for player_input. */
	static void SignalInputEvent(const UVerseInputEventsBase& Events, verse::player* Player, const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime)
	{
		switch (TriggerEvent)
		{
		case ETriggerEvent::Triggered:
			if (verse::subscribable_event_intrnl* Event = Events.GetActivationTriggeredEvent())
			{
				Event->Signal(MakeVerseValueForInput(Player, InputAction, InputValue));
			}
			break;

		case ETriggerEvent::Canceled:
			if (verse::subscribable_event_intrnl* Event = Events.GetActivationCanceledEvent())
			{
				Event->Signal(MakeVerseValueForInput(Player, InputAction, InputValue, ElapsedTime));
			}
			break;

		case ETriggerEvent::Started:
			if (verse::subscribable_event_intrnl* Event = Events.GetDetectionBeginEvent())
			{
				Event->Signal(MakeVerseValueForInput(Player, InputAction, InputValue));
			}
			break;

		case ETriggerEvent::Ongoing:
			if (verse::subscribable_event_intrnl* Event = Events.GetDetectionOngoingEvent())
			{
				Event->Signal(MakeVerseValueForInput(Player, InputAction, InputValue, ElapsedTime));
			}
			break;

		case ETriggerEvent::Completed:
			if (verse::subscribable_event_intrnl* Event = Events.GetDetectionEndEvent())
			{
				verse::tuple<TNonNullPtr<verse::player>, double> Result(Player, ElapsedTime);
				Event->Signal(FVerseValue(Result));
			}
			break;

		default:
			break;
		}
	}

	/** VerseInput's input_events class, defined privately there; found by the UClass name its VNI registration gives it (Input_input_events). */
	static UClass* FindInputEventsClass()
	{
		static TWeakObjectPtr<UClass> Cached;
		if (UClass* Class = Cached.Get())
		{
			return Class;
		}

		TArray<UClass*> Derived;
		GetDerivedClasses(UVerseInputEventsBase::StaticClass(), Derived, /*bRecursive*/ true);
		for (UClass* Class : Derived)
		{
			if (!Class->HasAnyClassFlags(CLASS_Abstract) && Class->GetFName() == TEXT("Input_input_events"))
			{
				Cached = Class;
				return Class;
			}
		}

		return nullptr;
	}
}

void UCadencePossessedInputReceiver::BindHostAction(const UInputAction* Action)
{
	if (Action == nullptr || BoundActions.Contains(Action))
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	BoundActions.Add(Action);

	static const ETriggerEvent TriggerEvents[] = {
		ETriggerEvent::Started,
		ETriggerEvent::Ongoing,
		ETriggerEvent::Triggered,
		ETriggerEvent::Canceled,
		ETriggerEvent::Completed,
	};
	for (const ETriggerEvent TriggerEvent : TriggerEvents)
	{
		BindAction(Action, TriggerEvent, this, &UCadencePossessedInputReceiver::HandleInput);
	}
}

void UCadencePossessedInputReceiver::HandleInput(const FInputActionInstance& Instance)
{
	const UWorld* World = GetWorld();
	if (const UCadencePossessedInputSubsystem* Subsystem = World ? World->GetSubsystem<UCadencePossessedInputSubsystem>() : nullptr)
	{
		Subsystem->SignalInput(Host.Get(), Instance);
	}
}

bool UCadencePossessedInputSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCadencePossessedInputSubsystem::Deinitialize()
{
	for (FCadencePossessedInputHost& Entry : Hosts)
	{
		ReleaseReceiver(Entry);
	}
	Hosts.Empty();

	Super::Deinitialize();
}

bool UCadencePossessedInputSubsystem::IsTickable() const
{
	return !Hosts.IsEmpty();
}

void UCadencePossessedInputSubsystem::Tick(float DeltaTime)
{
	/** Polled because a client learns of a possession change only through the replicated Agent, which has no change notification here. */
	for (int32 Index = Hosts.Num() - 1; Index >= 0; --Index)
	{
		if (!Hosts[Index].Host.IsValid())
		{
			ReleaseReceiver(Hosts[Index]);
			Hosts.RemoveAtSwap(Index);
			continue;
		}
		SyncReceiver(Hosts[Index]);
	}
}

TStatId UCadencePossessedInputSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCadencePossessedInputSubsystem, STATGROUP_Tickables);
}

UVerseInputEventsBase* UCadencePossessedInputSubsystem::FindEvents(const UObject* Host, const UInputAction* Action) const
{
	const FCadencePossessedInputHost* Entry = FindHost(Host);
	const TObjectPtr<UVerseInputEventsBase>* Events = Entry ? Entry->Events.Find(Action) : nullptr;
	return Events ? Events->Get() : nullptr;
}

const UVerseInputEventsBase* UCadencePossessedInputSubsystem::FindEventsToSignal(const UObject* Host, const UInputAction* Action) const
{
	const UVerseInputEventsBase* Events = FindEvents(Host, Action);
	if (Events && GetWorld()->IsNetMode(NM_Client) && !VersePredicts().IsBoundClientObjectUsable(Events))
	{
		return nullptr;
	}
	return Events;
}

void UCadencePossessedInputSubsystem::AddEvents(UObject* Host, const UInputAction* Action, UVerseInputEventsBase* Events)
{
	if (Host == nullptr || Action == nullptr || Events == nullptr)
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	FCadencePossessedInputHost& Entry = FindOrAddHost(Host);
	Entry.Events.Add(Action, Events);
	SyncReceiver(Entry);
}

UVerseInputEventsBase* UCadencePossessedInputSubsystem::GetOrCreateClientEvents(UObject* Host, const UInputAction* Action)
{
	if (UVerseInputEventsBase* Existing = FindEvents(Host, Action))
	{
		return Existing;
	}

	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	UClass* EventsClass = UE::CadenceSceneGraph::Private::FindInputEventsClass();
	if (Host == nullptr || Action == nullptr || !ensureMsgf(EventsClass, TEXT("VerseInput's input_events class was not found; possessed input cannot be predicted on this client.")))
	{
		return nullptr;
	}

	/** Raw NewObject: Predicts instantiates the <predicts> event fields when the handler resolves this, so initialized fields would be ones no subscriber is on. */
	UVerseInputEventsBase* NewEvents = NewObject<UVerseInputEventsBase>(Host, EventsClass);
	NewEvents->SetAssociatedInputAction(Action);
	AddEvents(Host, Action, NewEvents);
	return NewEvents;
}

void UCadencePossessedInputSubsystem::SignalInput(const UObject* Host, const FInputActionInstance& Instance) const
{
	const UInputAction* Action = Instance.GetSourceAction();
	const UVerseInputEventsBase* Events = FindEventsToSignal(Host, Action);
	if (Events == nullptr)
	{
		return;
	}

	/** The payload's player is non-null, and an agent that is not a player has no input to give. */
	verse::player* Player = nullptr;
	ResolvePossessingPlayer(Host, Player);
	if (Player == nullptr)
	{
		return;
	}

	const FVector InputValue = Instance.GetValue().ConvertToType(EInputActionValueType::Axis3D).Get<FVector>();
	UE::CadenceSceneGraph::Private::SignalInputEvent(*Events, Player, Action, InputValue, Instance.GetTriggerEvent(), Instance.GetElapsedTime());
}

APlayerState* UCadencePossessedInputSubsystem::ResolvePossessingPlayer(const UObject* Host, verse::player*& OutPlayer)
{
	OutPlayer = nullptr;

	const verse::component* HostComponent = Cast<verse::component>(Host);
	const verse::entity* Entity = HostComponent ? HostComponent->GetEntity() : nullptr;
	const verse::possessable_component* Possessable = Entity ? Entity->GetComponentByType<verse::possessable_component>() : nullptr;
	return Possessable ? Possessable->ResolvePossessingPlayerState(&OutPlayer) : nullptr;
}

FCadencePossessedInputHost* UCadencePossessedInputSubsystem::FindHost(const UObject* Host)
{
	return Hosts.FindByPredicate([Host](const FCadencePossessedInputHost& Entry) { return Entry.Host.Get() == Host; });
}

const FCadencePossessedInputHost* UCadencePossessedInputSubsystem::FindHost(const UObject* Host) const
{
	return Hosts.FindByPredicate([Host](const FCadencePossessedInputHost& Entry) { return Entry.Host.Get() == Host; });
}

FCadencePossessedInputHost& UCadencePossessedInputSubsystem::FindOrAddHost(UObject* Host)
{
	if (FCadencePossessedInputHost* Existing = FindHost(Host))
	{
		return *Existing;
	}

	LLM_SCOPE_BYTAG(Cadence_SceneGraph);
	FCadencePossessedInputHost& Entry = Hosts.AddDefaulted_GetRef();
	Entry.Host = Host;
	return Entry;
}

void UCadencePossessedInputSubsystem::SyncReceiver(FCadencePossessedInputHost& Entry)
{
	verse::player* Player = nullptr;
	APlayerState* Source = ResolvePossessingPlayer(Entry.Host.Get(), Player);

	/** A component's owner is fixed by its outer, so a new possessor gets a new receiver. */
	if (Entry.Receiver != nullptr && (Source == nullptr || Entry.Receiver->GetOwner() != Source))
	{
		ReleaseReceiver(Entry);
	}
	if (Source == nullptr)
	{
		return;
	}

	if (Entry.Receiver == nullptr)
	{
		LLM_SCOPE_BYTAG(Cadence_SceneGraph);
		Entry.Receiver = NewObject<UCadencePossessedInputReceiver>(Source, NAME_None, RF_Transient);
		Entry.Receiver->Host = Entry.Host;
		Entry.Receiver->RegisterComponent();
	}

	for (const TPair<TObjectPtr<const UInputAction>, TObjectPtr<UVerseInputEventsBase>>& Pair : Entry.Events)
	{
		Entry.Receiver->BindHostAction(Pair.Key);
	}

	/** The machine that owns the player processes its input itself, so there the receiver joins the controller's input stack and the input recorder sees it. */
	APlayerController* LocalController = Source->GetPlayerController();
	if (LocalController != nullptr && !LocalController->IsLocalController())
	{
		LocalController = nullptr;
	}
	if (Entry.PushedController.Get() != LocalController)
	{
		if (APlayerController* Previous = Entry.PushedController.Get())
		{
			Previous->PopInputComponent(Entry.Receiver);
		}
		if (LocalController != nullptr)
		{
			LocalController->PushInputComponent(Entry.Receiver);
		}
		Entry.PushedController = LocalController;
	}
}

void UCadencePossessedInputSubsystem::ReleaseReceiver(FCadencePossessedInputHost& Entry)
{
	if (Entry.Receiver == nullptr)
	{
		return;
	}

	if (APlayerController* Pushed = Entry.PushedController.Get())
	{
		Pushed->PopInputComponent(Entry.Receiver);
	}
	Entry.PushedController = nullptr;

	if (IsValid(Entry.Receiver))
	{
		Entry.Receiver->DestroyComponent();
	}
	Entry.Receiver = nullptr;
}
