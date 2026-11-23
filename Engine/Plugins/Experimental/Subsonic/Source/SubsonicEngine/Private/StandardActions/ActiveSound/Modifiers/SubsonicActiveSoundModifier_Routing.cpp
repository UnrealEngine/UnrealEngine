// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicActiveSoundModifier_Routing.h"

#include "Engine/World.h"
#include "IAudioModulation.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "SubsonicCoreLog.h"

#if WITH_EDITOR
#include "Internationalization/Internationalization.h"
#include "Styling/SlateIconFinder.h"
#endif // WITH_EDITOR

namespace UE::Subsonic
{
	void FSubsonicEventAction_ActiveSoundModifier_SetAttenuation::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName AttenuationPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetAttenuation, Attenuation);

		const TObjectPtr<USoundAttenuation>* ResolvedAttenuation = GetParameter<TObjectPtr<USoundAttenuation>>(InContext, AttenuationPropName, StaticStruct());
		if (!ResolvedAttenuation)
		{
			return;
		}

		// A sound is positioned when the executor's parent gives it a transform to follow in a world, as a UAudioComponent
		// is positioned once registered with one.
		const UWorld* World = ActiveSound.GetWorld();
		const bool bIsPositioned = ActiveSound.HasTransformSource() && World != nullptr;
		if (World && (World->WorldType != EWorldType::Editor))
		{
			UE_CLOGF(ActiveSound.IsPlaying(), LogSubsonic, Display,
				"Set Attenuation on sound '%ls' does not affect playback already in progress: "
				"order the attenuation action ahead of the action that starts playback.",
				*ActiveSound.GetName().ToString());

			UE_CLOGF(*ResolvedAttenuation && !bIsPositioned, LogSubsonic, Warning,
				"Ignoring attenuation on sound '%ls': the owning executor has no parent "
				"carrying a world transform, so the sound stays non-spatialized.",
				*ActiveSound.GetName().ToString());
		}

		const bool bAttenuate = *ResolvedAttenuation != nullptr && bIsPositioned;

		// Marks the sound as part of game simulation, which is what the flag means to the engine -- it
		// carries no spatialization of its own. Outside a game world a source is only started for a UI
		// sound, so clearing this is what leaves an attenuated audition silent.
		const bool bIsGameSound = bAttenuate && World && World->IsGameWorld();
		ActiveSound.SetSpatialization(bAttenuate, /*bReverb*/ bAttenuate, /*bIsUISound*/ !bIsGameSound);
		ActiveSound.SetAttenuationSettings(*ResolvedAttenuation);
	}

	void FSubsonicEventAction_ActiveSoundModifier_SetConcurrency::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		ActiveSound.SetConcurrencySet(Concurrency);
	}

	void FSubsonicEventAction_ActiveSoundModifier_SetModulationRouting::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		ActiveSound.SetModulationRouting(Modulators, Destination, RoutingMethod);
	}

#if WITH_EDITOR
	const FSlateBrush* FSubsonicEventAction_ActiveSoundSetAttenuation::GetEditorIcon() const
	{
		if (const FSlateBrush* AttenuationIcon = FSlateIconFinder::FindIconBrushForClass(USoundAttenuation::StaticClass()))
		{
			return AttenuationIcon;
		}

		return Super::GetEditorIcon();
	}

	FText FSubsonicEventAction_ActiveSoundSetAttenuation::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetAttenuation_Header", "{Type} of {Handle} to {Modifier.Attenuation}");
	}

	const FSlateBrush* FSubsonicEventAction_ActiveSoundSetConcurrency::GetEditorIcon() const
	{
		if (const FSlateBrush* ConcurrencyIcon = FSlateIconFinder::FindIconBrushForClass(USoundConcurrency::StaticClass()))
		{
			return ConcurrencyIcon;
		}

		return Super::GetEditorIcon();
	}

	FText FSubsonicEventAction_ActiveSoundSetConcurrency::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetConcurrency_Header", "{Type} of {Handle} to {Modifier.Concurrency}");
	}

	FText FSubsonicEventAction_ActiveSoundSetModulationRouting::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetModulationRouting_Header", "{Type} of {Handle} to {Modifier.Modulators}");
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
