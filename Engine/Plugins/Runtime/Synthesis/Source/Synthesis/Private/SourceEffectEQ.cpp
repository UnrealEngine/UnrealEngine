// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SourceEffects/SourceEffectEQ.h"
#include "AudioMixer.h"
#include "Algo/Transform.h"
#include "DSP/Filter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SourceEffectEQ)

FSourceEffectEQ::FSourceEffectEQ()
	: SampleRate(0)
	, NumChannels(0)
	, AudioDeviceId(INDEX_NONE)
{
}

void FSourceEffectEQ::Init(const FSoundEffectSourceInitData& InitData)
{
	SampleRate = InitData.SampleRate;
	NumChannels = InitData.NumSourceChannels;
	AudioDeviceId = InitData.AudioDeviceId;
}

void FSourceEffectEQ::UpdateBandCount(int32 NumBands)
{
	if (Filters.Num() < NumBands)
	{
		int32 i = Filters.AddDefaulted(NumBands - Filters.Num());
		for (; i < Filters.Num(); ++i)
		{
			Filters[i].Init(SampleRate, NumChannels, Audio::EBiquadFilter::ParametricEQ);
		}
	}

#if UE_AUDIO_PROFILERTRACE_ENABLED
	const USoundEffectPreset* const OwnerPreset = Preset.Get();
	const FString OwnerName = OwnerPreset ? OwnerPreset->GetPathName() : FString();
#endif // UE_AUDIO_PROFILERTRACE_ENABLED

	// These arrays are only touched on the audio render thread (here, ProcessAudio, and the deferred EffectCommand
	// setters); TArray relocation preserves each destination's registration (its move ctor moves the handle set).
	auto GrowMods = [&](TArray<Audio::FModulationDestination>& Mods, FName ParamName, const TCHAR* const InDestinationLabel)
	{
		if (Mods.Num() < NumBands)
		{
			int32 i = Mods.AddDefaulted(NumBands - Mods.Num());
			for (; i < Mods.Num(); ++i)
			{
				Mods[i].Init(AudioDeviceId, ParamName, false /* bInIsBuffered */);

#if UE_AUDIO_PROFILERTRACE_ENABLED
				if (OwnerPreset)
				{
					Mods[i].SetTraceOwnerInfo(Audio::EModulationDestinationOwnerType::SourceEffect, GetInitializedData().PlayOrder, OwnerName, FString::Printf(TEXT("Band %d %s"), i, InDestinationLabel));
				}
#endif // UE_AUDIO_PROFILERTRACE_ENABLED
			}
		}
	};

	GrowMods(FrequencyMods, FName("BandFilterFrequency"), TEXT("Frequency"));
	GrowMods(BandwidthMods, FName("Bandwidth"), TEXT("Bandwidth"));
	GrowMods(GainMods, FName("EQGain"), TEXT("Gain"));
}

void FSourceEffectEQ::OnPresetChanged()
{
	GET_EFFECT_SETTINGS(SourceEffectEQ);

	// Cache an audio-thread-safe copy; ProcessAudio reads the carrier values and applies modulation from it.
	SettingsCopy = Settings;

	const int32 NumSettingBands = SettingsCopy.EQBands.Num();

	// Size the biquad bank and the per-band modulation destinations to the band count.
	UpdateBandCount(NumSettingBands);

	// Disable any filters beyond the current band count (the bank is never shrunk).
	for (int32 i = NumSettingBands; i < Filters.Num(); ++i)
	{
		Filters[i].SetEnabled(false);
	}

	// Push each band's modulator set to its destinations and seed the biquad from the (unmodulated) carriers.
	for (int32 i = 0; i < NumSettingBands; ++i)
	{
		const FSourceEffectEQBand& EQBandSetting = SettingsCopy.EQBands[i];

		// FModulationDestination::SetModulators has a TObjectPtr overload, so the asset's set can be passed directly.
		FrequencyMods[i].SetModulators(EQBandSetting.FrequencyModulation.Modulators);
		BandwidthMods[i].SetModulators(EQBandSetting.BandwidthModulation.Modulators);
		GainMods[i].SetModulators(EQBandSetting.GainDbModulation.Modulators);

		Filters[i].SetEnabled(EQBandSetting.bEnabled);
		Filters[i].SetParams(Audio::EBiquadFilter::ParametricEQ,
			FMath::Max(20.0f, EQBandSetting.FrequencyModulation.Value),
			EQBandSetting.BandwidthModulation.Value,
			EQBandSetting.GainDbModulation.Value);
	}
}

