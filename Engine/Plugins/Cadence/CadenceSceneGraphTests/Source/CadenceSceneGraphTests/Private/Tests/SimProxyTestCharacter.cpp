// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SimProxyTestCharacter.h"

#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimProxyTestCharacter)

bool UCadenceSimProxyTestMovement::bLeaveCapsuleToUpdates = true;

UCadenceSimProxyTestMovement::UCadenceSimProxyTestMovement()
{
	NetworkSmoothingMode = ENetworkSmoothingMode::Linear;
	DefaultLandMovementMode = MOVE_Flying;
	NavAgentProps.bCanCrouch = true;
}

void UCadenceSimProxyTestMovement::ServerPlace(const FVector& Location, const FRotator& Rotation, const FVector& InVelocity)
{
	if (CharacterOwner != nullptr && GetWorld() != nullptr)
	{
		CharacterOwner->SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
		Velocity = InVelocity;
		UpdateComponentVelocity();
		/** Nothing possesses the character, so no move of the component's own stamps the transform; linear smoothing interpolates over the stamps' spacing. */
		ServerLastTransformUpdateTimeStamp = static_cast<float>(GetWorld()->GetTimeSeconds());
	}
}

void UCadenceSimProxyTestMovement::ServerSetCrouched(bool bCrouched, bool bKeepBase)
{
	if (CharacterOwner != nullptr && GetWorld() != nullptr)
	{
		bCrouchMaintainsBaseLocation = bKeepBase;
		bWantsToCrouch = bCrouched;
		if (bCrouched)
		{
			Crouch(false);
		}
		else
		{
			UnCrouch(false);
		}
		ServerLastTransformUpdateTimeStamp = static_cast<float>(GetWorld()->GetTimeSeconds());
	}
}

/** The test character flies, which the engine does not crouch in. */
bool UCadenceSimProxyTestMovement::CanCrouchInCurrentState() const
{
	return CanEverCrouch();
}

void UCadenceSimProxyTestMovement::SimulateMovement(float DeltaTime)
{
	if (!bLeaveCapsuleToUpdates)
	{
		Super::SimulateMovement(DeltaTime);
		return;
	}
	if (bNetworkMovementModeChanged && CharacterOwner != nullptr)
	{
		ApplyNetworkMovementMode(CharacterOwner->GetReplicatedMovementMode());
		bNetworkMovementModeChanged = false;
	}
	UpdateComponentVelocity();
	bNetworkUpdateReceived = false;
	bJustTeleported = false;
}

ACadenceSimProxyTestCharacter::ACadenceSimProxyTestCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UCadenceSimProxyTestMovement>(ACharacter::CharacterMovementComponentName))
{
}
