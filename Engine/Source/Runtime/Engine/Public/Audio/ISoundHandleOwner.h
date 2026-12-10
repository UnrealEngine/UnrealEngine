// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Audio.h"
#include "Audio/ISoundHandleSystem.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

class UE_DEPRECATED(6.0, "ISoundHandleSystem was never completed. Use UAudioComponent to play sounds from gameplay.") ISoundHandleOwner
{
public:
	virtual ~ISoundHandleOwner() = default;
	
	Audio::EResult CreateSoundHandle(USoundBase* Sound, Audio::FSoundHandleID& OutSoundHandleID)
	{
		return Audio::EResult::Failure;
	}
	
	/**
	 * Called when the sound handle is being removed from a ISoundHandle implementer,
	 * i.e. when the active sound it handles is notified for delete
	 */
	virtual void OnSoundHandleRemoved() {}
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
