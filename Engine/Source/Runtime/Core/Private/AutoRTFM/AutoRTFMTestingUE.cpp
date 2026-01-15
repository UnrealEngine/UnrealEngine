// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/AutoRTFMTestingUE.h"

#include "HAL/PlatformStackWalk.h"

#if AUTORTFM_ENABLE_TEST_UTILS

void AutoRTFM::Testing::PrintCallstackOnCrash()
{
	AutoRTFM::Testing::OnCrash([](const AutoRTFM::Testing::FCrashInfo& Info)
	{
		static constexpr uint32 MaxCallstackDepth = 256;
		uint64 Callstack[MaxCallstackDepth] = {};
		uint32 NumFrames = FPlatformStackWalk::CaptureStackBackTrace(Callstack, MaxCallstackDepth);
		uint64* Frames = Callstack;
		for (uint32 FrameIndex = 0; FrameIndex < NumFrames; FrameIndex++)
		{
			if (Frames[FrameIndex] == reinterpret_cast<uint64>(Info.ProgramCounter))
			{
				Frames += FrameIndex;
				NumFrames -= FrameIndex;
				break;
			}
		}
		fprintf(stderr, "=== Critical error: %s ===\n", Info.Kind);
		for (uint32 FrameIndex = 0; FrameIndex < NumFrames; FrameIndex++)
		{
			static constexpr uint32 StringSize = 1024;
			char String[StringSize] = {};
			FPlatformStackWalk::ProgramCounterToHumanReadableString(
				static_cast<int32>(FrameIndex), Frames[FrameIndex], String, StringSize);
			fprintf(stderr, "%s\n", String);
		}
	});
}

#endif // AUTORTFM_ENABLE_TEST_UTILS
