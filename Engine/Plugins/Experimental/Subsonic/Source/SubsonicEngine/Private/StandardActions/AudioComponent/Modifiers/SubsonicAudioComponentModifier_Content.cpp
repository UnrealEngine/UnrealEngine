// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Content.h"

#include "Components/AudioComponent.h"
#include "Internationalization/Internationalization.h"
#include "Sound/SoundBase.h"

namespace UE::Subsonic
{
#if WITH_EDITOR
	FText FSubsonicEventAction_AudioComponentSetSound::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "AudioComponentSetSound_Header", "{Type} of {Handle} to {Modifier.Sound}");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_AudioComponentModifier_SetSound::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName SoundPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_SetSound, Sound);

		const TObjectPtr<USoundBase>* ResolvedSound = GetParameter<TObjectPtr<USoundBase>>(InContext, SoundPropName, StaticStruct());
		if (!ResolvedSound || !*ResolvedSound)
		{
			return;
		}

		AudioComponent.SetSound(*ResolvedSound);
	}
} // namespace UE::Subsonic
