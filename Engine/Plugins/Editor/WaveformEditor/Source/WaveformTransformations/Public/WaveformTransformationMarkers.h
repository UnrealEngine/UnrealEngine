// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IWaveformTransformation.h"

#include "WaveformTransformationMarkers.generated.h"

//Used to make CuePoints work with PropertyHandles
UCLASS(BlueprintType, DefaultToInstanced)
class WAVEFORMTRANSFORMATIONS_API UWaveCueArray : public UObject
{
	GENERATED_BODY()
public:
	void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent);

	UPROPERTY(EditAnywhere, Category = "Markers")
	TArray<FSoundWaveCuePoint> WaveCues;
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
	void OverwriteTransformation() override;
};
