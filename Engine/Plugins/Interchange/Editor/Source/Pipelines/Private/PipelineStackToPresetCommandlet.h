// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "PipelineStackToPresetCommandlet.generated.h"

/**
 * Converts the pipeline stacks of the legacy Interchange project settings into Interchange import preset assets,
 * and writes the sorted object paths of the presets to [ProjectDir]/Config/InterchangeProjectSettings.ini as +PresetAssets entries
 * of the preset based Interchange project settings, to be merged in the appropriate config file.
 *
 * Usage: -run=PipelineStackToPreset [-OverrideEnginePresets]
 */
UCLASS()
class UPipelineStackToPresetCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UPipelineStackToPresetCommandlet();

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface
};
