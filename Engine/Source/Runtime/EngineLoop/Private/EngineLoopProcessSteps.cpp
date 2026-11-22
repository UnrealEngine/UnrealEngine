// Copyright Epic Games, Inc. All Rights Reserved.

#include "EngineLoopProcessSteps.h"

#include "Async/TaskGraphInterfaces.h"
#include "AutoRTFM.h"
#include "CoreGlobals.h"
#include "EngineLoopContext.h"
#include "EngineLoopStepIds.h"
#include "HAL/ExceptionHandling.h"
#include "HAL/FileManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "HAL/UnrealMemory.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/TextLocalizationManager.h"
#include "Internationalization/TextLocalizationManagerGlobals.h"
#include "Math/Color.h"
#include "MemPro/MemProProfiler.h"
#include "Misc/CommandLine.h"
#include "Misc/CommandLineStartup.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/EngineVersion.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDeviceError.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/OutputDeviceStdOut.h"
#include "Misc/PageAllocator.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/QueuedThreadPool.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Stats/Stats.h"

namespace UE::EngineLoop
{

void InitGameThread()
{
	// remember thread id of the main thread
	GGameThreadId = FPlatformTLS::GetCurrentThreadId();
	GIsGameThreadIdInitialized = true;

	FPlatformProcess::SetThreadPriority(FPlatformAffinity::GetGameThreadPriority());
	FPlatformProcess::SetThreadAffinityMask(FPlatformAffinity::GetMainGameMask());
	FPlatformProcess::SetupGameThread();
}

void InitOutputDevices(FOutputDeviceError* Error, FFeedbackContext* Warn)
{
	SCOPED_BOOT_TIMING("Init Output Devices");
	GError = Error ? Error : FPlatformOutputDevices::GetError();
	GWarn = Warn ? Warn : FPlatformOutputDevices::GetFeedbackContext();

	SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnOutputDevicesInit", FColor::Cyan);
	FCoreDelegates::OnOutputDevicesInit.Broadcast();
}

void InitPlatform()
{
	{
		SCOPED_BOOT_TIMING("BeginInitTextLocalization");
		BeginInitTextLocalization();
	}

	// Error history.
	FCString::Strcpy(GErrorHist, TEXT("Fatal error!" LINE_TERMINATOR_ANSI LINE_TERMINATOR_ANSI));

	// Platform specific pre-init.
	{
		SCOPED_BOOT_TIMING("FPlatformMisc::PlatformPreInit");
		FPlatformMisc::PlatformPreInit();
	}
}

void InitNamedEvents(const TCHAR* CommandLine)
{
	if (FParse::Param(CommandLine, TEXT("statnamedevents")))
	{
		++GCycleStatsShouldEmitNamedEvents;
	}

	if (FParse::Param(CommandLine, TEXT("verbosenamedevents")))
	{
		++GCycleStatsShouldEmitNamedEvents;
		GShouldEmitVerboseNamedEvents = true;
	}
}

void InitMemoryTracking(const TCHAR* CommandLine)
{
	// disable/enable LLM based on commandline
	{
		SCOPED_BOOT_TIMING("LLM Init");
		LLM(FLowLevelMemTracker::Get().ProcessCommandLine(CommandLine));
#if MEMPRO_ENABLED
		FMemProProfiler::Init(CommandLine);
#endif
	}

	{
		SCOPED_BOOT_TIMING("InitTaggedStorage");
		FPlatformMisc::InitTaggedStorage(1024);
	}
}

void InitLogging()
{
	// Keep track of start time.
	GSystemStartTime = FDateTime::Now().ToString();

	// Switch into executable's directory.
#if !defined(DISABLE_CWD_CHANGES) || DISABLE_CWD_CHANGES==0
	FPlatformProcess::SetCurrentWorkingDirectoryToBaseDir();
#endif

	{
		SCOPED_BOOT_TIMING("IFileManager::Get().ProcessCommandLineOptions()");
		// Now finish initializing the file manager after the command line is set up
		IFileManager::Get().ProcessCommandLineOptions();
	}

	FPageAllocator::Get().LatchProtectedMode();

	if (FParse::Param(FCommandLine::Get(), TEXT("purgatorymallocproxy")))
	{
		FMemory::EnablePurgatoryTests();
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("poisonmallocproxy")))
	{
		FMemory::EnablePoisonTests();
	}

#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("BUILDMACHINE")))
	{
		GIsBuildMachine = true;
		// propagate to subprocesses, especially because some - like ShaderCompileWorker - use DDC, for which this switch matters
		FCommandLine::AddToSubprocessCommandLine(TEXT(" -buildmachine"), ECommandLineArgumentFlags::AllContexts);
	}

