// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoopCoreSteps.h"

#include "Async/TaskGraphInterfaces.h"
#include "Compression/OodleDataCompression.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "MainLoopFrame.h"
#include "MainLoopTicker.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/PlatformTime.h"
#include "HAL/ThreadManager.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationManagerGlobals.h"
#include "IO/IoDispatcher.h"
#include "Logging/LogSuppressionInterface.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Compression.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Stats/Stats.h"
#include "Stats/StatsSystem.h"
#include "Virtualization/VirtualizationSystem.h"

namespace UE::MainLoop
{

struct FFrameLimit
{
	FMainLoopTicker Ticker;
	FMainLoopLimits Limits;
};

void InitDeterminism()
{
#if !UE_BUILD_SHIPPING
	// Benchmarking.
	FApp::SetBenchmarking(FParse::Param(FCommandLine::Get(), TEXT("BENCHMARK")));
#else
	FApp::SetBenchmarking(false);
#endif // !UE_BUILD_SHIPPING

#if WITH_FIXED_TIME_STEP_SUPPORT
	// "-Deterministic" is a shortcut for "-UseFixedTimeStep -FixedSeed"
	bool bDeterministic = FParse::Param(FCommandLine::Get(), TEXT("Deterministic"));

	FApp::SetUseFixedTimeStep(bDeterministic || FParse::Param(FCommandLine::Get(), TEXT("UseFixedTimeStep")));

	FApp::bUseFixedSeed = bDeterministic || FApp::IsBenchmarking() || FParse::Param(FCommandLine::Get(), TEXT("FixedSeed"));
#endif

	// Initialize random number generator.
	{
		uint32 Seed1 = 0;
		uint32 Seed2 = 0;

		if (!FApp::bUseFixedSeed)
		{
			Seed1 = FPlatformTime::Cycles();
			Seed2 = FPlatformTime::Cycles();
		}

		FMath::RandInit(Seed1);
		FMath::SRandInit(Seed2);

		UE_LOGF(LogInit, Verbose, "RandInit(%d) SRandInit(%d).", Seed1, Seed2);
	}
}

void InitCompression()
{
	// init Oodle here ; note Decompressions are okay to run before this point
	FOodleDataCompression::StartupPreInit();

	// install named compression format modular features
	// must be done after FCommandLine and DLL dirs are set up
	FCompression::Init();
}

void InitErrorHandling()
{
#if !UE_BUILD_SHIPPING
	// Prompt the user for remote debugging?
	bool bPromptForRemoteDebug = false;
	GConfig->GetBool(TEXT("Engine.ErrorHandling"), TEXT("bPromptForRemoteDebugging"), bPromptForRemoteDebug, GEngineIni);
	bool bPromptForRemoteDebugOnEnsure = false;
	GConfig->GetBool(TEXT("Engine.ErrorHandling"), TEXT("bPromptForRemoteDebugOnEnsure"), bPromptForRemoteDebugOnEnsure, GEngineIni);

	if (FParse::Param(FCommandLine::Get(), TEXT("PROMPTREMOTEDEBUG")))
	{
		bPromptForRemoteDebug = true;
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("PROMPTREMOTEDEBUGENSURE")))
	{
		bPromptForRemoteDebug = true;
		bPromptForRemoteDebugOnEnsure = true;
	}

	FPlatformMisc::SetShouldPromptForRemoteDebugging(bPromptForRemoteDebug);
	FPlatformMisc::SetShouldPromptForRemoteDebugOnEnsure(bPromptForRemoteDebugOnEnsure);

	// Feedback context.
	if (FParse::Param(FCommandLine::Get(), TEXT("WARNINGSASERRORS")))
	{
		GWarn->TreatWarningsAsErrors = true;
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("ERRORSASWARNINGS")))
	{
		GWarn->TreatErrorsAsWarnings = true;
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("SILENT")))
	{
		GIsSilent = true;
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("RUNNINGUNATTENDEDSCRIPT")))
	{
		GIsRunningUnattendedScript = true;
	}