void FSourceEffectEQ::ProcessAudio(const FSoundEffectSourceInputData& InData, float* OutAudioBufferData)
{
	float* InAudioBufferData = InData.InputSourceEffectBufferPtr;

	if (Filters.Num() == 0)
	{
		FMemory::Memcpy(OutAudioBufferData, InAudioBufferData, sizeof(float)*InData.NumSamples);
		return;
	}

	// |= not ||: each ProcessControl must run (it advances the destination); short-circuiting would stall bands.
	const int32 NumBands = SettingsCopy.EQBands.Num();
	for (int32 i = 0; i < NumBands; ++i)
	{
		const FSourceEffectEQBand& EQBandSetting = SettingsCopy.EQBands[i];

		bool bUpdateBand = false;
		bUpdateBand |= FrequencyMods[i].ProcessControl(EQBandSetting.FrequencyModulation.Value);
		bUpdateBand |= BandwidthMods[i].ProcessControl(EQBandSetting.BandwidthModulation.Value);
		bUpdateBand |= GainMods[i].ProcessControl(EQBandSetting.GainDbModulation.Value);

		if (bUpdateBand)
		{
			Filters[i].SetParams(Audio::EBiquadFilter::ParametricEQ,
				FMath::Max(20.0f, FrequencyMods[i].GetValue()),
				BandwidthMods[i].GetValue(),
				GainMods[i].GetValue());
		}
	}

	for (int32 FilterIndex = 0; FilterIndex < Filters.Num(); ++FilterIndex)
	{
		Filters[FilterIndex].ProcessAudio(InAudioBufferData, InData.NumSamples, InAudioBufferData);
	}

	FMemory::Memcpy(OutAudioBufferData, InAudioBufferData, sizeof(float)*InData.NumSamples);
}

void FSourceEffectEQ::SetBandFrequencyModulator(int32 BandIndex, const USoundModulatorBase* InModulator)
{
	if (FrequencyMods.IsValidIndex(BandIndex))
	{
		FrequencyMods[BandIndex].SetModulators({ InModulator });
	}
}

void FSourceEffectEQ::SetBandFrequencyModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators)
{
	if (FrequencyMods.IsValidIndex(BandIndex))
	{
		FrequencyMods[BandIndex].SetModulators(InModulators);
	}
}

void FSourceEffectEQ::SetBandBandwidthModulator(int32 BandIndex, const USoundModulatorBase* InModulator)
{
	if (BandwidthMods.IsValidIndex(BandIndex))
	{
		BandwidthMods[BandIndex].SetModulators({ InModulator });
	}
}

void FSourceEffectEQ::SetBandBandwidthModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators)
{
	if (BandwidthMods.IsValidIndex(BandIndex))
	{
		BandwidthMods[BandIndex].SetModulators(InModulators);
	}
}

void FSourceEffectEQ::SetBandGainModulator(int32 BandIndex, const USoundModulatorBase* InModulator)
{
	if (GainMods.IsValidIndex(BandIndex))
	{
		GainMods[BandIndex].SetModulators({ InModulator });
	}
}

void FSourceEffectEQ::SetBandGainModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators)
{
	if (GainMods.IsValidIndex(BandIndex))
	{
		GainMods[BandIndex].SetModulators(InModulators);
	}
}

void USourceEffectEQPreset::OnInit()
{
	auto TransformObjectPtrSet = [](const TSet<TObjectPtr<USoundModulatorBase>>& InPtrs)
	{
		TSet<USoundModulatorBase*> Objects;
		Algo::Transform(InPtrs, Objects, [](const TObjectPtr<USoundModulatorBase>& Obj) { return Obj; });
		return Objects;
	};

	for (int32 BandIndex = 0; BandIndex < Settings.EQBands.Num(); ++BandIndex)
	{
		const FSourceEffectEQBand& Band = Settings.EQBands[BandIndex];
		SetBandFrequencyModulators(BandIndex, TransformObjectPtrSet(Band.FrequencyModulation.Modulators));
		SetBandBandwidthModulators(BandIndex, TransformObjectPtrSet(Band.BandwidthModulation.Modulators));
		SetBandGainModulators(BandIndex, TransformObjectPtrSet(Band.GainDbModulation.Modulators));
	}
}

