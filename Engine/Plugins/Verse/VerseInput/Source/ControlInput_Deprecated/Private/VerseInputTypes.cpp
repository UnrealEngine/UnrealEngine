// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseInputTypes.h"

#include "Assets/AssetTypes.h"
#include "GameFramework/PlayerController.h"
#include "VerseEvent.h"
#include "VerseRuntimeType.h"
#include "VerseValue.h"
#include "VerseInputLogging.h"
#include "SpatialMath/Vector3.h"
#include "Utils/ContentScopeRepository.h"
#include "EntityVerseEngineSubsystem.h"
#include "Player/VersePlayer.h"
#include "Engine/World.h"
#include "InputMappingContext.h"

#include "ControlInput.input_events.gen.ipp"
#include "ControlInput.input_events_base.gen.ipp"
#include "ControlInput.player_input_base.gen.ipp"
#include "ControlInput.player_input.gen.ipp"
#include "ControlInput_Deprecated.ControlInput.gen.ipp"
#include "VerseInputFunctionLibrary.h"

namespace verse
{

INPUT_EVENTS_VNI_ALT_IMPL()

// Returns true if the given listenable has any subscribers
static bool DoesEventHaveAnySubscribers(const TVal<TInterfaceInstance<verse::listenable>>& ListenableEvent)
{
	if (const subscribable_event_intrnl* EventData = Cast<subscribable_event_intrnl>(ListenableEvent.Get().GetObject().Get()))
	{
		return EventData->GetSubscriptionCount() > 0;
	}
	return false;
}

verse::subscribable_event_intrnl* input_events_vni_alt::GetActivationTriggeredEvent() const
{
	return Cast<verse::subscribable_event_intrnl>(ActivationTriggeredEvent.Get().GetObject().Get());
}

verse::subscribable_event_intrnl* input_events_vni_alt::GetActivationCanceledEvent() const
{
	return Cast<verse::subscribable_event_intrnl>(ActivationCanceledEvent.Get().GetObject().Get());
}

verse::subscribable_event_intrnl* input_events_vni_alt::GetDetectionBeginEvent() const
{
	return Cast<verse::subscribable_event_intrnl>(DetectionBeginEvent.Get().GetObject().Get());
}

verse::subscribable_event_intrnl* input_events_vni_alt::GetDetectionOngoingEvent() const
{
	return Cast<verse::subscribable_event_intrnl>(DetectionOngoingEvent.Get().GetObject().Get());
}

verse::subscribable_event_intrnl* input_events_vni_alt::GetDetectionEndEvent() const
{
	return Cast<verse::subscribable_event_intrnl>(DetectionEndEvent.Get().GetObject().Get());
}

ETriggerEvent input_events_vni_alt::GetTriggerEventMask() const
{
	ETriggerEvent OutEventMask = ETriggerEvent::None;
	
	if (DoesEventHaveAnySubscribers(ActivationTriggeredEvent))
	{
		OutEventMask |= ETriggerEvent::Triggered;
	}

	if (DoesEventHaveAnySubscribers(ActivationCanceledEvent))
	{
		OutEventMask |= ETriggerEvent::Canceled;
	}

	if (DoesEventHaveAnySubscribers(DetectionBeginEvent))
	{
		OutEventMask |= ETriggerEvent::Started;
	}

	if (DoesEventHaveAnySubscribers(DetectionOngoingEvent))
	{
		OutEventMask |= ETriggerEvent::Ongoing;
	}

	if (DoesEventHaveAnySubscribers(DetectionEndEvent))
	{
		OutEventMask |= ETriggerEvent::Completed;
	}
	
	return OutEventMask;
}

PLAYER_INPUT_VNI_ALT_IMPL()

// Note: This function will be running on the server. Input only exists on the client, so we need to replicate
// what input mappings the verse code wants down to the client.

// Verse API
void player_input_vni_alt::AddInputMapping(TNonNullPtr<verse::input_mapping> InputMapping)
{
	// TODO: We could buffer these calls in a command queue on the server and only send them once per-frame

	// Call this RPC which will run on the client, and actually let the client know to add this IMC
	// Note: We don't support setting priority directly from verse right now, this will default to CVar_InputMappingDefaultPriority. 
	AddMappingContextFromVerse(InputMapping->Get<UInputMappingContext>()/*, Priority*/);
}

void player_input_vni_alt::RemoveInputMapping(TNonNullPtr<verse::input_mapping> InputMapping)
{
	// TODO: We could buffer these calls in a command queue on the server and only send them once per-frame

	// Call this RPC which will run on the client, and actually let the client know to remove this IMC
	RemoveMappingContextFromVerse(InputMapping->Get<UInputMappingContext>());
}

TNonNullPtr<verse::input_events_vni_alt> player_input_vni_alt::GetInputEvents(TNonNullPtr<verse::input_action> ActionToBind)
{
	UInputAction* NativeInputAction = ActionToBind.Get()->Get<UInputAction>();
	TNonNullPtr<verse::input_events_vni_alt> InputEvents = Cast<verse::input_events_vni_alt>(GetInputEvents_Internal(NativeInputAction));
	return { InputEvents };
}

UVerseInputEventsBase* player_input_vni_alt::GetInputEvents_Internal(const UInputAction* NativeInputAction)
{
	if (!NativeInputAction)
	{
		return nullptr;
	}
	
	// Take this opportunity to clear out any invalid entries
	TArray<TObjectPtr<const UInputAction>> ListToRemove;
	for (TPair<TObjectPtr<const UInputAction>, TObjectPtr<UObject>> const& Pair : InputEventMap)
	{
		if (!Pair.Key)
		{
			ListToRemove.Add(Pair.Key);
		}
	}
	for (TObjectPtr<const UInputAction> const& KeyToRemove : ListToRemove)
	{
		InputEventMap.Remove(KeyToRemove);
	}

	TObjectPtr<UObject>& RawInputEvents = InputEventMap.FindOrAdd(NativeInputAction);
	if (RawInputEvents.Get() == nullptr)
	{
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), this);
		TIfNoRuntimeError<TOptional<TNonNullPtr<verse::input_events_vni_alt>>> FunctionCallResult;
		switch (NativeInputAction->ValueType)
		{
		case EInputActionValueType::Boolean:
			FunctionCallResult = MakeLogicInputEvents(verse::FExecutionContext::GetActiveContext());
			break;
		case EInputActionValueType::Axis1D:
			FunctionCallResult = MakeFloatInputEvents(verse::FExecutionContext::GetActiveContext());
			break;
		// TODO: Vector2 spatial math API is not approved yet, so shove any 2D input actions into 3d for now because its approved.
		// We will need to change PlayerInput.native.verse to expose the vector 2 events when it gets approved, replacing "vector2" with whatever it is we need:
		//case EInputActionValueType::Axis2D:
			//FunctionCallResult = MakeVector2InputEvents(verse::FExecutionContext::GetActiveContext());
			//break;
		case EInputActionValueType::Axis2D:	
		case EInputActionValueType::Axis3D:
			FunctionCallResult = MakeVector3InputEvents(verse::FExecutionContext::GetActiveContext());
			break;
		default:
			ensureMsgf(false, TEXT("Unknown value type:%d"), EnumToUnderlyingType(NativeInputAction->ValueType));
			break;
		}
		ensure(FunctionCallResult.GetNativeCallResult() == EVerseNativeCallResult::Valid);
		TNonNullPtr<verse::input_events_vni_alt>* InputEventsPtr = FunctionCallResult->GetPtrOrNull();
		if (ensure(InputEventsPtr))
		{
			RawInputEvents = TObjectPtr<UObject>(InputEventsPtr->Get());
		}
	}
	
	// Call a function for handling the fact that a new listener binding has been made
	// so that we can check for what changes have been made to the subscriptions of it
	Server_HandleInputActionEventBindingChange(NativeInputAction);
	
	input_events_vni_alt* InputEvents = Cast<verse::input_events_vni_alt>(RawInputEvents.Get());
	check(InputEvents);
	return InputEvents;
}

namespace ControlInput
{
	TOptional<TNonNullPtr<verse::player_input_vni_alt>> GetPlayerInput(TNonNullPtr<verse::player> Player)
	{
		// TODO: Call into the new VerseInput module impl once we have it
		
		APlayerController* Controller = Player->GetPlayerController();
		if (Controller == nullptr)
		{
			return {};
		}

		// TODO: the player_input object should just be a member property on the verse::player class itself
		// because you will always want it...
		player_input_vni_alt* PlayerInput = Controller->GetComponentByClass<player_input_vni_alt>();
		if (PlayerInput == nullptr)
		{
			PlayerInput = NewObject<player_input_vni_alt>(Controller);
				
			Controller->AddReplicatedSubObject(PlayerInput);
			PlayerInput->RegisterComponent();
		}

		return { PlayerInput };
	}
	
	TNonNullPtr<verse::input_action> MakeInputAsset(TNonNullPtr<verse::input_action> Asset, verse::string const& Path)
	{
		return verse::Input::MakeInputAsset(Asset, Path);
	}
}	// namespace ControlInput
}	// namespace verse