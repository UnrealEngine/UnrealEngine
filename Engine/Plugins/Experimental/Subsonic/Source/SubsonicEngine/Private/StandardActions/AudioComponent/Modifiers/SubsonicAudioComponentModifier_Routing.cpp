// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Routing.h"

#include "Algo/Transform.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "IAudioModulation.h"
#include "SubsonicCoreLog.h"

#if WITH_EDITOR
#include "Internationalization/Internationalization.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "Styling/SlateIconFinder.h"
#endif // WITH_EDITOR

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifier_SetAttenuation::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName AttenuationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetAttenuation, Attenuation);

		const TObjectPtr<USoundAttenuation>* ResolvedAttenuation = GetParameter<TObjectPtr<USoundAttenuation>>(InContext, AttenuationPropName, StaticStruct());
		if (!ResolvedAttenuation)
		{
			return;
		}

		const bool bIsPositioned = AudioComponent.IsRegistered();
		const UWorld* World = AudioComponent.GetWorld();
		if (World && (World->WorldType != EWorldType::Editor))
		{
			UE_CLOGF(AudioComponent.IsPlaying(), LogSubsonic, Display,
				"Set Attenuation on audio component '%ls' does not affect playback already in progress: "
				"order the attenuation action ahead of the action that starts playback.",
				*AudioComponent.GetName());

			UE_CLOGF(*ResolvedAttenuation && !bIsPositioned, LogSubsonic, Warning,
				"Ignoring attenuation on audio component '%ls': the owning executor has no parent "
				"carrying a world transform, so the sound stays non-spatialized.",
				*AudioComponent.GetName());
		}

		const bool bAttenuate = *ResolvedAttenuation != nullptr && bIsPositioned;
		AudioComponent.bAllowSpatialization = bAttenuate;
		AudioComponent.bReverb = bAttenuate;

		// Marks the sound as part of game simulation, which is what the flag means to the engine -- it
		// carries no spatialization of its own. Outside a game world a source is only started for a UI
		// sound, so clearing this is what leaves an attenuated audition silent.
		const bool bIsGameSound = bAttenuate && World && World->IsGameWorld();
		AudioComponent.bIsUISound = !bIsGameSound;

		AudioComponent.SetAttenuationSettings(*ResolvedAttenuation);
	}

	void FSubsonicEventAction_AudioComponentModifier_SetConcurrency::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		AudioComponent.ConcurrencySet = Concurrency;
	}

	void FSubsonicEventAction_AudioComponentModifier_SetModulationRouting::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		TSet<USoundModulatorBase*> ModulatorSet;
		Algo::Transform(Modulators, ModulatorSet, [](const TObjectPtr<USoundModulatorBase>& Modulator) { return Modulator.Get(); });
		AudioComponent.SetModulationRouting(ModulatorSet, Destination, RoutingMethod);
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_AudioComponentSetAttenuation::GetEditorIcon() const
	{
		if (const FSlateBrush* AttenuationIcon = FSlateIconFinder::FindIconBrushForClass(USoundAttenuation::StaticClass()))
		{
			return AttenuationIcon;
		}

		return Super::GetEditorIcon();
	}

	FText FSubsonicEventAction_AudioComponentSetAttenuation::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "AudioComponentSetAttenuation_Header", "{Type} of {Handle} to {Modifier.Attenuation}");
	}

	const FSlateBrush* FSubsonicEventAction_AudioComponentSetConcurrency::GetEditorIcon() const
	{
		if (const FSlateBrush* ConcurrencyIcon = FSlateIconFinder::FindIconBrushForClass(USoundConcurrency::StaticClass()))
		{
			return ConcurrencyIcon;
		}

		return Super::GetEditorIcon();
	}

	FText FSubsonicEventAction_AudioComponentSetConcurrency::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "AudioComponentSetConcurrency_Header", "{Type} of {Handle} to {Modifier.Concurrency}");
	}

	FText FSubsonicEventAction_AudioComponentSetModulationRouting::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "AudioComponentSetModulationRouting_Header", "{Type} of {Handle} to {Modifier.Modulators}");
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
