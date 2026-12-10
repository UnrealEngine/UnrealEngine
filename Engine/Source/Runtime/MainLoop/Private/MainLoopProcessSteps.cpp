// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MainLoopProcessSteps.h"

#include "Async/TaskGraphInterfaces.h"
#include "AutoRTFM.h"
#include "CoreGlobals.h"
#include "MainLoopContext.h"
#include "MainLoopStepIds.h"
#include "HAL/ExceptionHandling.h"
#include "HAL/FileManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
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
#include "Misc/MessageDialog.h"
#include "Misc/OutputDeviceError.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/OutputDeviceStdOut.h"
#include "Misc/PageAllocator.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/QueuedThreadPool.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Stats/Stats.h"

namespace UE::MainLoop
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

// Null when the wrapper is not asked for or fails to initialize. Its module owns it either way.
static IPlatformFile* CreatePlatformFileWrapper(const TCHAR* Name, IPlatformFile* Inner, const TCHAR* CommandLine, bool* bOutFailed = nullptr, bool* bOutShouldBeUsed = nullptr)
{
	IPlatformFile* Wrapper = FPlatformFileManager::Get().GetPlatformFile(Name);
	const bool bShouldBeUsed = Wrapper && Wrapper->ShouldBeUsed(Inner, CommandLine);
	const bool bFailed = bShouldBeUsed && !Wrapper->Initialize(Inner, CommandLine);
	if (bOutShouldBeUsed)
	{
		*bOutShouldBeUsed = bShouldBeUsed;
	}
	if (bOutFailed)
	{
		*bOutFailed = bFailed;
	}
	return bShouldBeUsed && !bFailed ? Wrapper : nullptr;
}

