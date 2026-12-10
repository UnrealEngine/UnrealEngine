// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "AudioToolkitMeterEnvelopeSettings.generated.h"

// How a window of samples is reduced to a single meter level.
UENUM(BlueprintType)
enum class EAudioToolkitMeterEnvelopeMode : uint8
{
	RMS,
	Peak
};

// Default settings
namespace UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults
{
	constexpr EAudioToolkitMeterEnvelopeMode Mode = EAudioToolkitMeterEnvelopeMode::RMS;
	constexpr float IntegrationTimeMs = 50.0f;
	constexpr float AttackTimeMs   = 10.0f;
	constexpr float ReleaseTimeMs  = 100.0f;
	constexpr float PeakHoldTimeMs = 1000.0f;
	constexpr float PeakFallTimeMs = 300.0f;
}

// Controls how audio from an attached data provider is reduced to the meter's 0..1 level. Used by the
// envelope bridge that drives the meter from a sample-data provider; unrelated to the widget's visual style.
USTRUCT(BlueprintType)
struct FAudioToolkitMeterEnvelopeSettings
{
	GENERATED_BODY()

	// How each sample window is reduced to a level.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope")
	EAudioToolkitMeterEnvelopeMode Mode = UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults::Mode;

	// How much of the most recent audio each level is measured over, in milliseconds. Longer reads steadier.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope", meta = (ClampMin = "1.0"))
	float IntegrationTimeMs = UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults::IntegrationTimeMs;

	// Rise time constant, in milliseconds. Smaller reacts faster as audio gets louder.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope", meta = (ClampMin = "0.0"))
	float AttackTimeMs = UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults::AttackTimeMs;

	// Fall time constant, in milliseconds. Larger holds the level longer as audio gets quieter.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope", meta = (ClampMin = "0.0"))
	float ReleaseTimeMs = UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults::ReleaseTimeMs;

	// How long the peak line stays at a new peak before it starts to fall, in milliseconds.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope", meta = (ClampMin = "0.0"))
	float PeakHoldTimeMs = UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults::PeakHoldTimeMs;

	// Fall time constant of the peak line after the hold, in milliseconds; eases like the release. Smaller falls faster.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Envelope", meta = (ClampMin = "0.0"))
	float PeakFallTimeMs = UE::Audio::WidgetToolkit::MeterEnvelopeSettingsDefaults::PeakFallTimeMs;
};
