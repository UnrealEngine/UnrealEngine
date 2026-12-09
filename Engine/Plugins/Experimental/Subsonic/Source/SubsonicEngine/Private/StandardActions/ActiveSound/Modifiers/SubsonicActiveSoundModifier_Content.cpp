// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicActiveSoundModifier_Content.h"

#include "Internationalization/Internationalization.h"
#include "Sound/SoundBase.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"

namespace UE::Subsonic
{
#if WITH_EDITOR
	FText FSubsonicEventAction_ActiveSoundSetSound::GetHeaderFormat() const
	{
		return NSLOCTEXT("SubsonicEngine", "ActiveSoundSetSound_Header", "{Type} of {Handle} to {Modifier.Sound}");
	}
#endif // WITH_EDITOR

	void FSubsonicEventAction_ActiveSoundModifier_SetSound::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName SoundPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_SetSound, Sound);

		const TObjectPtr<USoundBase>* ResolvedSound = GetParameter<TObjectPtr<USoundBase>>(InContext, SoundPropName, StaticStruct());
		if (!ResolvedSound || !*ResolvedSound)
		{
			return;
		}

		ActiveSound.SetSound(*ResolvedSound);
	}
} // namespace UE::Subsonic
