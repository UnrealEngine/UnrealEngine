// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "CoreMinimal.h"
#endif // UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

#include "EngineDefines.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "VisualLogger/VisualLogger.h"

namespace RewindDebugger
{
	class FRewindDebuggerVLogRuntime : public IRewindDebuggerRuntimeExtension
	{
#if ENABLE_VISUAL_LOG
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
#endif // ENABLE_VISUAL
	};
}
