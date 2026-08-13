// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EnhancedPlayerInput.h"
#include "UObject/Interface.h"

#include "EnhancedPlayerInputAsyncMirror.generated.h"

#define UE_API ENHANCEDINPUT_API

class UEnhancedInputUserSettings;
class UInputAction;
struct FInputActionValue;

UINTERFACE(MinimalAPI, Experimental, meta = (CannotImplementInterfaceInBlueprint))
class UEnhancedPlayerInputAsyncMirror : public UInterface
{
	GENERATED_BODY()
};

/**
 * The contract for a player input that mirrors an authoritative local player's Enhanced Input
 * state so an async input listener can evaluate it off the game thread.
 *
 * Implement on a UEnhancedPlayerInput subclass so game-specific input processing (deadzones etc.) runs on the async lane too.
 */
class IEnhancedPlayerInputAsyncMirror
{
	GENERATED_BODY()

public:
	/**
	 * Re-apply the authoritative player input's applied mapping contexts (with priorities) and
	 * input mode, then rebuild control mappings against the given user settings, so this mirror
	 * resolves rebinds and input-mode filtering identically to the game-thread player input.
	 * Game thread, synchronized by the owning listener against the async evaluation.
	 */
	UE_EXPERIMENTAL(6.0, "Async player-input mirroring is experimental")
	UE_API virtual void MirrorFromAuthoritative(const UEnhancedPlayerInput* SourcePlayerInput, UEnhancedInputUserSettings* UserSettings);

	// TODO_BH: Better async input thread injection.
	// Right now if you inject input from enhanced input it wont make it here to phyics.
	// We could enforce that you have to call the physics input subsystem to do that if you want it too,
	// but this feels like a bug factory for users and is something I'd like to improve.

	UE_EXPERIMENTAL(6.0, "Async player-input mirroring is experimental")
	UE_API virtual void StartContinuousInjection(const UInputAction* Action, const FInputActionValue& Value);
	UE_EXPERIMENTAL(6.0, "Async player-input mirroring is experimental")
	UE_API virtual void StopContinuousInjection(const UInputAction* Action);

	/** Async evaluation thread, once per evaluation before ProcessInputStack, synchronized by the owning listener. */
	UE_EXPERIMENTAL(6.0, "Async player-input mirroring is experimental")
	UE_API virtual void ApplyContinuousInjections();

protected:

	/**
	 * The injected input data storage. Interfaces cannot hold UPROPERTY state, and the injected
	 * instanced modifiers/triggers (see FInjectedInput) must stay GC-reachable. so the
	 * implementing player input declares something like this:
	 * 
	 *   UPROPERTY(Transient) 
	 *   TMap<TObjectPtr<const UInputAction>, FInjectedInput> ContinuousInjections;
	 * 
	 * and returns it here.
	 */
	virtual TMap<TObjectPtr<const UInputAction>, FInjectedInput>& GetContinuousInjectionStorage() = 0;
};

#undef UE_API