bool InitPlatformFiles(const TCHAR* CommandLine, TFunctionRef<bool(TConstArrayView<FString>)> OnPakMountFailed)
{
	FPlatformFileManager& Manager = FPlatformFileManager::Get();
	IPlatformFile* Current = &Manager.GetPlatformFile();
	const auto Use = [&Manager, &Current](IPlatformFile* Wrapper)
	{
		if (Wrapper)
		{
			Current = Wrapper;
			Manager.SetPlatformFile(*Wrapper);
		}
		return Wrapper;
	};
	const auto Wrap = [&Use, &Current, CommandLine](const TCHAR* Name, bool* bOutFailed = nullptr, bool* bOutShouldBeUsed = nullptr)
	{
		return Use(CreatePlatformFileWrapper(Name, Current, CommandLine, bOutFailed, bOutShouldBeUsed));
	};

	// One of StorageServerClient, StreamingFile or NetworkFile. A network file disables CachedReadFile and SandboxFile.
	// StorageServer also supports a pak layer.
	IPlatformFile* Network = nullptr;

#if !UE_BUILD_SHIPPING
	Network = Wrap(TEXT("StorageServerClient"));
	// Pak streaming needs this to be the physical file, though that can cause issues for code that takes the
	// physical file for the lowest level of the platform.
	if (Network && UE::IsUsingZenPakFileStreaming())
	{
		Manager.SetPlatformPhysical(*Network);
	}

	// The streaming wrapper has priority over the network wrapper, which is only tried when the streaming one was not asked for.
	for (bool bRetry = !Network; bRetry;)
	{
		bool bUseStreaming = false;
		Network = Wrap(TEXT("StreamingFile"), &bRetry, &bUseStreaming);
		if (!bUseStreaming && !Network)
		{
			Network = Wrap(TEXT("NetworkFile"), &bRetry);
		}

		if (bRetry)
		{
			FString HostIpString;
			FParse::Value(CommandLine, TEXT("-FileHostIP="), HostIpString);
#if PLATFORM_REQUIRES_FILESERVER
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Failed to connect to file server at %s. RETRYING in 5s.\n"), *HostIpString);
			FPlatformProcess::Sleep(5.0f);
			constexpr uint32 Result = 2;
#else
			// Not localized: this is before a file server is connected, and localizing would make ICU load over that connection.
			FString Error = FString::Printf(TEXT("Failed to connect to any of the following file servers:\n\n    %s\n\nWould you like to try again? No will fallback to local disk files, Cancel will quit."), *HostIpString.Replace(TEXT("+"), TEXT("\n    ")));
			uint32 Result = FMessageDialog::Open(EAppMsgType::YesNoCancel, FText::FromString(Error));
#endif

			if (Result == EAppReturnType::No)
			{
				break;
			}
			else if (Result == EAppReturnType::Cancel)
			{
				return false;
			}
		}
	}
#endif

	if (UE::IsUsingZenPakFileStreaming() || !Network)
	{
		TArray<FString> MountErrors;
		const FDelegateHandle Handle = FCoreDelegates::PakFileMountFailedDelegate.AddLambda([&MountErrors](const FString& Error) { MountErrors.Add(Error); });
		IPlatformFile* PakFile = CreatePlatformFileWrapper(TEXT("PakFile"), Current, CommandLine);
		FCoreDelegates::PakFileMountFailedDelegate.Remove(Handle);
		if (!MountErrors.IsEmpty() && !OnPakMountFailed(MountErrors))
		{
			return false;
		}
		Use(PakFile);
	}
#if !UE_BUILD_SHIPPING && !WITH_EDITOR
	else if (UE::IsUsingZenLooseFileStreaming() && !FParse::Param(CommandLine, TEXT("NoPak")))
	{
		// Install the empty pak layer at startup so runtime mounts never mutate the active platform file chain.
		if (IPlatformFile* PakFile = Manager.GetPlatformFile(TEXT("PakFile")))
		{
			if (!PakFile->Initialize(Current, CommandLine))
			{
				UE_LOGF(LogInit, Error, "Failed to initialize PakPlatformFile for runtime mounts over the storage server");
				return false;
			}
			Use(PakFile);
		}
	}
#endif

	if (!Network)
	{
		Wrap(TEXT("CachedReadFile"));
		Wrap(TEXT("SandboxFile"));
	}

#if !UE_BUILD_SHIPPING
	Wrap(TEXT("ProfileFile"));
	Wrap(TEXT("SimpleProfileFile"));
	Wrap(TEXT("FileReadStats"));
	// Lists the order files are first opened.
	Wrap(TEXT("FileOpenLog"));
#endif

	Wrap(TEXT("LogFile"));

	CSV_METADATA(TEXT("ZenStreaming"), Manager.FindPlatformFile(TEXT("StorageServer")) == nullptr ? TEXT("0") : TEXT("1"));
	return true;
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

void ExitPlatform()
{
	UE_LOGF(LogExit, Log, "Exiting.");
	FPlatformMisc::PlatformTearDown();
}

void ExitLogging()
{
	if (GLog)
	{
		GLog->TearDown();
	}
	FTextLocalizationManager::TearDown();
	FInternationalization::TearDown();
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

// Replaces a command line the host set earlier: the one of the context is what the host decided to run with.
void InitCommandLineStep(FContext& Context)
{
	if (!FCommandLine::Set(*Context.CommandLine))
	{
		Context.RequestExit(TEXT("The command line is not valid"), 1);
		return;
	}
	UE::CommandLine::AppendEnvironment();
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
	// Switch into the executable's directory before anything reads the working directory: the Mac application
	// pre-init checks its volume for case sensitivity.
#if !defined(DISABLE_CWD_CHANGES) || DISABLE_CWD_CHANGES==0
	FPlatformProcess::SetCurrentWorkingDirectoryToBaseDir();
#endif
	const FOutputDeviceSettings* Devices = Context.Find<FOutputDeviceSettings>(Steps::Platform);
	InitOutputDevices(Devices ? Devices->Error : nullptr, Devices ? Devices->Warn : nullptr);
	// Subscribes to pak mounts, so before anything can mount one.
	BeginPreInitTextLocalization();
}

void PreInitPlatformStep(FContext&)
{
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

void InitFileSystemStep(FContext& Context)
{
	if (!InitPlatformFiles(*Context.CommandLine, [](TConstArrayView<FString>) { return true; }))
	{
		Context.RequestExit(TEXT("The platform files failed to initialize"), 1);
		return;
	}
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
	if (Context.HasParam(TEXT("UTF8Output")))
	{
		// UE_DEPRECATED(5.6, "This comment exists to describe when -UTF8Output was deprecated and allow finding it in a search for UE 5.6 deprecations.")
		UE_LOGF(LogInit, Display, "Output is UTF-8 by default. Use of -UTF8Output on the command is deprecated and can be removed.");
	}
}

// A program has no UEngine to broadcast this.
void EnginePreExitStep(FContext&)
{
	FCoreDelegates::OnEnginePreExit.Broadcast();
}

void PreExitStep(FContext&)
{
	BroadcastPreExit();
	BroadcastExit();
	ExitIoThreadPool();
}

void ExitPlatformStep(FContext&)
{
	ExitPlatform();
}

void ExitLoggingStep(FContext&)
{
	ExitLogging();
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

} // namespace UE::MainLoop
