// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaControllerModule.h"
#include "HttpModule.h"
#include "Misc/ConfigCacheIni.h"
#include "UbaJobProcessor.h"
#include "UbaHordeConfig.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"
#include "Modules/ModuleManager.h"
#include "CoreMinimal.h"


DEFINE_LOG_CATEGORY(LogUbaController);

namespace UbaControllerModule
{
	static constexpr int32 SubFolderCount = 32;

	static bool bDumpTraceFiles = true;
	static FAutoConsoleVariableRef CVarDumpTraceFiles(
		TEXT("r.UbaController.DumpTraceFiles"),
		bDumpTraceFiles,
		TEXT("If true, UBA controller dumps trace files for later use with UBA visualizer in the Saved folder under UbaController (Enabled by default)"));

	static FString MakeAndGetDebugInfoPath()
	{
		// Build machines should dump to the AutomationTool/Saved/Logs directory and they will upload as build artifacts via the AutomationTool.
		FString BaseDebugInfoPath = FPaths::ProjectSavedDir();
		if (GIsBuildMachine)
		{
			BaseDebugInfoPath = FPaths::Combine(*FPaths::EngineDir(), TEXT("Programs"), TEXT("AutomationTool"), TEXT("Saved"), TEXT("Logs"));
		}

		FString AbsoluteDebugInfoDirectory = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*(BaseDebugInfoPath / TEXT("UbaController")));
		FPaths::NormalizeDirectoryName(AbsoluteDebugInfoDirectory);

		// Create directory if it doesn't exit yet
		if (!IFileManager::Get().DirectoryExists(*AbsoluteDebugInfoDirectory))
		{
			IFileManager::Get().MakeDirectory(*AbsoluteDebugInfoDirectory, true);
		}

		return AbsoluteDebugInfoDirectory;
	}

	/** Prefix of the marker file a process leaves in its working directory. The process id follows the prefix. */
	static const TCHAR* ProcessMarkerFilePrefix = TEXT("UbaController_");

	static FString MakeProcessMarkerFileName(uint32 ProcessId)
	{
		return FString::Printf(TEXT("%s%d"), ProcessMarkerFilePrefix, ProcessId);
	}

	static const FString GetTempDir()
	{
		static FString HordeSharedDir = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_HORDE_SHARED_DIR"));
		if (HordeSharedDir.IsEmpty())
			HordeSharedDir = FPlatformProcess::UserTempDir();
		return HordeSharedDir;
	}

};

FUbaControllerModule::FUbaControllerModule()
	: bSupported(false)
	, bModuleInitialized(false)
	, bControllerInitialized(false)
	, RootWorkingDirectory(FPaths::Combine(*UbaControllerModule::GetTempDir(), TEXT("UbaWorking")))
	, WorkingDirectory(FPaths::Combine(RootWorkingDirectory, FGuid::NewGuid().ToString(EGuidFormats::Digits)))
	, NextFileID(0)
	, NextTaskID(0)
{
}

FString FUbaControllerModule::GetTempDir()
{
	return UbaControllerModule::GetTempDir();
}

FUbaControllerModule::~FUbaControllerModule()
{	
	StopAndWaitForDispatcherThread();
	CleanWorkingDirectory();
}

static bool IsUbaControllerEnabled()
{
	if (FParse::Param(FCommandLine::Get(), TEXT("NoUbaController")) || // Compatibility to old terminology
		FParse::Param(FCommandLine::Get(), TEXT("NoUbaShaderCompile")) || // Same terminology as other shader controllers
		FParse::Param(FCommandLine::Get(), TEXT("NoShaderWorker")))
	{
		return false;
	}

	// Check if UbaController is enabled via command line argument
	if (FParse::Param(FCommandLine::Get(), TEXT("UBA")) ||
		FParse::Param(FCommandLine::Get(), TEXT("UBAEnableHorde")))
	{
		return true;
	}

	// Check if UbaController is enabled via INI configuration in [UbaController] section.
	return FUbaHordeConfig::Get().bIsProviderEnabled;
}

