// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaJobProcessor.h"

#include "Hash/xxhash.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/PathViews.h"
#include "Serialization/MemoryReader.h"
#include "UbaControllerModule.h"
#include "UbaHordeAgentManager.h"
#include "UbaHordeConfig.h"
#include "UbaStringConversion.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"

#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"

namespace UbaJobProcessorOptions
{
	static float MaxTimeWithoutTasks = 100.0f;
	static FAutoConsoleVariableRef CVarMaxTimeWithoutTasks(
		TEXT("r.UbaController.MaxTimeWithoutTasks"),
		MaxTimeWithoutTasks,
		TEXT("Time to wait for pending tasks (in seconds) when the queue is empty before shutting down the UBA/Horde session."));

	static float HeartBeatInterval = 180.0f;
	static FAutoConsoleVariableRef CVarHeartBeatInterval(
		TEXT("r.UbaController.HeartBeatInterval"),
		HeartBeatInterval,
		TEXT("Time between heart beat log messages"));

	static int32 RemoteCoreCountLogThreshold = 32;
	static FAutoConsoleVariableRef CVarRemoteCoreCountLogThreshold(
		TEXT("r.UbaController.RemoteCoreCountLogThreshold"),
		RemoteCoreCountLogThreshold,
		TEXT("Only log the remote-core diagnostic when the requested, granted, or active core count changes by at least this many cores."));

	static float RemoteCoreLogHeartbeat = 10.0f;
	static FAutoConsoleVariableRef CVarRemoteCoreLogHeartbeat(
		TEXT("r.UbaController.RemoteCoreLogHeartbeat"),
		RemoteCoreLogHeartbeat,
		TEXT("Log the remote-core diagnostic at least this often (seconds) while a session is active, even when nothing has changed."));

	static float TargetUpdateInterval = 2.0f;
	static FAutoConsoleVariableRef CVarTargetUpdateInterval(
		TEXT("r.UbaController.TargetUpdateInterval"),
		TargetUpdateInterval,
		TEXT("Minimum seconds between recalculations of the remote core target. The request can still drop every loop when work drains."));

	static int32 GrowthAllowance = 384;
	static FAutoConsoleVariableRef CVarGrowthAllowance(
		TEXT("r.UbaController.GrowthAllowance"),
		GrowthAllowance,
		TEXT("How many cores the request may exceed what Horde has delivered, limiting how far ahead of delivery we lease.\n")
		TEXT("Higher values will cause leased agent pool to grow faster but risks leasing agents that only connect after a short-lived burst of jobs has already completed."));

	static float IntakeActiveThreshold = 16.0f;
	static FAutoConsoleVariableRef CVarIntakeActiveThreshold(
		TEXT("r.UbaController.IntakeActiveThreshold"),
		IntakeActiveThreshold,
		TEXT("Job intake rate (jobs/sec) above which new work is still arriving, so r.UbaController.GrowthAllowance applies.\n")
		TEXT("At or below it the queue is treated as a draining backlog and no new agents are leased."));

	static float ProcessIdleTime = 15.0f;
	static FAutoConsoleVariableRef CVarProcessIdleTime(
		TEXT("r.UbaController.ProcessIdleTime"),
		ProcessIdleTime,
		TEXT("Time ShaderCompileWorker will wait for new tasks before exiting. Only used when process reuse is enabled.\n")
		TEXT("Set to 0 to only re-use processes if there are tasks in the queue pending assignment."));

	static bool bAutoLaunchVisualizer = false;
	static FAutoConsoleVariableRef CVarAutoLaunchVisualizer(
		TEXT("r.UbaController.AutoLaunchVisualizer"),
		bAutoLaunchVisualizer,
		TEXT("If true, UBA visualizer will be launched automatically\n"));

	static bool bUseTraceChannel = false;
	static FAutoConsoleVariableRef CVarUseTraceChannel(
		TEXT("r.UbaController.UseTraceChannel"),
		bUseTraceChannel,
		TEXT("If true, UBA sessions announce their trace on a per-MultiprocessId named channel (UbaController / UbaController_Worker<N>) and a single visualizer is reused across subsequent sessions using the same channel.\n")
		TEXT("If false, traces post to the default channel and each session spawns its own visualizer."));

	static bool bAllowProcessReuse = true;
	static FAutoConsoleVariableRef CVarAllowProcessReuse(
		TEXT("r.UbaController.AllowProcessReuse"),
		bAllowProcessReuse,
		TEXT("If true, remote process is allowed to fetch new processes from the queue (this requires the remote processes to have UbaRequestNextProcess implemented)\n"));

	static bool bDetailedTrace = false;
	static FAutoConsoleVariableRef CVarDetailedTrace(
		TEXT("r.UbaController.DetailedTrace"),
		bDetailedTrace,
		TEXT("If true, a UBA will output detailed trace file containing additional diagnostic information."));

	static int32 TraceReserveSizeMB = 1024;
	static FAutoConsoleVariableRef CVarTraceReserveSizeMB(
		TEXT("r.UbaController.TraceReserveSizeMB"),
		TraceReserveSizeMB,
		TEXT("Maximum size of a UBA session's trace. Only address space is reserved up front; memory is committed as the trace grows.\n")
		TEXT("Entries written past this ceiling are dropped and the trace is truncated; a full cook worker session can exceed the UBA default of 128MB."));

	static bool bDumpDirectoryTable = false;
	static FAutoConsoleVariableRef CVarDumpDirectoryTable(
		TEXT("r.UbaController.DumpDirectoryTable"),
		bDumpDirectoryTable,
		TEXT("If true, the UBA directory table and a journal of the writes which built it are dumped when each session ends, alongside that session's trace and named after it.\n")
		TEXT("Intended for diagnosing directory table growth. Both files are plain text and can reach hundreds of megabytes on a full cook."));

	enum EUbaLogVerbosity
	{
		UbaLogVerbosity_Default = 0, // foward erros and warnings only
		UbaLogVerbosity_High, // also forward infos
		UbaLogVerbosity_Max // forward all UBA logs to UE_LOGF
	};

	static int32 UbaLogVerbosity = UbaLogVerbosity_Default;
	static FAutoConsoleVariableRef CVarShowUbaLog(
		TEXT("r.UbaController.LogVerbosity"),
		UbaLogVerbosity,
		TEXT("Specifies how much of UBA logs is forwarded to UE logs..\n")
		TEXT("0 - Default, only forward errrors and warnings.\n")
		TEXT("1 - Also forward regular information about UBA sessions.\n")
		TEXT("2 - Forward all UBA logs."));

	static int32 SaveUbaTraceSnapshotInterval = 0;
	static FAutoConsoleVariableRef CVarSaveUbaTraceSnapshotInterval(
		TEXT("r.UbaController.SaveTraceSnapshotInterval"),
		SaveUbaTraceSnapshotInterval,
		TEXT("Specifies the interval (in seconds) in which a snapshot of the current state of the UBA trace will be saved to file.\n")
		TEXT("A value of 0 disables the periodic snapshots and only saves the UBA trace at the end of each server session. By default 0.\n"));

	static bool bProcessLogEnabled = false;
	static FAutoConsoleVariableRef CVarProcessLogEnabled(
		TEXT("r.UbaController.ProcessLogEnabled"),
		bProcessLogEnabled,
		TEXT("If true, each detoured process will write a log file. Note this is only useful if UBA is compiled in debug\n"));

#if PLATFORM_WINDOWS
	static bool bUseVirtualFiles = true;
#else
	// virtual file mechanism (which relies on shared memory) is not currently implemented in UBA for Mac/Linux, so we cannot use this on those platforms until that is fixed
	static bool bUseVirtualFiles = false;
#endif
	static FAutoConsoleVariableRef CVarUseVirtualFiles(
		TEXT("r.UbaController.UseVirtualFiles"),
		bUseVirtualFiles,
		TEXT("If true, UBA virtual file mechanism will be used for input and output files (avoiding writing them to disk)"));

