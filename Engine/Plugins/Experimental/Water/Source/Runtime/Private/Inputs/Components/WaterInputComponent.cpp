// Copyright Epic Games, Inc. All Rights Reserved.

#include "Inputs/Components/WaterInputComponent.h"

#include "WaterInputsSubsystem.h"
#include "Engine/World.h"

UWaterInputComponent::UWaterInputComponent(const FObjectInitializer& ObjectInitializer)
	: USceneComponent(ObjectInitializer)
{
	bWantsOnUpdateTransform = true;
}

void UWaterInputComponent::SetWeight(float InWeight)
{
	if (Weight != InWeight)
	{
		Weight = InWeight;
		DirtyRenderState();
	}
}

void UWaterInputComponent::OnRegister()
{
	Super::OnRegister();

	if (bActive)
	{
		RegisterInput();
	}
}

void UWaterInputComponent::OnUnregister()
{
	// Unconditional: bActive can flip without a matching unregister (paste, reset-to-default); unregistering when not registered is a no-op.
	UnregisterInput();

	Super::OnUnregister();
}

#if WITH_EDITOR
void UWaterInputComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UWaterInputComponent, bActive))
	{
		if (bActive)
		{
			RegisterInput();
		}
		else
		{
			UnregisterInput();
		}
	}
	else if (bActive)
	{
		DirtyRenderState();
	}
}

void UWaterInputComponent::PostEditUndo()
{
	Super::PostEditUndo();

	if (IsValid(this) && IsRegistered() && bActive)
	{
		RegisterInput();
	}
	else
	{
		UnregisterInput();
	}
}
#endif

void UWaterInputComponent::OnUpdateTransform(EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
{
	Super::OnUpdateTransform(UpdateTransformFlags, Teleport);

	if (bActive)
	{
		DirtyRenderState();
	}
}

void UWaterInputComponent::RegisterInput()
{
	if (!IsValid(this) || !IsRegistered())
	{
		return;
	}

	if (UWaterInputsSubsystem* WaterInputsSubsystem = GetWorld() ? GetWorld()->GetSubsystem<UWaterInputsSubsystem>() : nullptr)
	{
		InputHandle = WaterInputsSubsystem->RegisterWaterInput(this);
	}
}

void UWaterInputComponent::UnregisterInput()
{
	InputHandle.Reset();
}

void UWaterInputComponent::DirtyRenderState()
{
	// Constructors can dirty render state during async loading, before the input is registered.
	if (!InputHandle)
	{
		return;
	}

	if (UWaterInputsSubsystem* WaterInputsSubsystem = GetWorld() ? GetWorld()->GetSubsystem<UWaterInputsSubsystem>() : nullptr)
	{
		WaterInputsSubsystem->DirtyRenderState(this);
	}
}
