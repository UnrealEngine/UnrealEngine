// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicActiveSoundModifier_Playback.h"

#include "Components/AudioComponent.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_ActiveSoundModifier_Play::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName StartTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_Play, StartTime);

		const float ResolvedStartTime = ResolveParameter<float>(InContext, StartTimePropName, StaticStruct());

		AudioComponent.Play(ResolvedStartTime);
	}

	void FSubsonicEventAction_ActiveSoundModifier_Stop::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		AudioComponent.Stop();
	}

	void FSubsonicEventAction_ActiveSoundModifier_FadeIn::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeIn, Duration);
		static const FName StartTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeIn, StartTime);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeIn, VolumeLevel);

		const float ResolvedDuration = ResolveParameter<float>(InContext, DurationPropName, StaticStruct());
		const float ResolvedStartTime = ResolveParameter<float>(InContext, StartTimePropName, StaticStruct());
		const float ResolvedVolumeLevel = ResolveParameter<float>(InContext, VolumeLevelPropName, StaticStruct());

		AudioComponent.FadeIn(ResolvedDuration, ResolvedVolumeLevel, ResolvedStartTime, Curve);
	}

	void FSubsonicEventAction_ActiveSoundModifier_FadeOut::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeOut, Duration);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeOut, VolumeLevel);

		const float ResolvedDuration = ResolveParameter<float>(InContext, DurationPropName, StaticStruct());
		const float ResolvedVolumeLevel = ResolveParameter<float>(InContext, VolumeLevelPropName, StaticStruct());

		AudioComponent.FadeOut(ResolvedDuration, ResolvedVolumeLevel, Curve);
	}

	void FSubsonicEventAction_ActiveSoundModifier_AdjustVolume::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_AdjustVolume, Duration);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_AdjustVolume, VolumeLevel);

		const float ResolvedDuration = ResolveParameter<float>(InContext, DurationPropName, StaticStruct());
		const float ResolvedVolumeLevel = ResolveParameter<float>(InContext, VolumeLevelPropName, StaticStruct());

		AudioComponent.AdjustVolume(ResolvedDuration, ResolvedVolumeLevel, Curve);
	}

	void FSubsonicEventAction_ActiveSoundModifier_SetPaused::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName PausedPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetPaused, bPaused);

		const bool* ResolvedPaused = GetParameter<bool>(InContext, PausedPropName, StaticStruct());
		if (!ResolvedPaused)
		{
			return;
		}

		AudioComponent.SetPaused(*ResolvedPaused);
	}
} // namespace UE::Subsonic
