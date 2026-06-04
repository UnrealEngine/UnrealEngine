// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/ObjectMacros.h"

#include "CascadeEditorSettings.generated.h"

/**
 * Editor-only settings for Cascade.
 */
UCLASS(config=Editor, defaultconfig, meta=(DisplayName="Cascade"))
class UCascadeEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** If "Camera Align" emitter handling uses a custom zoom or not. */
	UPROPERTY(EditAnywhere, config, Category="Camera")
	bool bCustomCameraAlignEmitter = true;

	/** The distance to place the camera from an emitter actor when custom zooming is enabled. */
	UPROPERTY(EditAnywhere, config, Category="Camera")
	float CustomCameraAlignEmitterDistance = 100.0f;
};
