// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Sound/SoundEffectSource.h"
#include "Sound/SoundModulationDestination.h"
#include "SourceEffectEQ.generated.h"

#define UE_API SYNTHESIS_API

namespace Audio { class FBiquadFilter; }

class USoundModulatorBase;


USTRUCT(BlueprintType)
struct FSourceEffectEQBand
{
	GENERATED_USTRUCT_BODY()

	// The cutoff frequency of the band. Modulatable via the Audio Modulation system.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Equalizer, meta = (DisplayName = "Frequency", AudioParam = "BandFilterFrequency", AudioParamClass = "SoundModulationParameterFrequency", ClampMin = "20.0", ClampMax = "20000.0", UIMin = "20.0", UIMax = "20000.0", EditCondition = "bEnabled"))
	FSoundModulationDestinationSettings FrequencyModulation;

	// The bandwidth (in octaves) of the band. Modulatable via the Audio Modulation system.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Equalizer, meta = (DisplayName = "Bandwidth", AudioParam = "Bandwidth", AudioParamClass = "SoundModulationParameterScaled", ClampMin = "0.1", ClampMax = "2.0", UIMin = "0.1", UIMax = "2.0", EditCondition = "bEnabled"))
	FSoundModulationDestinationSettings BandwidthModulation;

	// The gain in decibels to apply to the eq band. Modulatable via the Audio Modulation system.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Equalizer, meta = (DisplayName = "Gain", AudioParam = "EQGain", AudioParamClass = "SoundModulationParameterVolume", ClampMin = "-60.0", ClampMax = "20.0", UIMin = "-60.0", UIMax = "20.0", EditCondition = "bEnabled"))
	FSoundModulationDestinationSettings GainDbModulation;

	// Whether or not the band is enabled. Allows changing bands on the fly.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Equalizer, meta = (DisplayName = "Enabled"))
	uint32 bEnabled : 1;

#if WITH_EDITORONLY_DATA
	// Migrated into the destinations' .Value in PostLoad. Each sentinel is outside its param's valid range to
	// mark the absence of a value to migrate.
	UPROPERTY()
	float Frequency_DEPRECATED = -1.0f;

	UPROPERTY()
	float Bandwidth_DEPRECATED = -1.0f;

	UPROPERTY()
	float GainDb_DEPRECATED = -1000.0f;
#endif // WITH_EDITORONLY_DATA

	FSourceEffectEQBand()
		: bEnabled(false)
	{
		// FSoundModulationDestinationSettings::Value defaults to 1.0f; set the band defaults explicitly.
		FrequencyModulation.Value = 500.0f;
		BandwidthModulation.Value = 2.0f;
		GainDbModulation.Value = 0.0f;
	}
};

// EQ source effect settings
USTRUCT(BlueprintType)
struct FSourceEffectEQSettings
{
	GENERATED_USTRUCT_BODY()

	// The EQ bands to use
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SourceEffectPreset)
	TArray<FSourceEffectEQBand> EQBands;
};

class FSourceEffectEQ : public FSoundEffectSource
{
public:
	SYNTHESIS_API FSourceEffectEQ();

	// Called on an audio effect at initialization on main thread before audio processing begins.
	SYNTHESIS_API virtual void Init(const FSoundEffectSourceInitData& InitData) override;

	// Called when an audio effect preset is changed
	SYNTHESIS_API virtual void OnPresetChanged() override;

	// Process the input block of audio. Called on audio thread.
	SYNTHESIS_API virtual void ProcessAudio(const FSoundEffectSourceInputData& InData, float* OutAudioBufferData) override;

	// Per-band modulator (re)connection hooks, called from the preset. Bounds-checked against the current band count.
	SYNTHESIS_API void SetBandFrequencyModulator(int32 BandIndex, const USoundModulatorBase* InModulator);
	SYNTHESIS_API void SetBandFrequencyModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators);
	SYNTHESIS_API void SetBandBandwidthModulator(int32 BandIndex, const USoundModulatorBase* InModulator);
	SYNTHESIS_API void SetBandBandwidthModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators);
	SYNTHESIS_API void SetBandGainModulator(int32 BandIndex, const USoundModulatorBase* InModulator);
	SYNTHESIS_API void SetBandGainModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators);

protected:

	// Grows the biquad bank and the three per-band modulation-destination arrays to NumBands, initializing any
	// newly added biquads and destinations. The arrays are never shrunk; extra bands are disabled instead.
	SYNTHESIS_API void UpdateBandCount(int32 NumBands);

	// Bank of biquad filters
	TArray<Audio::FBiquadFilter> Filters;

	// Audio-thread-safe copy of the settings (carrier values + modulator sets); refreshed in OnPresetChanged.
	FSourceEffectEQSettings SettingsCopy;

	// Per-band Audio Modulation destinations (control buses / LFOs / patches), kept sized to the band count.
	TArray<Audio::FModulationDestination> FrequencyMods;
	TArray<Audio::FModulationDestination> BandwidthMods;
	TArray<Audio::FModulationDestination> GainMods;

	float SampleRate;
	int32 NumChannels;
	uint32 AudioDeviceId;
};

UCLASS(MinimalAPI, ClassGroup = AudioSourceEffect, meta = (BlueprintSpawnableComponent))
class USourceEffectEQPreset : public USoundEffectSourcePreset
{
	GENERATED_BODY()

public:
	EFFECT_PRESET_METHODS(SourceEffectEQ)

	UE_API virtual void OnInit() override;

	UE_API virtual void PostLoad() override;

	// The biquad bank (Audio::FBiquadFilter) and ProcessAudio() already handle arbitrary channel counts;
	UE_API virtual int32 GetMaxSupportedChannels() const override;

	virtual FColor GetPresetColor() const override { return FColor(53.0f, 158.0f, 153.0f); }

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetSettings(const FSourceEffectEQSettings& InSettings);

	// Sets the base (carrier) frequency of a band without modifying modulation source references.
	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandFrequency(int32 BandIndex, float InFrequency);

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandFrequencyModulator(int32 BandIndex, const USoundModulatorBase* InModulator);

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandFrequencyModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators);

	// Sets the base (carrier) bandwidth (octaves) of a band without modifying modulation source references.
	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandBandwidth(int32 BandIndex, float InBandwidth);

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandBandwidthModulator(int32 BandIndex, const USoundModulatorBase* InModulator);

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandBandwidthModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators);

	// Sets the base (carrier) gain (dB) of a band without modifying modulation source references.
	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandGain(int32 BandIndex, float InGainDb);

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandGainModulator(int32 BandIndex, const USoundModulatorBase* InModulator);

	UFUNCTION(BlueprintCallable, Category = "Audio|Effects")
	UE_API void SetBandGainModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = SourceEffectPreset, meta = (ShowOnlyInnerProperties))
	FSourceEffectEQSettings Settings;
};

#undef UE_API
