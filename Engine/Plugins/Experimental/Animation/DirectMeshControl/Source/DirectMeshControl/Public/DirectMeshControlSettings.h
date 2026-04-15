// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "DirectMeshControlSettings.generated.h"

#define UE_API DIRECTMESHCONTROL_API

/**
 * UDirectMeshControlSettings are per-project editor settings for the Direct Mesh Control plugin.
 */
UCLASS(MinimalAPI, config=EditorPerProjectUserSettings, meta = (Experimental, DisplayName = "Direct Mesh Control Settings"))
class UDirectMeshControlSettings : public UDeveloperSettings
{
	GENERATED_UCLASS_BODY()

public:

	/** The overlay color used when hovering a direct mesh. */
	UPROPERTY(config, EditAnywhere, Category = "Direct Mesh Control Settings")
	FLinearColor OverlayColor = FLinearColor(0.25f, 0.25f, 0.25f, 0.25f);
	
	/** Delegate type broadcast whenever a DMC setting property changes. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnUpdateSettings,  const UDirectMeshControlSettings*);
	
	/** Broadcast to all listeners after any property on this settings object is changed. */
	static UE_API FOnUpdateSettings OnSettingsChange;

	/** UObject override. */
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
};

#undef UE_API
