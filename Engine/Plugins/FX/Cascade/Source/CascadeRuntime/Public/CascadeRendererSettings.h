// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "CascadeRendererSettings.generated.h"

/**
 * Project settings for Cascade's GPU particle simulation.
 */
UCLASS(config=Engine, defaultconfig, meta=(DisplayName="Cascade"), MinimalAPI)
class UCascadeRendererSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UCascadeRendererSettings(const FObjectInitializer& ObjectInitializer);

	//~ Begin UObject Interface
	virtual void PostInitProperties() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject Interface

	UPROPERTY(config, EditAnywhere, Category = GPUSimulation, meta = (
		ConsoleVariable = "fx.GPUSimulationTextureSizeX",
		DisplayName = "GPU Particle simulation texture size - X",
		ToolTip = "The X size of the GPU simulation texture size. SizeX*SizeY determines the maximum number of GPU simulated particles in an emitter. Potentially overridden by CVar settings in BaseDeviceProfile.ini.",
		ConfigRestartRequired = true))
	int32 GPUSimulationTextureSizeX;

	UPROPERTY(config, EditAnywhere, Category = GPUSimulation, meta = (
		ConsoleVariable = "fx.GPUSimulationTextureSizeY",
		DisplayName = "GPU Particle simulation texture size - Y",
		ToolTip = "The Y size of the GPU simulation texture size. SizeX*SizeY determines the maximum number of GPU simulated particles in an emitter. Potentially overridden by CVar settings in BaseDeviceProfile.ini.",
		ConfigRestartRequired = true))
	int32 GPUSimulationTextureSizeY;
};
