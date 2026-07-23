// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Content.h"

#include "Components/AudioComponent.h"
#include "Sound/SoundBase.h"

namespace UE::Subsonic
{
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
