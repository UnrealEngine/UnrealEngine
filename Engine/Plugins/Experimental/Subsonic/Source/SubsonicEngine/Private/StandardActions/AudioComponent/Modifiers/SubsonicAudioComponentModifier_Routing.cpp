// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Routing.h"

#include "Algo/Transform.h"
#include "Components/AudioComponent.h"
#include "IAudioModulation.h"

#if WITH_EDITOR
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

	const FSlateBrush* FSubsonicEventAction_AudioComponentSetConcurrency::GetEditorIcon() const
	{
		if (const FSlateBrush* ConcurrencyIcon = FSlateIconFinder::FindIconBrushForClass(USoundConcurrency::StaticClass()))
		{
			return ConcurrencyIcon;
		}

		return Super::GetEditorIcon();
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic
