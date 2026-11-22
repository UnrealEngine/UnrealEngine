// Copyright Epic Games, Inc. All Rights Reserved.

// Every step table, in the order the groups run. The plan follows the dependencies declared in the rows
// (-EngineLoopPlan logs it), so the tables interleave where a row says so.
//
// Included by the main cpp of a host, which adds the tables it wants to its loop. The process and core tables are
// always here. A table of a module above Core is compiled when the includer, which then depends on that module, asks
// for it before the include:
//   #define UE_ENGINELOOP_COREUOBJECT_STEPS 1
//   #define UE_ENGINELOOP_PROJECT_STEPS 1
//   #define UE_ENGINELOOP_APPLICATION_STEPS 1
//   #include "EngineLoopSteps.inl"
// The functions of the process and core tables are in EngineLoopProcessSteps.cpp and EngineLoopCoreSteps.cpp, the
// rest in EngineLoopStepFunctions.inl. Everything here has internal linkage so more than one module of a target can
// include it.

#pragma once

#ifndef UE_ENGINELOOP_COREUOBJECT_STEPS
#define UE_ENGINELOOP_COREUOBJECT_STEPS 0
#endif
#ifndef UE_ENGINELOOP_PROJECT_STEPS
#define UE_ENGINELOOP_PROJECT_STEPS 0
#endif
#ifndef UE_ENGINELOOP_APPLICATION_STEPS
#define UE_ENGINELOOP_APPLICATION_STEPS 0
#endif

#include "Containers/ArrayView.h"
#include "EngineLoopCoreSteps.h"
#include "EngineLoopStepFunctions.inl"

