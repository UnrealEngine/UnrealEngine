// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoopFrame.h"

#include "CoreGlobals.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/Optional.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"

namespace UE::MainLoop
{

bool FMainLoopLimits::IsReached(const FMainLoopTicker& Ticker) const
{
	return (MaxFrames && Ticker.GetFrameCount() > MaxFrames) || (MaxSeconds && Ticker.GetElapsedSeconds() > MaxSeconds);
}

FMainLoopLimits FMainLoopLimits::ReadCommandLine(const TCHAR* CommandLine)
{
	FMainLoopLimits Limits;

#if (!UE_BUILD_SHIPPING || ENABLE_PGO_PROFILE)
	float MaxSeconds = 0;
	FParse::Value(CommandLine, TEXT("SECONDS="), MaxSeconds);
	Limits.MaxSeconds = MaxSeconds;

	// -benchmarkseconds= only applies when benchmarking and then wins over -seconds=, so a platform with a benchmark
	// toggle does not have to remove -seconds= as well.
	if (FApp::IsBenchmarking())
	{
		if (FParse::Value(CommandLine, TEXT("BENCHMARKSECONDS="), MaxSeconds) && MaxSeconds)
		{
			Limits.MaxSeconds = MaxSeconds;
		}
	}

	float FixedFPS = 0;
	FParse::Value(CommandLine, TEXT("FPS="), FixedFPS);
	if (FixedFPS > 0)
	{
		FApp::SetFixedDeltaTime(1 / FixedFPS);
	}
#endif

	Limits.MaxFrames = FMath::TruncToInt(Limits.MaxSeconds / FApp::GetFixedDeltaTime());
	return Limits;
}

void FlushThreadedLogs()
{
	GLog->FlushThreadedLogs(EOutputDeviceRedirectorFlushOptions::Async);

	// wait for logging from two ticks ago to be flushed
	static int32 FenceIndex = 0;
	static TOptional<FOutputDeviceFence> Fences[2];
	FenceIndex ^= 1;
	Fences[FenceIndex] = GLog->CreateFence();
	if (const TOptional<FOutputDeviceFence>& PreviousFence = Fences[FenceIndex ^ 1])
	{
		PreviousFence->Wait();
	}
}

} // namespace UE::MainLoop
