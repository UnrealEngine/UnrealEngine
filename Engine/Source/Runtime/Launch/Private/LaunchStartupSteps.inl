// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// The start of FEngineLoop::PreInitPreStartupScreen as step tables. A table runs top to bottom.

static constexpr UE::MainLoop::FStepId GLaunchLogBacklogStep("Launch.LogBacklog");
static constexpr UE::MainLoop::FStepId GLaunchGameNameStep("Launch.GameName");
static constexpr UE::MainLoop::FStepId GLaunchBinariesRootsStep("Launch.BinariesRoots");

static void RunStartOfPreInitDelegates(UE::MainLoop::FContext&)
{
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StartOfEnginePreInit);
}

#if WITH_ENGINE && CSV_PROFILER
// As early as possible, in case we're boot profiling with -csvCaptureFrames
static void PreInitCsvProfiler(UE::MainLoop::FContext& Context)
{
	FCsvProfiler::PreInit(*Context.CommandLine);
}
#endif

// GLog is initialized lazily and its default primary thread is the thread that initialized it.
// This lazy initialization can happen during initialization of a DLL, which Windows does on a
// worker thread, which makes that worker thread the primary thread. Make this the primary thread
// until initialization is far enough along to try to start a dedicated primary thread.
static void SetPrimaryLogThread(UE::MainLoop::FContext&)
{
	GLog->SetCurrentThreadAsPrimaryThread();
}

#if IS_PROGRAM
struct FLaunchLogBacklog
{
	bool bDisable = false;
};

// Non-program targets have the backlog enabled by default. Enable it as early as possible here for
// cases where it is disabled by default. It will be disabled when module loading is complete.
// Do not disable the backlog if the program enabled it explicitly before calling PreInit().
static void EnableLaunchLogBacklog(UE::MainLoop::FContext& Context)
{
	Context.Add<FLaunchLogBacklog>(GLaunchLogBacklogStep, !GLog->EnableBacklog(true));
}
#endif

// The engine does not know whether we've built DebugGame instead of Development (whereas the launch module does), because it is always built in development.
static void SetDebugGame(UE::MainLoop::FContext&)
{
#if UE_BUILD_DEVELOPMENT && defined(UE_BUILD_DEVELOPMENT_WITH_DEBUGGAME) && UE_BUILD_DEVELOPMENT_WITH_DEBUGGAME
	FApp::SetDebugGame(true);
#endif
}

#if BUILD_EMBEDDED_APP
static void InitEmbeddedApp(UE::MainLoop::FContext&)
{
#ifdef EMBEDDED_LINKER_GAME_HELPER_FUNCTION
	extern void EMBEDDED_LINKER_GAME_HELPER_FUNCTION();
	EMBEDDED_LINKER_GAME_HELPER_FUNCTION();
#endif
	FEmbeddedCommunication::Init();
	FEmbeddedCommunication::KeepAwake(TEXT("Startup"), false);
}
#endif

static void SetupMallocCaches(UE::MainLoop::FContext&)
{
	FMemory::SetupTLSCachesOnCurrentThread();
}

static void SetUTF8Output(UE::MainLoop::FContext&)
{
	FPlatformMisc::SetUTF8Output();
}

static void InitIgnoreDebugger(UE::MainLoop::FContext& Context)
{
#if !UE_BUILD_SHIPPING
	if (Context.HasParam(TEXT("IgnoreDebugger")))
	{
		GIgnoreDebugger = true;
	}
#endif
}

// Switch into executable's directory (may be required by some of the platform file overrides)
static void SetWorkingDirectory(UE::MainLoop::FContext&)
{
#if !defined(DISABLE_CWD_CHANGES) || DISABLE_CWD_CHANGES==0
	FPlatformProcess::SetCurrentWorkingDirectoryToBaseDir();
#endif
}

// This is set later with shorter command lines, but we want to make sure it is set ASAP as some subsystems will do the tests themselves...
// also realize that command lines can be pulled from the network at a slightly later time.
static void SetLaunchCommandLine(UE::MainLoop::FContext& Context)
{
	if (!FCommandLine::Set(*Context.CommandLine))
	{
		// Fail, shipping builds will crash if setting command line fails
		Context.RequestExit(TEXT("The command line is not valid"), -1);
	}
}

// AppendEnvironment does not say whether it appended, and the command line of the context is only refreshed when it did.
static void AppendCommandLineEnvironment(UE::MainLoop::FContext& Context)
{
#if !UE_BUILD_SHIPPING && WITH_EDITORONLY_DATA
	if (!FPlatformMisc::GetEnvironmentVariable(TEXT("UE-CmdLineArgs")).TrimStart().IsEmpty())
	{
		UE::CommandLine::AppendEnvironment();
		Context.CommandLine = FCommandLine::Get();
	}
#endif
}

struct FLaunchGameName
{
	// The project file as the command line names it, before normalization. Used to fix up the project name if necessary.
	FString ProjectFilePathUnnormalized;
};