#endif // !UE_BUILD_SHIPPING
}

void PrintStartupLog()
{
	// Print all initial startup logging
	FApp::PrintStartupLogMessages();

	// if a logging build, clear out old log files. Avoid races when multiple processes are running at once.
#if !NO_LOGGING
	if (!FParse::Param(FCommandLine::Get(), TEXT("MULTIPROCESS")))
	{
		FMaintenance::DeleteOldLogs();
	}
#endif
}

void StartLogThread()
{
	// Try to start the dedicated primary thread now that the command line is available,
	// and the default output devices have been created. Initializing earlier will cause
	// logs to be missed by the default output devices.
	if (!FParse::Param(FCommandLine::Get(), TEXT("NoLogThread")))
	{
		GLog->TryStartDedicatedPrimaryThread();
	}
}

static TAutoConsoleVariable<int32> CVarLogTimestamp(
	TEXT("log.Timestamp"),
	1,
	TEXT("Defines if time is included in each line in the log file and in what form. Layout: [time][frame mod 1000]\n"
	     "  0 = Do not display log timestamps\n"
	     "  1 = Log time stamps in UTC and frame time (default) e.g. [2015.11.25-21.28.50:803][376]\n"
	     "  2 = Log timestamps in seconds elapsed since GStartTime e.g. [0130.29][420]"
	     "  3 = Log timestamps in local time and frame time e.g. [2017.08.04-17.59.50:803][420]"
	     "  4 = Log timestamps with the engine's timecode and frame time e.g. [17:59:50:18][420]"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarLogCategory(
	TEXT("log.Category"),
	1,
	TEXT("Defines if the categoy is included in each line in the log file and in what form.\n"
	     "  0 = Do not log category\n"
	     "  2 = Log the category (default)"),
	ECVF_Default);

// Gets called any time cvars change (on the main thread)
static void CVarLogSinkFunction()
{
	// Note GPrintLogTimes can be used on multiple threads but it should be no issue to change it on the fly
	switch (CVarLogTimestamp.GetValueOnGameThread())
	{
		default:
		case 0: GPrintLogTimes = ELogTimes::None; break;
		case 1: GPrintLogTimes = ELogTimes::UTC; break;
		case 2: GPrintLogTimes = ELogTimes::SinceGStartTime; break;
		case 3: GPrintLogTimes = ELogTimes::Local; break;
		case 4: GPrintLogTimes = ELogTimes::Timecode; break;
	}

	// Note GPrintLogCategory can be used on multiple threads but it should be no issue to change it on the fly
	GPrintLogCategory = CVarLogCategory.GetValueOnGameThread() != 0;
}

static FAutoConsoleVariableSink CVarLogSink(FConsoleCommandDelegate::CreateStatic(&CVarLogSinkFunction));

void InitLogTimes()
{
	// Determine whether to override the default setting for including timestamps in the log.
	FString LogTimes;
	if (GConfig->GetString(TEXT("LogFiles"), TEXT("LogTimes"), LogTimes, GEngineIni))
	{
		if (LogTimes == TEXT("None"))
		{
			CVarLogTimestamp->Set((int)ELogTimes::None, ECVF_SetBySystemSettingsIni);
		}
		else if (LogTimes == TEXT("UTC"))
		{
			CVarLogTimestamp->Set((int)ELogTimes::UTC, ECVF_SetBySystemSettingsIni);
		}
		else if (LogTimes == TEXT("SinceStart"))
		{
			CVarLogTimestamp->Set((int)ELogTimes::SinceGStartTime, ECVF_SetBySystemSettingsIni);
		}
		else if (LogTimes == TEXT("Local"))
		{
			CVarLogTimestamp->Set((int)ELogTimes::Local, ECVF_SetBySystemSettingsIni);
		}
		else if (LogTimes == TEXT("Timecode"))
		{
			CVarLogTimestamp->Set((int)ELogTimes::Timecode, ECVF_SetBySystemSettingsIni);
		}
		// Assume this is a bool for backward compatibility
		else if (FCString::ToBool(*LogTimes))
		{
			CVarLogTimestamp->Set((int)ELogTimes::UTC, ECVF_SetBySystemSettingsIni);
		}
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("LOGTIMES")))
	{
		CVarLogTimestamp->Set((int)ELogTimes::UTC, ECVF_SetByCommandline);
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("UTCLOGTIMES")))
	{
		CVarLogTimestamp->Set((int)ELogTimes::UTC, ECVF_SetByCommandline);
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("NOLOGTIMES")))
	{
		CVarLogTimestamp->Set((int)ELogTimes::None, ECVF_SetByCommandline);
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("LOGTIMESINCESTART")))
	{
		CVarLogTimestamp->Set((int)ELogTimes::SinceGStartTime, ECVF_SetByCommandline);
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("LOCALLOGTIMES")))
	{
		CVarLogTimestamp->Set((int)ELogTimes::Local, ECVF_SetByCommandline);
	}
	else if (FParse::Param(FCommandLine::Get(), TEXT("LOGTIMECODE")))
	{
		CVarLogTimestamp->Set((int)ELogTimes::Timecode, ECVF_SetByCommandline);
	}
}

