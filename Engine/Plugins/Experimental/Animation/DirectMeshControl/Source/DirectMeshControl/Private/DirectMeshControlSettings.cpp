// Copyright Epic Games, Inc. All Rights Reserved.

#include "DirectMeshControlSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DirectMeshControlSettings)

UDirectMeshControlSettings::UDirectMeshControlSettings(const FObjectInitializer& ObjectInitializer)
	: UDeveloperSettings(ObjectInitializer)
{}

UDirectMeshControlSettings::FOnUpdateSettings UDirectMeshControlSettings::OnSettingsChange;

void UDirectMeshControlSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	OnSettingsChange.Broadcast(this);
}
