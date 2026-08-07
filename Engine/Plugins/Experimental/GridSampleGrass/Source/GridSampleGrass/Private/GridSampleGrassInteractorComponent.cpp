// Copyright Epic Games, Inc. All Rights Reserved.

#include "GridSampleGrassInteractorComponent.h"

#include "GridSampleGrassRenderer.h"

UGridSampleGrassInteractorComponent::UGridSampleGrassInteractorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UGridSampleGrassInteractorComponent::OnRegister()
{
	Super::OnRegister();
	LastLocation = GetComponentLocation();
	VelocityCmPerSec = FVector2f::ZeroVector;
	FGridSampleGrassInteractorRegistry::Get().Add(this);
}

void UGridSampleGrassInteractorComponent::OnUnregister()
{
	FGridSampleGrassInteractorRegistry::Get().Remove(this);
	Super::OnUnregister();
}

void UGridSampleGrassInteractorComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const FVector Location = GetComponentLocation();
	if (DeltaTime > UE_SMALL_NUMBER)
	{
		const FVector Delta = Location - LastLocation;
		VelocityCmPerSec = FVector2f((float)(Delta.X / DeltaTime), (float)(Delta.Y / DeltaTime));
	}
	LastLocation = Location;
}
