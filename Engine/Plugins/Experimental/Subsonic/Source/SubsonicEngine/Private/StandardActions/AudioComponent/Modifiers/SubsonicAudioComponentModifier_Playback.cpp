// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Playback.h"

#include "Components/AudioComponent.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifier_Play::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName StartTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_Play, StartTime);

		const float* ResolvedStartTime = GetParameter<float>(InContext, StartTimePropName, StaticStruct());
		if (!ResolvedStartTime)
		{
			return;
		}

		AudioComponent.Play(*ResolvedStartTime);
	}

	void FSubsonicEventAction_AudioComponentModifier_Stop::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		AudioComponent.Stop();
	}

	void FSubsonicEventAction_AudioComponentModifier_FadeIn::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_FadeIn, Duration);
		static const FName StartTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_FadeIn, StartTime);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_FadeIn, VolumeLevel);

		const float* ResolvedDuration = GetParameter<float>(InContext, DurationPropName, StaticStruct());
		const float* ResolvedStartTime = GetParameter<float>(InContext, StartTimePropName, StaticStruct());
		const float* ResolvedVolumeLevel = GetParameter<float>(InContext, VolumeLevelPropName, StaticStruct());
		if (!ResolvedDuration || !ResolvedStartTime || !ResolvedVolumeLevel)
		{
			return;
		}

		AudioComponent.FadeIn(*ResolvedDuration, *ResolvedVolumeLevel, *ResolvedStartTime, Curve);
	}

	void FSubsonicEventAction_AudioComponentModifier_FadeOut::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_FadeOut, Duration);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_FadeOut, VolumeLevel);

		const float* ResolvedDuration = GetParameter<float>(InContext, DurationPropName, StaticStruct());
		const float* ResolvedVolumeLevel = GetParameter<float>(InContext, VolumeLevelPropName, StaticStruct());
		if (!ResolvedDuration || !ResolvedVolumeLevel)
		{
			return;
		}

		AudioComponent.FadeOut(*ResolvedDuration, *ResolvedVolumeLevel, Curve);
	}

	void FSubsonicEventAction_AudioComponentModifier_AdjustVolume::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_AdjustVolume, Duration);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_AdjustVolume, VolumeLevel);

		const float* ResolvedDuration = GetParameter<float>(InContext, DurationPropName, StaticStruct());
		const float* ResolvedVolumeLevel = GetParameter<float>(InContext, VolumeLevelPropName, StaticStruct());
		if (!ResolvedDuration || !ResolvedVolumeLevel)
		{
			return;
		}

		AudioComponent.AdjustVolume(*ResolvedDuration, *ResolvedVolumeLevel, Curve);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetPaused::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName PausedPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetPaused, bPaused);

		const bool* ResolvedPaused = GetParameter<bool>(InContext, PausedPropName, StaticStruct());
		if (!ResolvedPaused)
		{
			return;
		}

		AudioComponent.SetPaused(*ResolvedPaused);
	}
} // namespace UE::Subsonic
