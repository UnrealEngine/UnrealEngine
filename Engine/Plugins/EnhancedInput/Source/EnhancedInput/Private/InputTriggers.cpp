// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputTriggers.h"

#include "EnhancedInputModule.h"
#include "EnhancedPlayerInput.h"
#include "Misc/DataValidation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InputTriggers)

#define LOCTEXT_NAMESPACE "EnhancedInputTriggers"

namespace UE::Input
{
	FString LexToString(const ETriggerEvent TriggerEvent)
	{
		if (TriggerEvent == ETriggerEvent::None)
		{
			return TEXT("None");
		}

		FString Result = TEXT("");
#define TRIGGER_STATE(StatusFlag, DisplayName) if( EnumHasAllFlags(TriggerEvent, StatusFlag) ) Result += (FString(DisplayName) + TEXT("|"));
		TRIGGER_STATE(ETriggerEvent::Triggered, TEXT("Triggered"));
		TRIGGER_STATE(ETriggerEvent::Started, TEXT("Started"));
		TRIGGER_STATE(ETriggerEvent::Ongoing, TEXT("Ongoing"));
		TRIGGER_STATE(ETriggerEvent::Canceled, TEXT("Canceled"));
		TRIGGER_STATE(ETriggerEvent::Completed, TEXT("Completed"));
#undef TRIGGER_STATE

		Result.RemoveFromEnd(TEXT("|"));
		return Result;
	}

	static FString LexToString(const ETriggerState State)
	{
		switch (State)
		{
		case ETriggerState::Triggered: return TEXT("Triggered");
		case ETriggerState::Ongoing: return TEXT("Ongoing");
		case ETriggerState::None: return TEXT("None");
		}

		return TEXT("Invalid");
	}
}


// Abstract trigger bases
ETriggerState UInputTrigger::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	return IsActuated(ModifiedValue) ? ETriggerState::Triggered : ETriggerState::None;
};

void UInputTrigger::OnTriggerReinstanced(const UInputTrigger* OldTrigger)
{
	if (!OldTrigger)
	{
		return;
	}

	// The old trigger must be guaranteed to be the same class
	check(OldTrigger->GetClass() == GetClass());
	
	LastValue = OldTrigger->LastValue;
	ReceiveTriggerReinstanced(OldTrigger);
}

bool UInputTrigger::IsSupportedTriggerEvent(const ETriggerEventsSupported SupportedEvents, const ETriggerEvent Event)
{
	if(SupportedEvents == ETriggerEventsSupported::All)
	{
		return true;
	}
	else if(SupportedEvents == ETriggerEventsSupported::None)
	{
		return false;
	}
	
	// Check the bitmask of SupportedEvent types for each ETriggerEvent
	switch (Event)
	{
	case ETriggerEvent::Started:
		return EnumHasAnyFlags(SupportedEvents, ETriggerEventsSupported::Uninterruptible | ETriggerEventsSupported::Ongoing);
	case ETriggerEvent::Ongoing:
		return EnumHasAnyFlags(SupportedEvents, ETriggerEventsSupported::Uninterruptible | ETriggerEventsSupported::Ongoing);
	case ETriggerEvent::Canceled:
		return EnumHasAnyFlags(SupportedEvents, ETriggerEventsSupported::Ongoing);
	// Triggered can happen from Instant, Overtime, or Cancelable trigger events.
	case ETriggerEvent::Triggered:
		return EnumHasAnyFlags(SupportedEvents, (ETriggerEventsSupported::Instant | ETriggerEventsSupported::Uninterruptible | ETriggerEventsSupported::Ongoing));
		// Completed is supported by every UInputTrigger
	case ETriggerEvent::Completed:
		return EnumHasAnyFlags(SupportedEvents, ETriggerEventsSupported::All);
	case ETriggerEvent::None:
	default:
		return false;
	}	
}

ETriggerState UInputTriggerTimedBase::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	ETriggerState State = ETriggerState::None;

	// Transition to Ongoing on actuation. Update the held duration.
	if (IsActuated(ModifiedValue))
	{
		State = ETriggerState::Ongoing;
		HeldDuration = CalculateHeldDuration(PlayerInput, DeltaTime);
	}
	else
	{
		// Reset duration
		HeldDuration = 0.0f;
	}

	return State;
}

