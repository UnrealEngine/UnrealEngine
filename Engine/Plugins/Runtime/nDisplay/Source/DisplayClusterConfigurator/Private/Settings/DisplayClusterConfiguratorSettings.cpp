// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterConfiguratorSettings.h"

#include "UObject/UnrealType.h"

UDisplayClusterConfiguratorEditorSettings::UDisplayClusterConfiguratorEditorSettings()
{
	EditorDefaultCameraLocation = FVector(0.f, -1000.f, 0.f);
	EditorDefaultCameraRotation = FRotator(0.f, 180.f, 0.f);
	
	bEditorShowFloor = true;
	bEditorShowGrid = true;
	bEditorShowWorldOrigin = false;
	bEditorShowPreview = true;
	bEditorShow3DViewportNames = true;
	bExportOnSave = false;
	bUpdateAssetsOnStartup = true;
	bDisplayAssetUpdateProgress = true;

	VisXformScale = 1.0f;
	bShowVisXforms = true;

	bEditorEnableAA = true;

	NewAssetIndex = 0;
}

#if WITH_EDITOR
void UDisplayClusterConfiguratorEditorSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// The Settings window saves on its own; script edits only reach the ini through this
	SaveConfig();

	OnSettingsChanged().Broadcast(PropertyChangedEvent.GetMemberPropertyName());
}
#endif

UDisplayClusterConfiguratorEditorSettings::FOnSettingsChanged& UDisplayClusterConfiguratorEditorSettings::OnSettingsChanged()
{
	static FOnSettingsChanged Delegate;
	return Delegate;
}