void InitSmokeTests()
{
	bool bForceSmokeTests = false;
	GConfig->GetBool(TEXT("AutomationTesting"), TEXT("bForceSmokeTests"), bForceSmokeTests, GEngineIni);
	bForceSmokeTests |= FParse::Param(FCommandLine::Get(), TEXT("bForceSmokeTests"));
	FAutomationTestFramework::Get().SetForceSmokeTests(bForceSmokeTests);
}

// Init

void InitDeterminismStep(FContext&)
{
	InitDeterminism();
}

void InitCompressionStep(FContext&)
{
	InitCompression();
}

void InitPlatformInitStep(FContext&)
{
	SCOPED_BOOT_TIMING("PlatformInit");
	FPlatformMisc::PlatformInit();
	FPlatformMemory::Init();
}

void InitErrorHandlingStep(FContext&)
{
	FPlatformStackWalk::Init();
	InitErrorHandling();
}

void InitLogTimesStep(FContext&)
{
	InitLogTimes();
}

void PrintStartupLogStep(FContext&)
{
	PrintStartupLog();
}

void StartLogThreadStep(FContext&)
{
	StartLogThread();
}

void RunSmokeTestsStep(FContext&)
{
	InitSmokeTests();
	FAutomationTestFramework::Get().RunSmokeTests();
}

void InitConfigStep(FContext&)
{
	InitConfig();
	ApplyBootConfig();
	FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();
}

void InitTaskGraph(FContext& Context)
{
	// Some programs might not use the taskgraph or thread pool. With STATS the task graph is always needed.
#if IS_PROGRAM && !STATS
	if (Context.HasParam(TEXT("ReduceThreadUsage")))
	{
		return;
	}
#endif

	SCOPED_BOOT_TIMING("FTaskGraphInterface::Startup");
	FTaskGraphInterface::Startup(FPlatformMisc::NumberOfWorkerThreadsToSpawn());
	FTaskGraphInterface::Get().AttachToThread(ENamedThreads::GameThread);
}

