// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicActiveSoundModifier_Playback.h"

#include "StandardDataStores/SubsonicActiveSoundInstance.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_ActiveSoundModifier_Play::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName StartTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_Play, StartTime);

		const float ResolvedStartTime = ResolveParameter<float>(InContext, StartTimePropName, StaticStruct());

		ActiveSound.Play(ResolvedStartTime);
	}

	void FSubsonicEventAction_ActiveSoundModifier_Stop::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		ActiveSound.Stop();
	}

	void FSubsonicEventAction_ActiveSoundModifier_FadeIn::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeIn, Duration);
		static const FName StartTimePropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeIn, StartTime);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeIn, VolumeLevel);

		const float ResolvedDuration = ResolveParameter<float>(InContext, DurationPropName, StaticStruct());
		const float ResolvedStartTime = ResolveParameter<float>(InContext, StartTimePropName, StaticStruct());
		const float ResolvedVolumeLevel = ResolveParameter<float>(InContext, VolumeLevelPropName, StaticStruct());

		ActiveSound.FadeIn(ResolvedDuration, ResolvedVolumeLevel, ResolvedStartTime, static_cast<::Audio::EFaderCurve>(Curve));
	}

	void FSubsonicEventAction_ActiveSoundModifier_FadeOut::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeOut, Duration);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_FadeOut, VolumeLevel);

		const float ResolvedDuration = ResolveParameter<float>(InContext, DurationPropName, StaticStruct());
		const float ResolvedVolumeLevel = ResolveParameter<float>(InContext, VolumeLevelPropName, StaticStruct());

		ActiveSound.FadeOut(ResolvedDuration, ResolvedVolumeLevel, static_cast<::Audio::EFaderCurve>(Curve));
	}

	void FSubsonicEventAction_ActiveSoundModifier_AdjustVolume::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName DurationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_AdjustVolume, Duration);
		static const FName VolumeLevelPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_AdjustVolume, VolumeLevel);

		const float ResolvedDuration = ResolveParameter<float>(InContext, DurationPropName, StaticStruct());
		const float ResolvedVolumeLevel = ResolveParameter<float>(InContext, VolumeLevelPropName, StaticStruct());

		ActiveSound.AdjustVolume(ResolvedDuration, ResolvedVolumeLevel, static_cast<::Audio::EFaderCurve>(Curve));
	}

#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundModifier_SetPaused::GetHeaderValue() const
	{
		return bPaused
			? NSLOCTEXT("SubsonicEngine", "ActiveSoundSetPaused_True", "true")
			: NSLOCTEXT("SubsonicEngine", "ActiveSoundSetPaused_False", "false");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_ActiveSoundModifier_SetPaused::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName PausedPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetPaused, bPaused);

		const bool* ResolvedPaused = GetParameter<bool>(InContext, PausedPropName, StaticStruct());
		if (!ResolvedPaused)
		{
			return;
		}

		ActiveSound.SetPaused(*ResolvedPaused);
	}
} // namespace UE::Subsonic
