// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "SubsonicGeneratorSourceParameterStore.h"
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

	// Typed command for the per-device command queue on FSubsonicRelay. Commands are expected to be added on the game thread but can
	//  be safely added from other threads. All commands in one game tick are pushed to the audio render thread in a single batch.
	struct FRelayCommand
	{
		enum class EType : uint8
		{
			SetParameters,
			Play,
			Stop
		};

		EType Type = EType::SetParameters;
		FRelayPayload Payload;
		TSharedPtr<FSubsonicGenerator> Target;

		// Stop only: the release this stop takes in place of the target's own ReleaseTime.
		TOptional<float> ReleaseTime;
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
