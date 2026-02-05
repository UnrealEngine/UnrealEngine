// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Styling/StyleColors.h"
#include "LoudnessMeterRackUnitSettings.generated.h"

USTRUCT()
struct FLoudnessMetricDisplayOptions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	bool bShowValue = false;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	bool bShowMeter = false;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	FLinearColor Color = FStyleColors::AccentGreen.GetSpecifiedColor().CopyWithNewOpacity(0.5f);
};

USTRUCT()
struct FLoudnessMeterRackUnitSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter, meta = (ClampMin = "10", ClampMax = "70", UIMin = "10", UIMax = "70"))
	int32 LoudnessScaleRange = 60;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter, meta = (ClampMin = "-10", ClampMax = "30", UIMin = "-10", UIMax = "30"))
	int32 LoudnessScaleOffset = 0;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter, meta = (ClampMin = "-60", ClampMax = "30", UIMin = "-60", UIMax = "30"))
	int32 LoudnessScaleTarget = -23;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	bool bUseRelativeLoudnessScale = false;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	bool bDisplayAnalysisTimer = true;

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	FLoudnessMetricDisplayOptions LongTermLoudness = { .bShowValue = true, .bShowMeter = false };

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	FLoudnessMetricDisplayOptions ShortTermLoudness = { .bShowValue = false, .bShowMeter = true };

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	FLoudnessMetricDisplayOptions MomentaryLoudness = { .bShowValue = false, .bShowMeter = true };

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	FLoudnessMetricDisplayOptions LoudnessRange = { .bShowValue = true, .bShowMeter = false };

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter)
	FLoudnessMetricDisplayOptions TruePeak = { .bShowValue = true, .bShowMeter = false };

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter, meta = (ClampMin = "0", ClampMax = "119", UIMin = "0", UIMax = "119"))
	uint64 ValuesOrderingPermutation = 0; // Max == 5! - 1

	UPROPERTY(EditAnywhere, config, Category = LoudnessMeter, meta = (ClampMin = "0", ClampMax = "119", UIMin = "0", UIMax = "119"))
	uint64 MetersOrderingPermutation = 0; // Max == 5! - 1
};
