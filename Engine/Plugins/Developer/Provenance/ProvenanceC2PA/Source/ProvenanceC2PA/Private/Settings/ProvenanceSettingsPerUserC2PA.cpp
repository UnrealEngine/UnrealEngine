// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Settings/ProvenanceSettingsPerUserC2PA.h"

void UProvenanceSettingsPerUserC2PA::SetSigningSettings(const FSigningSettingsC2PA& InSigningSettings)
{
	SigningSettings = InSigningSettings;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettingsPerUserC2PA::SetTrustSettings(const FProvenanceC2PA_TrustSettings& InTrustSettings)
{
	TrustSettings = InTrustSettings;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettingsPerUserC2PA::SetGeneratedCredentialDirectory(const FDirectoryPath& InGeneratedCredentialDirectory)
{
	GeneratedCredentialDirectory = InGeneratedCredentialDirectory;
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettingsPerUserC2PA::PostReloadConfig(FProperty* InPropertyThatWasLoaded)
{
	Super::PostReloadConfig(InPropertyThatWasLoaded);
	OnChangedDelegate.Broadcast();
}

#if WITH_EDITOR
void UProvenanceSettingsPerUserC2PA::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);
	OnChangedDelegate.Broadcast();
}

void UProvenanceSettingsPerUserC2PA::PostEditUndo()
{
	Super::PostEditUndo();
	OnChangedDelegate.Broadcast();
}
#endif
