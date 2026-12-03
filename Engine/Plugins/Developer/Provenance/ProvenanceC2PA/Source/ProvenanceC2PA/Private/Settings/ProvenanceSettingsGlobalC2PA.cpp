// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/ProvenanceSettingsGlobalC2PA.h"

void UProvenanceSettingsGlobalC2PA::SetContextSettings(const FProvenanceC2PA_ContextSettings& InContextSettings)
{
	ContextSettings = InContextSettings;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettingsGlobalC2PA::PostReloadConfig(FProperty* InPropertyThatWasLoaded)
{
	Super::PostReloadConfig(InPropertyThatWasLoaded);
	OnChangedDelegate.Broadcast();
}

#if WITH_EDITOR
void UProvenanceSettingsGlobalC2PA::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettingsGlobalC2PA::PostEditUndo()
{
	Super::PostEditUndo();
	OnChangedDelegate.Broadcast();
}
#endif