	if (FParse::Param(FCommandLine::Get(), TEXT("SubmitTool")))
	{
		GIsRunFromSubmitTool = true;
		// propagate to subprocesses, just in case
		FCommandLine::AddToSubprocessCommandLine(TEXT(" -submittool"), ECommandLineArgumentFlags::AllContexts);
	}
#endif // !UE_BUILD_SHIPPING

#if PLATFORM_WINDOWS
	// make sure that the log directory tree exists
	IFileManager::Get().MakeDirectory(*FPaths::ProjectLogDir(), true);

	// update the mini dump filename now that we have enough info to point it to the log folder even in installed builds
	FCString::Strcpy(MiniDumpFilenameW, *IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*FString::Printf(TEXT("%sunreal-v%i-%s.dmp"), *FPaths::ProjectLogDir(), FEngineVersion::Current().GetChangelist(), *FDateTime::Now().ToString())));
#endif
	{
		SCOPED_BOOT_TIMING("FPlatformOutputDevices::SetupOutputDevices");
		// Init logging to disk
		FPlatformOutputDevices::SetupOutputDevices();
	}
}

void BroadcastPreExit()
{
	UE_LOGF(LogExit, Log, "Preparing to exit.");

	SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnPreExit", FColor::Cyan);
	FCoreDelegates::OnPreExit.Broadcast();
}

void BroadcastExit()
{
	SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnExit", FColor::Cyan);
	FCoreDelegates::OnExit.Broadcast();
}

void ExitIoThreadPool()
{
	// FGenericRHIGPUFence uses GFrameNumberRenderThread to tell when a frame is finished. If such an object is added in the last frame before we
	// exit, it will never be "signaled", since nothing ever increments GFrameNumberRenderThread again. This can lead to deadlocks in code
	// which uses async tasks to wait until resources are safe to be deleted (for example, FMediaTextureResource).
	// To avoid this, we set the frame number to the maximum possible value here, before waiting for the thread pool to die. It's safe to do so
	// because FlushRenderingCommands() is called multiple times on exit before reaching this point, so there's no way the render thread has any
	// more frames in flight.
	GFrameNumberRenderThread = MAX_uint32;

	if (GIOThreadPool != nullptr)
	{
		GIOThreadPool->Destroy();
	}
}

static void TearDownPlatform()
{
	UE_LOGF(LogExit, Log, "Exiting.");

	FPlatformMisc::PlatformTearDown();

	if (GLog)
	{
		GLog->TearDown();
	}

	FTextLocalizationManager::TearDown();
	FInternationalization::TearDown();
}

AUTORTFM_DISABLE void ExitPlatform()
{
	TearDownPlatform();
	FTraceAuxiliary::Shutdown();
	AutoRTFM::Shutdown();
}

void InitTerminationHandlerStep(FContext&)
{
#if PLATFORM_WINDOWS
	FPlatformMisc::SetGracefulTerminationHandler();
#endif
}

void InitGameThreadStep(FContext& Context)
{
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StartOfEnginePreInit);
	// GLog may have been created on a worker thread that initialized a DLL.
	GLog->SetCurrentThreadAsPrimaryThread();
	FMemory::SetupTLSCachesOnCurrentThread();
	InitGameThread();
	// A host that calls into the loop may have tagged the thread already.
	if (!FTaskTagScope::IsCurrentTag(ETaskTag::EGameThread))
	{
		Context.Add<FTaskTagScope>(Steps::GameThread, ETaskTag::EGameThread);
	}
}

