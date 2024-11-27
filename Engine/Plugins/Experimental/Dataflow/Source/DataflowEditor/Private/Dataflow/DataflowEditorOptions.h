// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "DataflowEditorOptions.generated.h"

/** A settings class used to store and retreive user settings related to the Dataflow Editor */
UCLASS(hidecategories = Object, config = EditorPerProjectUserSettings, MinimalAPI)
class UDataflowEditorOptions : public UObject
{
	GENERATED_UCLASS_BODY()

	/** FOV for the Construction viewport camera */
	UPROPERTY(config)
	float ConstructionViewFOV;

	/** FOV for the Simulation viewport camera */
	UPROPERTY(config)
	float SimulationViewFOV;

	/** Whether the Construction viewport has Auto or Fixed exposure */
	UPROPERTY(config)
	bool bConstructionViewFixedExposure;

	/** Whether the Simulation viewport has Auto or Fixed exposure */
	UPROPERTY(config)
	bool bSimulationViewFixedExposure;

};
