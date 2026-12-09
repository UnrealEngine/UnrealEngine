// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicActiveSoundModifier_Reactive.h"

#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "SubsonicExecutor.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_ActiveSoundModifier_ExecuteOnFinished::Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const
	{
		static const FName EventPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_ActiveSoundModifier_ExecuteOnFinished, Event);

		const FName* ResolvedEvent = GetParameter<FName>(InContext, EventPropName, StaticStruct());
		if (!ResolvedEvent || ResolvedEvent->IsNone())
		{
			return;
		}

		// Keyed by this action, so executing it again on the same sound rebinds rather than adding a second listener. Each
		// executor has a sound of its own, so the action, which every executor shares, fires once per executor.
		ActiveSound.SetFinishedListener(this, FSubsonicActiveSoundInstance::FOnActiveSoundFinished::FDelegate::CreateLambda(
			[ExecWeakPtr = InExecutor.AsWeak(), EventName = *ResolvedEvent](FSubsonicActiveSoundInstance&, const bool bFailedToStart)
			{
				// A start the device rejected never played, so it never finished either, as UAudioComponent::OnAudioFinished has it.
				if (bFailedToStart)
				{
					return;
				}

				if (TSharedPtr<const Core::FSubsonicExecutor> ExecPtr = ExecWeakPtr.Pin())
				{
					ExecPtr->ExecuteEvent(EventName, { });
				}
			}));
	}
} // namespace UE::Subsonic