struct FLogBacklog
{
	bool bWasEnabled = false;
};

void EnableLogBacklogStep(FContext& Context)
{
	Context.Add<FLogBacklog>(Steps::LogBacklog, GLog->EnableBacklog(true));
}

// A host that set the command line of the process keeps it as it is, and the context takes it over.
void InitCommandLineStep(FContext& Context)
{
	if (!FCommandLine::IsInitialized())
	{
		if (!FCommandLine::Set(*Context.CommandLine))
		{
			Context.RequestExit(TEXT("The command line is not valid"), 1);
			return;
		}
		UE::CommandLine::AppendEnvironment();
	}
	Context.CommandLine = FCommandLine::Get();
}

void ExpandCommandLineStep(FContext& Context)
{
	UE::CommandLine::ExpandAliasesAndFiles();
	Context.CommandLine = FCommandLine::Get();
}

void InitPlatformStep(FContext& Context)
{
	FPlatformMisc::SetUTF8Output();
#if !UE_BUILD_SHIPPING
	if (Context.HasParam(TEXT("IgnoreDebugger")))
	{
		GIgnoreDebugger = true;
	}
#endif
	const FOutputDeviceSettings* Devices = Context.Find<FOutputDeviceSettings>(Steps::Platform);
	InitOutputDevices(Devices ? Devices->Error : nullptr, Devices ? Devices->Warn : nullptr);
	// Subscribes to pak mounts, so before anything can mount one.
	BeginPreInitTextLocalization();
	InitPlatform();
}

void InitNamedEventsStep(FContext& Context)
{
	InitNamedEvents(*Context.CommandLine);
}

void InitMemoryTrackingStep(FContext& Context)
{
	InitMemoryTracking(*Context.CommandLine);
}

void InitFileSystemStep(FContext&)
{
#if PLATFORM_DESKTOP && !IS_MONOLITHIC
	FModuleManager::Get().AddExtraBinarySearchPaths();
#endif
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::FileSystemReady);
}

// The trace worker logs through GWarn as soon as it starts, so the output devices of the platform step come first.
void InitTraceStep(FContext& Context)
{
	FTraceAuxiliary::Initialize(*Context.CommandLine);
	FTraceAuxiliary::TryAutoConnect();
}

void ExitTraceStep(FContext&)
{
	FTraceAuxiliary::Shutdown();
}

void InitLoggingStep(FContext& Context)
{
	InitLogging();
	if (!Context.Find<FLogBacklog>(Steps::LogBacklog)->bWasEnabled)
	{
		GLog->EnableBacklog(false);
	}
}

void InitStdOutStep(FContext& Context)
{
#if PLATFORM_DESKTOP && UE_ALLOW_ENGINE_STDIO_OUTPUT
	if (Context.HasParam(TEXT("stdout")))
	{
		GLog->AddOutputDevice(&Context.Add<FOutputDeviceStdOutput>(Steps::StdOut));
	}
#endif
}

// A program has no UEngine to broadcast this.
void EnginePreExitStep(FContext&)
{
	FCoreDelegates::OnEnginePreExit.Broadcast();
}

void PreExitStep(FContext&)
{
	if (!IsEngineExitRequested())
	{
		RequestEngineExit(TEXT("EngineLoop exit"));
	}
	BroadcastPreExit();
	BroadcastExit();
	ExitIoThreadPool();
}

void ExitPlatformStep(FContext&)
{
	TearDownPlatform();
}

AUTORTFM_DISABLE void InitAutoRTFMStep(FContext& Context)
{
	const FAutoRTFMSettings* Settings = Context.Find<FAutoRTFMSettings>(Steps::AutoRTFM);
	AutoRTFM::InitializeForUE(Settings ? Settings->RollbackWrite : nullptr);
}

AUTORTFM_DISABLE void ExitAutoRTFMStep(FContext&)
{
	AutoRTFM::Shutdown();
}

} // namespace UE::EngineLoop