bool FUbaControllerModule::IsSupported()
{
	if (bControllerInitialized)
	{
		return bSupported;
	}
	
	const bool bEnabled = IsUbaControllerEnabled();

	bSupported = FPlatformProcess::SupportsMultithreading() && bEnabled;
	return bSupported;
}

void FUbaControllerModule::CreateWorkingDirectory() const
{
	IFileManager& FileManager = IFileManager::Get();

	FileManager.MakeDirectory(*WorkingDirectory, true);

	// Pre-create the directories so we don't have to explicitly register them to uba later
	for (int32 FolderIndex = 0; FolderIndex < UbaControllerModule::SubFolderCount; ++FolderIndex)
	{
		FileManager.MakeDirectory(*FPaths::Combine(WorkingDirectory, FString::FromInt(FolderIndex)));
	}

	// Stamp the directory with our process id so that a later process can tell whether this directory is still in use. See CleanWorkingDirectory.
	const FString MarkerFilePath = FPaths::Combine(WorkingDirectory, UbaControllerModule::MakeProcessMarkerFileName(FPlatformProcess::GetCurrentProcessId()));
	const TUniquePtr<FArchive> MarkerFile(FileManager.CreateFileWriter(*MarkerFilePath));
	if (!MarkerFile)
	{
		UE_LOGF(LogUbaController, Warning, "%s => Failed to create process marker file => %ls", __FUNCTION__, *MarkerFilePath);
	}
}

void FUbaControllerModule::CleanWorkingDirectory() const
{
	IFileManager& FileManager = IFileManager::Get();

	if (!WorkingDirectory.IsEmpty())
	{
		if (!FileManager.DeleteDirectory(*WorkingDirectory, false, true))
		{
			UE_LOGF(LogUbaController, Log, "%s => Failed to delete current working Directory => %ls", __FUNCTION__, *WorkingDirectory);
		}
	}
	if (UE::GetMultiprocessId() != 0) // Only director is allowed to clean stale WorkingDirectories
	{
		return;
	}

	// The root working directory is shared with the other processes. Delete subdirectories from other processes
	// that exited without completing their deletion.
	TArray<FString> SubDirectoryNames;
	FileManager.FindFiles(SubDirectoryNames, *FPaths::Combine(RootWorkingDirectory, TEXT("*")), false, true);

	for (const FString& SubDirectoryName : SubDirectoryNames)
	{
		const FString SubDirectory = FPaths::Combine(RootWorkingDirectory, SubDirectoryName);

		TArray<FString> MarkerFileNames;
		FileManager.FindFiles(MarkerFileNames,
			*FPaths::Combine(SubDirectory, FString(UbaControllerModule::ProcessMarkerFilePrefix) + TEXT("*")),
			true, false);

		bool bFoundMarkerId = false;
		uint32 ProcessId = 0;
		if (!MarkerFileNames.IsEmpty())
		{
			const FString ProcessIdString = MarkerFileNames[0].RightChop(
				FCString::Strlen(UbaControllerModule::ProcessMarkerFilePrefix));
			if (LexTryParseString(ProcessId, *ProcessIdString) && ProcessId != 0)
			{
				bFoundMarkerId = true;
			}
		}
		if (!bFoundMarkerId)
		{
			// We allow deletion of unmarked directories because they can commonly arise in our current stategy:
			// The deletion attempt by the owner process might fail to delete some files because they are still in use,
			// but it will always be able to delete the marker file. Rather than hardening our deletion to handle that
			// case and preserve the marker file, we take the simpler route of allowing the next process to finish
			// the job on the now-unmarked directory.
			UE_LOGF(LogUbaController, Display,
				"%s => No process marker file found, deleting partially deleted working directory => %ls",
				__FUNCTION__, *SubDirectory);
		}
		else if (FPlatformProcess::IsApplicationRunning(ProcessId))
		{
			continue;
		}
		else
		{
			UE_LOGF(LogUbaController, Display,
				"%s => Deleting working directory left behind by exited process %d => %ls",
				__FUNCTION__, ProcessId, *SubDirectory);
		}
		if (!FileManager.DeleteDirectory(*SubDirectory, false, true))
		{
			UE_LOGF(LogUbaController, Log, "%s => Failed to delete stale working Directory => %ls",
				__FUNCTION__, *SubDirectory);
		}
	}
}

