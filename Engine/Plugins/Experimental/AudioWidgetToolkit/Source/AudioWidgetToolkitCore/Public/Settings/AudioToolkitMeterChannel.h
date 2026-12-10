// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "UObject/ObjectMacros.h"

#include "AudioToolkitMeterChannel.generated.h"

// One bar of a meter: its name and its manually set level and peak. While a data provider drives the meter, the
// provider's levels and peaks are shown instead of Value and PeakValue.
USTRUCT(BlueprintType)
struct FAudioToolkitMeterChannel
{
	GENERATED_BODY()

	// Shown beside the bar; empty shows the channel number, counted from 1.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Channel")
	FText Name;

	// Normalized level, 0..1; read as linear amplitude under Decibels mapping (0.001 shows -60 dB).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Channel", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Value = 0.0f;

	// Normalized peak level for the peak line (and the readout when it displays the peak), 0..1, read like Value.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Channel", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float PeakValue = 0.0f;
};
