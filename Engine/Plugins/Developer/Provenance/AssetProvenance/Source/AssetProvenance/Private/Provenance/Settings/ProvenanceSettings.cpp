// Copyright Epic Games, Inc. All Rights Reserved.

#include "Provenance/Settings/ProvenanceSettings.h"

void UProvenanceSettings::SetEngineIdentity(const FEngineIdentitySettings& InEngineIdentity)
{
	EngineIdentity = InEngineIdentity;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettings::SetThumbnails(const FProvenanceThumbnailSettings& InThumbnails)
{
	Thumbnails = InThumbnails;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettings::SetSensitiveData(const FAssetProvenance_SensitiveDataSettings& InSensitiveData)
{
	SensitiveData = InSensitiveData;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettings::PostReloadConfig(FProperty* InPropertyThatWasLoaded)
{
	Super::PostReloadConfig(InPropertyThatWasLoaded);
	OnChangedDelegate.Broadcast();
}

#if WITH_EDITOR
void UProvenanceSettings::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettings::PostEditUndo()
{
	Super::PostEditUndo();
	OnChangedDelegate.Broadcast();
}
#endif