FString GetUbaBinariesPath()
{
#if PLATFORM_WINDOWS
#if PLATFORM_CPU_ARM_FAMILY
	const TCHAR* BinariesArch = TEXT("arm64");
#else
	const TCHAR* BinariesArch = TEXT("x64");
#endif
	return FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), TEXT("Win64"), TEXT("UnrealBuildAccelerator"), BinariesArch);
#elif PLATFORM_MAC
    return FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), TEXT("Mac"), TEXT("UnrealBuildAccelerator"));
#elif PLATFORM_LINUX
    return FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), TEXT("Linux"), TEXT("UnrealBuildAccelerator"));
#else
#error Unsupported platform to compile UbaController plugin. Only Win64, Mac, and Linux are supported!
#endif
}

void FUbaControllerModule::LoadDependencies()
{
	const FString UbaBinariesPath = GetUbaBinariesPath();
	FPlatformProcess::AddDllDirectory(*UbaBinariesPath);
	#if PLATFORM_WINDOWS
	FPlatformProcess::GetDllHandle(*(FPaths::Combine(UbaBinariesPath, "UbaHost.dll")));
	#elif PLATFORM_LINUX
	FPlatformProcess::GetDllHandle(*(FPaths::Combine(UbaBinariesPath, "libUbaHost.so")));
	#endif
}

void FUbaControllerModule::StartupModule()
{
	check(!bModuleInitialized);

	LoadDependencies();

	IModularFeatures::Get().RegisterModularFeature(GetModularFeatureType(), this);

	bModuleInitialized = true;

	FCoreDelegates::OnEnginePreExit.AddLambda([&]()
	{
		if (bControllerInitialized)
		{
			StopAndWaitForDispatcherThread();
		}
	});
}

void FUbaControllerModule::ShutdownModule()
{
	check(bModuleInitialized);
	
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureType(), this);
	
	if (bControllerInitialized)
	{
		// Stop the jobs thread
		StopAndWaitForDispatcherThread();

		FDistributedBuildTask* Task;
		while (PendingRequestedCompilationTasks.Dequeue(Task))
		{
			Task->Cancel();
			delete Task;
		}

		PendingRequestedCompilationTasks.Empty();
		PendingRequestedCompilationCount = 0;
	}

	CleanWorkingDirectory();
	bModuleInitialized = false;
	bControllerInitialized = false;
}

void FUbaControllerModule::InitializeController()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FUbaControllerModule::InitializeController);

	// We should never Initialize the controller twice
	if (ensureAlwaysMsgf(!bControllerInitialized, TEXT("Multiple initialization of UBA controller!")))
	{
		CleanWorkingDirectory();

		if (IsSupported())
		{
			CreateWorkingDirectory();

			if (UbaControllerModule::bDumpTraceFiles)
			{
				DebugInfoPath = UbaControllerModule::MakeAndGetDebugInfoPath();
			}

            // Make sure HTTP and Scokets modules are loaded in game thread before launching UBA client
			FModuleManager::LoadModuleChecked<FHttpModule>("HTTP");
			FModuleManager::LoadModuleChecked<FHttpModule>("Sockets");

			StartDispatcherThread();
		}

		bControllerInitialized = true;
	}
}

void FUbaControllerModule::SetTaskMessageHandler(FTaskMessageHandler Handler)
{
	FWriteScopeLock HandlerLock(TaskMessageHandlerLock);
	TaskMessageHandler = MoveTemp(Handler);
}

int32 FUbaControllerModule::HandleTaskMessage(TConstArrayView<uint8> Request, TArrayView<uint8> Response) const
{
	FReadScopeLock HandlerLock(TaskMessageHandlerLock);
	return TaskMessageHandler ? TaskMessageHandler(Request, Response) : 0;
}

