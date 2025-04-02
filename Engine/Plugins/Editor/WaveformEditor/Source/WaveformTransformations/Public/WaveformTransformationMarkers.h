// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IWaveformTransformation.h"

#include "WaveformTransformationMarkers.generated.h"

class USoundWave;

//Used to make CuePoints work with PropertyHandles
UCLASS(BlueprintType, DefaultToInstanced)
class WAVEFORMTRANSFORMATIONS_API UWaveCueArray : public UObject
{
	GENERATED_BODY()
public:
	void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent);
	
	//If uninitialized, init wavecue array
	void InitMarkersIfNotSet(const TArray<FSoundWaveCuePoint>& InMarkers);
	//Uninitialize and empty wavecue array
	void Reset();

	void EnableLoopRegion(FSoundWaveCuePoint* OutSoundWaveCue);

	UPROPERTY(EditAnywhere, Category = "Markers")
	TArray<FSoundWaveCuePoint> WaveCues;

private:
	UPROPERTY()
	bool bIsInitialized = false;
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

#if WITH_EDITOR
	void OverwriteSoundWaveData(USoundWave& InOutSoundWave) override;
	void GetTransformationInfo(FWaveformTransformationInfo& InOutTransformationInfo) const override;
#endif //WITH_EDITOR
};
