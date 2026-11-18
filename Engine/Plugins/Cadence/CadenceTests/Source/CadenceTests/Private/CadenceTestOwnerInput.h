// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "CadenceInputReplicationComponent.h"
#include "CadenceTestPawn.h"
#include "GameFramework/PlayerState.h"
#include "InputTriggers.h"
#include "CadenceTestOwnerInput.generated.h"

class UInputAction;

/** One input event the server raised to a player's listeners, and how Cadence raised it. */
struct FCadenceTestOwnerInputRaise
{
	TWeakObjectPtr<const UInputAction> Action;
	FVector Value = FVector::ZeroVector;
	ETriggerEvent Event = ETriggerEvent::None;
	/** Whether Cadence's scheduler made the raise (cadence.Input.ScheduleOwnerInput); false for the component's own raise. */
	bool bScheduled = false;
	ECadenceOwnerInputRaiseKind Kind = ECadenceOwnerInputRaiseKind::Whole;
};

/**
 * The owner input component with nothing behind it, on the player state as the Verse input component is: the owning client's copy takes
 * input events from a spec and sends them as the player's own input, the server's copy records every event raised to the player's
 * listeners and forwards the player's input to the other clients, and their copies hand it to Cadence as it arrives.
 */
UCLASS(NotPlaceable, Transient)
class UCadenceTestOwnerInputComponent : public UCadenceInputReplicationComponent
{
	GENERATED_BODY()

public:
	UCadenceTestOwnerInputComponent();

	/** An Axis3D action whose value is a position while pressed and zero otherwise, stably named so it can be sent by reference. */
	static const UInputAction* GetPointerAction();

	/** Client: one input event of the local player, as the input stack reports it. */
	void ClientReportInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime);

	/** Client: sends what was reported, and what the server has not acknowledged, to the server. */
	void ClientSend();

	/** Server: every event raised to the player's listeners, in order. */
	TArray<FCadenceTestOwnerInputRaise> ServerRaises;

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void InputMappingActionTriggered(const UInputAction* InputAction, const FVector InputValue, ETriggerEvent TriggerEvent, float ElapsedTime) override;
};

/** A player state that carries UCadenceTestOwnerInputComponent on the server and on every client. */
UCLASS(NotPlaceable, Transient)
class ACadenceTestOwnerInputPlayerState : public APlayerState
{
	GENERATED_BODY()

public:
	ACadenceTestOwnerInputPlayerState();

	UPROPERTY(Transient)
	TObjectPtr<UCadenceTestOwnerInputComponent> OwnerInput;
};

/** ACadenceTestGameMode with ACadenceTestOwnerInputPlayerState for every player. */
UCLASS(NotPlaceable, Transient)
class ACadenceTestOwnerInputGameMode : public ACadenceTestGameMode
{
	GENERATED_BODY()

public:
	ACadenceTestOwnerInputGameMode();
};