bool FUbaControllerModule::SupportsLocalWorkers()
{
	// UbaController supports local workers if the maximum number of local cores is greater than zero or -1 (special value to use all available cores)
	const int32 MaxLocalCores = FUbaHordeConfig::Get().MaxParallelActions;
	return MaxLocalCores > 0 || MaxLocalCores == -1;
}

FString FUbaControllerModule::CreateUniqueFilePath()
{
	check(bSupported);
	const int32 FileID = NextFileID++;
	const int32 FolderID = FileID % UbaControllerModule::SubFolderCount; // We use sub folders to be nicer to file system (we can end up with 20000 files in one folder otherwise)
	return FPaths::Combine(WorkingDirectory, FString::FromInt(FolderID), FString::Printf(TEXT("%d.uba"), FileID));
}

bool FUbaControllerModule::SupportsVirtualFiles() const
{
	return JobDispatcherThread != nullptr && JobDispatcherThread->IsUsingVirtualFiles();
}

FString FUbaControllerModule::GetSharedInputVirtualFileRoot() const
{
	// Shared inputs are registered directly in the working directory: it already exists on disk, which UBA requires
	// to register the virtual files into its directory tables (the parent directory must be enumerable). Task files
	// all live in the numbered subfolders and shared input names are category-prefixed, so nothing collides.
	if (!SupportsVirtualFiles())
	{
		return FString();
	}
	return WorkingDirectory;
}

bool FUbaControllerModule::IsJobBatchingEnabled() const
{
	// Batching stays on while virtual files are unavailable: without them shared inputs cannot be externalized, so
	// batching is still what amortizes the shared data serialized into every task file.
	return !SupportsVirtualFiles() || JobDispatcherThread->IsJobBatchingEnabled();
}

TSharedPtr<void> FUbaControllerModule::CreateSharedInputReleaseHandle(const FString& VirtualPath)
{
	if (!SupportsVirtualFiles())
	{
		return nullptr;
	}
	return JobDispatcherThread->CreateSharedInputReleaseHandle(VirtualPath);
}

TFuture<FDistributedBuildTaskResult> FUbaControllerModule::EnqueueTask(const FTaskCommandData& CommandData)
{
	check(bSupported);

	TPromise<FDistributedBuildTaskResult> Promise;
	TFuture<FDistributedBuildTaskResult> Future = Promise.GetFuture();

	// Enqueue the new task
	FDistributedBuildTask* Task = new FDistributedBuildTask(NextTaskID++, CommandData, MoveTemp(Promise));
	{
		PendingRequestedCompilationTasks.Enqueue(Task);
		PendingRequestedCompilationCount++;
		ProcessorWakeEvent->Trigger();
	}

	return MoveTemp(Future);
}

bool FUbaControllerModule::PollStats(FDistributedBuildStats& OutStats)
{
	return JobDispatcherThread != nullptr && JobDispatcherThread->PollStats(OutStats);
}

void FUbaControllerModule::SaveDiagnosticSnapshot()
{
	bTraceSnapshotRequested = true;
	ProcessorWakeEvent->Trigger();
}

const FLogCategoryBase* FUbaControllerModule::GetLogCategory() const
{
	return &LogUbaController;
}

UBACONTROLLER_API FUbaControllerModule& FUbaControllerModule::Get()
{
	return FModuleManager::LoadModuleChecked<FUbaControllerModule>(TEXT("UbaController"));
}

void FUbaControllerModule::StartDispatcherThread()
{
	checkf(JobDispatcherThread == nullptr, TEXT("UBA job dispatcher thread was not previoulsy shut down before starting it again"));
	JobDispatcherThread = MakeUnique<FUbaJobProcessor>(*this);
	JobDispatcherThread->StartThread();
}

void FUbaControllerModule::StopAndWaitForDispatcherThread()
{
	if (JobDispatcherThread)
	{
		JobDispatcherThread->Stop();
		ProcessorWakeEvent->Trigger();
		// Wait until the thread is done
		FPlatformProcess::ConditionalSleep([&]() { return !JobDispatcherThread || JobDispatcherThread->IsWorkDone(); }, 0.1f);
		JobDispatcherThread = nullptr;
	}
}

IMPLEMENT_MODULE(FUbaControllerModule, UbaController);
