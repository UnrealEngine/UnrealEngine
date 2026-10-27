// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosModularVehicle/VehicleSimBaseComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VehicleSimBaseComponent)

void UVehicleSimBaseComponent::SetTreeIndex(const int32 NewValue)
{
	TreeIndex = NewValue;
}

UVehicleSimActorComponent::UVehicleSimActorComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	bWantsInitializeComponent = false;
}

void UVehicleSimActorComponent::SetTreeIndex(const int32 NewValue)
{
	TreeIndex = NewValue;
}