	static bool bJobBatching = false;
	static FAutoConsoleVariableRef CVarJobBatching(
		TEXT("r.UbaController.JobBatching"),
		bJobBatching,
		TEXT("If true, shader compile jobs are packed into multi-job batches before being dispatched to UBA.\n")
		TEXT("If false (default), jobs are dispatched individually when virtual files are enabled (shared inputs are externalized\n")
		TEXT("into session virtual files, so batching amortizes nothing); batching stays on while virtual files are disabled.\n")
		TEXT("Individual dispatch relies on process reuse (r.UbaController.AllowProcessReuse) to amortize worker startup."));

	FString ReplaceEnvironmentVariablesInPath(const FString& ExtraFilePartialPath) // Duplicated code with FAST build.. put it somewhere else?
	{
		FString ParsedPath;

		// Fast build cannot read environmental variables easily
		// Is better to resolve them here
		if (ExtraFilePartialPath.Contains(TEXT("%")))
		{
			TArray<FString> PathSections;
			ExtraFilePartialPath.ParseIntoArray(PathSections, TEXT("/"));

			for (FString& Section : PathSections)
			{
				if (Section.Contains(TEXT("%")))
				{
					Section.RemoveFromStart(TEXT("%"));
					Section.RemoveFromEnd(TEXT("%"));
					Section = FPlatformMisc::GetEnvironmentVariable(*Section);
				}
			}

			for (FString& Section : PathSections)
			{
				ParsedPath /= Section;
			}

			FPaths::NormalizeDirectoryName(ParsedPath);
		}

		if (ParsedPath.IsEmpty())
		{
			ParsedPath = ExtraFilePartialPath;
		}

		return ParsedPath;
	}
}

FUbaJobProcessor::FUbaJobProcessor(
	FUbaControllerModule& InControllerModule) :

	Thread(nullptr),
	ControllerModule(InControllerModule),
	bForceStop(false),
	LastTimeCheckedForTasks(0),
	bIsWorkDone(false),
	LogWriter([]() {}, []() {}, [](uba::LogEntryType type, const uba::tchar* str, uba::u32 /*strlen*/)
	{
			switch (type)
			{
			case uba::LogEntryType_Error:
				UE_LOGF(LogUbaController, Error, "%ls", UBASTRING_TO_TCHAR(str));
				break;
			case uba::LogEntryType_Warning:
				UE_LOGF(LogUbaController, Warning, "%ls", UBASTRING_TO_TCHAR(str));
				break;
			case uba::LogEntryType_Info:
				if (UbaJobProcessorOptions::UbaLogVerbosity >= UbaJobProcessorOptions::UbaLogVerbosity_High)
				{
					UE_LOGF(LogUbaController, Display, "%ls", UBASTRING_TO_TCHAR(str));
				}
				break;
			default:
				if (UbaJobProcessorOptions::UbaLogVerbosity >= UbaJobProcessorOptions::UbaLogVerbosity_Max)
				{
					UE_LOGF(LogUbaController, Display, "%ls", UBASTRING_TO_TCHAR(str));
				}
				break;
			}
	})
{
	Uba_SetCustomAssertHandler([](const uba::tchar* text)
		{
			checkf(false, TEXT("%s"), UBASTRING_TO_TCHAR(text));
		});

	PendingSharedInputReleases = MakeShared<FSharedInputReleaseQueue>();

	UpdateMaxLocalParallelJobs();
}

FUbaJobProcessor::~FUbaJobProcessor()
{
	delete Thread;
}

void FUbaJobProcessor::UpdateMaxLocalParallelJobs()
{
	// Limit number of parallel jobs by UBA/Horde configuration
	MaxLocalParallelJobs = FUbaHordeConfig::Get().MaxParallelActions;
	if (MaxLocalParallelJobs == -1)
	{
		MaxLocalParallelJobs = FPlatformMisc::NumberOfCoresIncludingHyperthreads();
	}

	// Also apply limits from shader compiling manager, i.e. [DevOptions.Shaders]:NumUnusedShaderCompilingThreads etc.
	const int32 MaxNumLocalWorkers = ControllerModule.GetMaxNumLocalWorkers();
	if (MaxNumLocalWorkers != -1)
	{
		MaxLocalParallelJobs = FMath::Min(MaxLocalParallelJobs, MaxNumLocalWorkers);
	}
}

void FUbaJobProcessor::CalculateKnownInputs()
{
	// TODO: This is ShaderCompileWorker specific and this code is designed to handle all kinds of distributed workload.
	// Instead this information should be provided from the outside


	if (KnownInputsCount) // In order to improve startup we provide some of the input we know will be loaded by ShaderCompileWorker.exe
	{
		return;
	}

	auto AddKnownInput = [&](const FString& file)
		{
			#if PLATFORM_WINDOWS
			auto& fileData = file.GetCharArray();
			const uba::tchar* fileName = fileData.GetData();
			size_t fileNameLen = fileData.Num();
			#else
			FStringToUbaStringConversion conv(*file);
			const uba::tchar* fileName = conv.Get();
			size_t fileNameLen = strlen(fileName) + 1;
			#endif
			auto num = KnownInputsBuffer.Num();
			KnownInputsBuffer.SetNum(num + fileNameLen);
			memcpy(KnownInputsBuffer.GetData() + num, fileName, fileNameLen * sizeof(uba::tchar));
			++KnownInputsCount;
		};

	// Get the binaries
	TArray<FString> KnownFileNames;
	FString BinDir = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());

	#if PLATFORM_WINDOWS
	AddKnownInput(*FPaths::Combine(BinDir, TEXT("ShaderCompileWorker.exe")));
	#else
	AddKnownInput(*FPaths::Combine(BinDir, TEXT("ShaderCompileWorker")));
	#endif

	IFileManager::Get().FindFilesRecursive(KnownFileNames, *BinDir, TEXT("ShaderCompileWorker-*.*"), true, false);
	for (const FString& file : KnownFileNames)
	{
		if (file.EndsWith(FPlatformProcess::GetModuleExtension()))
		{
			AddKnownInput(file);
		}
	}

	// Get the compiler dependencies for the platforms being built for. These are only a pre-seed hint
	// for the scheduler - anything not listed is fetched on demand - so there is nothing to gain from
	// listing platforms no shader is being compiled for. Asking for every platform would also create
	// them all from this thread, which the TargetPlatform manager cannot do for platforms needing
	// AutoSDK setup.
	if (ITargetPlatformManagerModule* TargetPlatformManager = GetTargetPlatformManager())
	{
		for (ITargetPlatform* TargetPlatform : TargetPlatformManager->GetActiveTargetPlatforms())
		{
			KnownFileNames.Empty();
			TargetPlatform->GetShaderCompilerDependencies(KnownFileNames);

			for (const FString& ExtraFilePartialPath : KnownFileNames)
			{
				if (!ExtraFilePartialPath.Contains(TEXT("*"))) // Seems like there are some *.x paths in there.. TODO: Do a find files
				{
					AddKnownInput(UbaJobProcessorOptions::ReplaceEnvironmentVariablesInPath(ExtraFilePartialPath));
				}
			}
		}
	}

	// Get all the config files
	for (const FString& ConfigDir : FPaths::GetExtensionDirs(FPaths::EngineDir(), TEXT("Config")))
	{
		KnownFileNames.Empty();
		IFileManager::Get().FindFilesRecursive(KnownFileNames, *ConfigDir, TEXT("*.ini"), true, false);
		for (const FString& file : KnownFileNames)
		{
			AddKnownInput(file);
		}
	}

	KnownInputsBuffer.Add(0);
}

