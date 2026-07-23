// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicAudioComponentModifier_Reactive.h"

#include "Components/AudioComponent.h"
#include "SubsonicExecutor.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_AudioComponentModifier_ExecuteOnFinished::Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const
	{
		static const FName EventPropName = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_AudioComponentModifier_ExecuteOnFinished, Event);

		const FName* ResolvedEvent = GetParameter<FName>(InContext, EventPropName, StaticStruct());
		if (!ResolvedEvent || ResolvedEvent->IsNone())
		{
			return;
		}

		AudioComponent.OnAudioFinishedNative.Remove(ActiveDelegate);
		ActiveDelegate = AudioComponent.OnAudioFinishedNative.AddLambda([ExecWeakPtr = InExecutor.AsWeak(), EventName = *ResolvedEvent](UAudioComponent* Component)
		{
			if (TSharedPtr<const Core::FSubsonicExecutor> ExecPtr = ExecWeakPtr.Pin())
			{
				ExecPtr->ExecuteEvent(EventName, { });
			}
		});
	}
} // namespace UE::Subsonic
