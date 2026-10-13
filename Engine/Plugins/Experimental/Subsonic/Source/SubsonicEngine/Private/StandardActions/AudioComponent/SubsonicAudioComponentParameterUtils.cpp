// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/AudioComponent/SubsonicAudioComponentParameterUtils.h"

#include "AudioParameter.h"
#include "Components/AudioComponent.h"
#include "DSP/Dsp.h"
#include "MetasoundSource.h"
#include "Sound/SoundBase.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioParameterConversion.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicGeneratorSourceParameterStore.h"

namespace UE::Subsonic::AudioComponentPrivate
{
	// True when Name is one of the always-on built-in Default parameters that map to a native
	// UAudioComponent control rather than a Sound input.
	static bool IsBuiltInParameter(FName Name)
	{
		return Name == BuiltInParameters::Volume
			|| Name == BuiltInParameters::PitchShift
			|| Name == BuiltInParameters::HighpassCutoff
			|| Name == BuiltInParameters::LowpassCutoff
			|| Name == BuiltInParameters::ReleaseTime;
	}

	// Parameter names the Sound exposes as its own inputs. A plain USoundWave exposes none; a
	// UMetaSoundSource reports its graph/interface inputs. Names are the unsanitized asset
	// parameter names, matching FSourceParameterInfo::ParameterName.
	static TSet<FName> GetSoundExposedParameterNames(const USoundBase* Sound)
	{
		TSet<FName> Names;
		if (Sound)
		{
			TArray<FAudioParameter> SoundParams;
			if (Sound->GetAllDefaultParameters(SoundParams))
			{
				Names.Reserve(SoundParams.Num());
				for (const FAudioParameter& SoundParam : SoundParams)
				{
					Names.Add(SoundParam.ParamName);
				}
			}
		}
		return Names;
	}

	// Forwards a single built-in parameter to the matching native UAudioComponent control, converting
	// from the GeneratorSource canonical unit into the engine control space.
	static void ApplyBuiltInParameter(UAudioComponent& AudioComponent, FName Name, float Value)
	{
		if (Name == BuiltInParameters::Volume)
		{
			// Decibels -> linear gain multiplier (0 dB = unity).
			AudioComponent.SetVolumeMultiplier(Audio::ConvertToLinear(Value));
		}
		else if (Name == BuiltInParameters::PitchShift)
		{
			// Semitones -> frequency ratio (0 semitones = unity).
			AudioComponent.SetPitchMultiplier(Audio::GetFrequencyMultiplier(Value));
		}
		else if (Name == BuiltInParameters::HighpassCutoff)
		{
			// Hz. The member holds the value the sound reads when it starts; the setter updates a
			// currently-playing sound. A nonpositive cutoff disables the filter, matching the generator DSP.
			const bool bEnabled = Value > 0.0f;
			AudioComponent.bEnableHighPassFilter = bEnabled;
			AudioComponent.SetHighPassFilterEnabled(bEnabled);
			if (bEnabled)
			{
				AudioComponent.HighPassFilterFrequency = Value;
				AudioComponent.SetHighPassFilterFrequency(Value);
			}
		}
		else if (Name == BuiltInParameters::LowpassCutoff)
		{
			// Hz. The member holds the value the sound reads when it starts; the setter updates a
			// currently-playing sound. A nonpositive cutoff disables the filter, matching the generator DSP.
			const bool bEnabled = Value > 0.0f;
			AudioComponent.bEnableLowPassFilter = bEnabled;
			AudioComponent.SetLowPassFilterEnabled(bEnabled);
			if (bEnabled)
			{
				AudioComponent.LowPassFilterFrequency = Value;
				AudioComponent.SetLowPassFilterFrequency(Value);
			}
		}
		else if (Name == BuiltInParameters::ReleaseTime)
		{
			// A UAudioComponent has no release-time control and a component FadeOut cannot reproduce
			// the generator's per-source release, so a ReleaseTime the Sound does not consume is ignored.
			// A Sound that exposes a ReleaseTime input receives it via SetParameters instead.
		}
	}

	void ApplyParametersToComponent(UAudioComponent& AudioComponent, const FGeneratorSourceParameterStore& Store, bool bResetParameters)
	{
		if (bResetParameters)
		{
			AudioComponent.GetInstanceParameters() = { };
			AudioComponent.SetParameters({ });
		}

		if (Store.IsEmpty())
		{
			return;
		}

		const FInstancedPropertyBag& Bag = Store.GetConstParameters();
		const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
		if (!BagStruct)
		{
			return;
		}

		// A built-in the Sound consumes flows to the Sound; one it does not is applied natively. A
		// MetaSound only reports its inputs once its runtime resources are built, so initialize them
		// first; otherwise the exposure query returns nothing and a built-in the graph consumes would
		// be misrouted to a native control.
		USoundBase* Sound = AudioComponent.GetSound();
		if (UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(Sound))
		{
			MetaSound->InitResources();
		}
		const TSet<FName> ExposedNames = GetSoundExposedParameterNames(Sound);

		// Bag descriptors carry sanitized names; ParameterInfo is keyed identically and holds the
		// unsanitized Sound-asset parameter name used both for the exposure test and on FAudioParameter.
		const TMap<FName, FSourceParameterInfo>& ParamInfo = Store.GetParameterInfo();

		TArray<FAudioParameter> SoundParams;
		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			const FSourceParameterInfo* Info = ParamInfo.Find(Desc.Name);
			const FName OriginalName = Info ? Info->ParameterName : Desc.Name;

			if (IsBuiltInParameter(OriginalName) && !ExposedNames.Contains(OriginalName))
			{
				const TValueOrError<float, EPropertyBagResult> Value = Bag.GetValueFloat(Desc);
				if (Value.IsValid())
				{
					ApplyBuiltInParameter(AudioComponent, OriginalName, Value.GetValue());
				}
				continue;
			}

			FAudioParameter Param;
			if (BagEntryToAudioParameter(Bag, Desc, OriginalName, Param))
			{
				SoundParams.Add(MoveTemp(Param));
			}
		}

		if (!SoundParams.IsEmpty())
		{
			AudioComponent.SetParameters(MoveTemp(SoundParams));
		}
	}

	void ResetBuiltInDefaults(UAudioComponent& AudioComponent)
	{
		// Neutral baseline: unity volume/pitch multipliers, filters disabled. The members hold the
		// values the sound reads when it starts; the setters update a currently-playing sound.
		AudioComponent.SetVolumeMultiplier(1.0f);
		AudioComponent.SetPitchMultiplier(1.0f);

		AudioComponent.bEnableHighPassFilter = false;
		AudioComponent.SetHighPassFilterEnabled(false);

		AudioComponent.bEnableLowPassFilter = false;
		AudioComponent.SetLowPassFilterEnabled(false);
	}
} // namespace UE::Subsonic::AudioComponentPrivate