void FUbaJobProcessor::RunTaskWithUba(FDistributedBuildTask* Task)
{
	FTaskCommandData& Data = Task->CommandData;

	FString InputFileName = FPaths::GetCleanFilename(Data.InputFileName);
	FString AppDir = FPaths::GetPath(Data.Command);
	FStringToUbaStringConversion UbaInputFileNameStr(*InputFileName);
	FString Parameters = Data.ExtraCommandArgs;
	if (!Data.ProcessReuseKey.IsEmpty())
	{
		const float TimeToLive = UbaJobProcessorOptions::bAllowProcessReuse ? UbaJobProcessorOptions::ProcessIdleTime : 0.0f;
		Parameters += FString::Printf(TEXT(" -TimeToLive=%.1f"), TimeToLive);
	}

	uba::Config* Config = Config_Create();
	uba::ConfigTable* RootTable = Config_RootTable(*Config);
	if (!Data.ProcessReuseKey.IsEmpty())
	{
		uint64 ProcessReuseKey = FXxHash64::HashBuffer(*Data.ProcessReuseKey, Data.ProcessReuseKey.Len() * sizeof(TCHAR)).Hash;
		if (ProcessReuseKey == 0)
		{
			ProcessReuseKey = 1;
		}
		ConfigTable_AddValueU64(*RootTable, TC("ProcessReuseKey"), ProcessReuseKey);
	}
	ConfigTable_AddValueString(*RootTable, TC("Application"), FStringToUbaStringConversion(*Data.Command).Get());
	ConfigTable_AddValueString(*RootTable, TC("Arguments"), FStringToUbaStringConversion(*Parameters).Get());

	// With job batching disabled every task is a single job, so its description is used directly as the process
	// display name instead of the input file name, and passing it again as breadcrumbs would be redundant.
	const bool bJobBatchingEnabled = UbaJobProcessorOptions::bJobBatching || !UbaJobProcessorOptions::bUseVirtualFiles;
	const bool bUseDescriptionAsDisplayName = (!bJobBatchingEnabled || InputFileName.IsEmpty()) && !Data.Description.IsEmpty();
	FString Description = Data.Description;
	if (bUseDescriptionAsDisplayName)
	{
		// The description travels through fixed buffers in UBA trace serialization; truncate to fit with a log message
		if (Description.Len() > 510)
		{
			UE_LOGF(LogUbaController, Log, "Task description is %d characters long and was truncated: %ls", Description.Len(), *Description.Left(256));
			Description.LeftInline(510);
		}
		ConfigTable_AddValueString(*RootTable, TC("Description"), FStringToUbaStringConversion(*Description).Get());
	}
	else
	{
		// Batch details go in the breadcrumbs, which the trace stores without a length limit
		ConfigTable_AddValueString(*RootTable, TC("Description"), UbaInputFileNameStr.Get());
		ConfigTable_AddValueString(*RootTable, TC("Breadcrumbs"), FStringToUbaStringConversion(*Description).Get());
	}
	ConfigTable_AddValueString(*RootTable, TC("WorkingDir"), FStringToUbaStringConversion(*AppDir).Get());
	ConfigTable_AddValueBool(*RootTable,   TC("WriteOutputFilesOnFail"), true);

	if (UbaJobProcessorOptions::bProcessLogEnabled)
	{
		// A filesystem-safe form of the description names the log when there is no input file, truncated
		// to keep the log path well under MAX_PATH and suffixed with the task id to ensure uniqueness.
		// Sized for the truncated description plus the longest possible task id suffix.
		TStringBuilder<160> LogName;
		if (!InputFileName.IsEmpty())
		{
			LogName << InputFileName;
		}
		else
		{
			for (int32 Index = 0, Count = FMath::Min(Description.Len(), 128); Index < Count; ++Index)
			{
				const TCHAR Char = Description[Index];
				LogName << (FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT('-') || Char == TEXT('.') ? Char : TEXT('_'));
			}
			if (LogName.Len() > 0)
			{
				LogName << TEXT('_');
			}
			LogName << TEXT("Task") << Task->ID;
		}
		ConfigTable_AddValueString(*RootTable, TC("LogFile"), FStringToUbaStringConversion(LogName.ToString()).Get());
	}

	if (UbaJobProcessorOptions::bUseVirtualFiles)
	{
		// create a map of "overlay" files for the process; doing so prevents dir/file table bloat by ensuring these temp files don't get stored in these tables indefinitely, only for the lifetime of the process
		// note that this is only done if we're using virtual files since it requires shared memory to be enabled (and we keep this off when using the file-based path)
		TStringBuilder<512> OverlayFiles;
		if (!Data.InputFileName.IsEmpty())
		{
			OverlayFiles << Data.InputFileName;

			if (!SessionServer_CreateVirtualFile(UbaSessionServer, TCHAR_TO_UBASTRING(*Data.InputFileName), Data.InputFileData.GetData(), Data.InputFileData.GetSize(), true, false))
			{
				UE_LOGF(LogUbaController, Warning, "SessionServer_CreateVirtualFile failed (%ls)", *Data.InputFileName);
			}
		}

		for (const FTaskVirtualSourceFile& Source : Data.VirtualSourceFiles)
		{
			if (OverlayFiles.Len() > 0)
			{
				OverlayFiles << ';';
			}
			OverlayFiles << Source.VirtualPath;

			if (!SessionServer_CreateVirtualFile(UbaSessionServer, TCHAR_TO_UBASTRING(*Source.VirtualPath), Source.Contents.GetData(), Source.Contents.GetSize(), true, false))
			{
				UE_LOGF(LogUbaController, Warning, "SessionServer_CreateVirtualFile failed (%ls)", *Source.VirtualPath);
			}
		}

		RegisterTaskSharedInputs(Data.SharedInputs, OverlayFiles);

		ConfigTable_AddValueString(*RootTable, TC("OverlayFiles"), FStringToUbaStringConversion(*OverlayFiles).Get());
	}
	else if (!Data.InputFileName.IsEmpty())
	{
		SessionServer_RegisterNewFile(UbaSessionServer, TCHAR_TO_UBASTRING(*Data.InputFileName));
	}

	// A folder is registered so the task can see that it exists. For a transient output folder that visibility is only
	// wanted for the duration of the task, so it goes in the process overlay instead of the session's directory table,
	// where one record per folder per task would otherwise accumulate for the life of the session.
	TStringBuilder<512> OverlayDirs;
	const TArray<FString>& TransientOutputFolders = ControllerModule.GetTransientOutputFolders();
	for (const FString& AdditionalOutputFolder : Data.AdditionalOutputFolders)
	{
		const bool bIsTransient = TransientOutputFolders.ContainsByPredicate([&AdditionalOutputFolder](const FString& TransientFolder)
			{
				return AdditionalOutputFolder.StartsWith(TransientFolder, ESearchCase::IgnoreCase);
			});

		if (bIsTransient)
		{
			if (OverlayDirs.Len() > 0)
			{
				OverlayDirs << ';';
			}
			OverlayDirs << AdditionalOutputFolder;
		}
		else
		{
			SessionServer_RegisterNewDirectory(UbaSessionServer, TCHAR_TO_UBASTRING(*AdditionalOutputFolder));
		}
	}

	if (OverlayDirs.Len() > 0)
	{
		ConfigTable_AddValueString(*RootTable, TC("OverlayDirs"), TCHAR_TO_UBASTRING(OverlayDirs.ToString()));
	}

	struct FUbaProcessData
	{
		FUbaJobProcessor* Processor;
		FString InputFile;
		FDistributedBuildTask* Task;
	};

	auto ProcessData = new FUbaProcessData;
	ProcessData->Processor = this;
	ProcessData->InputFile = Data.InputFileName;
	ProcessData->Task = Task;

	static auto ExitedFunc = [](void* UserData, const uba::ProcessHandle& Process)
		{
			if (UbaJobProcessorOptions::UbaLogVerbosity >= UbaJobProcessorOptions::UbaLogVerbosity_High)
			{
				for (uint32 LogLineIndex = 0; const uba::tchar* LogLine = ProcessHandle_GetLogLine(&Process, LogLineIndex); ++LogLineIndex)
				{
					UE_LOGF(LogUbaController, Display, "%ls", UBASTRING_TO_TCHAR(LogLine));
				}
			}

			if (FUbaProcessData* ProcessData = static_cast<FUbaProcessData*>(UserData)) // It can be null if custom message has already handled all of them
			{
				struct FProcessOutputData
				{
					FUbaProcessData* ProcessData;
					FTaskOutputDataArray Outputs;
					uint32 ReportedOutputCount = 0;
				};
				FProcessOutputData OutputData{ ProcessData };
				for (const FTaskOutputDescriptor& Descriptor : ProcessData->Task->CommandData.Outputs)
				{
					FTaskOutputData& Output = OutputData.Outputs.AddDefaulted_GetRef();
					Output.Path = Descriptor.Path;
				}

				if (UbaJobProcessorOptions::bUseVirtualFiles)
				{
					if (!ProcessData->InputFile.IsEmpty())
					{
						SessionServer_DeleteVirtualFile(ProcessData->Processor->UbaSessionServer, TCHAR_TO_UBASTRING(*ProcessData->InputFile), false);
					}

					for (const FTaskVirtualSourceFile& Source : ProcessData->Task->CommandData.VirtualSourceFiles)
					{
						SessionServer_DeleteVirtualFile(ProcessData->Processor->UbaSessionServer, TCHAR_TO_UBASTRING(*Source.VirtualPath), false);
					}

					// Declared outputs are returned in memory. Undeclared outputs remain debug artifacts and are written to disk.
					auto OutputFileCallback = [](void* InUserData, const uba::tchar* OutputFileName)
						{
							FProcessOutputData* UserData = static_cast<FProcessOutputData*>(InUserData);
							++UserData->ReportedOutputCount;
							FUbaProcessData* ProcessData = UserData->ProcessData;
							const FString OutputFileNameStr = UBASTRING_TO_TCHAR(OutputFileName);
							FTaskOutputData* DeclaredOutput = UserData->Outputs.FindByPredicate(
								[&OutputFileNameStr](const FTaskOutputData& Output)
								{
									// Cheap suffix test first; IsSamePath normalises both paths and allocates.
									return OutputFileNameStr.EndsWith(FPathViews::GetCleanFilename(Output.Path))
										&& FPaths::IsSamePath(Output.Path, OutputFileNameStr);
								});
							if (DeclaredOutput)
							{
								uint64 OutputFileSize = 0;
								const bool bFoundOutput = SessionServer_GetOutputFileSize(
									ProcessData->Processor->UbaSessionServer, OutputFileSize, OutputFileName);
								bool bReadOutput = false;
								if (bFoundOutput)
								{
									checkf(OutputFileSize < INT_MAX, TEXT("Task output file size too large for a 32-bit indexed TArray (%llu)"), OutputFileSize);
									DeclaredOutput->Data.SetNumUninitialized(OutputFileSize);
									bReadOutput = SessionServer_GetOutputFileData(
										ProcessData->Processor->UbaSessionServer, DeclaredOutput->Data.GetData(), OutputFileName, true);
								}
								// An empty capture is never a valid output, so it is not produced
								DeclaredOutput->bProduced = bReadOutput && OutputFileSize > 0;
								if (!DeclaredOutput->bProduced)
								{
									// Drop the uninitialized buffer left by the failed read
									DeclaredOutput->Data.Empty();
									UE_LOGF(LogUbaController, Warning,
										"Failed to capture declared output '%ls' reported as '%ls' (size lookup: %d, data read: %d, size: %llu)",
										*DeclaredOutput->Path, *OutputFileNameStr, bFoundOutput, bReadOutput, OutputFileSize);
								}
							}
							else
							{
								SessionServer_WriteOutputFile(ProcessData->Processor->UbaSessionServer, OutputFileName, true);
							}
						};
					ProcessHandle_TraverseOutputFiles(const_cast<uba::ProcessHandle*>(&Process), OutputFileCallback, &OutputData);
					if (!OutputData.Outputs.IsEmpty() && !OutputData.Outputs.ContainsByPredicate([](const FTaskOutputData& Output) { return Output.bProduced; }))
					{
						UE_LOGF(LogUbaController, Warning, "Task '%ls' captured no declared outputs (%u reported, %d declared)",
							*ProcessData->Task->CommandData.Description, OutputData.ReportedOutputCount, OutputData.Outputs.Num());
					}
				}
				else
				{
					if (!ProcessData->InputFile.IsEmpty())
					{
						IFileManager::Get().Delete(*ProcessData->InputFile);
						FStringToUbaStringConversion InputFileUba(*ProcessData->InputFile);
						SessionServer_RegisterDeleteFile(ProcessData->Processor->UbaSessionServer, InputFileUba.Get());
						StorageServer_DeleteFile(ProcessData->Processor->UbaStorageServer, InputFileUba.Get());
					}

					for (FTaskOutputData& Output : OutputData.Outputs)
					{
						Output.bProduced = FFileHelper::LoadFileToArray(Output.Data, *Output.Path) && !Output.Data.IsEmpty();
						if (!Output.bProduced)
						{
							Output.Data.Empty();
						}
						StorageServer_DeleteFile(ProcessData->Processor->UbaStorageServer, TCHAR_TO_UBASTRING(*Output.Path));
					}

				}
				ProcessData->Processor->HandleUbaJobFinished(ProcessData->Task, MoveTemp(OutputData.Outputs), ProcessHandle_GetExitCode(&Process));
				delete ProcessData->Task;
				delete ProcessData;
			}
		};


	uba::ProcessStartInfo* StartInfo = ProcessStartInfo_Create3(*Config);
	ProcessStartInfo_SetExitedCallback(*StartInfo, ExitedFunc, ProcessData);

	Scheduler_EnqueueProcess2(UbaScheduler, *StartInfo, 1.0f, true, !Data.bRequestLocalExecution, nullptr, 0, KnownInputsBuffer.GetData(), KnownInputsBuffer.Num()*sizeof(uba::tchar), KnownInputsCount, 0);

	ProcessStartInfo_Destroy(StartInfo);
	Config_Destroy(Config);
}

