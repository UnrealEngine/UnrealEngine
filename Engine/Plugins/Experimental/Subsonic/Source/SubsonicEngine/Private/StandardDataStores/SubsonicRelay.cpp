// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StandardDataStores/SubsonicRelay.h"

#include "AudioMixerDevice.h"
#include "SubsonicGenerator.h"

namespace UE::Subsonic
{
	namespace RelayPrivate
	{
		// Runs one relayed command on its target, on the audio render thread.
		struct FApplyCommand
		{
			FSubsonicGenerator& Target;

			void operator()(const FRelayCommand::FSetParameters& Command) const
			{
				if (Command.Payload.IsValid())
				{
					Target.ApplyParameters(*Command.Payload);
				}
			}

			void operator()(const FRelayCommand::FSetLevels& Command) const
			{
				Target.ApplyLevels(Command.Levels);
			}

			void operator()(const FRelayCommand::FPlay&) const
			{
				Target.Play();
			}

			void operator()(const FRelayCommand::FStop& Command) const
			{
				Target.Stop(Command.ReleaseTime);
			}
		};
	} // namespace RelayPrivate

	void FSubsonicRelay::EnqueueCommand(FRelayCommand&& Cmd)
	{
		FScopeLock ScopeLock(&CommandLock);
		PendingCommands.Add(MoveTemp(Cmd));
	}

	void FSubsonicRelay::Tick(Audio::FMixerDevice& MixerDevice)
	{
		TArray<FRelayCommand> Commands;
		{
			FScopeLock ScopeLock(&CommandLock);
			Commands = MoveTemp(PendingCommands);
			// PendingCommands is now empty after move
		}

		if (Commands.IsEmpty())
		{
			return;
		}

		MixerDevice.AudioRenderThreadCommand([Cmds = MoveTemp(Commands)]()
		{
			for (const FRelayCommand& Cmd : Cmds)
			{
				if (Cmd.Target)
				{
					Visit(RelayPrivate::FApplyCommand{ *Cmd.Target }, Cmd.Command);
				}
			}
		});
	}
} // namespace UE::Subsonic
