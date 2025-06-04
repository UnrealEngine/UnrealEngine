// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EpicRtcAudioCapturer.h"
#include "EpicRtcConferenceUtils.h"
#include "TickableTask.h"

namespace UE::PixelStreaming2
{
	class FSharedTickableTasks
	{
	public:
		FSharedTickableTasks(
			TSharedPtr<FEpicRtcTickConferenceTask>&& InTickConferenceTask)
			: TickConferenceTask(MoveTemp(InTickConferenceTask)){};
		

		TSharedPtr<FEpicRtcAudioCapturer> GetAudioCapturer()
		{
			if (!AudioCapturer)
			{
				AudioCapturer = FEpicRtcAudioCapturer::Create();
			}
			return AudioCapturer;
		}

	private:
		
		TSharedPtr<FEpicRtcTickConferenceTask> TickConferenceTask;
		TSharedPtr<FEpicRtcAudioCapturer>	   AudioCapturer;
	};
} // namespace UE::PixelStreaming2
