// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RECORDING_ENABLED
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "VisualLogger/VisualLogger.h"

namespace RewindDebugger
{
	class FRewindDebuggerVLogRuntime : public IRewindDebuggerRuntimeExtension
	{
	public:
		virtual void RecordingStarted() override
		{
			// start recording visual logger data
			bWasRecording = FVisualLogger::Get().IsRecording();
			FVisualLogger::Get().SetIsRecordingToTrace(true);
		}

		virtual void RecordingStopped() override
		{
			// stop recording visual logger data
			FVisualLogger::Get().SetIsRecordingToTrace(false);
			if (!bWasRecording)
			{
				FVisualLogger::Get().SetIsRecording(false);
			}
		}

	private:
		bool bWasRecording = false;
	};
}
#endif // UE_DEBUG_RECORDING_ENABLED
