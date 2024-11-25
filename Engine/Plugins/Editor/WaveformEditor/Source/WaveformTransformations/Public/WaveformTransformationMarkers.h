// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IWaveformTransformation.h"

#include "WaveformTransformationMarkers.generated.h"

//USTRUCT version of FWaveCue
USTRUCT()
struct FCuePoint
{
	GENERATED_BODY()
	FCuePoint(const FWaveCue& WaveCue) 
		: CuePointID(WaveCue.CuePointID)
		, Position(WaveCue.Position)
		, Label(WaveCue.Label)
		, SampleLength(WaveCue.SampleLength){}
	FCuePoint() {};

	// Unique identifying value for the cue
	UPROPERTY()
	uint32 CuePointID = 0;
	// Sample offset associated with the cue point
	UPROPERTY()
	uint32 Position = 0;
	// Cue label
	UPROPERTY()
	FString Label = "";
	// If this is a region, it will have a duration (sample length)
	UPROPERTY()
	uint32 SampleLength = 0;
};

//Used to make CuePoints work with PropertyHandles
UCLASS(BlueprintType, DefaultToInstanced)
class WAVEFORMTRANSFORMATIONS_API UWaveCueArray : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	TArray<FCuePoint> WaveCues;
};

class WAVEFORMTRANSFORMATIONS_API FWaveTransformationMarkers : public Audio::IWaveTransformation
{
public:
	explicit FWaveTransformationMarkers() = default;
};

UCLASS()
class WAVEFORMTRANSFORMATIONS_API UWaveformTransformationMarkers : public UWaveformTransformationBase
{
	GENERATED_BODY()
public:
	UWaveformTransformationMarkers(const FObjectInitializer& ObjectInitializer);

	UPROPERTY(VisibleAnywhere, Category = "Markers")
	TObjectPtr<UWaveCueArray> Markers;
	
	virtual Audio::FTransformationPtr CreateTransformation() const override;

	void UpdateConfiguration(FWaveTransformUObjectConfiguration& InOutConfiguration) override;
};
