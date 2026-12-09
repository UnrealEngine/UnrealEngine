// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputAction.h"
#include "InputActionValue.h"
#include "InputTriggers.h"

#include "CadenceInputActionInstance.generated.h"

/**
 * An action instance whose evaluated result Cadence writes directly, for record-and-replay and for firing
 * replicated input into bindings without a UEnhancedPlayerInput.
 *
 * Only the fields a binding reads are writable (value, trigger event, elapsed times). The private trigger
 * evaluation state of FInputActionInstance is left as constructed, so a write replays a result; it does not
 * rewind trigger evaluation.
 */
USTRUCT()
struct FCadenceInputActionInstance : public FInputActionInstance
{
	GENERATED_BODY()

	FCadenceInputActionInstance() = default;

	explicit FCadenceInputActionInstance(const UInputAction* InSourceAction)
		: FInputActionInstance(InSourceAction)
	{
	}

	explicit FCadenceInputActionInstance(const FInputActionInstance& InInstance)
		: FInputActionInstance(InInstance)
	{
	}

	/** The value as evaluated, regardless of EnhancedInput.bAlwaysGetRealValueFromActionInstanceData. */
	const FInputActionValue& GetRawValue() const
	{
		return Value;
	}

	void SetValue(const FInputActionValue& InValue)
	{
		Value = InValue;
	}

	void SetTriggerEvent(ETriggerEvent InTriggerEvent)
	{
		TriggerEvent = InTriggerEvent;
	}

	void SetElapsedTimes(float InElapsedProcessedTime, float InElapsedTriggeredTime)
	{
		ElapsedProcessedTime = InElapsedProcessedTime;
		ElapsedTriggeredTime = InElapsedTriggeredTime;
	}

	void SetLastTriggeredWorldTime(float InLastTriggeredWorldTime)
	{
		LastTriggeredWorldTime = InLastTriggeredWorldTime;
	}
};
