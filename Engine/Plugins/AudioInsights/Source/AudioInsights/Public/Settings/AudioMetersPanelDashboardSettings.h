// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioMeterDisplayOptions.h"

#include "AudioMetersPanelDashboardSettings.generated.h"

// Which part of a meter name is elided when it does not fit
UENUM()
enum class EAudioMeterNameEllipsisMode : uint8
{
	Start,
	Middle,
	End
};

USTRUCT()
struct FAudioMetersPanelDashboardSettings
{
	GENERATED_BODY()

	UPROPERTY(config)
	FAudioMeterDisplayOptions MeterDisplayOptions;

	// Horizontal padding around each meter, in slate units
	UPROPERTY(config)
	int32 MetersSpacing = 10;

	UPROPERTY(config)
	EAudioMeterNameEllipsisMode NameEllipsisMode = EAudioMeterNameEllipsisMode::End;

	UPROPERTY(config)
	bool bNameWordWrap = false;
};
