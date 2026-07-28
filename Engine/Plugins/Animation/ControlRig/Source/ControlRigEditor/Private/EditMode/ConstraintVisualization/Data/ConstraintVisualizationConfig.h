// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ConstraintVisualizationParameters.h"
#include "ConstraintVisualizationConfig.generated.h"

/** Root struct for all settings affecting constraint visualization. */
USTRUCT()
struct FControlRigEditor_ConstraintVisualizationConfig
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Visualization")
	bool bShouldVisualize = true;
	
	UPROPERTY(EditAnywhere, Category = "Visualization")
	FControlRigEditor_ConstraintVisualizationParameters VisualizationParameters;
};

namespace UE::ControlRigEditor
{
using FConstraintVisualizationConfig = FControlRigEditor_ConstraintVisualizationConfig;
}