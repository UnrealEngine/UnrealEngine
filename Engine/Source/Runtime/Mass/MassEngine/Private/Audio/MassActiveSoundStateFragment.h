// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Audio/MassActiveSoundHandle.h"
#include "Audio/MassEngineActiveSoundFragments.h"
#include "Mass/EntityElementTypes.h"
#include "Math/Transform.h"

#include "MassActiveSoundStateFragment.generated.h"

/**
 * Derived playback state of one sound entity.
 *
 * Lives in the module's private headers because UMassActiveSoundCreateProcessor is its only author.
 * The audio passes own the whole lifetime of the sound behind it, so nothing outside them has a reason to read or write it.
 *
 * The handle is the entity's audio component id, and AppliedPlayState is what that id was last told to do.
 * The update pass issues only the transitions between AppliedPlayState and FMassActiveSoundFragment::PlayState,
 * so a signal that changed something else does not restart the sound.
 */
USTRUCT()
struct FMassActiveSoundStateFragment : public FMassFragment
{
	GENERATED_BODY()

	UE::MassEngine::FActiveSoundHandle Sound;

	/**
	 * The FMassActiveSoundFragment::PlayEpoch the device was last driven with, so a new play of an entity believed to be playing still restarts it.
	 * Carried even for a play that could not start, which leaves AppliedPlayState at Stopped and retries on the next playback signal.
	 */
	uint32 AppliedPlayEpoch = UE::MassEngine::ActiveSound::InitialPlayEpoch;

	/**
	 * The state the device was last driven to, which is not always the authored one:
	 * a Playing entity whose sound could not start (no asset, or a world with no audio device) stays Stopped here.
	 * Its presence is what lets the update pass retry on the next playback signal.
	 */
	EMassActiveSoundPlayState AppliedPlayState = EMassActiveSoundPlayState::Stopped;

	/**
	 * The render pose the device was last given for the sound.
	 * A render pose signal can leave it as it was, as a change of a mesh's render transform override does, and then nothing is sent.
	 */
	FTransform AppliedTransform = FTransform::Identity;
};