static uint64 GetSharedInputPathHash(const FString& VirtualPath)
{
	return FXxHash64::HashBuffer(*VirtualPath, VirtualPath.Len() * sizeof(TCHAR)).Hash;
}

void FUbaJobProcessor::RegisterTaskSharedInputs(const TArray<FSharedInputDescriptor>& SharedInputs, FStringBuilderBase& OverlayFiles)
{
	for (const FSharedInputDescriptor& SharedInput : SharedInputs)
	{
		FRegisteredSharedInput* Registered = RegisteredSharedInputs.Find(SharedInput.VirtualPath);

		// An entry stamped by an earlier session lost its virtual file with that session, and one left unstamped by a
		// failed registration attempt is retried here; both must register before use.
		const bool bNeedsRegistration = !Registered || Registered->SessionGeneration != SessionGeneration;
		if (bNeedsRegistration)
		{
			checkf(!ReleasedSharedInputHashes.Contains(GetSharedInputPathHash(SharedInput.VirtualPath)),
				TEXT("Shared input '%s' is being registered after its release handle was destroyed; a task referencing it outlived the object owning its contents"), *SharedInput.VirtualPath);

			// Session-persistent inputs only carry bytes on the first task referencing them; registering again (after
			// a session restart or a failed earlier attempt) uses the copy kept on the entry.
			FSharedBuffer Bytes = !SharedInput.Bytes.IsNull() ? SharedInput.Bytes : (Registered ? Registered->Bytes : FSharedBuffer());
			if (Bytes.IsNull())
			{
				UE_LOGF(LogUbaController, Error, "Shared input '%ls' was referenced without contents but has no live registration; the task will fail to load it", *SharedInput.VirtualPath);
				continue;
			}

			// The entry is created before the registration is attempted: persistent bytes only arrive once, so they
			// must be kept even when registering them fails.
			if (!Registered)
			{
				FRegisteredSharedInput NewInput;
				NewInput.bSessionPersistent = SharedInput.bSessionPersistent;
				if (SharedInput.bSessionPersistent)
				{
					NewInput.Bytes = Bytes;
				}
				Registered = &RegisteredSharedInputs.Add(SharedInput.VirtualPath, MoveTemp(NewInput));
			}

			// Session-persistent files go into the session's dir/file tables (a bounded set visible to every process
			// for the whole session); the rest stay out of those tables to avoid bloat and are surfaced to each
			// referencing process via its overlay, like the per-task input files.
			if (!SessionServer_CreateVirtualFile(UbaSessionServer, TCHAR_TO_UBASTRING(*SharedInput.VirtualPath), Bytes.GetData(), Bytes.GetSize(), !SharedInput.bSessionPersistent, SharedInput.bSessionPersistent))
			{
				// The entry stays unstamped so the next referencing task retries the registration; this task's worker
				// reports the input as missing.
				UE_LOGF(LogUbaController, Error, "SessionServer_CreateVirtualFile failed (%ls)", *SharedInput.VirtualPath);
				continue;
			}
			Registered->SessionGeneration = SessionGeneration;
		}

		if (!Registered->bSessionPersistent)
		{
			if (OverlayFiles.Len() > 0)
			{
				OverlayFiles << ';';
			}
			OverlayFiles << SharedInput.VirtualPath;
		}
	}
}

