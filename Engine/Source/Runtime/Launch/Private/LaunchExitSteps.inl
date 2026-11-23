// Copyright Epic Games, Inc. All Rights Reserved.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// The exit step table of Launch and its functions.

#if WITH_ENGINE

static void ExitBeforeModules(UE::MainLoop::FContext&)
{
#if USE_IO_DISPATCHER && UE_WITH_IOSTOREONDEMAND
	FModuleManager::Get().UnloadModule("IoStoreOnDemand", true);
#endif

#if WITH_EDITOR
	// Make sure we shut this down before the modules are torn down, we can clean this up if/when the
	// virtualization module is moved to be a plugin
	UE::Virtualization::Shutdown();
#endif //WITH_EDITOR

	// Save the hot reload state
	IHotReloadInterface* HotReload = IHotReloadInterface::GetPtr();
	if(HotReload != nullptr)
	{
		HotReload->SaveConfig();
	}
}

static void ExitStreaming(UE::MainLoop::FContext&)
{
	IStreamingManager::Shutdown();

	DestroyMoviePlayer();
}

static void ExitRHI(UE::MainLoop::FContext&)
{
	RHIExit();
}

// What FEngineLoop::Exit runs between the core exit steps
static const UE::MainLoop::FStep GLaunchExitSteps[] =
{
	{ .Id = UE::MainLoop::FStepId("Launch.BeforeModules"), .Phase = UE::MainLoop::EPhase::Exit, .Function = ExitBeforeModules,
		.After = { UE::MainLoop::Steps::IoDispatcher }, .Before = { UE::MainLoop::Steps::Modules } },
	{ .Id = UE::MainLoop::FStepId("Launch.Streaming"), .Phase = UE::MainLoop::EPhase::Exit, .Function = ExitStreaming,
		.After = { UE::MainLoop::Steps::Modules }, .Before = { UE::MainLoop::Steps::Stats } },
	{ .Id = GLaunchRHIStep, .Phase = UE::MainLoop::EPhase::Exit, .Function = ExitRHI,
		.After = { UE::MainLoop::Steps::ThreadPools }, .Before = { UE::MainLoop::Steps::TaskGraph } },
};

#endif // WITH_ENGINE