static void SetGameName(UE::MainLoop::FContext& Context)
{
	SCOPED_BOOT_TIMING("LaunchSetGameName");
	if (!LaunchSetGameName(*Context.CommandLine, Context.Add<FLaunchGameName>(GLaunchGameNameStep).ProjectFilePathUnnormalized))
	{
		Context.RequestExit(TEXT("The game name could not be set"), 1);
	}
}

// Output devices must be initialized before Trace. Program targets start the Trace
// worker thread from FTraceAuxiliary::Initialize, and TraceLog can immediately
// emit Display/Warning/Error messages from that thread. Those log records are
// dispatched through GWarn, so publishing GWarn after the worker starts races
// with the worker's logging during startup.
static void InitLaunchOutputDevices(UE::MainLoop::FContext&)
{
#if WITH_APPLICATION_CORE
	UE::MainLoop::InitOutputDevices(FPlatformApplicationMisc::GetErrorOutputDevice(), FPlatformApplicationMisc::GetFeedbackContext());
#else
	UE::MainLoop::InitOutputDevices();
#endif
}

// Process: threads, command line, game name, output devices, trace, memory tracking.
static const UE::MainLoop::FStep GLaunchProcessSteps[] =
{
	{ .Id = "Launch.StartOfPreInit", .Function = RunStartOfPreInitDelegates },
#if WITH_ENGINE && CSV_PROFILER
	{ .Id = "Launch.CsvProfiler", .Function = PreInitCsvProfiler },
#endif
	{ .Id = "Launch.PrimaryLogThread", .Function = SetPrimaryLogThread },
#if IS_PROGRAM
	{ .Id = GLaunchLogBacklogStep, .Function = EnableLaunchLogBacklog },
#endif
	{ .Id = UE::MainLoop::Steps::NamedEvents, .Function = UE::MainLoop::InitNamedEventsStep },
	{ .Id = "Launch.DebugGame", .Function = SetDebugGame },
	{ .Id = UE::MainLoop::Steps::TerminationHandler, .Function = UE::MainLoop::InitTerminationHandlerStep },
#if BUILD_EMBEDDED_APP
	{ .Id = "Launch.EmbeddedApp", .Function = InitEmbeddedApp },
#endif
	{ .Id = "Launch.MallocCaches", .Function = SetupMallocCaches },
	{ .Id = "Launch.UTF8Output", .Function = SetUTF8Output },
	{ .Id = "Launch.IgnoreDebugger", .Function = InitIgnoreDebugger },
	{ .Id = "Launch.WorkingDirectory", .Function = SetWorkingDirectory },
	{ .Id = UE::MainLoop::Steps::CommandLine, .Function = SetLaunchCommandLine },
	{ .Id = "Launch.CommandLineEnvironment", .Function = AppendCommandLineEnvironment },
	{ .Id = GLaunchGameNameStep, .Function = SetGameName },
	{ .Id = "Launch.OutputDevices", .Function = InitLaunchOutputDevices },
	{ .Id = UE::MainLoop::Steps::Trace, .Function = UE::MainLoop::InitTraceStep },
	{ .Id = UE::MainLoop::Steps::MemoryTracking, .Function = UE::MainLoop::InitMemoryTrackingStep },
};

#if WITH_ENGINE
static void AddPhysResourceCleanup(UE::MainLoop::FContext&)
{
	FCoreUObjectDelegates::PostGarbageCollectConditionalBeginDestroy.AddStatic(DeferredPhysResourceCleanup);
}
#endif

#if defined(WITH_LAUNCHERCHECK) && WITH_LAUNCHERCHECK
// Make sure the LauncherCheckModule is loaded before we start mounting any pak, since we can't load the module in worker threads.
static void CheckRanFromLauncher(UE::MainLoop::FContext& Context)
{
	const ILauncherCheckModule& LauncherCheckModule = ILauncherCheckModule::Get();
#if !WITH_EDITOR
	if (LauncherCheckModule.WasRanFromLauncher() == false)
	{
		// Tell Launcher to run us instead
		LauncherCheckModule.RunLauncher(ELauncherAction::AppLaunch);
		// We wish to exit
		RequestEngineExit(TEXT("Run outside of launcher; restarting via launcher"));
		Context.RequestExit(TEXT("Run outside of launcher; restarting via launcher"), 1);
	}
#endif // !WITH_EDITOR
}
#endif // defined(WITH_LAUNCHERCHECK) && WITH_LAUNCHERCHECK

#if WITH_APPLICATION_CORE
// Initialize log console here to avoid statics initialization issues when launched from the command line.
static void CreateLogConsole(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("CreateConsoleOutputDevice");
	GScopedLogConsole = TUniquePtr<FOutputDeviceConsole>(FPlatformApplicationMisc::CreateConsoleOutputDevice());
}
#endif

// Initialize std out device as early as possible if requested in the command line
static void InitStdOut(UE::MainLoop::FContext&)
{
#if PLATFORM_DESKTOP && UE_ALLOW_ENGINE_STDIO_OUTPUT
	// consoles don't typically have stdout, and FOutputDeviceDebug is responsible for echoing logs to the
	// terminal
	if (FParse::Param(FCommandLine::Get(), TEXT("stdout")))
	{
		InitializeStdOutDevice();
	}
#endif
}

