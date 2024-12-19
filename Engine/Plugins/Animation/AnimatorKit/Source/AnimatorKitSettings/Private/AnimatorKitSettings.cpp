// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimatorKitSettings.h"

UAnimatorKitSettings::UAnimatorKitSettings(const FObjectInitializer& ObjectInitlaizer)
	: UDeveloperSettings(ObjectInitlaizer)
{}

UAnimatorKitSettings::FOnUpdateSettings UAnimatorKitSettings::OnSettingsChange;

void UAnimatorKitSettings::PostInitProperties()
{
	Super::PostInitProperties(); 

	if (IsTemplate())
	{
		ImportConsoleVariableValues();
	}
}

void UAnimatorKitSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	if (PropertyChangedEvent.Property)
	{
		ExportValuesToConsoleVariables(PropertyChangedEvent.Property);
	}
	
	OnSettingsChange.Broadcast(this);
}