void FUbaJobProcessor::ProcessSharedInputReleases()
{
	FString VirtualPath;
	while (PendingSharedInputReleases->Dequeue(VirtualPath))
	{
		ReleasedSharedInputHashes.Add(GetSharedInputPathHash(VirtualPath));

		// The entry may not exist: a shared input can be externalized and released without any task referencing it
		// reaching dispatch (e.g. all of them were cancelled while queued).
		FRegisteredSharedInput Released;
		if (RegisteredSharedInputs.RemoveAndCopyValue(VirtualPath, Released))
		{
			checkf(!Released.bSessionPersistent, TEXT("Session-persistent shared input '%s' had a release handle"), *VirtualPath);

			// A registration stamped by an earlier session already died with it; only a current one has a file to delete.
			if (UbaSessionServer && Released.SessionGeneration == SessionGeneration)
			{
				SessionServer_DeleteVirtualFile(UbaSessionServer, TCHAR_TO_UBASTRING(*VirtualPath), false);
			}
		}
	}
}

TSharedPtr<void> FUbaJobProcessor::CreateSharedInputReleaseHandle(const FString& VirtualPath)
{
	struct FSharedInputReleaseHandle
	{
		TSharedPtr<FSharedInputReleaseQueue> Queue;
		FString VirtualPath;

		~FSharedInputReleaseHandle()
		{
			Queue->Enqueue(MoveTemp(VirtualPath));
		}
	};

	TSharedPtr<FSharedInputReleaseHandle> Handle = MakeShared<FSharedInputReleaseHandle>();
	Handle->Queue = PendingSharedInputReleases;
	Handle->VirtualPath = VirtualPath;
	return Handle;
}

void FUbaJobProcessor::RegisterPersistentSharedInputsWithSession()
{
	for (TPair<FString, FRegisteredSharedInput>& Registered : RegisteredSharedInputs)
	{
		if (!Registered.Value.bSessionPersistent)
		{
			// This registration died with the previous session; the next task referencing it re-registers it from
			// its carried bytes.
			continue;
		}
		if (!SessionServer_CreateVirtualFile(UbaSessionServer, TCHAR_TO_UBASTRING(*Registered.Key), Registered.Value.Bytes.GetData(), Registered.Value.Bytes.GetSize(), /*transient*/ false, /*registerToDir*/ true))
		{
			// The entry stays unstamped so the next task referencing it retries the registration from the bytes kept
			// on the entry.
			UE_LOGF(LogUbaController, Error, "SessionServer_CreateVirtualFile failed (%ls)", *Registered.Key);
			continue;
		}
		Registered.Value.SessionGeneration = SessionGeneration;
	}
}

FString GetUbaBinariesPath();

void FUbaJobProcessor::StartUba()
{
	// A request from a previous session must not produce a snapshot of the new one
	ControllerModule.bTraceSnapshotRequested = false;

	static uint32 UbaSessionCounter = 0;
	const uint32 ThisSession = UbaSessionCounter++;
	const uint32 MultiprocessId = UE::GetMultiprocessId();
	const uint32 EditorPid = FPlatformProcess::GetCurrentProcessId();
	const FString TraceChannelName = (MultiprocessId == 0)
		? FString(TEXT("UbaController"))
		: FString::Printf(TEXT("UbaController_Worker%u"), MultiprocessId);
	// The PID disambiguates trace names across editor restarts so a visualizer that
	// retains a handle to an old trace mapping doesn't collide with the new session.
	FString TraceName = FString::Printf(TEXT("%s_%u_%u"), *TraceChannelName, EditorPid, ThisSession);
	UE_LOGF(LogUbaController, Display, "Starting up UBA/Horde connection for session %ls", *TraceName);

	checkf(UbaServer == nullptr, TEXT("FUbaJobProcessor::StartUba() was called twice before FUbaJobProcessor::ShutDownUba()"));

	FString RootDir;
	int32 FolderIndex = 0;
	while (true)
	{
		RootDir = FPaths::Combine(*FUbaControllerModule::GetTempDir(), TEXT("UbaControllerStorageDir"), FString::FromInt(FolderIndex));
		if (Uba_GetExclusiveAccess(TCHAR_TO_UBASTRING(*RootDir)))
		{
			break;
		}
		++FolderIndex;
	}
	IFileManager::Get().MakeDirectory(*RootDir, true);

	if (!ControllerModule.GetDebugInfoPath().IsEmpty())
	{
		TraceOutputFilename = ControllerModule.GetDebugInfoPath() / FString::Printf(TEXT("UbaController.MultiprocessId-%u.Session-%u.uba"), MultiprocessId, ThisSession);
	}

	uba::Config* Config = Config_Create();
	{
		uba::ConfigTable* RootTable = Config_RootTable(*Config);
		ConfigTable_AddValueString(*RootTable,     TC("RootDir"), TCHAR_TO_UBASTRING(*RootDir));

		uba::ConfigTable* StorageTable = Config_AddTable(*Config, TC("Storage"));
		const uint64 CasSizeMb = UbaJobProcessorOptions::bUseVirtualFiles ? 512 : 32 * 1024; // CAS is basically only populated with SCW and SCW-related binaries when using virtual files, so CAS can be much smaller.
		ConfigTable_AddValueU64(*StorageTable,     TC("CasCapacityBytes"), CasSizeMb * 1024 * 1024);

		uba::ConfigTable* SessionTable = Config_AddTable(*Config, TC("Session"));
		ConfigTable_AddValueBool(*SessionTable,    TC("LaunchVisualizer"), UbaJobProcessorOptions::bAutoLaunchVisualizer);
		ConfigTable_AddValueBool(*SessionTable,    TC("AllowMemoryMaps"), UbaJobProcessorOptions::bUseVirtualFiles);
		ConfigTable_AddValueBool(*SessionTable,    TC("RemoteLogEnabled"), UbaJobProcessorOptions::bProcessLogEnabled);
		ConfigTable_AddValueBool(*SessionTable,    TC("TraceEnabled"), true);
		ConfigTable_AddValueString(*SessionTable,  TC("TraceOutputFile"), TCHAR_TO_UBASTRING(*TraceOutputFilename));
		ConfigTable_AddValueBool(*SessionTable,    TC("DetailedTrace"), UbaJobProcessorOptions::bDetailedTrace);
		// this is just a virtual address space reservation; allocation will only grow to this size if sessions persist for a very long time
		ConfigTable_AddValueU32(*SessionTable,     TC("TraceReserveSizeMB"), (uint32)UbaJobProcessorOptions::TraceReserveSizeMB);
		ConfigTable_AddValueString(*SessionTable,  TC("TraceName"), TCHAR_TO_UBASTRING(*TraceName));
		if (UbaJobProcessorOptions::bUseTraceChannel)
		{
			ConfigTable_AddValueString(*SessionTable,  TC("TraceChannel"), TCHAR_TO_UBASTRING(*TraceChannelName));
		}
		ConfigTable_AddValueBool(*SessionTable,    TC("ShouldWriteToDisk"), !UbaJobProcessorOptions::bUseVirtualFiles); // files generated by processes should not be written to disk if virtual files are enabled, this will be handled manually
		const TArray<FString>& TransientOutputFolders = ControllerModule.GetTransientOutputFolders();
		if (!TransientOutputFolders.IsEmpty())
		{
			TStringBuilder<512> InvisibleFolders;
			InvisibleFolders.Join(TransientOutputFolders, TEXT(';'));
			ConfigTable_AddValueString(*SessionTable, TC("InvisibleFolders"), TCHAR_TO_UBASTRING(InvisibleFolders.ToString()));
		}

		// ConfigTable_AddValueBool(*SessionTable,    TC("RemoteTraceEnabled"), true); Enable this to have the remotes send back the uba trace to the host (ends up in log folder)

		uba::ConfigTable* SchedulerTable = Config_AddTable(*Config, TC("Scheduler"));
		ConfigTable_AddValueU32(*SchedulerTable,   TC("MaxLocalProcessors"), MaxLocalParallelJobs);
		ConfigTable_AddValueBool(*SchedulerTable,  TC("EnableProcessReuse"), UbaJobProcessorOptions::bAllowProcessReuse);
	}


	UbaServer = NetworkServer_Create(LogWriter);
	UbaStorageServer = StorageServer_Create2(*UbaServer, *Config, LogWriter);
	UbaSessionServer = SessionServer_Create2(*UbaStorageServer, *UbaServer, *Config, LogWriter);

	// Back-channel a running task uses to ask the dispatcher for something only the host knows (see
	// IDistributedBuildController::SetTaskMessageHandler). The service belongs to the session, so a session
	// restart re-registers it here against the new server. Sizes are bounded by the fixed buffer UBA routes
	// these messages through, so they always fit an int32.
	SessionServer_RegisterCustomService(UbaSessionServer,
		[](uba::ProcessHandle*, const void* Recv, uba::u32 RecvSize, void* Send, uba::u32 SendCapacity, void* UserData) -> uba::u32
		{
			const FUbaJobProcessor& Processor = *static_cast<const FUbaJobProcessor*>(UserData);
			const TConstArrayView<uint8> Request(static_cast<const uint8*>(Recv), static_cast<int32>(RecvSize));
			const TArrayView<uint8> Response(static_cast<uint8*>(Send), static_cast<int32>(SendCapacity));
			return static_cast<uba::u32>(Processor.ControllerModule.HandleTaskMessage(Request, Response));
		}, this);

	UbaScheduler = Scheduler_Create2(*UbaSessionServer, *Config);

	Config_Destroy(Config);

	// Config used by clients that connect
	{
		uba::Config* ClientConfig = Config_Create();
		uba::ConfigTable* StorageTable = Config_AddTable(*ClientConfig, TC("Storage"));
		ConfigTable_AddValueBool(*StorageTable,  TC("ResendCas"), true); // Since we call StorageServer_DeleteFile there is a tiny risk we might delete a cas file that is needed in the future
		NetworkServer_SetClientsConfig(UbaServer, *ClientConfig);
		Config_Destroy(ClientConfig);
	}

	CalculateKnownInputs();

	// Virtual file registrations die with their session; bumping the generation makes every surviving entry stale
	// so it registers with this session before use.
	++SessionGeneration;

	// Session-persistent shared inputs registered before an idle shutdown must exist in the new session before any
	// task referencing them is dispatched; the engine only sends their contents once per editor/cook session.
	RegisterPersistentSharedInputsWithSession();

	Scheduler_Start(UbaScheduler);

	if (FolderIndex == 0)
	{
		NetworkServer_StartListen(UbaServer, uba::DefaultPort, nullptr); // Start listen so any helper on the LAN can join in
	}

	// Only request Horde agents if Horde is enabled for UBA
	if (FUbaHordeConfig::Get().bIsProviderEnabled)
	{
		SessionServer_UpdateStatus(UbaSessionServer, 0, 1, TC("Horde"), uba::LogEntryType_Info, nullptr);
		SessionServer_UpdateStatus(UbaSessionServer, 0, 6, TC("Starting"), uba::LogEntryType_Info, nullptr);
		HordeAgentManager = MakeUnique<FUbaHordeAgentManager>(ControllerModule.GetWorkingDirectory(), GetUbaBinariesPath());

		HordeAgentManager->SetAddClientCallback([](void* UserData, const uba::tchar* Ip, uint16 Port, const uba::tchar* Crypto16Characters)
			{
				return NetworkServer_AddClient(reinterpret_cast<uba::NetworkServer*>(UserData), Ip, Port, Crypto16Characters);
			}, UbaServer);

		HordeAgentManager->SetIsAgentConnectedCallback([](void* UserData, const uba::tchar* AgentName)
			{
				return SessionServer_IsAgentConnected(static_cast<uba::SessionServer*>(UserData), AgentName);
			}, UbaSessionServer);

		HordeAgentManager->SetUpdateStatusCallback([](void* UserData, const TCHAR* Status)
			{
				SessionServer_UpdateStatus(static_cast<uba::SessionServer*>(UserData), 0, 6, TCHAR_TO_UBASTRING(Status), uba::LogEntryType_Info, nullptr);
			}, UbaSessionServer);
	}

	UE_LOGF(LogUbaController, Display, "Created UBA storage server: RootDir=%ls", *RootDir);
}

