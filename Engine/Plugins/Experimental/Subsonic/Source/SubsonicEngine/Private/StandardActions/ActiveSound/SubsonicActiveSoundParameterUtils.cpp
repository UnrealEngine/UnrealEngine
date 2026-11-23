// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/ActiveSound/SubsonicActiveSoundParameterUtils.h"

#include "AudioParameter.h"
#include "DSP/Dsp.h"
#include "MetasoundSource.h"
#include "Sound/SoundBase.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioParameterConversion.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicGeneratorSourceParameterStore.h"

namespace UE::Subsonic::ActiveSoundPrivate
{
	// True when Name is one of the always-on built-in Default parameters that map to a native
	// playback control rather than a Sound input.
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

	// Forwards a single built-in parameter to the matching native playback control, converting
	// from the GeneratorSource canonical unit into the engine control space.
	static void ApplyBuiltInParameter(FSubsonicActiveSoundInstance& ActiveSound, FName Name, float Value)
	{
		if (Name == BuiltInParameters::Volume)
		{
			// Decibels -> linear gain multiplier (0 dB = unity).
			ActiveSound.SetVolumeMultiplier(Audio::ConvertToLinear(Value));
		}
		else if (Name == BuiltInParameters::PitchShift)
		{
			// Semitones -> frequency ratio (0 semitones = unity).
			ActiveSound.SetPitchMultiplier(Audio::GetFrequencyMultiplier(Value));
		}
		else if (Name == BuiltInParameters::HighpassCutoff)
		{
			// Hz. A nonpositive cutoff disables the filter, matching the generator DSP.
			ActiveSound.SetHighPassFilter(Value > 0.0f, Value);
		}
		else if (Name == BuiltInParameters::LowpassCutoff)
		{
			// Hz. A nonpositive cutoff disables the filter, matching the generator DSP.
			ActiveSound.SetLowPassFilter(Value > 0.0f, Value);
		}
		else if (Name == BuiltInParameters::ReleaseTime)
		{
			// A sound has no release-time control and a fade out cannot reproduce the generator's
			// per-source release, so a ReleaseTime the Sound does not consume is ignored.
			// A Sound that exposes a ReleaseTime input receives it via SetParameters instead.
		}
	}

	void ApplyParametersToActiveSound(FSubsonicActiveSoundInstance& ActiveSound, const FGeneratorSourceParameterStore& Store, bool bResetParameters)
	{
		if (bResetParameters)
		{
			ActiveSound.ResetParameters();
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
		USoundBase* Sound = ActiveSound.GetSound();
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
					ApplyBuiltInParameter(ActiveSound, OriginalName, Value.GetValue());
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
			ActiveSound.SetParameters(MoveTemp(SoundParams));
		}
	}

	void ResetBuiltInDefaults(FSubsonicActiveSoundInstance& ActiveSound)
	{
		// Neutral baseline: unity volume/pitch multipliers, filters disabled. The values are both what the
		// sound reads when it starts and what reaches one already playing.
		ActiveSound.SetVolumeMultiplier(1.0f);
		ActiveSound.SetPitchMultiplier(1.0f);
		ActiveSound.SetHighPassFilter(false, 0.0f);
		ActiveSound.SetLowPassFilter(false, 0.0f);
	}
} // namespace UE::Subsonic::ActiveSoundPrivate