void InitThreadPools(FContext& Context)
{
	if (FPlatformProcess::SupportsMultithreading() && FTaskGraphInterface::IsRunning())
	{
		SCOPED_BOOT_TIMING("Init FQueuedThreadPool's");

		const FThreadPoolSettings* Found = Context.Find<FThreadPoolSettings>(Steps::ThreadPools);
		const FThreadPoolSettings Settings = Found ? *Found : FThreadPoolSettings();

#if WITH_EDITOR
		// Editor work like building lighting and cooking runs on the large pool. GThreadPool schedules on it with the
		// concurrency of the workers.
		GLargeThreadPool = new FQueuedLowLevelThreadPool();
		GThreadPool = new FQueuedThreadPoolWrapper(GLargeThreadPool, FPlatformProperties::IsServerOnly() ? 1 : FPlatformMisc::NumberOfWorkerThreadsToSpawn());
#else
		GThreadPool = new FQueuedLowLevelThreadPool();
#endif

		GBackgroundPriorityThreadPool = FQueuedThreadPool::Allocate();
		const uint32 StackSize = Settings.StackSize ? Settings.StackSize : FPlatformProcess::GetDefaultPoolThreadStackSize();
		verify(GBackgroundPriorityThreadPool->Create(Settings.NumBackgroundThreads, StackSize, TPri_Lowest, TEXT("BackgroundThreadPool")));
	}

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::TaskGraphSystemReady);
}

void InitStats(FContext&)
{
	UE::Stats::FStats::Init();
#if STATS
	FThreadStats::StartThread();
#endif
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StatSystemReady);
}

void InitTime(FContext&)
{
	FApp::SetCurrentTime(FPlatformTime::Seconds());
}

void InitFrameLimit(FContext& Context)
{
	FFrameLimit& FrameLimit = Context.Add<FFrameLimit>(Steps::FrameLimit);
	FrameLimit.Limits = FMainLoopLimits::ReadCommandLine(*Context.CommandLine);
	if (!FApp::IsBenchmarking())
	{
		FrameLimit.Limits.MaxFrames = 0;
	}
}

// Destroyed by ExitIoThreadPool, which the PreExit step runs.
void InitIoThreadPool(FContext&)
{
	if (FPlatformProcess::SupportsMultithreading())
	{
		SCOPED_BOOT_TIMING("GIOThreadPool->Create");
		GIOThreadPool = FQueuedThreadPool::Allocate();
		verify(GIOThreadPool->Create(FPlatformMisc::NumberOfIOWorkerThreadsToSpawn(), 96 * 1024, TPri_AboveNormal, TEXT("IOThreadPool")));
	}
}

void InitIoDispatcher(FContext& Context)
{
	if (FIoStatus Status = FIoDispatcher::Initialize(); !Status.IsOk())
	{
		UE_LOGF(LogInit, Error, "Failed to initialize I/O dispatcher: '%ls'", *Status.ToString());
		Context.RequestExit(TEXT("The I/O dispatcher failed to initialize"), 1);
	}
}

void InitIoDispatcherSettings(FContext&)
{
	FIoDispatcher::InitializePostSettings();
	FModuleManager::Get().LoadModule("IoStoreOnDemandCore");
}

void InitConsoleVariables(FContext&)
{
	SCOPED_BOOT_TIMING("LoadConsoleVariablesFromINI");
	FConfigCacheIni::LoadConsoleVariablesFromINI();
}

void InitColorList(FContext&)
{
	GColorList.CreateColorMap();
}

void InitSession(FContext&)
{
#if !UE_BUILD_SHIPPING
	FApp::InitializeSession();
#endif
}

void InitTextLocalization(FContext&)
{
	InitEngineTextLocalization();
	InitGameTextLocalization();
	FTextLocalizationManager::Get().WaitForAsyncTasks();
}

void RunEarlyPluginRegistrations(FContext&)
{
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::EarliestPossiblePluginsLoaded);
}

void BroadcastOnInit(FContext&)
{
	SCOPED_BOOT_TIMING("FCoreDelegates::OnInit");
	FCoreDelegates::OnInit.Broadcast();
}

// Update

void UpdateMemoryStats(FContext&)
{
	LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
}

void BeginFrame(FContext&)
{
	TRACE_BEGIN_FRAME(TraceFrameType_Game);
	IConsoleManager::Get().CallAllConsoleVariableSinks();
	FCoreDelegates::OnBeginFrame.Broadcast();
}

void UpdateLogFlush(FContext&)
{
	FlushThreadedLogs();
}