void FUbaJobProcessor::ShutDownUba()
{
	UE_LOGF(LogUbaController, Display, "Shutting down UBA/Horde connection");

	HordeAgentManager = nullptr;

	if (UbaSessionServer == nullptr)
	{
		return;
	}

	NetworkServer_Stop(UbaServer);

	// Dumped after the server has stopped so no remote can append to the table while it is being walked. Named after
	// the session's trace so the files for a session sit together.
	if (UbaJobProcessorOptions::bDumpDirectoryTable && !TraceOutputFilename.IsEmpty())
	{
		const FString DirectoryTableFilename = FPaths::SetExtension(TraceOutputFilename, TEXT("dirtable.txt"));
		UE_LOGF(LogUbaController, Display, "Saving UBA directory table: %ls", *DirectoryTableFilename);
		SessionServer_WriteDirectoryTableToFile(UbaSessionServer, TCHAR_TO_UBASTRING(*DirectoryTableFilename));

		const FString DirectoryTableJournalFilename = FPaths::SetExtension(TraceOutputFilename, TEXT("dirtable.journal.txt"));
		UE_LOGF(LogUbaController, Display, "Saving UBA directory table journal: %ls", *DirectoryTableJournalFilename);
		SessionServer_WriteDirectoryTableJournalToFile(UbaSessionServer, TCHAR_TO_UBASTRING(*DirectoryTableJournalFilename));
	}

	// Drop released shared inputs while their virtual files can still be deleted; entries whose release handle is
	// still alive survive the shutdown and re-register with the next session.
	ProcessSharedInputReleases();

	Scheduler_Destroy(UbaScheduler);
	SessionServer_Destroy(UbaSessionServer);
	StorageServer_Destroy(UbaStorageServer);
	NetworkServer_Destroy(UbaServer);

	UbaScheduler = nullptr;
	UbaSessionServer = nullptr;
	UbaStorageServer = nullptr;
	UbaServer = nullptr;
}

