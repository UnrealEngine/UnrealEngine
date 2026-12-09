// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "Templates/SharedPointer.h"


// Forward Declarations
namespace Audio
{
	class FMixerDevice;
} // namespace Audio

namespace UE::Subsonic
{
	class FSubsonicGenerator;

	using FRelayPayload = TSharedPtr<FGeneratorSourceParameterStore>;

	// Typed command for the per-device command queue on FSubsonicRelay: a target generator and one command for it, which
	// holds only its own data. Commands are expected to be added on the game thread but can be safely added from other
	// threads. All commands in one game tick are pushed to the audio render thread in a single batch.
	struct FRelayCommand
	{
		// Applies Payload's parameters to the target.
		struct FSetParameters
		{
			FRelayPayload Payload;
		};

		// Sends the target a live update of its level, pitch and filters (see FSubsonicGenerator::ApplyLevels).
		struct FSetLevels
		{
			SoundContainer::FGeneratorLevels Levels;
		};

		// Starts the target.
		struct FPlay
		{
		};

		// Stops the target, with ReleaseTime, if set, in place of the target's own release.
		struct FStop
		{
			TOptional<float> ReleaseTime;
		};

		template <typename CommandType>
		FRelayCommand(TSharedPtr<FSubsonicGenerator> InTarget, CommandType&& InCommand)
			: Target(MoveTemp(InTarget))
			, Command(TInPlaceType<std::decay_t<CommandType>>(), Forward<CommandType>(InCommand))
		{
		}

		TSharedPtr<FSubsonicGenerator> Target;
		TVariant<FSetParameters, FSetLevels, FPlay, FStop> Command;
	};

	// Per-device object responsible for communicating state changes to the audio render thread.
	class FSubsonicRelay
	{
	public:
		// Append a command to the pending queue (lock-protected).
		UE_INTERNAL void EnqueueCommand(FRelayCommand&& Cmd);

		// Game thread (called from the data store's Tick): flush pending commands into a single
		// AudioRenderThreadCommand lambda on the mixer device.
		UE_INTERNAL void Tick(::Audio::FMixerDevice& MixerDevice);

	private:
		FCriticalSection CommandLock;
		TArray<FRelayCommand> PendingCommands;
	};
} // namespace UE::Subsonic
