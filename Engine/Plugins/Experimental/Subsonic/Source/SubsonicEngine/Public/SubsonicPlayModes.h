// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "UObject/ObjectMacros.h"

#include "SubsonicPlayModes.generated.h"

namespace UE::Subsonic
{
	// What a play does when its name already has Max Count sounds playing, as Play Source and Play Sound decide it. Below
	// Max Count, earlier sounds play out under either mode.
	UENUM()
	enum class ESubsonicTriggerMode : uint8
	{
		// Stops the name's oldest sound to make room for the new one. A Max Count of 1 plays one sound at a time.
		Steal,

		// Ignores the play, with a warning, and leaves the name's sounds to play out.
		Limit
	};

	// Whether a wave plays once or loops. A MetaSound plays as its graph does.
	//~ The sound container Play Source and Play Sound play from decides it (see FSoundContainer::PlaybackMode). A
	//~ MetaSound has no playback mode: one that declares the OneShot interface plays once, and any other plays until
	//~ stopped.
	UENUM(BlueprintType)
	enum class ESubsonicPlaybackMode : uint8
	{
		// Plays the wave once, whether or not it loops by itself.
		OneShot UMETA(DisplayName = "One Shot"),

		// Loops the wave until it is stopped, whether or not it loops by itself. The next play on its name stops it.
		//~ A loop never ends, so the next play stops it whatever the trigger mode.
		Loop
	};
} // namespace UE::Subsonic
