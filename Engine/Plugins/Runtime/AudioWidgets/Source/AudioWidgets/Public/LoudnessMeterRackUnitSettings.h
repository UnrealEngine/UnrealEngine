// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "LoudnessMeterRackUnitSettings.generated.h"

USTRUCT()
struct FLoudnessMeterRackUnitSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	bool bDisplayAnalysisTimer = true;
};