void UInputTriggerTimedBase::ReceiveTriggerReinstanced_Implementation(const UInputTrigger* OldTrigger)
{
	if (const UInputTriggerTimedBase* OldTimed = CastChecked<UInputTriggerTimedBase>(OldTrigger))
	{
		HeldDuration = OldTimed->HeldDuration;
	}
}

float UInputTriggerTimedBase::CalculateHeldDuration(const UEnhancedPlayerInput* const PlayerInput, const float DeltaTime) const
{
	// We may not have a PlayerInput object during automation tests, so default to 1.0f if we don't have one.
	// This will mean that TimeDilation has no effect.
	const float TimeDilation = PlayerInput ? PlayerInput->GetEffectiveTimeDilation() : 1.0f;
	
	// Calculates the new held duration, applying time dilation if desired
	return HeldDuration + (!bAffectedByTimeDilation ? DeltaTime : DeltaTime * TimeDilation);
}


// Implementations

ETriggerState UInputTriggerDown::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Triggered on down.
	return IsActuated(ModifiedValue) ? ETriggerState::Triggered : ETriggerState::None;
}

ETriggerState UInputTriggerPressed::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Triggered on transition to actuated.
	return IsActuated(ModifiedValue) && !IsActuated(LastValue) ? ETriggerState::Triggered : ETriggerState::None;
}

ETriggerState UInputTriggerReleased::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Ongoing on hold
	if (IsActuated(ModifiedValue))
	{
		return ETriggerState::Ongoing;
	}

	// Triggered on release
	if (IsActuated(LastValue))
	{
		return ETriggerState::Triggered;
	}

	return ETriggerState::None;
}

ETriggerState UInputTriggerHold::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Update HeldDuration and derive base state
	ETriggerState State = Super::UpdateState_Implementation(PlayerInput, ModifiedValue, DeltaTime);

	// Trigger when HeldDuration reaches the threshold
	bool bIsFirstTrigger = !bTriggered;
	bTriggered = HeldDuration >= HoldTimeThreshold;
	if (bTriggered)
	{
		return (bIsFirstTrigger || !bIsOneShot) ? ETriggerState::Triggered : ETriggerState::None;
	}

	return State;
}

void UInputTriggerHold::ReceiveTriggerReinstanced_Implementation(const UInputTrigger* OldTrigger)
{
	Super::ReceiveTriggerReinstanced_Implementation(OldTrigger);
	
	if (const UInputTriggerHold* OldHold = CastChecked<UInputTriggerHold>(OldTrigger))
	{
		bTriggered = OldHold->bTriggered;
	}
}

ETriggerState UInputTriggerHoldAndRelease::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Evaluate the updated held duration prior to calling Super to update the held timer
	// This stops us failing to trigger if the input is released on the threshold frame due to HeldDuration being 0.
	const float TickHeldDuration = CalculateHeldDuration(PlayerInput, DeltaTime);

	// Update HeldDuration and derive base state
	ETriggerState State = Super::UpdateState_Implementation(PlayerInput, ModifiedValue, DeltaTime);

	// Trigger if we've passed the threshold and released
	if (TickHeldDuration >= HoldTimeThreshold && State == ETriggerState::None)
	{
		State = ETriggerState::Triggered;
	}

	return State;
}

ETriggerState UInputTriggerTap::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	float LastHeldDuration = HeldDuration;

	// Updates HeldDuration
	ETriggerState State = Super::UpdateState_Implementation(PlayerInput, ModifiedValue, DeltaTime);

	// Only trigger if pressed then released quickly enough
	if (IsActuated(LastValue) && State == ETriggerState::None && LastHeldDuration < TapReleaseTimeThreshold)
	{
		State = ETriggerState::Triggered;
	}
	else if (HeldDuration >= TapReleaseTimeThreshold)
	{
		// Once we pass the threshold halt all triggering until released
		State = ETriggerState::None;
	}

	return State;
}

UInputTriggerRepeatedTap::UInputTriggerRepeatedTap()
{
	// Without always-tick, UEnhancedPlayerInput::ProcessActionMappingEvent skips evaluation on frames where the key
	// has no event. This would cause the "cancelled" event to fire any time you aren't pressing
	// the button. We want a consistent "Ongoing" trigger while you are within the possible repeat
	// timing window, so we will always tick this trigger.
	bShouldAlwaysTick = true;
}