namespace UE::EngineLoop
{

// Process: game thread, command line, platform, logging, file system.
// What a process needs before and after the core steps. These steps own process-global state and run once per
// process: a second loop with them, or initializing again after Exit, is not supported.
// Platform exit tears down logging and localization, so only the trace and AutoRTFM exits come after it. That holds
// because Platform is the first of these to init after GameThread and TerminationHandler, which have no exit.
static const FStep GProcessSteps[] =
{
	{ .Id = Steps::GameThread, .Function = InitGameThreadStep },
	{ .Id = Steps::LogBacklog, .Function = EnableLogBacklogStep, .Before = { Steps::CommandLine, Steps::Platform } },
	{ .Id = Steps::CommandLine, .Function = InitCommandLineStep, .After = { Steps::GameThread } },
	{ .Id = Steps::NamedEvents, .Function = InitNamedEventsStep, .After = { Steps::GameThread, Steps::CommandLine }, .Before = { Steps::Platform } },
	{ .Id = Steps::TerminationHandler, .Function = InitTerminationHandlerStep, .Before = { Steps::Platform } },
	{ .Id = Steps::Platform, .Function = InitPlatformStep, .Requires = { Steps::CommandLine }, .After = { Steps::GameThread } },
	// Reads the project directory, so the project is set first.
	{ .Id = Steps::CommandLineAliases, .Function = ExpandCommandLineStep, .Requires = { Steps::Platform }, .After = { Steps::MemoryTracking }, .Before = { Steps::StdOut, Steps::Logging } },
	{ .Id = Steps::Trace, .Function = InitTraceStep, .Requires = { Steps::Platform }, .Before = { Steps::Logging } },
	{ .Id = Steps::MemoryTracking, .Function = InitMemoryTrackingStep, .Requires = { Steps::Platform }, .After = { Steps::Trace }, .Before = { Steps::Logging } },
	{ .Id = Steps::Logging, .Function = InitLoggingStep, .Requires = { Steps::GameThread, Steps::LogBacklog, Steps::Platform, Steps::StdOut } },
	{ .Id = Steps::StdOut, .Function = InitStdOutStep, .Requires = { Steps::Platform }, .After = { Steps::MemoryTracking }, .Before = { Steps::Logging } },
	{ .Id = Steps::FileSystem, .Function = InitFileSystemStep, .Requires = { Steps::Logging }, .Before = { Steps::TaskGraph, Steps::Config } },
	// Reads its console variables, so the ones from the ini files are set first.
	{ .Id = Steps::AutoRTFM, .Function = InitAutoRTFMStep, .Requires = { Steps::Platform }, .After = { Steps::OnInit, Steps::ConsoleVariables, Steps::PlatformInit } },
	{ .Id = Steps::Process, .Requires = { Steps::TerminationHandler, Steps::CommandLineAliases, Steps::Trace, Steps::MemoryTracking, Steps::StdOut, Steps::FileSystem, Steps::AutoRTFM } },
	// Not part of Process: its exit step runs only in a loop that requires it.
	{ .Id = Steps::EnginePreExit, .Requires = { Steps::Platform } },

	{ .Id = Steps::EnginePreExit, .Phase = EPhase::Exit, .Function = EnginePreExitStep, .Before = { Steps::PreExit } },
	{ .Id = Steps::PreExit, .Phase = EPhase::Exit, .Function = PreExitStep, .Requires = { Steps::Platform }, .Before = { Steps::IoDispatcher } },
	{ .Id = Steps::Platform, .Phase = EPhase::Exit, .Function = ExitPlatformStep },
	{ .Id = Steps::Trace, .Phase = EPhase::Exit, .Function = ExitTraceStep, .After = { Steps::Platform } },
	{ .Id = Steps::AutoRTFM, .Phase = EPhase::Exit, .Function = ExitAutoRTFMStep, .After = { Steps::Trace } },
};

[[maybe_unused]] static TConstArrayView<FStep> GetProcessSteps()
{
	return GProcessSteps;
}

// Core: task graph, config, threads, systems, diagnostics, the frame.
// Everything the core loop does, in the order it runs. Exit steps that have an init step run in reverse init order.
// A host that sets the command line of the process itself adds { .Id = Steps::CommandLine } in place of the process table.
static const FStep GCoreSteps[] =
{
	{ .Id = Steps::TaskGraph, .Function = InitTaskGraph, .Requires = { Steps::CommandLine }, .After = { Steps::GameThread, Steps::Logging } },
	{ .Id = Steps::ThreadPools, .Function = InitThreadPools, .Requires = { Steps::TaskGraph } },
	// Where other platforms have config, it is loaded on GThreadPool. The stats step starts the preloaded files,
	// and binary config takes its own before or starts a second read.
	{ .Id = Steps::Config, .Function = InitConfigStep, .Requires = { Steps::Platform, Steps::Logging, Steps::ThreadPools }, .After = { Steps::Stats } },
	{ .Id = Steps::Stats, .Function = InitStats, .Requires = { Steps::TaskGraph }, .After = { Steps::ThreadPools } },
	{ .Id = Steps::EarlyPluginRegistrations, .Function = RunEarlyPluginRegistrations, .Requires = { Steps::Config },
		.After = { Steps::PluginsEarliestPossible }, .Before = { Steps::OnInit } },
	{ .Id = Steps::OnInit, .Function = BroadcastOnInit, .Requires = { Steps::Config }, .After = { Steps::Stats } },
	{ .Id = Steps::Time, .Function = InitTime },
	{ .Id = Steps::Determinism, .Function = InitDeterminismStep, .Requires = { Steps::CommandLine }, .After = { Steps::Platform } },
	{ .Id = Steps::FrameLimit, .Function = InitFrameLimit, .Requires = { Steps::Time, Steps::Determinism } },
	{ .Id = Steps::IoThreadPool, .Function = InitIoThreadPool, .After = { Steps::ThreadPools } },
	{ .Id = Steps::Compression, .Function = InitCompressionStep, .Requires = { Steps::Platform }, .After = { Steps::FileSystem } },
	{ .Id = Steps::ConsoleVariables, .Function = InitConsoleVariables, .Requires = { Steps::Config } },
	{ .Id = Steps::ErrorHandling, .Function = InitErrorHandlingStep, .Requires = { Steps::Config }, .Before = { Steps::StartupLog } },
	{ .Id = Steps::StartupLog, .Function = PrintStartupLogStep, .Requires = { Steps::Config } },
	{ .Id = Steps::Session, .Function = InitSession, .Requires = { Steps::CommandLine }, .After = { Steps::Config, Steps::StartupLog } },
	{ .Id = Steps::ColorList, .Function = InitColorList, .After = { Steps::Session }, .Before = { Steps::OnInit } },
	{ .Id = Steps::LogThread, .Function = StartLogThreadStep, .Requires = { Steps::Logging }, .After = { Steps::Config, Steps::StartupLog } },
	{ .Id = Steps::PlatformInit, .Function = InitPlatformInitStep, .Requires = { Steps::ConsoleVariables }, .After = { Steps::StartupLog, Steps::LogThread } },
	{ .Id = Steps::TextLocalization, .Function = InitTextLocalization, .Requires = { Steps::Config }, .After = { Steps::OnInit } },
	// Modules loaded by the steps before it have registered their tests.
	{ .Id = Steps::SmokeTests, .Function = RunSmokeTestsStep, .Requires = { Steps::Config },
		.After = { Steps::TextLocalization, Steps::UObjectRegistration, Steps::AutoRTFM, Steps::PlatformInit } },
	{ .Id = Steps::Threads, .Requires = { Steps::TaskGraph, Steps::ThreadPools, Steps::IoThreadPool } },
	{ .Id = Steps::Systems, .Requires = { Steps::Determinism, Steps::Compression, Steps::PlatformInit, Steps::ConsoleVariables, Steps::Session, Steps::ColorList } },
	{ .Id = Steps::Diagnostics, .Requires = { Steps::NamedEvents, Steps::Stats, Steps::ErrorHandling, Steps::StartupLog, Steps::LogThread, Steps::SmokeTests } },
	{ .Id = Steps::Program, .Requires = { Steps::Process, Steps::Config, Steps::Threads, Steps::Systems, Steps::Diagnostics,
		Steps::TextLocalization, Steps::EarlyPluginRegistrations, Steps::OnInit } },

	{ .Id = Steps::MemoryStats, .Phase = EPhase::Update, .Function = UpdateMemoryStats },
	{ .Id = Steps::BeginFrame, .Phase = EPhase::Update, .Function = BeginFrame },
	{ .Id = Steps::LogFlush, .Phase = EPhase::Update, .Function = UpdateLogFlush },
	{ .Id = Steps::Time, .Phase = EPhase::Update, .Function = UpdateTime },
	{ .Id = Steps::Stats, .Phase = EPhase::Update, .Function = UpdateStats },
	{ .Id = Steps::CoreTicker, .Phase = EPhase::Update, .Function = UpdateCoreTicker, .Requires = { Steps::Time } },
	{ .Id = Steps::TaskGraph, .Phase = EPhase::Update, .Function = UpdateTaskGraph },
	{ .Id = Steps::EndFrame, .Phase = EPhase::Update, .Function = EndFrame, .After = { Steps::BeginFrame } },
	{ .Id = Steps::FrameLimit, .Phase = EPhase::Update, .Function = UpdateFrameLimit, .Requires = { Steps::Time } },

	{ .Id = Steps::IoDispatcher, .Phase = EPhase::Exit, .Function = ExitIoDispatcher },
	{ .Id = Steps::Modules, .Phase = EPhase::Exit, .Function = ExitModules },
	{ .Id = Steps::Stats, .Phase = EPhase::Exit, .Function = ExitStats },
	{ .Id = Steps::ThreadPools, .Phase = EPhase::Exit, .Function = ExitThreadPools },
	{ .Id = Steps::TaskGraph, .Phase = EPhase::Exit, .Function = ExitTaskGraph },
	{ .Id = Steps::Config, .Phase = EPhase::Exit, .Function = ExitConfigStep, .After = { Steps::ThreadPools, Steps::TaskGraph } },
};

[[maybe_unused]] static TConstArrayView<FStep> GetCoreSteps()
{
	return GCoreSteps;
}

#if UE_ENGINELOOP_COREUOBJECT_STEPS

// CoreUObject: the UObject system.
#if WITH_COREUOBJECT

// The module binds InitUObject to FCoreDelegates::OnInit, so it loads before that broadcast and the rest waits for it.
// The exit runs before modules unload, where the chained order would put it after.
static const FStep GCoreUObjectSteps[] =
{
	{ .Id = Steps::CoreUObjectModule, .Function = LoadCoreUObjectModuleStep, .Requires = { Steps::Config, Steps::TaskGraph }, .After = { Steps::ThreadPools }, .Before = { Steps::OnInit } },
	// The Verse runtime turns the AutoRTFM runtime on when it starts.
	{ .Id = Steps::CoreUObject, .Function = InitCoreUObjectStep, .Requires = { Steps::CoreUObjectModule, Steps::OnInit, Steps::AutoRTFM } },
	{ .Id = Steps::UObjectRegistration, .Function = CloseUObjectRegistrationStep, .Requires = { Steps::CoreUObject } },

	{ .Id = Steps::CoreUObject, .Phase = EPhase::Exit, .Function = ExitCoreUObjectStep, .After = { Steps::PreExit }, .Before = { Steps::Modules } },
};

#else

// A target built without WITH_COREUOBJECT can link the module but does not start it.
static const FStep GCoreUObjectSteps[] =
{
	{ .Id = Steps::CoreUObjectModule, .Requires = { Steps::Config } },
	{ .Id = Steps::CoreUObject, .Requires = { Steps::CoreUObjectModule, Steps::OnInit } },
	{ .Id = Steps::UObjectRegistration, .Requires = { Steps::CoreUObject } },
};

#endif

static TConstArrayView<FStep> GetCoreUObjectSteps()
{
	return GCoreUObjectSteps;
}

#endif // UE_ENGINELOOP_COREUOBJECT_STEPS

#if UE_ENGINELOOP_PROJECT_STEPS

// Project: project file, plugins and the module loading phases.
// The project decides the project directory, which the platform and the log read.
static constexpr FStepId GProjectNameStep("ProjectName");

// A program requires the last loading phase it needs. Each phase requires the one before it, so module steps that a
// phase registers are ordered against the phases that have not run.
static const FStep GProjectSteps[] =
{
	{ .Id = GProjectNameStep, .Function = SetProjectStep, .Requires = { Steps::CommandLine }, .Before = { Steps::Platform } },
	{ .Id = Steps::Project, .Function = LoadProjectStep, .Requires = { GProjectNameStep, Steps::Logging }, .After = { Steps::FileSystem }, .Before = { Steps::Config } },
	{ .Id = Steps::PluginsDiscover, .Function = DiscoverPluginsStep, .Requires = { Steps::Project } },
	{ .Id = Steps::PluginsConfigure, .Function = ConfigurePluginsStep, .Requires = { Steps::PluginsDiscover, Steps::Config }, .After = { Steps::CoreUObjectModule } },

	{ .Id = Steps::PluginsEarliestPossible, .Function = LoadPhaseStep<ELoadingPhase::EarliestPossible>, .Requires = { Steps::PluginsConfigure } },
	{ .Id = Steps::PluginsPostConfigInit, .Function = LoadPhaseStep<ELoadingPhase::PostConfigInit>, .Requires = { Steps::PluginsEarliestPossible }, .After = { Steps::Stats },
		.Before = { Steps::ErrorHandling, Steps::OnInit } },
	{ .Id = Steps::PluginsPostSplashScreen, .Function = LoadPhaseStep<ELoadingPhase::PostSplashScreen>, .Requires = { Steps::PluginsPostConfigInit }, .Before = { Steps::UObjectRegistration } },
	{ .Id = Steps::PluginsPreEarlyLoadingScreen, .Function = LoadPhaseStep<ELoadingPhase::PreEarlyLoadingScreen>, .Requires = { Steps::PluginsPostSplashScreen }, .Before = { Steps::UObjectRegistration } },
	{ .Id = Steps::PluginsPreLoadingScreen, .Function = LoadPhaseStep<ELoadingPhase::PreLoadingScreen>, .Requires = { Steps::PluginsPreEarlyLoadingScreen }, .After = { Steps::UObjectRegistration }, .Before = { Steps::SmokeTests } },
	{ .Id = Steps::PluginsPreDefault, .Function = LoadPhaseStep<ELoadingPhase::PreDefault>, .Requires = { Steps::PluginsPreLoadingScreen }, .After = { Steps::UObjectRegistration }, .Before = { Steps::SmokeTests } },
	{ .Id = Steps::PluginsDefault, .Function = LoadPhaseStep<ELoadingPhase::Default>, .Requires = { Steps::PluginsPreDefault }, .After = { Steps::UObjectRegistration }, .Before = { Steps::SmokeTests } },
	{ .Id = Steps::PluginsPostDefault, .Function = LoadPhaseStep<ELoadingPhase::PostDefault>, .Requires = { Steps::PluginsDefault }, .After = { Steps::UObjectRegistration }, .Before = { Steps::SmokeTests } },
	{ .Id = Steps::PluginsPostEngineInit, .Function = LoadPhaseStep<ELoadingPhase::PostEngineInit>, .Requires = { Steps::PluginsPostDefault }, .After = { Steps::UObjectRegistration }, .Before = { Steps::SmokeTests } },
};

static TConstArrayView<FStep> GetProjectSteps()
{
	return GProjectSteps;
}

#endif // UE_ENGINELOOP_PROJECT_STEPS

#if UE_ENGINELOOP_APPLICATION_STEPS

// Application: platform application and log console.
// The platform step sets the devices published here, so its broadcast sees them. The log console is added to the
// log by the Logging step and is gone from it when the platform exits.
static const FStep GApplicationSteps[] =
{
	{ .Id = Steps::OutputDevices, .Function = PublishOutputDevicesStep, .Before = { Steps::Platform } },
	{ .Id = Steps::Application, .Function = InitApplicationStep, .Requires = { Steps::OutputDevices, Steps::Platform }, .Before = { Steps::Trace, Steps::Logging } },
	{ .Id = Steps::LogConsole, .Function = InitLogConsoleStep, .Requires = { Steps::Platform }, .Before = { Steps::Logging } },
	{ .Id = Steps::LogConsoleSettings, .Function = InitLogConsoleSettingsStep, .Requires = { Steps::LogConsole, Steps::Config } },
	{ .Id = Steps::ApplicationInit, .Function = InitApplicationInitStep, .Requires = { Steps::Application, Steps::PlatformInit } },
	{ .Id = Steps::ApplicationPostInit, .Function = PostInitApplicationStep, .Requires = { Steps::ApplicationInit },
		.After = { Steps::UObjectRegistration, Steps::TextLocalization }, .Before = { Steps::SmokeTests } },

	{ .Id = Steps::ApplicationInit, .Phase = EPhase::Exit, .Function = ExitApplicationStep, .Before = { Steps::Platform } },
	{ .Id = Steps::LogConsole, .Phase = EPhase::Exit, .Function = ExitLogConsoleStep, .After = { Steps::Platform } },
};

static TConstArrayView<FStep> GetApplicationSteps()
{
	return GApplicationSteps;
}

#endif // UE_ENGINELOOP_APPLICATION_STEPS

} // namespace UE::EngineLoop
