// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMeterDisplayOptions.generated.h"

// Audio meter display options adjustable at runtime, e.g. via the widget's optional right-click context menu
USTRUCT()
struct FAudioMeterDisplayOptions
{
	GENERATED_BODY()

	// Minimum displayed value in dB (scale bottom)
	UPROPERTY(EditAnywhere, config, Category = Meter, meta = (ClampMin = "-160", ClampMax = "10"))
	int32 MinValueDb = -160;

	// Maximum displayed value in dB (scale top)
	UPROPERTY(EditAnywhere, config, Category = Meter, meta = (ClampMin = "-160", ClampMax = "10"))
	int32 MaxValueDb = 10;

	// Number of decibels between scale hashes
	UPROPERTY(EditAnywhere, config, Category = Meter, meta = (ClampMin = "3", ClampMax = "10"))
	int32 DecibelsPerHash = 10;

	// Whether to draw the dB scale hashes and labels
	UPROPERTY(EditAnywhere, config, Category = Meter)
	bool bShowScale = true;

	// True draws the scale above the bars on horizontal meters, left of the bars on vertical meters
	UPROPERTY(EditAnywhere, config, Category = Meter)
	bool bScaleSide = true;
};
