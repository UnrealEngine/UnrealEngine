// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EnhancedPlayerInput.h"
#include "EnhancedPlayerInputAsyncMirror.h"
#include "InputCoreTypes.h"

#include "InputSimulatedKeyForwardingTest.generated.h"

/** Async mirror that records the key events it receives, so tests can see what forwarding delivered. */
UCLASS(Transient, hidedropdown, NotBlueprintable, NotBlueprintType)
class UInputTestAsyncMirrorPlayerInput : public UEnhancedPlayerInput, public IEnhancedPlayerInputAsyncMirror
{
	GENERATED_BODY()

public:
	struct FReceivedKeyEvent
	{
		FKey Key;
		EInputEvent Event = IE_MAX;
		bool bIsSimulated = false;
	};

	TArray<FReceivedKeyEvent> ReceivedKeyEvents;

	virtual bool InputKey(const FInputKeyEventArgs& Params) override
	{
		ReceivedKeyEvents.Add({ Params.Key, Params.Event, Params.IsSimulatedInput() });
		return Super::InputKey(Params);
	}

protected:
	virtual TMap<TObjectPtr<const UInputAction>, FInjectedInput>& GetContinuousInjectionStorage() override
	{
		return ContinuousInjections;
	}

private:
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputAction>, FInjectedInput> ContinuousInjections;
};