void UpdateTime(FContext& Context)
{
	FApp::UpdateLastTime();

	if (FApp::IsBenchmarking() || FApp::UseFixedTimeStep())
	{
		Context.DeltaSeconds = FApp::GetFixedDeltaTime();
		FApp::SetCurrentTime(FApp::GetCurrentTime() + Context.DeltaSeconds);
	}
	else
	{
		const double CurrentSeconds = FPlatformTime::Seconds();
		Context.DeltaSeconds = FMath::Max(CurrentSeconds - FApp::GetCurrentTime(), 0.0);
		FApp::SetCurrentTime(CurrentSeconds);
	}
	FApp::SetDeltaTime(Context.DeltaSeconds);
}

void UpdateStats(FContext& Context)
{
	using FOnAdvanceRenderingThreadStats = UE::Stats::FStats::FOnAdvanceRenderingThreadStats;

	// A host with a rendering thread adds the delegate that advances that thread's stats
	const FOnAdvanceRenderingThreadStats* Found = Context.Find<FOnAdvanceRenderingThreadStats>(Steps::Stats);
	UE::Stats::FStats::AdvanceFrame(false /*bDiscardCallstack*/, Found ? *Found : FOnAdvanceRenderingThreadStats());
}

void UpdateCoreTicker(FContext& Context)
{
	FTSTicker::GetCoreTicker().Tick(static_cast<float>(Context.DeltaSeconds));
	FThreadManager::Get().Tick();
}

void UpdateTaskGraph(FContext&)
{
	if (FTaskGraphInterface::IsRunning())
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
}

void EndFrame(FContext&)
{
	FCoreDelegates::OnEndFrame.Broadcast();
	// The store is atomic because log line formatting reads the frame counter from other threads.
	FPlatformAtomics::AtomicStore_Relaxed(reinterpret_cast<volatile int64*>(&GFrameCounter), static_cast<int64>(GFrameCounter + 1));
	TRACE_END_FRAME(TraceFrameType_Game);
}

void UpdateFrameLimit(FContext& Context)
{
	FFrameLimit& FrameLimit = *Context.Find<FFrameLimit>(Steps::FrameLimit);
	FrameLimit.Ticker.Tick(Context.DeltaSeconds);
	if (FrameLimit.Limits.IsReached(FrameLimit.Ticker))
	{
		Context.RequestExit(TEXT("MainLoop time or frame limit reached"));
	}
}

// Exit

void ExitIoDispatcher(FContext&)
{
	if (FIoDispatcher::IsInitialized())
	{
		FIoDispatcher::Shutdown();
		FModuleManager::Get().UnloadModule("IoStoreOnDemandCore", true);
	}
}

void ExitVirtualization(FContext&)
{
	UE::Virtualization::Shutdown();
}

void ExitModules(FContext&)
{
	// Unload all modules.  Note that this doesn't actually unload the module DLLs (that happens at
	// process exit by the OS), but it does call ShutdownModule() on all loaded modules in the reverse
	// order they were loaded in, so that systems can unregister and perform general clean up.
	SCOPED_BOOT_TIMING("UnloadModulesAtShutdown");
	FModuleManager::Get().UnloadModulesAtShutdown();
}

void ExitStats(FContext&)
{
#if STATS
	FThreadStats::StopThread();
#endif
}

void ExitThreadPools(FContext&)
{
	// GThreadPool might be a wrapper around the large pool, so it is destroyed first.
	if (GThreadPool != nullptr)
	{
		GThreadPool->Destroy();
	}

#if WITH_EDITOR
	if (GLargeThreadPool != nullptr)
	{
		GLargeThreadPool->Destroy();
	}
#endif

	if (GBackgroundPriorityThreadPool != nullptr)
	{
		GBackgroundPriorityThreadPool->Destroy();
	}
}

void ExitTaskGraph(FContext&)
{
	FTaskGraphInterface::Shutdown();
	FPlatformMisc::ShutdownTaggedStorage();
}

void ExitConfigStep(FContext&)
{
	ExitConfig();
}

} // namespace UE::MainLoop
