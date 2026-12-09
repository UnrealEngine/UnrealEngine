// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Queries/AudioInsightsQueryTypes.h"
#include "UObject/ObjectMacros.h"

#include "AudioModulationInsightsQueryTypes.generated.h"

// Kind of modulator, as the Modulation dashboard shows it.
UENUM(BlueprintType)
enum class EAudioModulationInsightsModulatorType : uint8
{
	ControlBus,
	ControlBusMix,
	Generator,
	ParameterPatch
};

// Traced values of a modulator. IsBypassed is 1 while the modulator is bypassed and 0 otherwise. Control bus mixes trace no value of their own and report 0.
UENUM(BlueprintType)
enum class EAudioModulationInsightsModulatorParameter : uint8
{
	Value,
	IsBypassed
};

// Selects active modulators. Every non-empty field must match.
USTRUCT(BlueprintType)
struct FAudioModulationInsightsModulatorFilter : public FAudioInsightsQueryFilter
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries|Modulation")
	TArray<EAudioModulationInsightsModulatorType> ModulatorTypes;

	// Modulator ids, as returned in FAudioModulationInsightsModulator::ModulatorId and FAudioInsightsHistorySeries::Id.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries|Modulation")
	TArray<int64> ModulatorIds;
};

// Latest values of one active modulator.
USTRUCT(BlueprintType)
struct FAudioModulationInsightsModulator
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	int64 ModulatorId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	int64 DeviceId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	FString AssetPath;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	EAudioModulationInsightsModulatorType ModulatorType = EAudioModulationInsightsModulatorType::ControlBus;

	// Always 0 for control bus mixes, which trace no value of their own.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	float Value = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	bool bIsBypassed = false;

	// Ids of the modulators feeding this one, e.g. the generators and mixes of a control bus. The same id can appear more than once.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	TArray<int64> ContributingModulatorIds;

	// Values of the contributing modulators, in the order of ContributingModulatorIds.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	TArray<float> ContributingModulatorValues;
};

// Kind of object a modulation destination belongs to.
UENUM(BlueprintType)
enum class EAudioModulationInsightsDestinationType : uint8
{
	// Volume, pitch, lowpass and highpass of a playing source.
	MixerSource,
	// Volume, dry level and wet level of a submix.
	Submix,
	VirtualLoop,
	SourceEffect,
	MetaSoundNode,
	// Blueprint-facing modulation watcher.
	BlueprintDestination
};

// Traced values of a modulation destination.
UENUM(BlueprintType)
enum class EAudioModulationInsightsDestinationParameter : uint8
{
	// Normalized when FAudioModulationInsightsDestination::bIsValueNormalized is true, in the destination unit otherwise.
	Value
};

// Selects modulation destinations. Every non-empty field must match; AssetPaths and NameContains apply to the object that owns the destination.
USTRUCT(BlueprintType)
struct FAudioModulationInsightsDestinationFilter : public FAudioInsightsQueryFilter
{
	GENERATED_BODY()

	// Exact destination names, e.g. Volume or Pitch.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries|Modulation")
	TArray<FString> DestinationNames;

	// Destination ids, as returned in FAudioModulationInsightsDestination::DestinationId and FAudioInsightsHistorySeries::Id.
	UPROPERTY(BlueprintReadWrite, Category = "Audio Insights|Queries|Modulation")
	TArray<int64> DestinationIds;
};

// Latest values of one active modulation destination.
USTRUCT(BlueprintType)
struct FAudioModulationInsightsDestination
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	int64 DestinationId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	int64 DeviceId = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	EAudioModulationInsightsDestinationType DestinationType = EAudioModulationInsightsDestinationType::MixerSource;

	// Object path of the object that owns the destination, e.g. the playing sound or the submix.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	FString OwnerPath;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	FString OwnerDisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	FString DestinationName;

	// Normalized when bIsValueNormalized is true, in Unit otherwise.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	float Value = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	bool bIsValueNormalized = false;

	// Display unit of the destination parameter, e.g. dB; empty when it has none or in builds without editor-only data.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	FString Unit;

	// Ids of the modulators applied to the destination, as returned in FAudioModulationInsightsModulator::ModulatorId.
	UPROPERTY(BlueprintReadOnly, Category = "Audio Insights|Queries|Modulation")
	TArray<int64> ModulatorIds;
};
