// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Audio/ActorSoundParameterInterface.h"
#include "GameFramework/Actor.h"
#include "Templates/Function.h"

#include "SubsonicActiveSoundTestOwner.generated.h"

namespace UE::Subsonic::Test
{
	// An actor that owns Subsonic sounds and runs OnGetActorSoundParams whenever one of them gathers its actor sound
	// parameters, so a test can act from inside a sound's own start, as an owner's Blueprint can.
	UCLASS(Transient, NotBlueprintable, HideDropdown)
	class ASubsonicActiveSoundTestOwner : public AActor, public IActorSoundParameterInterface
	{
		GENERATED_BODY()

	public:
		TFunction<void()> OnGetActorSoundParams;

		virtual void GetActorSoundParams_Implementation(TArray<FAudioParameter>& Params) const override
		{
			if (OnGetActorSoundParams)
			{
				OnGetActorSoundParams();
			}
		}
	};
} // namespace UE::Subsonic::Test
