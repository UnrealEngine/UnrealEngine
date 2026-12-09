// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Components/AudioComponent.h" // EAudioFaderCurve
#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"

#include "SubsonicActiveSoundModifier_Playback.generated.h"


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Play")
	struct FSubsonicEventAction_ActiveSoundModifier_Play : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_Play() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// Play StartTime Offset (plays immediately if 0.0)
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float StartTime = 0.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Stop")
	struct FSubsonicEventAction_ActiveSoundModifier_Stop : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_Stop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;
	};

	// Hidden from the modifier menus: Play Sound's Attack fades a sound in, and Stop Sound's release fades it out.
	USTRUCT(MinimalAPI, DisplayName = "Fade In", meta = (Hidden))
	struct FSubsonicEventAction_ActiveSoundModifier_FadeIn : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_FadeIn() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// Curve applied to the fade.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		EAudioFaderCurve Curve = EAudioFaderCurve::Linear;

		// Duration of the fade in seconds.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Duration = 1.0f;

		// Play StartTime offset in seconds (plays from the start if 0.0).
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float StartTime = 0.0f;

		// Volume level to fade toward.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float VolumeLevel = 1.0f;
	};

	// Hidden from the modifier menus, as Fade In is.
	USTRUCT(MinimalAPI, DisplayName = "Fade Out", meta = (Hidden))
	struct FSubsonicEventAction_ActiveSoundModifier_FadeOut : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_FadeOut() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// Curve applied to the fade.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		EAudioFaderCurve Curve = EAudioFaderCurve::Linear;

		// Duration of the fade in seconds.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Duration = 1.0f;

		// Volume level to fade toward before stopping.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float VolumeLevel = 0.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Adjust Volume")
	struct FSubsonicEventAction_ActiveSoundModifier_AdjustVolume : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_AdjustVolume() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// Curve applied to the volume ramp.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		EAudioFaderCurve Curve = EAudioFaderCurve::Linear;

		// Duration of the volume ramp in seconds.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Duration = 1.0f;

		// Volume level to ramp live playback toward.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float VolumeLevel = 1.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Paused")
	struct FSubsonicEventAction_ActiveSoundModifier_SetPaused : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_SetPaused() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

#if WITH_EDITOR
		// True or false, as bPaused is authored.
		virtual FText GetHeaderValue() const override;
#endif // WITH_EDITOR

		// Whether the active sound is paused.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bPaused = true;
	};
} // namespace UE::Subsonic