void USourceEffectEQPreset::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	// Migrate any serialized deprecated band values into the modulation carriers. Delta-serialization only writes a
	// deprecated tag when it differed from the default, so the sentinel guard applies a stored value while leaving
	// an authored *Modulation.Value untouched when there is nothing to migrate.
	for (FSourceEffectEQBand& Band : Settings.EQBands)
	{
		if (Band.Frequency_DEPRECATED >= 20.0f)
		{
			Band.FrequencyModulation.Value = Band.Frequency_DEPRECATED;
			Band.Frequency_DEPRECATED = -1.0f;
		}
		if (Band.Bandwidth_DEPRECATED >= 0.1f)
		{
			Band.BandwidthModulation.Value = Band.Bandwidth_DEPRECATED;
			Band.Bandwidth_DEPRECATED = -1.0f;
		}
		if (Band.GainDb_DEPRECATED >= -90.0f)
		{
			Band.GainDbModulation.Value = Band.GainDb_DEPRECATED;
			Band.GainDb_DEPRECATED = -1000.0f;
		}
	}
#endif // WITH_EDITORONLY_DATA
}

int32 USourceEffectEQPreset::GetMaxSupportedChannels() const
{
	return AUDIO_MIXER_MAX_OUTPUT_CHANNELS;
}

void USourceEffectEQPreset::SetSettings(const FSourceEffectEQSettings& InSettings)
{
	UpdateSettings(InSettings);

	// Re-push modulators to the live effect instances after a full settings replacement.
	OnInit();
}

void USourceEffectEQPreset::SetBandFrequency(int32 BandIndex, float InFrequency)
{
	UpdateSettings([BandIndex, NewFrequency = InFrequency](FSourceEffectEQSettings& OutSettings)
	{
		if (OutSettings.EQBands.IsValidIndex(BandIndex))
		{
			OutSettings.EQBands[BandIndex].FrequencyModulation.Value = NewFrequency;
		}
	});
}

void USourceEffectEQPreset::SetBandFrequencyModulator(int32 BandIndex, const USoundModulatorBase* InModulator)
{
	EffectCommand<FSourceEffectEQ>([BandIndex, InModulator](FSourceEffectEQ& InEQ)
	{
		InEQ.SetBandFrequencyModulator(BandIndex, InModulator);
	});
}

void USourceEffectEQPreset::SetBandFrequencyModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators)
{
	EffectCommand<FSourceEffectEQ>([BandIndex, InModulators](FSourceEffectEQ& InEQ)
	{
		InEQ.SetBandFrequencyModulators(BandIndex, InModulators);
	});
}

void USourceEffectEQPreset::SetBandBandwidth(int32 BandIndex, float InBandwidth)
{
	UpdateSettings([BandIndex, NewBandwidth = InBandwidth](FSourceEffectEQSettings& OutSettings)
	{
		if (OutSettings.EQBands.IsValidIndex(BandIndex))
		{
			OutSettings.EQBands[BandIndex].BandwidthModulation.Value = NewBandwidth;
		}
	});
}

void USourceEffectEQPreset::SetBandBandwidthModulator(int32 BandIndex, const USoundModulatorBase* InModulator)
{
	EffectCommand<FSourceEffectEQ>([BandIndex, InModulator](FSourceEffectEQ& InEQ)
	{
		InEQ.SetBandBandwidthModulator(BandIndex, InModulator);
	});
}

void USourceEffectEQPreset::SetBandBandwidthModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators)
{
	EffectCommand<FSourceEffectEQ>([BandIndex, InModulators](FSourceEffectEQ& InEQ)
	{
		InEQ.SetBandBandwidthModulators(BandIndex, InModulators);
	});
}

void USourceEffectEQPreset::SetBandGain(int32 BandIndex, float InGainDb)
{
	UpdateSettings([BandIndex, NewGainDb = InGainDb](FSourceEffectEQSettings& OutSettings)
	{
		if (OutSettings.EQBands.IsValidIndex(BandIndex))
		{
			OutSettings.EQBands[BandIndex].GainDbModulation.Value = NewGainDb;
		}
	});
}

void USourceEffectEQPreset::SetBandGainModulator(int32 BandIndex, const USoundModulatorBase* InModulator)
{
	EffectCommand<FSourceEffectEQ>([BandIndex, InModulator](FSourceEffectEQ& InEQ)
	{
		InEQ.SetBandGainModulator(BandIndex, InModulator);
	});
}

void USourceEffectEQPreset::SetBandGainModulators(int32 BandIndex, const TSet<USoundModulatorBase*>& InModulators)
{
	EffectCommand<FSourceEffectEQ>([BandIndex, InModulators](FSourceEffectEQ& InEQ)
	{
		InEQ.SetBandGainModulators(BandIndex, InModulators);
	});
}
