// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicExecutorHost.h"

#include "AudioDevice.h"
#include "Engine/World.h"
#include "SubsonicCoreLog.h"
#include "SubsonicEventCollectionObjects.h"


namespace UE::Subsonic
{
	FExecutorHost::FExecutorHost() = default;

	FExecutorHost::~FExecutorHost()
	{
		Stop();
	}

	bool FExecutorHost::ShouldRunExecutor(const UWorld& World)
	{
		return ShouldRunExecutor(World.IsGameWorld(), World.GetNetMode());
	}

	bool FExecutorHost::ShouldRunExecutor(bool bIsGameWorld, ENetMode NetMode)
	{
		return bIsGameWorld && NetMode != NM_DedicatedServer;
	}

	bool FExecutorHost::Start(UObject& Owner, const UWorld& World, const USubsonicEventCollection& Collection)
	{
		Stop();

		if (!ShouldRunExecutor(World))
		{
			return false;
		}

		// INDEX_NONE resolves to the main audio device, as it does for any Subsonic executor.
		Audio::FDeviceId DeviceId = INDEX_NONE;
		if (const FAudioDevice* AudioDevice = World.GetAudioDeviceRaw())
		{
			DeviceId = AudioDevice->DeviceID;
		}

		Executor.Reset(USubsonicEventCollectionExecutor::Create(Owner, NAME_None, Collection, DeviceId));
		return IsRunning();
	}

	void FExecutorHost::Stop()
	{
		if (Executor.IsValid())
		{
			Executor->Unregister();
			Executor.Reset();
		}
	}

	bool FExecutorHost::IsRunning() const
	{
		return Executor.IsValid() && Executor->IsValid();
	}

	USubsonicEventCollectionExecutor* FExecutorHost::GetExecutor() const
	{
		return Executor.Get();
	}

	int32 FExecutorHost::ExecuteRecordedEvents(TConstArrayView<FRecordedEvent> Record)
	{
		int32 NumExecuted = 0;
		for (const FRecordedEvent& RecordedEvent : Record)
		{
			if (LastExecutedSequence.IsSet())
			{
				const int64 LastSequence = LastExecutedSequence.GetValue();
				if (RecordedEvent.Sequence <= LastSequence)
				{
					continue;
				}

				if (RecordedEvent.Sequence > LastSequence + 1)
				{
					UE_LOGF(LogSubsonic, Warning, "Subsonic: %lld recorded event(s) were dropped before this host saw them; continuing with '%ls'.",
						RecordedEvent.Sequence - LastSequence - 1, *RecordedEvent.EventName.ToString());
				}
			}

			LastExecutedSequence = RecordedEvent.Sequence;

			if (IsRunning() && Executor->ExecuteEvent(RecordedEvent.EventName, RecordedEvent.Parameters))
			{
				++NumExecuted;
			}
		}

		return NumExecuted;
	}

	void FExecutorHost::SetLastExecutedSequence(int64 Sequence)
	{
		LastExecutedSequence = Sequence;
	}

	TOptional<int64> FExecutorHost::GetLastExecutedSequence() const
	{
		return LastExecutedSequence;
	}
} // namespace UE::Subsonic
