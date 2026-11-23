// Copyright Epic Games, Inc. All Rights Reserved.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// The editor step table of Launch and its functions.

#if WITH_EDITOR

static constexpr UE::MainLoop::FStepId GLargeThreadPoolStep("Launch.LargeThreadPool");

static void InitLargeThreadPool(UE::MainLoop::FContext&)
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	// when we are in the editor we like to do things like build lighting and such
	// this thread pool can be used for those purposes
	GLargeThreadPool = new FQueuedLowLevelThreadPool();

	// we are only going to give dedicated servers one pool thread
	const int32 NumThreadsInThreadPool = FPlatformProperties::IsServerOnly() ? 1 : FPlatformMisc::NumberOfWorkerThreadsToSpawn();

	// GThreadPool will schedule on the LargeThreadPool but limit max concurrency to the given number.
	GThreadPool = new FQueuedThreadPoolWrapper(GLargeThreadPool, NumThreadsInThreadPool);
}

static void ExitLargeThreadPool(UE::MainLoop::FContext&)
{
	if (GLargeThreadPool != nullptr)
	{
		GLargeThreadPool->Destroy();
	}
}

#if PLATFORM_WINDOWS

static constexpr UE::MainLoop::FStepId GPerfCountersStep("Launch.PerfCounters");

static void InitPerfCounters(UE::MainLoop::FContext&)
{
	FWindowsPlatformPerfCounters::Init();
}

static void ExitPerfCounters(UE::MainLoop::FContext&)
{
	FWindowsPlatformPerfCounters::Shutdown();
}

#endif // PLATFORM_WINDOWS

// Editor owned. These belong in steps registered by an editor module once one can register before the pools are made.
static const UE::MainLoop::FStep GLaunchEditorSteps[] =
{
	{ .Id = GLargeThreadPoolStep, .Function = InitLargeThreadPool,
		.Requires = { UE::MainLoop::Steps::TaskGraph }, .Before = { UE::MainLoop::Steps::ThreadPools } },
	{ .Id = GLargeThreadPoolStep, .Phase = UE::MainLoop::EPhase::Exit, .Function = ExitLargeThreadPool,
		.After = { UE::MainLoop::Steps::ThreadPools }, .Before = { GLaunchRHIStep, UE::MainLoop::Steps::TaskGraph } },
#if PLATFORM_WINDOWS
	{ .Id = GPerfCountersStep, .Function = InitPerfCounters,
		.After = { UE::MainLoop::Steps::ThreadPools }, .Before = { UE::MainLoop::Steps::Stats } },
	{ .Id = GPerfCountersStep, .Phase = UE::MainLoop::EPhase::Exit, .Function = ExitPerfCounters, .After = { UE::MainLoop::Steps::TaskGraph } },
#endif
};

#endif // WITH_EDITOR
