// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicActiveSoundModifier_Content.h"

#include "Components/AudioComponent.h"
#include "Internationalization/Internationalization.h"
#include "Sound/SoundBase.h"

namespace UE::Subsonic
{
#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundSetSound::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetSound_Header", "{Type} of {Handle} to {Modifier.Sound}");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_ActiveSoundModifier_SetSound::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FActiveSoundModifierContext& InContext) const
	{
		static const FName SoundPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetSound, Sound);

		const TObjectPtr<USoundBase>* ResolvedSound = GetParameter<TObjectPtr<USoundBase>>(InContext, SoundPropName, StaticStruct());
		if (!ResolvedSound || !*ResolvedSound)
		{
			return;
		}

		AudioComponent.SetSound(*ResolvedSound);
	}
} // namespace UE::Subsonic