static void WarnUTF8OutputDeprecated(UE::MainLoop::FContext& Context)
{
	if (Context.HasParam(TEXT("UTF8Output")))
	{
		// UE_DEPRECATED(5.6, "This comment exists to describe when -UTF8Output was deprecated and allow finding it in a search for UE 5.6 deprecations.")
		UE_LOGF(LogInit, Display, "Output is UTF-8 by default. Use of -UTF8Output on the command is deprecated and can be removed.");
	}
}

// If we are in Debug, Development, or Test/Shipping with ALLOW_PROFILEGPU... enabled, then automatically allow draw events.
// Command lines allow disabling of draw events if WITH_PROGILEGPU is enabled. Test/Shipping on their own require explicit opt in.
static void InitDrawEvents(UE::MainLoop::FContext&)
{
#if WITH_PROFILEGPU
	if (!FParse::Param(FCommandLine::Get(), TEXT("nodrawevents")))
	{
		SetEmitDrawEvents(true);
	}
// Continue to protect shipping build from emitdrawevents (if needed in shipping, ALLOW_PROFILEGPU_IN_SHIPPING should be used instead to enable WITH_PROFILEGPU)
#elif !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("emitdrawevents")))
	{
		SetEmitDrawEvents(true);
	}
#endif
}

#if !UE_BUILD_SHIPPING
static void InitTestExit(UE::MainLoop::FContext&)
{
	if (FPlatformProperties::SupportsQuit())
	{
		FString ExitPhrases;
		if (FParse::Value(FCommandLine::Get(), TEXT("testexit="), ExitPhrases))
		{
			TArray<FString> ExitPhrasesList;
			if (ExitPhrases.ParseIntoArray(ExitPhrasesList, TEXT("+"), true) > 0)
			{
				LaunchAddTestExit(MoveTemp(ExitPhrasesList));
			}
		}
	}
}

// Activates malloc frame profiler from the command line
// Recommend enabling bGenerateSymbols to ensure callstacks can resolve and bRetainFramePointers to ensure frame pointers remain valid.
// Also disabling the hitch detector ALLOW_HITCH_DETECTION=0 helps ensure quicker more accurate runs.
static void InitMallocFrameProfiler(UE::MainLoop::FContext&)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("mallocframeprofiler")))
	{
		GMallocFrameProfilerEnabled = true;
		UE::Private::GMalloc = FMallocFrameProfiler::OverrideIfEnabled(UE::Private::GMalloc);
	}
}
#endif // !UE_BUILD_SHIPPING

// Diagnostics: launcher check, log console, stdout, draw events, test exit, malloc profiler.
static const UE::MainLoop::FStep GLaunchDiagnosticsSteps[] =
{
#if WITH_ENGINE
	{ .Id = "Launch.PhysResourceCleanup", .Function = AddPhysResourceCleanup },
#endif
#if defined(WITH_LAUNCHERCHECK) && WITH_LAUNCHERCHECK
	{ .Id = "Launch.LauncherCheck", .Function = CheckRanFromLauncher },
#endif
#if WITH_APPLICATION_CORE
	{ .Id = "Launch.LogConsole", .Function = CreateLogConsole },
#endif
	{ .Id = "Launch.StdOut", .Function = InitStdOut },
	{ .Id = "Launch.UTF8OutputDeprecated", .Function = WarnUTF8OutputDeprecated },
	{ .Id = "Launch.DrawEvents", .Function = InitDrawEvents },
#if !UE_BUILD_SHIPPING
	{ .Id = "Launch.TestExit", .Function = InitTestExit },
	{ .Id = "Launch.MallocFrameProfiler", .Function = InitMallocFrameProfiler },
#endif
};

// Needs to happen before we set platform file paths
static void FindMissingProjectFile(UE::MainLoop::FContext& Context)
{
	if (UE::Projects::FindMissingProjectFile(Context.Find<FLaunchGameName>(GLaunchGameNameStep)->ProjectFilePathUnnormalized))
	{
		Context.CommandLine = FCommandLine::Get();
	}
}

static void FindBinariesRoots(UE::MainLoop::FContext& Context)
{
	Context.Add<UE::Projects::FBinariesRoots>(GLaunchBinariesRootsStep, UE::Projects::GetBinariesRoots());
}

static void LoadProjectPreInitModule(UE::MainLoop::FContext& Context)
{
	UE::Projects::LoadProjectPreInitModule(Context.Find<UE::Projects::FBinariesRoots>(GLaunchBinariesRootsStep)->Project);
}

// Project: where the project file and the binaries are, and the module the project loads first.
static const UE::MainLoop::FStep GLaunchProjectSteps[] =
{
	{ .Id = "Launch.ProjectWorkingDirectory", .Function = SetWorkingDirectory },
	{ .Id = "Launch.MissingProjectFile", .Function = FindMissingProjectFile },
	{ .Id = GLaunchBinariesRootsStep, .Function = FindBinariesRoots },
	{ .Id = "Launch.ProjectPreInitModule", .Function = LoadProjectPreInitModule },
};
