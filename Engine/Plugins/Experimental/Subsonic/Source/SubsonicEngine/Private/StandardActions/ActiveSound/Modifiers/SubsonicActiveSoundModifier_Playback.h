// Copyright Epic Games, Inc. All Rights Reserved.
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

	USTRUCT(MinimalAPI, DisplayName = "Fade In")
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

	USTRUCT(MinimalAPI, DisplayName = "Fade Out")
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

		// Whether the active sound is paused.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bPaused = true;
	};

	USTRUCT(MinimalAPI, DisplayName = "Fade In")
	struct FSubsonicEventAction_ActiveSoundFadeIn : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_FadeIn Modifier;
	};

	USTRUCT(MinimalAPI, DisplayName = "Fade Out")
	struct FSubsonicEventAction_ActiveSoundFadeOut : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_FadeOut Modifier;
	};
} // namespace UE::Subsonic