uint32 FUbaJobProcessor::Run()
{
	bIsWorkDone = false;
	
	const double CurrentTime = FPlatformTime::Seconds();
	double LastTimeSinceHadJobs = CurrentTime;
	double LastHeartBeat = CurrentTime;
	double LastTraceSnapshot = CurrentTime;

	// Tracks the remote core figures we last logged so we only report meaningful changes (see RemoteCoreCountLogThreshold).
	// We track the request, the cores Horde has granted, and the number actually running remotely so a significant move
	// in any of them emits a line (e.g. the request can hold steady while granted cores and active jobs ramp).
	// INDEX_NONE forces the first iteration to always be logged.
	int32 LastReportedRemoteCoreCount = INDEX_NONE;
	int32 LastReportedGrantedCores = INDEX_NONE;
	int32 LastReportedActiveRemote = INDEX_NONE;

	// Remote-core targeting state.
	const double InitialSpinupLatencySeconds = 10.0;    // seed until measured
	const double EstimateSmoothing = 0.2;               // smoothing weight for new samples (0-1)

	int32 CurrentCapacityTarget = 0;                    // cores worth requesting
	double LastTargetUpdateTime = -1.0;                 // -1 until first evaluation
	double CompletionRate = 0.0;                        // smoothed drain rate (jobs/sec)
	uint32 LastFinishedJobCount = 0;                    // finished count at last sample
	double IntakeRate = 0.0;                            // rate work is arriving (jobs/sec)
	uint32 LastSubmittedJobCount = 0;                   // jobs-ever-seen at last sample
	bool bIntakeMeasured = false;                       // false until first intake sample
	double SpinupLatency = InitialSpinupLatencySeconds; // smoothed agent spin-up latency
	int32 LastRequestedCores = 0;                       // previous loop's request
	double SpinupMeasureStartTime = -1.0;               // -1 when no measurement in flight
	int32 SpinupMeasureFromGranted = 0;                 // granted cores when measurement started
	double LastDiagnosticLogTime = -1.0;                // last diagnostic emit (for heartbeat)

	while (!bForceStop)
	{
		// The core budget can shrink while a session is alive (e.g. the cook coordinator lowering the per-process limit
		// when it launches cook workers), so it is re-read every loop rather than only when a session starts.
		UpdateMaxLocalParallelJobs();

		const double ElapsedSeconds = (FPlatformTime::Seconds() - LastTimeSinceHadJobs);

		uint32 NumUbaQueuedJobs = 0;
		uint32 NumActiveLocalJobs = 0;
		uint32 NumActiveRemoteJobs = 0;
		uint32 NumFinishedJobs = 0;
		bool bNewTasks = !ControllerModule.PendingRequestedCompilationTasks.IsEmpty();
		// never empty if we have new tasks
		bool bIsEmpty = !bNewTasks;

		const double HeartBeatElapsedSeconds = (FPlatformTime::Seconds() - LastHeartBeat);

		if (UbaScheduler)
		{
			Scheduler_GetStats(UbaScheduler, NumUbaQueuedJobs, NumActiveLocalJobs, NumActiveRemoteJobs, NumFinishedJobs);
			bIsEmpty &= Scheduler_IsEmpty(UbaScheduler);
		}
		const uint32 NumActiveJobs = NumActiveLocalJobs + NumActiveRemoteJobs;

		// Snapshot requests are serviced here so the session cannot be torn down mid-save.
		if (ControllerModule.bTraceSnapshotRequested.exchange(false) && UbaScheduler)
		{
			SaveSnapshotOfTrace();
		}

		// We don't want to hog up Horde resources.
		if (UbaScheduler && bIsEmpty && ElapsedSeconds > UbaJobProcessorOptions::MaxTimeWithoutTasks)
		{
			// If we're optimizing job starting, we only want to shutdown UBA if all the processes have terminated
			ShutDownUba();
		}

		// Check if we have new tasks to process
		if (!bIsEmpty)
		{
			if (!UbaScheduler)
			{
				// We have new tasks. Start processing again
				StartUba();
			}

			LastTimeSinceHadJobs = FPlatformTime::Seconds();
		}

		if (UbaScheduler)
		{
			Scheduler_SetMaxLocalProcessors(UbaScheduler, MaxLocalParallelJobs);

			// Remote work outstanding beyond local capacity (queued + active + not-yet-submitted). Upper bound on the request.
			const int32 RemoteWorkDemand = FMath::Max(0, (int32)(NumUbaQueuedJobs + NumActiveJobs + ControllerModule.PendingRequestedCompilationCount) - MaxLocalParallelJobs);

			// Cores on connected agents (delivered, not just leased), and the jobs running on them.
			const int32 GrantedRemoteCores = HordeAgentManager ? (int32)HordeAgentManager->GetActiveCoreCount() : 0;
			const int32 ActiveRemote = (int32)NumActiveRemoteJobs;

			const double Now = FPlatformTime::Seconds();

			// Recompute the capacity target on a fixed cadence, not every loop: agent spin-up is slow, so there's
			// nothing to react to faster. The requested core count is still recomputed every loop below, so it can
			// fall the moment work drains.
			if (LastTargetUpdateTime < 0.0 || (Now - LastTargetUpdateTime) >= UbaJobProcessorOptions::TargetUpdateInterval)
			{
				// Jobs only move forward through these stages, so this sum is a monotonically increasing count of all jobs ever seen.
				// The rate of change is how fast new work is arriving.
				const uint32 TotalJobsSeen = 
					(uint32)FMath::Max(0, (int32)ControllerModule.PendingRequestedCompilationCount) 
					+ NumUbaQueuedJobs 
					+ NumActiveJobs 
					+ NumFinishedJobs;

				// Throughput (jobs finished/sec) is smoothed for a stable drain rate; it starts at zero so a cold
				// start ramps up quickly. Intake (jobs entering/sec) is left raw so it drops to zero as soon as
				// work stops arriving.
				if (LastTargetUpdateTime >= 0.0)
				{
					const double SampleSeconds = Now - LastTargetUpdateTime;
					if (SampleSeconds > 0.0)
					{
						const uint32 JustFinished = NumFinishedJobs - LastFinishedJobCount;
						CompletionRate = FMath::Lerp(CompletionRate, JustFinished / SampleSeconds, EstimateSmoothing);

						const int64 JustSubmitted = FMath::Max<int64>(0, (int64)TotalJobsSeen - (int64)LastSubmittedJobCount);
						IntakeRate = JustSubmitted / SampleSeconds;
						bIntakeMeasured = true;
					}
				}
				LastFinishedJobCount = NumFinishedJobs;
				LastSubmittedJobCount = TotalJobsSeen;

				// Measure spin-up latency: start timing when we ask for more agents than we hold, stop when delivered cores rise to meet the request.
				if (SpinupMeasureStartTime < 0.0)
				{
					if (LastRequestedCores > GrantedRemoteCores)
					{
						SpinupMeasureStartTime = Now;
						SpinupMeasureFromGranted = GrantedRemoteCores;
					}
				}
				else if (GrantedRemoteCores > SpinupMeasureFromGranted)
				{
					SpinupLatency = FMath::Lerp(SpinupLatency, Now - SpinupMeasureStartTime, EstimateSmoothing);
					SpinupMeasureStartTime = -1.0;
				}
				else if (LastRequestedCores <= GrantedRemoteCores)
				{
					SpinupMeasureStartTime = -1.0; // no longer short of cores - abandon the measurement
				}

				// Subtract our estimate of how much the leased agents we already hold will finish during spin-up:
				// small when throughput is low (ramp up quickly), larger as it rises (taper off).
				const int32 SpinupCompletion = FMath::CeilToInt(CompletionRate * SpinupLatency);
				CurrentCapacityTarget = FMath::Max(0, RemoteWorkDemand - SpinupCompletion);
				LastTargetUpdateTime = Now;
			}

			// Request the capacity target, floored at the cores actually running (never shed agents mid-job) and
			// capped at GrowthAllowance beyond what Horde has delivered (never lease far ahead of delivery). Demand
			// bounds it, so the requested core count drops as soon as work clears.
			
			// Once intake stalls the queue is a draining backlog, so drop the headroom and hold at the delivered
			// cores instead of leasing agents that would arrive after the backlog empties. That hold only kicks in once
			// we already hold a growth step's worth of leased agents; below that a stalled feed keeps the headroom, so
			// a backlog with no leased agents (e.g. Horde delivered none despite our requests) can still acquire remote
			// help once Horde starts delivering, instead of maintaining the requested core count at zero.
			const bool bManagerStillFeeding = !bIntakeMeasured || IntakeRate > UbaJobProcessorOptions::IntakeActiveThreshold;
			const bool bHaveWorkingAgents = ActiveRemote >= UbaJobProcessorOptions::GrowthAllowance;
			const int32 GrowthHeadroom = (bManagerStillFeeding || !bHaveWorkingAgents) ? UbaJobProcessorOptions::GrowthAllowance : 0;
			const int32 MaxRemoteCoresToRequest = FMath::Min3(RemoteWorkDemand, FMath::Max(CurrentCapacityTarget, ActiveRemote), GrantedRemoteCores + GrowthHeadroom);

			LastRequestedCores = MaxRemoteCoresToRequest;

			// Log on a significant change in request / granted / active-remote, or at least every
			// RemoteCoreLogHeartbeat seconds so steady state stays visible.
			const bool bLogHeartbeat = LastDiagnosticLogTime < 0.0 || (Now - LastDiagnosticLogTime) >= UbaJobProcessorOptions::RemoteCoreLogHeartbeat;
			if (LastReportedRemoteCoreCount == INDEX_NONE
				|| bLogHeartbeat
				|| FMath::Abs(MaxRemoteCoresToRequest - LastReportedRemoteCoreCount) > UbaJobProcessorOptions::RemoteCoreCountLogThreshold
				|| FMath::Abs(GrantedRemoteCores - LastReportedGrantedCores) > UbaJobProcessorOptions::RemoteCoreCountLogThreshold
				|| FMath::Abs(ActiveRemote - LastReportedActiveRemote) > UbaJobProcessorOptions::RemoteCoreCountLogThreshold)
			{
				const int32 LeasedAgentCount = HordeAgentManager ? HordeAgentManager->GetAgentCount() : 0;

				UE_LOGF(LogUbaController, Verbose, "Remote cores -- request: %d -> %d (demand %d, capacity %d), granted: %d across %d agents -- Active: %u local, %u remote -- Queued: %u submitted, %u pending -- rate: %.1f job/s, intake: %.1f job/s, spinup %.1fs",
					LastReportedRemoteCoreCount, MaxRemoteCoresToRequest, RemoteWorkDemand, CurrentCapacityTarget, GrantedRemoteCores, LeasedAgentCount, NumActiveLocalJobs, NumActiveRemoteJobs, NumUbaQueuedJobs, ControllerModule.PendingRequestedCompilationCount.load(), CompletionRate, IntakeRate, SpinupLatency);
				LastReportedRemoteCoreCount = MaxRemoteCoresToRequest;
				LastReportedGrantedCores = GrantedRemoteCores;
				LastReportedActiveRemote = ActiveRemote;
				LastDiagnosticLogTime = Now;
			}

			if (HordeAgentManager)
			{
				// The scheduler's own work, not the throttled request above
				const float ReadyWeight = Scheduler_GetProcessWeightThatCanRunRemotelyNow(UbaScheduler);
				float RemainingWeight, CrossArchitecture, CrossPlatform, CrossArchAndPlatform;
				Scheduler_GetProcessWeightRemainingRemotely(UbaScheduler, RemainingWeight, CrossArchitecture, CrossPlatform, CrossArchAndPlatform);
				// Horde asks for no more helpers while the unserved ready weight (about one core per unit) is at or below this,
				// leaving a small backlog to local cores. Matches the queueThreshold UnrealBuildTool uses for its own Horde requests.
				constexpr float QueueThreshold = 5.0f;
				// Zero leaves the request capped only by HordeMaxCores
				constexpr uint32 HostMaxCoreCount = 0;
				HordeAgentManager->SetDemandWeights(ReadyWeight, RemainingWeight, QueueThreshold, HostMaxCoreCount);
				HordeAgentManager->SetTargetCoreCount(MaxRemoteCoresToRequest);
			}

			SessionServer_SetMaxRemoteProcessCount(UbaSessionServer, MaxRemoteCoresToRequest);


			const float TaskProcessTimeSliceSeconds = 3.0f;
			float TaskProcessTimeStart = FPlatformTime::Seconds();

			if (bNewTasks)
			{
				while (true)
				{
					FDistributedBuildTask* Task = nullptr;
					// break out of the task loop if we've been processing tasks for more than TaskProcessTimeSliceSeconds, or the pending tasks queue is empty
					// the former ensures we don't go too long without updating the amount of remote help we request (this can cause pathological behaviour when
					// the queue grows large quickly after being empty or small for a period of time).
					if ((FPlatformTime::Seconds() > (TaskProcessTimeStart + TaskProcessTimeSliceSeconds))
						|| !ControllerModule.PendingRequestedCompilationTasks.Dequeue(Task) 
						|| !Task)
					{
						break;
					}
					ControllerModule.PendingRequestedCompilationCount--;
					RunTaskWithUba(Task);
				}
			}


			UpdateStats();

			ProcessSharedInputReleases();

			if (HeartBeatElapsedSeconds > UbaJobProcessorOptions::HeartBeatInterval)
			{
				// only print heartbeat log messages if currently executing tasks
				UE_LOGF(LogUbaController, Display, "Task Status -- Queued: %u submitted, %u pending -- Active: %u local, %u remote -- Completed: %u", NumUbaQueuedJobs, ControllerModule.PendingRequestedCompilationCount.load(), NumActiveLocalJobs, NumActiveRemoteJobs, NumFinishedJobs);
				LastHeartBeat = FPlatformTime::Seconds();
			}

			// Save snapshot of current trace if periodic saves are enabled
			if (UbaJobProcessorOptions::SaveUbaTraceSnapshotInterval > 0 && UbaSessionServer)
			{
				const int32 SnapshotIntervalElapsedSeconds = (int32)(FPlatformTime::Seconds() - LastTraceSnapshot);
				if (SnapshotIntervalElapsedSeconds >= UbaJobProcessorOptions::SaveUbaTraceSnapshotInterval)
				{
					SaveSnapshotOfTrace();
					LastTraceSnapshot = FPlatformTime::Seconds();
				}
			}
		}
		
		if (ControllerModule.PendingRequestedCompilationTasks.IsEmpty())
		{
			// No tasks queued. While a UBA session is active, cap the wait at the controller tick / log heartbeat so
			// it keeps re-evaluating the core target and logging while the scheduler drains; otherwise wait the full
			// timeout. The wait also ends early when new tasks or a shutdown are signalled.
			const float MaxWaitSeconds = UbaScheduler
				? FMath::Min(UbaJobProcessorOptions::TargetUpdateInterval, UbaJobProcessorOptions::RemoteCoreLogHeartbeat)
				: UbaJobProcessorOptions::MaxTimeWithoutTasks;
			ControllerModule.ProcessorWakeEvent->Wait((uint32)(MaxWaitSeconds * 1000.0f));
		}
	}

	ShutDownUba();

	bIsWorkDone = true;
	return 0;
}

