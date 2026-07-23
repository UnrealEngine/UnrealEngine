// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "SubsonicAudioComponentModifier_Mix.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Set Volume")
	struct FSubsonicEventAction_AudioComponentModifier_SetVolume : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetVolume() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// Volume multiplier applied to the component.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Volume = 1.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Pitch")
	struct FSubsonicEventAction_AudioComponentModifier_SetPitch : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetPitch() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// Pitch multiplier applied to the component.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Pitch = 1.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Low Pass Filter")
	struct FSubsonicEventAction_AudioComponentModifier_SetLowPassFilter : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetLowPassFilter() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// Whether the additional low pass filter stage is applied.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bEnabled = true;

		// Low pass filter cutoff frequency in Hz. Lowest cutoff among active sources wins.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Frequency = 20000.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set High Pass Filter")
	struct FSubsonicEventAction_AudioComponentModifier_SetHighPassFilter : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetHighPassFilter() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// Whether the additional high pass filter stage is applied.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bEnabled = true;

		// High pass filter cutoff frequency in Hz. Highest cutoff among active sources wins.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float Frequency = 0.0f;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Volume")
	struct FSubsonicEventAction_AudioComponentSetVolume : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetVolume Modifier;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Pitch")
	struct FSubsonicEventAction_AudioComponentSetPitch : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetPitch Modifier;
	};
} // namespace UE::Subsonic
