// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Mix.h"

#include "Components/AudioComponent.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifier_SetVolume::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName VolumePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetVolume, Volume);

		const float* ResolvedVolume = GetParameter<float>(InContext, VolumePropName, StaticStruct());
		if (!ResolvedVolume)
		{
			return;
		}

		AudioComponent.SetVolumeMultiplier(*ResolvedVolume);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetPitch::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName PitchPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetPitch, Pitch);

		const float* ResolvedPitch = GetParameter<float>(InContext, PitchPropName, StaticStruct());
		if (!ResolvedPitch)
		{
			return;
		}

		AudioComponent.SetPitchMultiplier(*ResolvedPitch);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetLowPassFilter::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName EnabledPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetLowPassFilter, bEnabled);
		static const FName FrequencyPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetLowPassFilter, Frequency);

		const bool* ResolvedEnabled = GetParameter<bool>(InContext, EnabledPropName, StaticStruct());
		const float* ResolvedFrequency = GetParameter<float>(InContext, FrequencyPropName, StaticStruct());
		if (!ResolvedEnabled || !ResolvedFrequency)
		{
			return;
		}

		AudioComponent.SetLowPassFilterFrequency(*ResolvedFrequency);
		AudioComponent.SetLowPassFilterEnabled(*ResolvedEnabled);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetHighPassFilter::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName EnabledPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetHighPassFilter, bEnabled);
		static const FName FrequencyPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetHighPassFilter, Frequency);

		const bool* ResolvedEnabled = GetParameter<bool>(InContext, EnabledPropName, StaticStruct());
		const float* ResolvedFrequency = GetParameter<float>(InContext, FrequencyPropName, StaticStruct());
		if (!ResolvedEnabled || !ResolvedFrequency)
		{
			return;
		}

		AudioComponent.SetHighPassFilterFrequency(*ResolvedFrequency);
		AudioComponent.SetHighPassFilterEnabled(*ResolvedEnabled);
	}
} // namespace UE::Subsonic
