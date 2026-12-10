// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// The editor step table of Launch and its functions.

#if WITH_EDITOR && PLATFORM_WINDOWS

static constexpr UE::MainLoop::FStepId GPerfCountersStep("Launch.PerfCounters");

static void InitPerfCounters(UE::MainLoop::FContext&)
{
	FWindowsPlatformPerfCounters::Init();
}

static void ExitPerfCounters(UE::MainLoop::FContext&)
{
	FWindowsPlatformPerfCounters::Shutdown();
}

// Editor owned. These belong in steps registered by an editor module once one can register before the pools are made.
static const UE::MainLoop::FStep GLaunchEditorSteps[] =
{
	{ .Id = GPerfCountersStep, .Function = InitPerfCounters,
		.After = { UE::MainLoop::Steps::ThreadPools }, .Before = { UE::MainLoop::Steps::Stats } },
	{ .Id = GPerfCountersStep, .Phase = UE::MainLoop::EPhase::Exit, .Function = ExitPerfCounters, .After = { UE::MainLoop::Steps::TaskGraph } },
};

#endif // WITH_EDITOR && PLATFORM_WINDOWS
