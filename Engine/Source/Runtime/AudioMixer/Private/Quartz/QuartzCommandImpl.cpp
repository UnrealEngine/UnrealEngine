// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Implementations of Engine-declared quartz command methods that touch AudioMixer-owned types
// (FMixerDevice / FQuartzClockManager). They live in the AudioMixer module so the Engine module's
// QuartzQuantizationUtilities translation unit names zero AudioMixer types. All callers are in AudioMixer.

#include "Sound/QuartzQuantizationUtilities.h"

#include "AudioMixerDevice.h"
#include "Quartz/AudioMixerClock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace Audio
{
	void IQuartzQuantizedCommand::OnQueued(const FQuartzQuantizedCommandInitInfo& InCommandInitInfo)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(QuartzQuantizedCommand::OnQueued);

		if (Audio::FMixerDevice* MixerDevice = InCommandInitInfo.OwningClockPointer->GetMixerDevice())
		{
			MixerDevice->QuantizedEventClockManager.PushLatencyTrackerResult(FQuartzCrossThreadMessage::RequestReceived());
		}

		GameThreadSubscribers.Append(InCommandInitInfo.GameThreadSubscribers);
		GameThreadDelegateID = InCommandInitInfo.GameThreadDelegateID;

		if (GameThreadSubscribers.Num())
		{
			FQuartzQuantizedCommandDelegateData Data;

			Data.CommandType = GetCommandType();
			Data.DelegateSubType = EQuartzCommandDelegateSubType::CommandOnQueued;
			Data.DelegateID = GameThreadDelegateID;

			for (auto& Subscriber : GameThreadSubscribers)
			{
				Subscriber.PushEvent(Data);
			}
		}

		UE_LOGF(LogAudioQuartz, Verbose, "OnQueued() called for quantized event type: [%ls]", *GetCommandName().ToString());
		OnQueuedCustom(InCommandInitInfo);
	}

	bool FQuartzQuantizedCommandHandle::Cancel()
	{
		checkSlow(MixerDevice);
		checkSlow(MixerDevice->IsAudioRenderingThread());

		if (CommandPtr && !OwningClockName.IsNone())
		{
			UE_LOGF(LogAudioQuartz, Verbose, "OnQueued() called for quantized event type: [%ls]", *CommandPtr->GetCommandName().ToString());
			return MixerDevice->QuantizedEventClockManager.CancelCommandOnClock(OwningClockName, CommandPtr);
		}

		return false;
	}

	void FQuartzQuantizedCommandHandle::Reset()
	{
		MixerDevice = nullptr;
		CommandPtr.Reset();
		OwningClockName = FName();
	}
} // namespace Audio