ETriggerState UInputTriggerRepeatedTap::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Returns None while the key is up and Ongoing while it is held, updating HeldDuration.
	const ETriggerState BaseState = Super::UpdateState_Implementation(PlayerInput, ModifiedValue, DeltaTime);

	const bool bIsActuated = BaseState == ETriggerState::Ongoing;
	const bool bIsPressEdge = bIsActuated && !IsActuated(LastValue);
	const double CurrentTime = FPlatformTime::Seconds();
	
	// If the last press has gone over the repeat delay count, reset our tap counter
	if (!TapStartTimes.IsEmpty() && CurrentTime - TapStartTimes.Last() > RepeatDelay)
	{
		TapStartTimes.Reset();
	}

	// Holding past the single-tap threshold disqualifies any further taps, reset
	if (bIsActuated && HeldDuration >= TapReleaseTimeThreshold)
	{
		TapStartTimes.Reset();
		return ETriggerState::None;
	}

	if (bIsPressEdge)
	{
		TapStartTimes.Add(CurrentTime);
		if (TapStartTimes.Num() >= NumberOfTapsWhichTriggerRepeat)
		{
			// Fire on the press that completes the sequence and resets
			TapStartTimes.Reset();
			return ETriggerState::Triggered;
		}
	}

	// Return ongoing if we have a valid pending tap count
	return TapStartTimes.IsEmpty() ? ETriggerState::None : ETriggerState::Ongoing;
}

FString UInputTriggerRepeatedTap::GetDebugState() const
{
	return FString::Printf(TEXT("Repeated Taps:%d/%d"), TapStartTimes.Num(), NumberOfTapsWhichTriggerRepeat);
}

void UInputTriggerPulse::ReceiveTriggerReinstanced_Implementation(const UInputTrigger* OldTrigger)
{
	Super::ReceiveTriggerReinstanced_Implementation(OldTrigger);
	
	if (const UInputTriggerPulse* OldPulse = CastChecked<UInputTriggerPulse>(OldTrigger))
	{
		TriggerCount = OldPulse->TriggerCount;
	}
}

ETriggerState UInputTriggerPulse::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Update HeldDuration and derive base state
	ETriggerState State = Super::UpdateState_Implementation(PlayerInput, ModifiedValue, DeltaTime);

	if (State == ETriggerState::Ongoing)
	{
		// If the repeat count limit has not been reached
		if (TriggerLimit == 0 || TriggerCount < TriggerLimit)
		{
			// Trigger when HeldDuration exceeds the interval threshold, optionally trigger on initial actuation
			if (HeldDuration > (Interval * static_cast<float>(bTriggerOnStart ? TriggerCount : TriggerCount + 1)))
			{
				++TriggerCount;
				State = ETriggerState::Triggered;
			}
		}
		else
		{
			State = ETriggerState::None;
		}
	}
	else
	{
		// Reset repeat count
		TriggerCount = 0;
	}

	return State;
}

#if WITH_EDITOR
EDataValidationResult UInputTriggerChordAction::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);
	
	// You can't evaluate the combo if there are no combo steps!
	if (!ChordAction)
	{
		Result = EDataValidationResult::Invalid;
		Context.AddError(LOCTEXT("NullChordedAction", "A valid action is required for the Chorded Action input trigger!"));
	}

	return Result;
}
#endif

ETriggerState UInputTriggerChordAction::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// Inherit state from the chorded action
	const FInputActionInstance* EventData = PlayerInput->FindActionInstanceData(ChordAction);
	return EventData ? EventData->GetEvaluatedActionTriggerState() : ETriggerState::None;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
#if WITH_EDITOR
EDataValidationResult UInputTriggerCombo::IsDataValid(FDataValidationContext& Context) const
{
	Super::IsDataValid(Context);

	Context.AddError(LOCTEXT("ComboTriggerRemoved", "The input combo trigger has been removed and never triggers. Remove it from this asset."));
	return EDataValidationResult::Invalid;
}
#endif

ETriggerState UInputTriggerCombo::UpdateState_Implementation(const UEnhancedPlayerInput* PlayerInput, FInputActionValue ModifiedValue, float DeltaTime)
{
	// The runtime copy of a trigger is not outered to its asset, so there is no asset name to report here.
	static bool bHasWarned = false;
	if (!bHasWarned)
	{
		bHasWarned = true;
		UE_LOGF(LogEnhancedInput, Warning, "An input action or key mapping still has a combo trigger. The combo trigger has been removed and never triggers, so that action does not fire. Run data validation on your input actions and mapping contexts to find it.");
	}

	return ETriggerState::None;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