void FUbaJobProcessor::Stop()
{
	bForceStop = true;
};

bool FUbaJobProcessor::IsUsingVirtualFiles() const
{
	return UbaJobProcessorOptions::bUseVirtualFiles;
}

bool FUbaJobProcessor::IsJobBatchingEnabled() const
{
	return UbaJobProcessorOptions::bJobBatching;
}

void FUbaJobProcessor::StartThread()
{
	Thread = FRunnableThread::Create(this, TEXT("UbaJobProcessor"), 0, TPri_SlightlyBelowNormal, FPlatformAffinity::GetPoolThreadMask());
}

void FUbaJobProcessor::HandleUbaJobFinished(FDistributedBuildTask* CompileTask, FTaskOutputDataArray&& Outputs, uint32 ExitCode)
{
	checkf(CompileTask, TEXT("Invalid FDistributedBuildTask processing finished UBA job"));

	CompileTask->Finalize(ExitCode, MoveTemp(Outputs), &ControllerModule);
}

bool FUbaJobProcessor::HasJobsInFlight() const
{
	if (!UbaScheduler)
	{
		return false;
	}

	return !Scheduler_IsEmpty(UbaScheduler);
}

bool FUbaJobProcessor::PollStats(FDistributedBuildStats& OutStats)
{
	// Return current stats and reset internal data
	FScopeLock StatsLockGuard(&StatsLock);
	OutStats = Stats;
	Stats = FDistributedBuildStats();
	return true;
}

void FUbaJobProcessor::UpdateStats()
{
	if (HordeAgentManager)
	{
		FScopeLock StatsLockGuard(&StatsLock);

		// Update maximum
		Stats.MaxRemoteAgents = FMath::Max(Stats.MaxRemoteAgents, (uint32)HordeAgentManager->GetAgentCount());
		Stats.MaxActiveAgentCores = FMath::Max(Stats.MaxActiveAgentCores, HordeAgentManager->GetActiveCoreCount());
	}
}

void FUbaJobProcessor::SaveSnapshotOfTrace()
{
	if (!TraceOutputFilename.IsEmpty())
	{
		UE_LOGF(LogUbaController, Display, "Saving snapshot of UBA trace: %ls", *TraceOutputFilename);
		SessionServer_SaveSnapshotOfTrace(UbaSessionServer);
	}
}
