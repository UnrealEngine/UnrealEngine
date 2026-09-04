// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderCompileWorkerUtil.h"

#include "Containers/AnsiString.h"
#include "Containers/Map.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Hash/xxhash.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/IShaderFormatModule.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Logging/StructuredLog.h"
#include "Misc/Compression.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RHIShaderFormatDefinitions.inl"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderDiagnostics.h"

static TAutoConsoleVariable<bool> CVarShadersPropagateLocalWorkerOOMs(
	TEXT("r.Shaders.PropagateLocalWorkerOOMs"),
	false,
	TEXT("When set, out-of-memory conditions in a local shader compile worker will be treated as regular out-of-memory conditions and propagated to the main process.\n")
	TEXT("This is useful when running in environment with hard memory limits, where it does not matter which process in particular caused us to violate the memory limit."),
	ECVF_Default);

bool FShaderErrorRemapRequest::Write(TArray<uint8>& OutBytes)
{
	while (!Errors.IsEmpty())
	{
		OutBytes.Reset();

		FMemoryWriter Ar(OutBytes);
		uint32 Magic = ShaderErrorRemapMagic;
		Ar << Magic;
		Ar << JobInputHash;
		Ar << bSecondaryOutput;
		Ar << Errors;

		if (OutBytes.Num() <= MaxShaderErrorRemapMessageSize)
		{
			return true;
		}

		// If they did not all fit, retry with one fewer. This only runs for a job that has already failed, over
		// the handful of errors worth reporting, so the cost of the repeated passes is not a practical concern.
		Errors.Pop();
	}

	return false;
}

bool FShaderErrorRemapResponse::Write(TArray<uint8>& OutBytes, int32 MaxSize)
{
	while (!ErrorStrings.IsEmpty())
	{
		OutBytes.Reset();

		FMemoryWriter Ar(OutBytes);
		uint32 Magic = ShaderErrorRemapMagic;
		Ar << Magic;
		Ar << ErrorStrings;

		if (OutBytes.Num() <= MaxSize)
		{
			return true;
		}

		// If they did not all fit, retry with one fewer.
		ErrorStrings.Pop();
	}

	return false;
}

bool FShaderErrorRemapRequest::Read(FArchive& Ar)
{
	uint32 Magic = 0;
	Ar << Magic;
	if (Magic != ShaderErrorRemapMagic)
	{
		return false;
	}

	Ar << JobInputHash;
	Ar << bSecondaryOutput;
	Ar << Errors;

	return !Ar.IsError();
}

bool FShaderErrorRemapResponse::Read(FArchive& Ar)
{
	uint32 Magic = 0;
	Ar << Magic;
	if (Magic != ShaderErrorRemapMagic)
	{
		return false;
	}

	Ar << ErrorStrings;

	return !Ar.IsError();
}

static void ModalErrorOrLog(const FString& Title, const FString& Text, int64 CurrentFilePos = 0, int64 ExpectedFileSize = 0, bool bIsErrorFatal = true)
{
	static FThreadSafeBool bModalReported;

	FString BadFile;
	if (CurrentFilePos > ExpectedFileSize)
	{
		// Corrupt file
		BadFile = FString::Printf(TEXT(" (Truncated or corrupt output file! Current file pos %lld, file size %lld)"), CurrentFilePos, ExpectedFileSize);
	}

	if (bIsErrorFatal)
	{
		// Ensure errors are logged before exiting
		GLog->Panic();

		if (FPlatformProperties::SupportsWindowedMode() && !FApp::IsUnattended())
		{
			if (!bModalReported.AtomicSet(true))
			{
				UE_LOGF(LogShaders, Error, "%ls\n%ls", *Text, *BadFile);

				// Show dialog box with error message and request exit
				FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text), FText::FromString(Title));
				constexpr bool bForceExit = true;
				FPlatformMisc::RequestExit(bForceExit, TEXT("ShaderCompiler.ModalErrorOrLog"));
			}
			else
			{
				// Another thread already opened a dialog box and requests exit
				FPlatformProcess::SleepInfinite();
			}
		}
		else
		{
			UE_LOGF(LogShaders, Fatal, "%ls\n%ls\n%ls", *Title, *Text, *BadFile);
		}
	}
	else
	{
		UE_LOGF(LogShaders, Error, "%ls\n%ls\n%ls", *Title, *Text, *BadFile);
	}
}

static TMap<FName, uint32> GetFormatVersionMap()
{
	TMap<FName, uint32> FormatVersionMap;

	const TArray<const class IShaderFormat*>& ShaderFormats = GetTargetPlatformManagerRef().GetShaderFormats();
	check(ShaderFormats.Num());
	for (int32 Index = 0; Index < ShaderFormats.Num(); Index++)
	{
		TArray<FName> OutFormats;
		ShaderFormats[Index]->GetSupportedFormats(OutFormats);
		check(OutFormats.Num());
		for (int32 InnerIndex = 0; InnerIndex < OutFormats.Num(); InnerIndex++)
		{
			uint32 Version = ShaderFormats[Index]->GetVersion(OutFormats[InnerIndex]);
			FormatVersionMap.Add(OutFormats[InnerIndex], Version);
		}
	}

	return FormatVersionMap;
}

static const TCHAR* GetCompileJobSuccessText(FShaderCompileJob* SingleJob)
{
	if (SingleJob)
	{
		return SingleJob->Output.bSucceeded ? TEXT("Succeeded") : TEXT("Failed");
	}
	return TEXT("");
}

void FShaderCompileWorkerUtil::LogQueuedCompileJobs(const TArray<FShaderCommonCompileJobPtr>& QueuedJobs, int32 NumProcessedJobs)
{
	if (NumProcessedJobs == -1)
	{
		UE_LOGF(LogShaders, Error, "SCW %d Queued Jobs, Unknown number of processed jobs!", QueuedJobs.Num());
	}
	else
	{
		UE_LOGF(LogShaders, Error, "SCW %d Queued Jobs, Finished %d single jobs", QueuedJobs.Num(), NumProcessedJobs);
	}

	for (int32 Index = 0; Index < QueuedJobs.Num(); ++Index)
	{
		if (FShaderCompileJob* SingleJob = QueuedJobs[Index]->GetSingleShaderJob())
		{
			UE_LOGF(LogShaders, Error, "Job %d [Single] %ls: %ls", Index, GetCompileJobSuccessText(SingleJob), *GetSingleJobCompilationDump(SingleJob));
		}
		else
		{
			FShaderPipelineCompileJob* PipelineJob = QueuedJobs[Index]->GetShaderPipelineJob();
			UE_LOGF(LogShaders, Error, "Job %d: Pipeline %ls ", Index, PipelineJob->Key.ShaderPipeline->GetName());
			for (int32 JobIndex = 0; JobIndex < PipelineJob->StageJobs.Num(); ++JobIndex)
			{
				FShaderCompileJob* StageJob = PipelineJob->StageJobs[JobIndex]->GetSingleShaderJob();
				UE_LOGF(LogShaders, Error, "PipelineJob %d %ls: %ls", JobIndex, GetCompileJobSuccessText(StageJob), *GetSingleJobCompilationDump(StageJob));
			}
		}
	}

	// Force a log flush so we can track the crash before the cooker potentially crashes before the output shows up
	GLog->Flush();
}

// Make functions so the crash reporter can disambiguate the actual error because of the different callstacks
namespace ShaderCompileWorkerError
{
	void HandleGeneralCrash(const TCHAR* ExceptionInfo, const TCHAR* Callstack)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker crashed"), *FString::Printf(TEXT("Exception:\n%s\n\nCallstack:\n%s"), ExceptionInfo, Callstack));
	}

	void HandleBadShaderFormatVersion(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleBadInputVersion(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleBadSingleJobHeader(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleBadPipelineJobHeader(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleCantDeleteInputFile(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleCantSaveOutputFile(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleNoTargetShaderFormatsFound(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleCantCompileForSpecificFormat(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), Data);
	}

	void HandleOutputFileEmpty(const TCHAR* Filename)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), FString::Printf(TEXT("Output file %s size is 0. Are you out of disk space?"), Filename));
	}

	void HandleOutputFileCorrupted(const TCHAR* Filename, int64 ExpectedSize, int64 ActualSize)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), FString::Printf(TEXT("Output file corrupted (expected %I64d bytes, but only got %I64d): %s"), ExpectedSize, ActualSize, Filename));
	}

	void HandleCrashInsidePlatformCompiler(const TCHAR* Data)
	{
		// If the crash originates from a platform compiler, the error code must have been reported and we don't have to assume a corrupted output file.
		// In that case, don't crash the cooker with a fatal error, just report the error so the cooker can dump debug info.
		constexpr bool bIsErrorFatal = false;
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), FString::Printf(TEXT("Crash inside the platform compiler:\n%s"), Data), 0, 0, bIsErrorFatal);
	}

	void HandleBadInputFile(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), FString::Printf(TEXT("Bad-input-file exception:\n%s"), Data));
	}

	void HandleMissingVirtualInputFile(const TCHAR* Data)
	{
		ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), FString::Printf(TEXT("Missing-virtual-input-file exception:\n%s"), Data));
	}

	bool HandleOutOfMemory(const TCHAR* ExceptionInfo, const TCHAR* Hostname, const FPlatformMemoryStats& MemoryStats, const TArray<FShaderCommonCompileJobPtr>& QueuedJobs, bool bWillRetry)
	{
		constexpr int64 Gibibyte = 1024 * 1024 * 1024;
		const FString ErrorReport = FString::Printf(
			TEXT("ShaderCompileWorker failed with out-of-memory (OOM) exception on machine \"%s\" (%s); MemoryStats:")
			TEXT("\n\tAvailablePhysical %llu (%.2f GiB)")
			TEXT("\n\t AvailableVirtual %llu (%.2f GiB)")
			TEXT("\n\t     UsedPhysical %llu (%.2f GiB)")
			TEXT("\n\t PeakUsedPhysical %llu (%.2f GiB)")
			TEXT("\n\t      UsedVirtual %llu (%.2f GiB)")
			TEXT("\n\t  PeakUsedVirtual %llu (%.2f GiB)"),
			Hostname,
			(ExceptionInfo[0] == TEXT('\0') ? TEXT("No exception information") : ExceptionInfo),
			MemoryStats.AvailablePhysical, double(MemoryStats.AvailablePhysical) / Gibibyte,
			MemoryStats.AvailableVirtual, double(MemoryStats.AvailableVirtual) / Gibibyte,
			MemoryStats.UsedPhysical, double(MemoryStats.UsedPhysical) / Gibibyte,
			MemoryStats.PeakUsedPhysical, double(MemoryStats.PeakUsedPhysical) / Gibibyte,
			MemoryStats.UsedVirtual, double(MemoryStats.UsedVirtual) / Gibibyte,
			MemoryStats.PeakUsedVirtual, double(MemoryStats.PeakUsedVirtual) / Gibibyte
		);

		if (bWillRetry)
		{
			// assume caller will retry the failed jobs rather than aborting
			return true;
		}
		else
		{
			if (CVarShadersPropagateLocalWorkerOOMs.GetValueOnAnyThread())
			{
				FPlatformMemory::OnOutOfMemory(0, 64);
			}
			ModalErrorOrLog(TEXT("ShaderCompileWorker failed"), ErrorReport);
			return false;
		}
	}
}


// Disable optimization for this crash handler to get full access to the entire stack frame when debugging a crash dump
UE_DISABLE_OPTIMIZATION_SHIP
bool FShaderCompileWorkerUtil::HandleWorkerCrash(
	const TArray<FShaderCommonCompileJobPtr>& QueuedJobs, 
	FArchive& OutputFile, 
	int32 OutputVersion, 
	int64 FileSize, 
	FSCWErrorCode::ECode ErrorCode, 
	int32 NumProcessedJobs, 
	int32 CallstackLength, 
	int32 ExceptionInfoLength, 
	int32 HostnameLength,
	bool bWillRetry)
{
	TArray<TCHAR> Callstack;
	Callstack.AddUninitialized(CallstackLength + 1);
	OutputFile.Serialize(Callstack.GetData(), CallstackLength * sizeof(TCHAR));
	Callstack[CallstackLength] = TEXT('\0');

	TArray<TCHAR> ExceptionInfo;
	ExceptionInfo.AddUninitialized(ExceptionInfoLength + 1);
	OutputFile.Serialize(ExceptionInfo.GetData(), ExceptionInfoLength * sizeof(TCHAR));
	ExceptionInfo[ExceptionInfoLength] = TEXT('\0');

	TArray<TCHAR> Hostname;
	Hostname.AddUninitialized(HostnameLength + 1);
	OutputFile.Serialize(Hostname.GetData(), HostnameLength * sizeof(TCHAR));
	Hostname[HostnameLength] = TEXT('\0');

	// Read available and used physical memory from worker machine on OOM error
	FPlatformMemoryStats MemoryStats;
	if (ErrorCode == FSCWErrorCode::OutOfMemory)
	{
		OutputFile
			<< MemoryStats.AvailablePhysical
			<< MemoryStats.AvailableVirtual
			<< MemoryStats.UsedPhysical
			<< MemoryStats.PeakUsedPhysical
			<< MemoryStats.UsedVirtual
			<< MemoryStats.PeakUsedVirtual
			;
	}

	// Store primary job information onto stack to make it part of a crash dump
	static const int32 MaxNumCharsForSourcePaths = 8192;
	int32 JobInputSourcePathsLength = 0;
	ANSICHAR JobInputSourcePaths[MaxNumCharsForSourcePaths];
	JobInputSourcePaths[0] = 0;

	auto WriteInputSourcePathOntoStack = [&JobInputSourcePathsLength, &JobInputSourcePaths](const ANSICHAR* InputSourcePath)
	{
		if (InputSourcePath != nullptr && JobInputSourcePathsLength + 3 < MaxNumCharsForSourcePaths)
		{
			// Copy input source path into stack buffer
			int32 InputSourcePathLength = FMath::Min(FCStringAnsi::Strlen(InputSourcePath), (MaxNumCharsForSourcePaths - JobInputSourcePathsLength - 2));
			FMemory::Memcpy(JobInputSourcePaths + JobInputSourcePathsLength, InputSourcePath, InputSourcePathLength);

			// Write newline character and put NUL character at the end
			JobInputSourcePathsLength += InputSourcePathLength;
			JobInputSourcePaths[JobInputSourcePathsLength] = TEXT('\n');
			++JobInputSourcePathsLength;
			JobInputSourcePaths[JobInputSourcePathsLength] = 0;
		}
	};

	auto StoreInputDebugInfo = [&WriteInputSourcePathOntoStack, &JobInputSourcePathsLength, &JobInputSourcePaths](const FShaderCompilerInput& Input)
	{
		FString DebugInfo = FString::Printf(TEXT("%s:%s"), *Input.VirtualSourceFilePath, *Input.EntryPointName);
		WriteInputSourcePathOntoStack(TCHAR_TO_UTF8(*DebugInfo));
	};

	for (auto CommonJob : QueuedJobs)
	{
		if (FShaderCompileJob* SingleJob = CommonJob->GetSingleShaderJob())
		{
			StoreInputDebugInfo(SingleJob->Input);
		}
		else if (FShaderPipelineCompileJob* PipelineJob = CommonJob->GetShaderPipelineJob())
		{
			for (int32 Job = 0; Job < PipelineJob->StageJobs.Num(); ++Job)
			{
				if (FShaderCompileJob* SingleStageJob = PipelineJob->StageJobs[Job])
				{
					StoreInputDebugInfo(SingleStageJob->Input);
				}
			}
		}
	}

	// One entry per error code as we want to have different callstacks for crash reporter...
	switch (ErrorCode)
	{
	default:
	case FSCWErrorCode::GeneralCrash:
		LogQueuedCompileJobs(QueuedJobs, NumProcessedJobs);
		ShaderCompileWorkerError::HandleGeneralCrash(ExceptionInfo.GetData(), Callstack.GetData());
		break;
	case FSCWErrorCode::BadShaderFormatVersion:
		ShaderCompileWorkerError::HandleBadShaderFormatVersion(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::BadInputVersion:
		ShaderCompileWorkerError::HandleBadInputVersion(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::BadSingleJobHeader:
		ShaderCompileWorkerError::HandleBadSingleJobHeader(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::BadPipelineJobHeader:
		ShaderCompileWorkerError::HandleBadPipelineJobHeader(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::CantDeleteInputFile:
		ShaderCompileWorkerError::HandleCantDeleteInputFile(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::CantSaveOutputFile:
		ShaderCompileWorkerError::HandleCantSaveOutputFile(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::NoTargetShaderFormatsFound:
		ShaderCompileWorkerError::HandleNoTargetShaderFormatsFound(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::CantCompileForSpecificFormat:
		ShaderCompileWorkerError::HandleCantCompileForSpecificFormat(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::CrashInsidePlatformCompiler:
		LogQueuedCompileJobs(QueuedJobs, NumProcessedJobs);
		ShaderCompileWorkerError::HandleCrashInsidePlatformCompiler(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::BadInputFile:
		ShaderCompileWorkerError::HandleBadInputFile(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::MissingVirtualInputFile:
		ShaderCompileWorkerError::HandleMissingVirtualInputFile(ExceptionInfo.GetData());
		break;
	case FSCWErrorCode::OutOfMemory:
		return ShaderCompileWorkerError::HandleOutOfMemory(ExceptionInfo.GetData(), Hostname.GetData(), MemoryStats, QueuedJobs, bWillRetry);
	case FSCWErrorCode::Success:
		// Can't get here...
		return true;
	}
	return false;
}
UE_ENABLE_OPTIMIZATION_SHIP


static void SplitJobsByType(TConstArrayView<FShaderCommonCompileJobPtr> QueuedJobs, TArray<FShaderCompileJob*>& OutQueuedSingleJobs, TArray<FShaderPipelineCompileJob*>& OutQueuedPipelineJobs)
{
	for (int32 Index = 0; Index < QueuedJobs.Num(); ++Index)
	{
		FShaderCommonCompileJobPtr CommonJob = QueuedJobs[Index];
		if (FShaderCompileJob* SingleJob = CommonJob->GetSingleShaderJob())
		{
			OutQueuedSingleJobs.Add(SingleJob);

		}
		else if (FShaderPipelineCompileJob* PipelineJob = CommonJob->GetShaderPipelineJob())
		{
			OutQueuedPipelineJobs.Add(PipelineJob);
		}
		else
		{
			checkf(0, TEXT("FShaderCommonCompileJob::Type=%d is not a valid type for a shader compile job"), (int32)CommonJob->Type);
		}
	}
}

// Builds the virtual path for an externalized shared input as <root>/<sanitized name>. The name is sanitized for use
// as a filename; if the full path would exceed the platform path limit, the name is truncated and hash-suffixed so
// truncation cannot make two distinct names collide.
static FString MakeSharedInputVirtualPath(const FExternalizedSharedInputCache& SharedInputCache, FStringView Name)
{
	TStringBuilder<256> SanitizedName;
	for (TCHAR Ch : Name)
	{
		const TCHAR* ValidSpecialChars = TEXT("_-+()[]");
		SanitizedName << ((TChar<TCHAR>::IsAlnum(Ch) || FCString::Strchr(ValidSpecialChars, Ch) != nullptr) ? Ch : TEXT('-'));
	}

	const int32 PathLimit = FPlatformMisc::GetExternalAppMaxPathLength();
	const int32 MaxNameLen = PathLimit - SharedInputCache.RootPath.Len() - 1; // -1 for the path separator
	constexpr int32 HashSuffixLen = 17; // '-' plus 16 hex digits
	if (SanitizedName.Len() > MaxNameLen)
	{
		checkf(MaxNameLen >= HashSuffixLen + 1, TEXT("Shared input virtual path root '%s' leaves no room for file names within the platform path limit of %d"), *SharedInputCache.RootPath, PathLimit);
		const uint64 NameHash = FXxHash64::HashBuffer(Name.GetData(), Name.Len() * sizeof(TCHAR)).Hash;
		SanitizedName.RemoveSuffix(SanitizedName.Len() - (MaxNameLen - HashSuffixLen));
		SanitizedName.Appendf(TEXT("-%016llx"), NameHash);
	}

	TStringBuilder<512> VirtualPath;
	FPathViews::Append(VirtualPath, SharedInputCache.RootPath, SanitizedName);
	return FString(VirtualPath);
}

// Serialize Queued Job information
bool FShaderCompileWorkerUtil::WriteTasks(TConstArrayView<FShaderCommonCompileJobPtr> QueuedJobs, FArchive& InTransferFile, EWriteTasksFlags Flags, TArray<FMemoryView>* OutCompressedSource, FExternalizedSharedInputCache* SharedInputCache, TArray<FExternalizedSharedInput>* OutSharedInputs)
{
	int32 InputVersion = ShaderCompileWorkerInputVersion;
	InTransferFile << InputVersion;

	TArray<uint8> UncompressedArray;
	FMemoryWriter TransferMemory(UncompressedArray);
	bool bCompressTaskFile = EnumHasAnyFlags(Flags, FShaderCompileWorkerUtil::EWriteTasksFlags::CompressTaskFile);
	FArchive& TransferFile = bCompressTaskFile ? TransferMemory : InTransferFile;
	if (!bCompressTaskFile)
	{
		// still write NAME_None as string
		FString FormatNone = FName(NAME_None).ToString();
		TransferFile << FormatNone;
	}

	const bool bExternalizeSharedInputs = EnumHasAnyFlags(Flags, FShaderCompileWorkerUtil::EWriteTasksFlags::ExternalizeSharedInputs);
	checkf(!bExternalizeSharedInputs || (SharedInputCache && OutSharedInputs && !SharedInputCache->RootPath.IsEmpty()),
		TEXT("Externalizing shared inputs requires a cache with a virtual path root and an output array for the externalized blobs"));

	uint8 SharedInputsExternalized = bExternalizeSharedInputs ? 1 : 0;
	TransferFile << SharedInputsExternalized;

	static TMap<FName, uint32> FormatVersionMap = GetFormatVersionMap();

	if (bExternalizeSharedInputs)
	{
		// The format version map is process-constant, so a single fixed path serves the whole session.
		FString FormatVersionMapPath = MakeSharedInputVirtualPath(*SharedInputCache, TEXT("FormatVersionMap"));
		bool bAlreadyEmitted = false;
		SharedInputCache->EmittedPersistentPaths.Add(FormatVersionMapPath, &bAlreadyEmitted);
		if (!bAlreadyEmitted)
		{
			TArray<uint8> Bytes;
			FMemoryWriter Writer(Bytes);
			BeginExternalizedSharedInput(Writer, FExternalizedSharedInputHeader::FormatVersionMapMagic);
			Writer << FormatVersionMap;
			FinalizeExternalizedSharedInput(Writer, Bytes, FExternalizedSharedInputHeader::FormatVersionMapMagic);
			OutSharedInputs->Add({ FormatVersionMapPath, MakeSharedBufferFromArray(MoveTemp(Bytes)), /*bSessionPersistent*/ true });
		}
		TransferFile << FormatVersionMapPath;
	}
	else
	{
		TransferFile << FormatVersionMap;
	}

	TArray<FShaderCompileJob*> QueuedSingleJobs;
	TArray<FShaderPipelineCompileJob*> QueuedPipelineJobs;
	SplitJobsByType(QueuedJobs, QueuedSingleJobs, QueuedPipelineJobs);

	TArray<TRefCountPtr<FSharedShaderCompilerEnvironment>> SharedEnvironments;
	TMap<const FSharedShaderCompilerEnvironment*, FString> SharedEnvironmentPaths;
	TArray<const FShaderParametersMetadata*> RequestShaderParameterStructures;

	// gather shared environments and parameter structures, these tend to be shared between jobs
	{

		for (int32 JobIndex = 0; JobIndex < QueuedSingleJobs.Num(); JobIndex++)
		{
			FShaderCompileJob* Job = QueuedSingleJobs[JobIndex];
			Job->Input.GatherSharedInputs(SharedEnvironments, RequestShaderParameterStructures);
			if (OutCompressedSource)
			{
				OutCompressedSource->Add(Job->PreprocessOutput.GetCompressedSource());
				if (Job->SecondaryPreprocessOutput.IsValid())
				{
					OutCompressedSource->Add(Job->SecondaryPreprocessOutput->GetCompressedSource());
				}
			}
		}

		for (int32 JobIndex = 0; JobIndex < QueuedPipelineJobs.Num(); JobIndex++)
		{
			auto* PipelineJob = QueuedPipelineJobs[JobIndex];
			int32 NumStageJobs = PipelineJob->StageJobs.Num();

			for (int32 Index = 0; Index < NumStageJobs; Index++)
			{
				FShaderCompileJob* Job = PipelineJob->StageJobs[Index];
				Job->Input.GatherSharedInputs(SharedEnvironments, RequestShaderParameterStructures);
				if (OutCompressedSource)
				{
					OutCompressedSource->Add(Job->PreprocessOutput.GetCompressedSource());
					if (Job->SecondaryPreprocessOutput.IsValid())
					{
						OutCompressedSource->Add(Job->SecondaryPreprocessOutput->GetCompressedSource());
					}
				}
			}
		}

		if (bExternalizeSharedInputs)
		{
			// An environment's virtual file registration lives exactly as long as the environment instance: the
			// release handle attached here is destroyed when the last job referencing the environment is gone,
			// telling the controller to delete the file. Every task still carries the bytes (serialized once and
			// cached on the environment) so the controller can register the file lazily and re-register it when a
			// build session is restarted; a given path is never re-registered after its handle was released.
			for (const TRefCountPtr<FSharedShaderCompilerEnvironment>& Environment : SharedEnvironments)
			{
				TStringBuilder<256> EnvironmentName;
				EnvironmentName << TEXT("Env_") << Environment->SessionUniqueId;
				if (!Environment->DebugName.IsEmpty())
				{
					EnvironmentName << TEXT('_') << Environment->DebugName;
				}
				FString EnvironmentPath = MakeSharedInputVirtualPath(*SharedInputCache, EnvironmentName);
				if (!Environment->ExternalizedReleaseHandle && SharedInputCache->CreateEnvironmentReleaseHandle)
				{
					Environment->ExternalizedReleaseHandle = SharedInputCache->CreateEnvironmentReleaseHandle(EnvironmentPath);
				}
				OutSharedInputs->Add({ EnvironmentPath, Environment->GetSerializedCompilationDependencies(), /*bSessionPersistent*/ false });
				SharedEnvironmentPaths.Add(Environment.GetReference(), MoveTemp(EnvironmentPath));
			}
		}
		else
		{
			int32 NumSharedEnvironments = SharedEnvironments.Num();
			TransferFile << NumSharedEnvironments;

			for (int32 EnvironmentIndex = 0; EnvironmentIndex < SharedEnvironments.Num(); EnvironmentIndex++)
			{
				SharedEnvironments[EnvironmentIndex]->SerializeCompilationDependencies(TransferFile);
			}
		}
	}

	// Write shader parameter structures
	TArray<const FShaderParametersMetadata*> AllShaderParameterStructures;
	{
		// List all dependencies. The post-order iteration guarantees nested structures precede structures referencing them.
		for (int32 StructId = 0; StructId < RequestShaderParameterStructures.Num(); StructId++)
		{
			RequestShaderParameterStructures[StructId]->IterateStructureMetadataDependencies(
				[&](const FShaderParametersMetadata* Struct)
			{
				AllShaderParameterStructures.AddUnique(Struct);
			});
		}

		// Writes one structure; the caller-provided function writes the reference to a member's nested structure
		// (an array index into this task's structure list, or a virtual path when shared inputs are externalized).
		auto WriteParameterStructure = [](FArchive& Ar, const FShaderParametersMetadata* Struct, TFunctionRef<void(FArchive&, const FShaderParametersMetadata*)> WriteStructReference)
		{
			FString LayoutName = Struct->GetLayout().GetDebugName();
			FString StructTypeName = Struct->GetStructTypeName();
			FString ShaderVariableName = Struct->GetShaderVariableName();
			uint8 UseCase = uint8(Struct->GetUseCase());
			FString StructFileName = FString(ANSI_TO_TCHAR(Struct->GetFileName()));
			int32 StructFileLine = Struct->GetFileLine();
			uint32 Size = Struct->GetSize();
			int32 MemberCount = Struct->GetMembers().Num();

			static_assert(sizeof(UseCase) == sizeof(FShaderParametersMetadata::EUseCase), "Cast failure.");

			Ar << LayoutName;
			Ar << StructTypeName;
			Ar << ShaderVariableName;
			Ar << UseCase;
			Ar << StructFileName;
			Ar << StructFileLine;
			Ar << Size;
			Ar << MemberCount;

			for (const FShaderParametersMetadata::FMember& Member : Struct->GetMembers())
			{
				FString Name = Member.GetName();
				FString ShaderType = Member.GetShaderType();
				int32 FileLine = Member.GetFileLine();
				uint32 Offset = Member.GetOffset();
				uint8 BaseType = uint8(Member.GetBaseType());
				uint8 PrecisionModifier = uint8(Member.GetPrecision());
				uint32 NumRows = Member.GetNumRows();
				uint32 NumColumns = Member.GetNumColumns();
				uint32 NumElements = Member.GetNumElements();

				static_assert(sizeof(BaseType) == sizeof(EUniformBufferBaseType), "Cast failure.");
				static_assert(sizeof(PrecisionModifier) == sizeof(EShaderPrecisionModifier::Type), "Cast failure.");

				Ar << Name;
				Ar << ShaderType;
				Ar << FileLine;
				Ar << Offset;
				Ar << BaseType;
				Ar << PrecisionModifier;
				Ar << NumRows;
				Ar << NumColumns;
				Ar << NumElements;
				WriteStructReference(Ar, Member.GetStructMetadata());
			}
		};

		if (bExternalizeSharedInputs)
		{
			// Each structure becomes its own self-contained session-persistent blob, content-addressed by hashing its
			// serialized bytes into the virtual path. The type name alone is not unique — every shader class's root
			// struct is declared as an inner 'FParameters', so all of them stringize to the same type name — and it is
			// kept in the path purely for readability. Members reference nested structures by virtual path, and the
			// post-order of AllShaderParameterStructures guarantees every nested structure's path is cached before it
			// is needed, so a structure's hash transitively covers the content of everything it references.
			for (const FShaderParametersMetadata* Struct : AllShaderParameterStructures)
			{
				if (SharedInputCache->ParameterStructurePaths.Contains(Struct))
				{
					continue;
				}

				TArray<uint8> Bytes;
				FMemoryWriter Writer(Bytes);
				BeginExternalizedSharedInput(Writer, FExternalizedSharedInputHeader::ParameterStructureMagic);
				WriteParameterStructure(Writer, Struct,
					[SharedInputCache](FArchive& Ar, const FShaderParametersMetadata* NestedStruct)
					{
						FString NestedStructPath;
						if (NestedStruct)
						{
							NestedStructPath = SharedInputCache->ParameterStructurePaths.FindChecked(NestedStruct);
						}
						Ar << NestedStructPath;
					});
				FinalizeExternalizedSharedInput(Writer, Bytes, FExternalizedSharedInputHeader::ParameterStructureMagic);

				TStringBuilder<256> StructName;
				StructName << TEXT("ParamStruct_") << Struct->GetStructTypeName() << TEXT('_');
				StructName.Appendf(TEXT("%016llx"), FXxHash64::HashBuffer(Bytes.GetData(), Bytes.Num()).Hash);
				FString StructPath = MakeSharedInputVirtualPath(*SharedInputCache, StructName);

				bool bAlreadyEmitted = false;
				SharedInputCache->EmittedPersistentPaths.Add(StructPath, &bAlreadyEmitted);
				if (!bAlreadyEmitted)
				{
					OutSharedInputs->Add({ StructPath, MakeSharedBufferFromArray(MoveTemp(Bytes)), /*bSessionPersistent*/ true });
				}
				SharedInputCache->ParameterStructurePaths.Add(Struct, MoveTemp(StructPath));
			}
		}
		else
		{
			// Write all shader parameter structure.
			int32 NumParameterStructures = AllShaderParameterStructures.Num();
			TransferFile << NumParameterStructures;
			for (const FShaderParametersMetadata* Struct : AllShaderParameterStructures)
			{
				WriteParameterStructure(TransferFile, Struct,
					[&AllShaderParameterStructures](FArchive& Ar, const FShaderParametersMetadata* NestedStruct)
					{
						int32 StructMetadataIndex = INDEX_NONE;
						if (NestedStruct)
						{
							StructMetadataIndex = AllShaderParameterStructures.Find(NestedStruct);
							check(StructMetadataIndex != INDEX_NONE);
						}
						Ar << StructMetadataIndex;
					});
			}
		}
	}

	bool bSkipSource = EnumHasAnyFlags(Flags, FShaderCompileWorkerUtil::EWriteTasksFlags::SkipSource);
	
	// Write individual shader jobs
	{
		int32 SingleJobHeader = ShaderCompileWorkerSingleJobHeader;
		TransferFile << SingleJobHeader;

		int32 NumBatches = QueuedSingleJobs.Num();
		TransferFile << NumBatches;

		// Serialize all the batched jobs
		for (int32 JobIndex = 0; JobIndex < QueuedSingleJobs.Num(); JobIndex++)
		{
			if (bSkipSource)
			{
				QueuedSingleJobs[JobIndex]->SerializeWorkerInputNoSource(TransferFile);
			}
			else
			{
				QueuedSingleJobs[JobIndex]->SerializeWorkerInput(TransferFile);
			}
			if (bExternalizeSharedInputs)
			{
				QueuedSingleJobs[JobIndex]->Input.SerializeSharedInputsExternalized(TransferFile, SharedEnvironmentPaths, SharedInputCache->ParameterStructurePaths);
			}
			else
			{
				QueuedSingleJobs[JobIndex]->Input.SerializeSharedInputs(TransferFile, SharedEnvironments, AllShaderParameterStructures);
			}
		}
	}

	// Write shader pipeline jobs
	{
		int32 PipelineJobHeader = ShaderCompileWorkerPipelineJobHeader;
		TransferFile << PipelineJobHeader;

		int32 NumBatches = QueuedPipelineJobs.Num();
		TransferFile << NumBatches;
		for (int32 JobIndex = 0; JobIndex < QueuedPipelineJobs.Num(); JobIndex++)
		{
			auto* PipelineJob = QueuedPipelineJobs[JobIndex];
			FString PipelineName = PipelineJob->Key.ShaderPipeline->GetName();
			TransferFile << PipelineName;
			int32 NumStageJobs = PipelineJob->StageJobs.Num();
			TransferFile << NumStageJobs;
			for (int32 Index = 0; Index < NumStageJobs; Index++)
			{
				if (bSkipSource)
				{
					PipelineJob->StageJobs[Index]->SerializeWorkerInputNoSource(TransferFile);
				}
				else
				{
					PipelineJob->StageJobs[Index]->SerializeWorkerInput(TransferFile);
				}
				if (bExternalizeSharedInputs)
				{
					PipelineJob->StageJobs[Index]->Input.SerializeSharedInputsExternalized(TransferFile, SharedEnvironmentPaths, SharedInputCache->ParameterStructurePaths);
				}
				else
				{
					PipelineJob->StageJobs[Index]->Input.SerializeSharedInputs(TransferFile, SharedEnvironments, AllShaderParameterStructures);
				}
			}
		}
	}

	if (bCompressTaskFile)
	{
		TransferFile.Close();

		FName CompressionFormatToUse = NAME_Oodle;

		FString FormatName = CompressionFormatToUse.ToString();
		InTransferFile << FormatName;

		// serialize uncompressed data size
		int32 UncompressedDataSize = UncompressedArray.Num();
		checkf(UncompressedDataSize != 0, TEXT("Did not write any data to the task file for the compression."));
		InTransferFile << UncompressedDataSize;

		// not using SerializeCompressed because it splits into smaller chunks
		int32 CompressedSizeBound = FCompression::CompressMemoryBound(CompressionFormatToUse, static_cast<int32>(UncompressedDataSize));
		TArray<uint8> CompressedBuffer;
		CompressedBuffer.SetNumUninitialized(CompressedSizeBound);

		int32 ActualCompressedSize = CompressedSizeBound;
		bool bSucceeded = FCompression::CompressMemory(CompressionFormatToUse, CompressedBuffer.GetData(), ActualCompressedSize, UncompressedArray.GetData(), UncompressedDataSize, COMPRESS_BiasSpeed);
		checkf(ActualCompressedSize <= CompressedSizeBound, TEXT("Compressed size was larger than the bound - we stomped the memory."));
		CompressedBuffer.SetNum(ActualCompressedSize, EAllowShrinking::No);

		InTransferFile << CompressedBuffer;
	}

	return InTransferFile.Close();
}

const TCHAR* DebugWorkerInputFileName = TEXT("DebugCompile.in");
const TCHAR* DebugWorkerOutputFileName = TEXT("DebugCompile.out");
const TCHAR* DebugCompileArgsFileName = TEXT("DebugCompileArgs.txt");
const TCHAR* DebugCompileBatchFileName = TEXT("ExecuteDebugCompile.bat");

static bool FindShaderCompileWorkerExecutableInLaunchDir(const FString& ExecutableName, FString& OutFilename)
{
	FString LocalShaderCompileWorkerName = FPaths::Combine(FPaths::LaunchDir(), ExecutableName);
	if (!IFileManager::Get().FileExists(*LocalShaderCompileWorkerName))
	{
		LocalShaderCompileWorkerName = FPaths::Combine(FPaths::LaunchDir(), TEXT("../../../Engine/Binaries"), FPlatformProcess::GetBinariesSubdirectory(), ExecutableName);

		if (!IFileManager::Get().FileExists(*LocalShaderCompileWorkerName))
		{
			return false;
		}
	}

	OutFilename = LocalShaderCompileWorkerName;
	return true;
}

FString FShaderCompileWorkerUtil::GetWorkerExecutablePath()
{
#if PLATFORM_WINDOWS
#if PLATFORM_WINDOWS_ARM64EC
	FString ExecutableName("ShaderCompileWorkerarm64ec.exe");
#elif PLATFORM_CPU_ARM_FAMILY
	FString ExecutableName("ShaderCompileWorkerarm64.exe");
#else
	FString ExecutableName("ShaderCompileWorker.exe");
#endif
#else
	FString ExecutableName("ShaderCompileWorker");
#endif

	// first look for project-specific version
	FString WorkerPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory(), ExecutableName);
	if (!IFileManager::Get().FileExists(*WorkerPath))
	{
		// fallback to standard Engine location
		WorkerPath = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory(), ExecutableName);
	}

	// Optionally allow the shader worker path to use the launch directory, this allows the engine to use a locally built shader compile worker when running with the -basedir argument
	bool bUseShaderCompilerFromLaunchDir = false;
	if (GConfig->GetBool(TEXT("DevOptions.Shaders"), TEXT("bUseShaderCompilerFromLaunchDir"), bUseShaderCompilerFromLaunchDir, GEngineIni) && bUseShaderCompilerFromLaunchDir)
	{
		FString LocalShaderCompileWorkerName;
		if (FindShaderCompileWorkerExecutableInLaunchDir(ExecutableName, LocalShaderCompileWorkerName))
		{
			WorkerPath = LocalShaderCompileWorkerName;
		}
		else
		{
			UE_LOGF(LogShaders, Warning, "Using bUseShaderCompilerFromLaunchDir but could not find shader compile worker in LaunchDir - '%ls'.", *FPaths::LaunchDir());
		}
	}

	// Threads must use absolute paths on Windows in case the current directory is changed on another thread!
	return FPaths::ConvertRelativePathToFull(WorkerPath);
}

/**
 * Writes a batch file which re-runs this job through the worker's debug compile mode. It reads the arguments from the
 * adjacent DebugCompileArgs.txt at run time rather than repeating them, so the two cannot drift apart. Jobs which resolved
 * from the cache or were deduplicated never ran a compile step, so running this is how their compile step artifacts (the
 * "_Final" source, disassembly and platform compile batches) get produced.
 */
static void WriteShaderCompileWorkerDebugBatchFile(const FString& JobDebugInfoPath)
{
#if PLATFORM_WINDOWS
	FString WorkerPath = FShaderCompileWorkerUtil::GetWorkerExecutablePath();
	FPaths::MakePlatformFilename(WorkerPath);

	// Built with a string builder rather than Printf so the batch file's own % syntax needs no escaping.
	TStringBuilder<2048> BatchFileContents;

	// Shader formats using AutoSDK resolve their SDK through environment variables which the engine sets on itself and its
	// workers, but which a worker launched from a plain shell would not see. A format whose reported version derives from
	// its SDK then rejects a debug compile whose input came from a build reporting a different version, so apply the same
	// environment here. Skipped entirely when AutoSDK is not in use.
	BatchFileContents << TEXT(
		"@echo off\n"
		"setlocal EnableExtensions\n"
		"\n"
		"if defined UE_SDKS_ROOT (\n"
		"\tfor /d %%D in (\"%UE_SDKS_ROOT%\\HostWin64\\*\") do (\n"
		"\t\tif exist \"%%~fD\\OutputEnvVars.txt\" (\n"
		"\t\t\tfor /f \"usebackq tokens=1,* delims==\" %%A in (\"%%~fD\\OutputEnvVars.txt\") do (\n"
		"\t\t\t\tif /i not \"%%A\"==\"ADDPATH\" if /i not \"%%A\"==\"STRIPPATH\" set \"%%A=%%B\"\n"
		"\t\t\t)\n"
		"\t\t)\n"
		"\t)\n"
		")\n"
		"\n");

	// %~dp0 resolves the args file next to this batch file whatever the working directory; the first argument in that file
	// is the absolute working directory for the job, so the worker runs correctly from anywhere.
	BatchFileContents << TEXT("set \"SCW=") << WorkerPath << TEXT("\"\n");
	BatchFileContents << TEXT("set /p ARGS=<\"%~dp0") << DebugCompileArgsFileName << TEXT("\"\n");
	BatchFileContents << TEXT("\"%SCW%\" %ARGS%\n");
	BatchFileContents << TEXT("pause\n");

	FFileHelper::SaveStringToFile(BatchFileContents.ToView(), *(JobDebugInfoPath / DebugCompileBatchFileName), FFileHelper::EEncodingOptions::ForceAnsi);
#endif
}

static void WriteShaderCompileWorkerDebugCommandLine(FShaderCommonCompileJob& Job, const FString& JobDebugInfoPath, const FString& InputFilePath, FShaderDebugDataContext& Ctx)
{

	TStringBuilder<512> JobArgsPath;
	FPathViews::Append(JobArgsPath, JobDebugInfoPath, TEXT("DebugCompileArgs.txt"));

	TStringBuilder<512> CmdLine;
	CmdLine << TEXT("\"") << JobDebugInfoPath << TEXT("\"");
	CmdLine << TEXT(" 0 \"DebugCompile\" "); // parent PID (not meaningful for debug compile mode) followed by window title

	// output path to the single generated input file for the root job. this will be written in the first stage folder for pipeline jobs,
	// so make the path relative to the working directory for the current stage. 
	
	// note that we pass the path of the compile args txt file to all invocations of FPaths::MakePathRelativeTo in this function 
	// because it doesn't properly handle normalized paths when the path points to a directory (lack of a trailing / causes an internal 
	// call to FPaths::GetPath to strip the last folder)
	FString InputFilePathRelative = InputFilePath;
	FPaths::MakePathRelativeTo(InputFilePathRelative, JobArgsPath.ToString());
	CmdLine << InputFilePathRelative << TEXT(" ") << DebugWorkerOutputFileName;

	CmdLine << " -DebugSourceFiles=";
	TArray<FString> RelativeSourcePaths;
	RelativeSourcePaths.Reserve(Ctx.DebugSourceFiles.Num());
	for (const TPair<EShaderFrequency, FString>& SourceFilePair : Ctx.DebugSourceFiles) 
	{
		FString SourceFile = SourceFilePair.Value; // note: intentional copy of path here since MakePathRelativeTo modifies in-place
		// as above this may refer to multiple source files for different stages of a pipeline job
		// so make all paths relative to the working directory for this specific job.
		FPaths::MakePathRelativeTo(SourceFile, JobArgsPath.ToString());
		RelativeSourcePaths.Add(SourceFile);
	}
	CmdLine.JoinQuoted(RelativeSourcePaths, TEXT(","), TEXT("\""));
	CmdLine << " -TimeToLive=0.0f -KeepInput"; // pass zero TTL and KeepInput to make SCW process the job and exit without deleting the input

	FFileHelper::SaveStringToFile(CmdLine.ToString(), JobArgsPath.ToString());

	WriteShaderCompileWorkerDebugBatchFile(JobDebugInfoPath);
}

void FShaderCompileWorkerUtil::DumpDebugCompileInput(FShaderCommonCompileJob& Job, FShaderDebugDataContext& Ctx)
{
	FString CreatedInput;
	Job.ForEachSingleShaderJob([&CreatedInput, &Job, &Ctx](FShaderCompileJob& SingleJob)
		{
			const FString& JobDebugPath = SingleJob.Input.DumpDebugInfoPath;
			FString JobInput = JobDebugPath / DebugWorkerInputFileName;
			if (CreatedInput.IsEmpty())
			{
				TArray<FShaderCommonCompileJobPtr> SingleJobArray;
				// export the .in file for just the "root" job; this is either a single job in which case this lambda will only be called once
				// (and Job == SingleJob), or it's a pipeline job and we want to export a single input file for all jobs and reference it for each stage directory
				SingleJobArray.Add(&Job);
				CreatedInput = JobInput;
				FArchive* DebugWorkerInputFileWriter = IFileManager::Get().CreateFileWriter(*CreatedInput);
				if (DebugWorkerInputFileWriter)
				{
					WriteTasks(
						SingleJobArray,
						*DebugWorkerInputFileWriter,
						// Always compress the debug input files; they are rather large so this saves some disk space
						EWriteTasksFlags::CompressTaskFile |
						// Do not include source code in the debug files; this will be read from the debug usf to maintain readability and save disk space
						EWriteTasksFlags::SkipSource);
					DebugWorkerInputFileWriter->Close();
					delete DebugWorkerInputFileWriter;
				}
				else
				{
					UE_LOGF(LogShaders, Error, "Failed to create shader debug compile input file '%ls'; skipping debug .in file dump for this job.", *CreatedInput);
				}
			}

			// Always write out the DebugCompileArgs.txt for every stage; this will always run the full pipeline compile for pipeline jobs,
			// but is just a workflow improvement (so you can navigate to the debug folder for any particular problematic stage and run the full job
			// without having to know which stage folder contains the input file).
			WriteShaderCompileWorkerDebugCommandLine(SingleJob, JobDebugPath, CreatedInput, Ctx);
		});
}

static void ReadSingleJob(FShaderCompileJob* CurrentJob, FArchive& WorkerOutputFileReader)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ReadSingleJob)

	// Deserialize the shader compilation output.
	CurrentJob->SerializeWorkerOutput(WorkerOutputFileReader);

	// The job should already have a non-zero output hash
	checkf(CurrentJob->Output.OutputHash != FShaderHash() || !CurrentJob->bSucceeded, TEXT("OutputHash for a successful job was not set in the shader compile worker!"));
}

// Helper struct to provide consistent error report with detailed information about corrupted ShaderCompileWorker output file.
struct FSCWOutputFileContext
{
	FArchive& OutputFile;
	int64 FileSize = 0;

	FSCWOutputFileContext(FArchive& OutputFile) :
		OutputFile(OutputFile)
	{
	}

	template <typename... Types>
	void ModalErrorOrLog(UE::Core::TCheckedFormatString<FString::FmtCharType, Types...> Format, Types... Args)
	{
		FString Text = FString::Printf(Format, Args...);
		Text = FString::Printf(TEXT("File path: \"%s\"\n%s\nForgot to build ShaderCompileWorker or delete invalidated DerivedDataCache?"), *OutputFile.GetArchiveName(), *Text);
		const TCHAR* Title = TEXT("Corrupted ShaderCompileWorker output file");
		if (FileSize > 0)
		{
			::ModalErrorOrLog(Title, Text, OutputFile.Tell(), FileSize);
		}
		else
		{
			::ModalErrorOrLog(Title, Text, 0, 0);
		}
	}
};

// Process results from Worker Process.
// Returns false if reading the tasks failed but we were able to recover from handing a crash report. In this case, all jobs must be submitted/processed again.
FSCWErrorCode::ECode FShaderCompileWorkerUtil::ReadTasks(const TArray<FShaderCommonCompileJobPtr>& QueuedJobs, FArchive& OutputFile, FShaderCompileWorkerDiagnostics* OutWorkerDiagnostics, EReadTasksFlags Flags)
{
	FSCWOutputFileContext OutputFileContext(OutputFile);

	if (OutputFile.TotalSize() == 0)
	{
		ShaderCompileWorkerError::HandleOutputFileEmpty(*OutputFile.GetArchiveName());
	}

	int32 OutputVersion = ShaderCompileWorkerOutputVersion;
	OutputFile << OutputVersion;

	if (ShaderCompileWorkerOutputVersion != OutputVersion)
	{
		OutputFileContext.ModalErrorOrLog(TEXT("Expecting output version %d, got %d instead!"), ShaderCompileWorkerOutputVersion, OutputVersion);
	}

	OutputFile << OutputFileContext.FileSize;

	// Check for corrupted output file
	if (OutputFileContext.FileSize > OutputFile.TotalSize())
	{
		ShaderCompileWorkerError::HandleOutputFileCorrupted(*OutputFile.GetArchiveName(), OutputFileContext.FileSize, OutputFile.TotalSize());
	}

	FShaderCompileWorkerDiagnostics WorkerDiagnostics;
	OutputFile << WorkerDiagnostics;

	if (OutWorkerDiagnostics)
	{
		*OutWorkerDiagnostics = WorkerDiagnostics;
	}

	int32 NumProcessedJobs = 0;
	OutputFile << NumProcessedJobs;

	int32 CallstackLength = 0;
	OutputFile << CallstackLength;

	int32 ExceptionInfoLength = 0;
	OutputFile << ExceptionInfoLength;

	int32 HostnameLength = 0;
	OutputFile << HostnameLength;

	bool bWillRetry = EnumHasAnyFlags(Flags, EReadTasksFlags::WillRetry);

	if (WorkerDiagnostics.ErrorCode != FSCWErrorCode::Success)
	{
		// If worker crashed in a way we were able to recover from, return and expect the compile jobs to be reissued already
		if (HandleWorkerCrash(QueuedJobs, OutputFile, OutputVersion, OutputFileContext.FileSize, (FSCWErrorCode::ECode)WorkerDiagnostics.ErrorCode, NumProcessedJobs, CallstackLength, ExceptionInfoLength, HostnameLength, bWillRetry))
		{
			FSCWErrorCode::Reset();
			return (FSCWErrorCode::ECode)WorkerDiagnostics.ErrorCode;
		}
	}

	TArray<FShaderCompileJob*> QueuedSingleJobs;
	TArray<FShaderPipelineCompileJob*> QueuedPipelineJobs;
	SplitJobsByType(QueuedJobs, QueuedSingleJobs, QueuedPipelineJobs);

	// Read single jobs
	{
		int32 SingleJobHeader = -1;
		OutputFile << SingleJobHeader;
		if (SingleJobHeader != ShaderCompileWorkerSingleJobHeader)
		{
			OutputFileContext.ModalErrorOrLog(TEXT("Expecting single job header ID 0x%08X, got 0x%08X instead!"), ShaderCompileWorkerSingleJobHeader, SingleJobHeader);
		}

		int32 NumJobs;
		OutputFile << NumJobs;
		if (NumJobs != QueuedSingleJobs.Num())
		{
			OutputFileContext.ModalErrorOrLog(TEXT("Expecting %d single %s, got %d instead!"), QueuedSingleJobs.Num(), (QueuedSingleJobs.Num() == 1 ? TEXT("job") : TEXT("jobs")), NumJobs);
		}
		else
		{
			for (int32 JobIndex = 0; JobIndex < NumJobs; JobIndex++)
			{
				auto* CurrentJob = QueuedSingleJobs[JobIndex];
				ReadSingleJob(CurrentJob, OutputFile);
			}
		}
	}

	// Pipeline jobs
	{
		int32 PipelineJobHeader = -1;
		OutputFile << PipelineJobHeader;
		if (PipelineJobHeader != ShaderCompileWorkerPipelineJobHeader)
		{
			OutputFileContext.ModalErrorOrLog(TEXT("Expecting pipeline jobs header ID 0x%08X, got 0x%08X instead!"), ShaderCompileWorkerPipelineJobHeader, PipelineJobHeader);
		}

		int32 NumJobs;
		OutputFile << NumJobs;
		if (NumJobs != QueuedPipelineJobs.Num())
		{
			OutputFileContext.ModalErrorOrLog(TEXT("Expecting %d pipeline %s, got %d instead!"), QueuedPipelineJobs.Num(), (QueuedPipelineJobs.Num() == 1 ? TEXT("job") : TEXT("jobs")), NumJobs);
		}
		else
		{
			for (int32 JobIndex = 0; JobIndex < NumJobs; JobIndex++)
			{
				FShaderPipelineCompileJob* CurrentJob = QueuedPipelineJobs[JobIndex];

				FString PipelineName;
				OutputFile << PipelineName;
				bool bSucceeded = false;
				OutputFile << bSucceeded;
				CurrentJob->bSucceeded = bSucceeded;
				if (PipelineName != CurrentJob->Key.ShaderPipeline->GetName())
				{
					OutputFileContext.ModalErrorOrLog(TEXT("Expecting pipeline job \"%s\", got \"%s\" instead!"), CurrentJob->Key.ShaderPipeline->GetName(), *PipelineName);
				}

				int32 NumStageJobs = -1;
				OutputFile << NumStageJobs;

				if (NumStageJobs != CurrentJob->StageJobs.Num())
				{
					OutputFileContext.ModalErrorOrLog(TEXT("Expecting %d stage pipeline %s, got %d instead!"), CurrentJob->StageJobs.Num(), (CurrentJob->StageJobs.Num() == 1 ? TEXT("job") : TEXT("jobs")), NumStageJobs);
				}
				else
				{
					for (int32 Index = 0; Index < NumStageJobs; Index++)
					{
						FShaderCompileJob* SingleJob = CurrentJob->StageJobs[Index];
						ReadSingleJob(SingleJob, OutputFile);
					}
				}
			}
		}
	}
	
	return FSCWErrorCode::Success;
}

const TArray<const IShaderFormat*>& FShaderCompileWorkerUtil::GetShaderFormats()
{
	static const TArray<const IShaderFormat*> Formats = []
	{
		TArray<const IShaderFormat*> Output;
		TArray<FName> Modules;
		FModuleManager::Get().FindModules(SHADERFORMAT_MODULE_WILDCARD, Modules);
		for (FName Module : Modules)
		{
			if (IShaderFormat* Format = FModuleManager::LoadModuleChecked<IShaderFormatModule>(Module).GetShaderFormat())
			{
				Output.Add(Format);
			}
		}
		return Output;
	}();
	return Formats;
}

// Like GetFormatVersionMap above but does not rely on TargetPlatformManager.
[[nodiscard]] static const TMap<FName, uint32>& GetShaderFormatVersionMap()
{
	static const TMap<FName, uint32> Versions = []
	{
		TMap<FName, uint32> Output;
		for (const IShaderFormat* ShaderFormat : FShaderCompileWorkerUtil::GetShaderFormats())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ShaderFormat);
			TArray<FName> Formats;
			ShaderFormat->GetSupportedFormats(Formats);
			for (FName Format : Formats)
			{
				UE_LOGFMT(LogShaders, Display, "Available Shader Format {Format}", Format);
				uint32 Version = ShaderFormat->GetVersion(Format);
				Output.Add(Format, Version);
			}
		}
		return Output;
	}();
	return Versions;
}

[[nodiscard]] static bool VerifyFormatVersions(const TMap<FName, uint32>& FormatVersionMap, TMap<FName, uint32>& ReceivedFormatVersionMap)
{
	for (const TTuple<FName, uint32>& Pair : ReceivedFormatVersionMap)
	{
		if (const uint32* Expected = FormatVersionMap.Find(Pair.Key))
		{
			if (Pair.Value != *Expected)
			{
				FSCWErrorCode::Report(FSCWErrorCode::BadShaderFormatVersion, FString::Printf(TEXT("Mismatched shader version for format %s: Found version %u but expected %u; did you forget to build ShaderCompilerWorker?"), *Pair.Key.ToString(), Pair.Value, *Expected));
				return false;
			}
		}
	}
	return true;
}

// Reads one shader parameter structure in the format written by WriteTasks. String storage is allocated from the
// caller-provided arrays, which must outlive the returned structure. The caller-provided function reads the reference
// to a member's nested structure (an array index or a virtual path, matching how the structure was written).
static TUniquePtr<FShaderParametersMetadata> ReadParameterStructure(
	FArchive& Ar,
	TArray<TUniquePtr<FString>>& AllocatedStrings,
	TArray<TUniquePtr<FAnsiString>>& AllocatedAnsiStrings,
	TFunctionRef<const FShaderParametersMetadata* (FArchive&)> ReadStructReference)
{
	// Strings are kept as allocated const TCHAR*/ANSICHAR* to avoid switching runtime FShaderParametersMetadata to FString.
	auto DeserializeConstTCHAR = [&AllocatedStrings](FArchive& Archive)
	{
		FString Name;
		Archive << Name;

		const TCHAR* CharName = nullptr;
		if (Name.Len() != 0)
		{
			if (AllocatedStrings.GetSlack() == 0)
			{
				AllocatedStrings.Reserve(AllocatedStrings.Num() + 1024);
			}
			CharName = **AllocatedStrings.Add_GetRef(MakeUnique<FString>(MoveTemp(Name)));
		}
		return CharName;
	};

	auto DeserializeConstANSICHAR = [&AllocatedAnsiStrings](FArchive& Archive)
	{
		FString Name;
		Archive << Name;

		const ANSICHAR* CharName = nullptr;
		if (Name.Len() != 0)
		{
			if (AllocatedAnsiStrings.GetSlack() == 0)
			{
				AllocatedAnsiStrings.Reserve(AllocatedAnsiStrings.Num() + 1024);
			}
			CharName = **AllocatedAnsiStrings.Add_GetRef(MakeUnique<FAnsiString>(MoveTemp(Name)));
		}
		return CharName;
	};

	const TCHAR* LayoutName;
	const TCHAR* StructTypeName;
	const TCHAR* ShaderVariableName;
	FShaderParametersMetadata::EUseCase UseCase;
	const ANSICHAR* StructFileName;
	int32 StructFileLine;
	uint32 Size;
	int32 MemberCount;

	LayoutName = DeserializeConstTCHAR(Ar);
	StructTypeName = DeserializeConstTCHAR(Ar);
	ShaderVariableName = DeserializeConstTCHAR(Ar);
	Ar << UseCase;
	StructFileName = DeserializeConstANSICHAR(Ar);
	Ar << StructFileLine;
	Ar << Size;
	Ar << MemberCount;

	TArray<FShaderParametersMetadata::FMember> Members;
	Members.Reserve(MemberCount);

	for (int32 MemberIndex = 0; MemberIndex < MemberCount; MemberIndex++)
	{
		const TCHAR* Name;
		const TCHAR* ShaderType;
		int32 FileLine;
		uint32 Offset;
		uint8 BaseType;
		uint8 PrecisionModifier;
		uint32 NumRows;
		uint32 NumColumns;
		uint32 NumElements;

		static_assert(sizeof(BaseType) == sizeof(EUniformBufferBaseType), "Cast failure.");
		static_assert(sizeof(PrecisionModifier) == sizeof(EShaderPrecisionModifier::Type), "Cast failure.");

		Name = DeserializeConstTCHAR(Ar);
		ShaderType = DeserializeConstTCHAR(Ar);
		Ar << FileLine;
		Ar << Offset;
		Ar << BaseType;
		Ar << PrecisionModifier;
		Ar << NumRows;
		Ar << NumColumns;
		Ar << NumElements;
		const FShaderParametersMetadata* StructMetadata = ReadStructReference(Ar);

		if (ShaderType == nullptr)
		{
			ShaderType = TEXT("");
		}

		FShaderParametersMetadata::FMember Member(
			Name,
			ShaderType,
			FileLine,
			Offset,
			EUniformBufferBaseType(BaseType),
			EShaderPrecisionModifier::Type(PrecisionModifier),
			NumRows,
			NumColumns,
			NumElements,
			StructMetadata);
		Members.Add(Member);
	}

	return MakeUnique<FShaderParametersMetadata>(
		UseCase,
		EUniformBufferBindingFlags::Shader,
		/* InLayoutName = */ LayoutName,
		/* InStructTypeName = */ StructTypeName,
		/* InShaderVariableName = */ ShaderVariableName,
		/* InStaticSlotName = */ nullptr,
		StructFileName,
		StructFileLine,
		Size,
		Members,
		/* bForceCompleteInitialization = */ true);
}

// Validates the verification header of an externalized shared input blob. On failure reports a detailed error via
// FSCWErrorCode and returns false; on success deserialization should begin at FExternalizedSharedInputHeader::SerializedSize.
static bool ValidateExternalizedSharedInput(const TArray<uint8>& Blob, uint32 ExpectedMagic, const FString& VirtualPath)
{
	auto MagicString = [](uint32 Magic)
	{
		FString Result;
		for (int32 Shift = 24; Shift >= 0; Shift -= 8)
		{
			const TCHAR Char = TCHAR((Magic >> Shift) & 0xff);
			Result.AppendChar(FChar::IsPrint(Char) ? Char : TEXT('?'));
		}
		return Result;
	};

	if (Blob.Num() < FExternalizedSharedInputHeader::SerializedSize)
	{
		FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, FString::Printf(TEXT("Shared input file '%s' is smaller (%d bytes) than the verification header."), *VirtualPath, Blob.Num()));
		return false;
	}

	FExternalizedSharedInputHeader Header;
	FMemoryReader Reader(Blob);
	Reader << Header;

	if (Header.Magic != ExpectedMagic)
	{
		FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, FString::Printf(TEXT("Shared input file '%s' was served the wrong content: expected magic %s, found %s (%u bytes)."), *VirtualPath, *MagicString(ExpectedMagic), *MagicString(Header.Magic), Blob.Num()));
		return false;
	}

	const uint64 ActualPayloadSize = uint64(Blob.Num()) - FExternalizedSharedInputHeader::SerializedSize;
	if (Header.PayloadSize != ActualPayloadSize)
	{
		FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, FString::Printf(TEXT("Shared input file '%s' is truncated or padded: header declares %llu payload bytes, file contains %llu."), *VirtualPath, Header.PayloadSize, ActualPayloadSize));
		return false;
	}

	const uint64 ActualPayloadHash = FXxHash64::HashBuffer(Blob.GetData() + FExternalizedSharedInputHeader::SerializedSize, ActualPayloadSize).Hash;
	if (Header.PayloadHash != ActualPayloadHash)
	{
		FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, FString::Printf(TEXT("Shared input file '%s' content is corrupt: payload hash %016llx does not match header hash %016llx."), *VirtualPath, ActualPayloadHash, Header.PayloadHash));
		return false;
	}

	return true;
}

// Loads and reconstructs an externalized parameter structure by virtual path, recursively resolving nested structure
// references (post-order write guarantees no cycles). The worker processes inputs sequentially on a single thread and
// structure content per path is stable for the whole session, so reconstructed structures (a bounded set) are cached
// for the process lifetime, spanning jobs when the worker process is reused. Returns null after reporting an error
// via FSCWErrorCode if the file or any nested structure is missing.
static const FShaderParametersMetadata* LoadExternalizedParameterStructure(const FString& VirtualPath, TFunctionRef<TArray<uint8> (const FString&)> LoadSharedInputFile)
{
	struct FCache
	{
		TArray<TUniquePtr<FString>> Strings;
		TArray<TUniquePtr<FAnsiString>> AnsiStrings;
		TMap<FString, TUniquePtr<FShaderParametersMetadata>> Structures;
	};
	static FCache Cache;

	if (TUniquePtr<FShaderParametersMetadata>* Existing = Cache.Structures.Find(VirtualPath))
	{
		return Existing->Get();
	}

	TArray<uint8> Blob = LoadSharedInputFile(VirtualPath);
	if (Blob.IsEmpty())
	{
		FSCWErrorCode::Report(FSCWErrorCode::MissingVirtualInputFile, FString::Printf(TEXT("Failed to load shared parameter structure file '%s'."), *VirtualPath));
		return nullptr;
	}
	if (!ValidateExternalizedSharedInput(Blob, FExternalizedSharedInputHeader::ParameterStructureMagic, VirtualPath))
	{
		return nullptr;
	}

	FMemoryReader Reader(Blob);
	Reader.Seek(FExternalizedSharedInputHeader::SerializedSize);
	TUniquePtr<FShaderParametersMetadata> Structure = ReadParameterStructure(Reader, Cache.Strings, Cache.AnsiStrings,
		[&LoadSharedInputFile](FArchive& Ar) -> const FShaderParametersMetadata*
		{
			FString NestedStructPath;
			Ar << NestedStructPath;
			return NestedStructPath.IsEmpty() ? nullptr : LoadExternalizedParameterStructure(NestedStructPath, LoadSharedInputFile);
		});

	if (FSCWErrorCode::IsSet())
	{
		// A nested structure failed to load; don't cache a structure with dangling references.
		return nullptr;
	}
	return Cache.Structures.Add(VirtualPath, MoveTemp(Structure)).Get();
}

void FShaderCompileWorkerUtil::ProcessInputFromArchive(
	FArchive* InputFilePtr,
	const FString& DumpDebugInfoPathOverride,
	TConstArrayView<FString> DebugSourceFiles,
	TFunctionRef<TArray<uint8> (int32)> LoadVirtualSourceFile,
	TFunctionRef<TArray<uint8> (const FString&)> LoadSharedInputFile,
	int32& OutNumProcessedJobs,
	TArray<FShaderCompileJob>& OutSingleJobs,
	TArray<FShaderPipelineCompileJob>& OutPipelineJobs,
	TArray<FString>& OutPipelineNames)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProcessInputFromArchive);

	int32 InputVersion;
	*InputFilePtr << InputVersion;
	if (ShaderCompileWorkerInputVersion != InputVersion)
	{
		FSCWErrorCode::Report(FSCWErrorCode::BadInputVersion, FString::Printf(TEXT("Exiting due to ShaderCompilerWorker expecting input version %d, got %d instead! Did you forget to build ShaderCompilerWorker?"), ShaderCompileWorkerInputVersion, InputVersion));
		return;
	}

	FString CompressionFormatString;
	*InputFilePtr << CompressionFormatString;
	FName CompressionFormat(*CompressionFormatString);

	const bool bWasCompressed = !CompressionFormat.IsNone();

	TArray<uint8> UncompressedData;
	if (bWasCompressed)
	{
		int32 UncompressedDataSize = 0;
		*InputFilePtr << UncompressedDataSize;

		if (UncompressedDataSize == 0)
		{
			FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, TEXT("Exiting due to bad input file to ShaderCompilerWorker (uncompressed size is 0)! Did you forget to build ShaderCompilerWorker?"));
			return;
		}

		UncompressedData.SetNumUninitialized(UncompressedDataSize);
		TArray<uint8> CompressedData;
		*InputFilePtr << CompressedData;
		if (!FCompression::UncompressMemory(CompressionFormat, UncompressedData.GetData(), UncompressedDataSize, CompressedData.GetData(), CompressedData.Num()))
		{
			FSCWErrorCode::Report(FSCWErrorCode::BadInputFile, FString::Printf(TEXT("Exiting due to bad input file to ShaderCompilerWorker (cannot uncompress with the format %s)! Did you forget to build ShaderCompilerWorker?"), *CompressionFormatString));
			return;
		}
	}
	FMemoryReader InputMemory(UncompressedData);
	FArchive& InputFile = bWasCompressed ? InputMemory : *InputFilePtr;

	uint8 SharedInputsExternalized = 0;
	InputFile << SharedInputsExternalized;
	const bool bSharedInputsExternalized = SharedInputsExternalized != 0;

	TMap<FName, uint32> ReceivedFormatVersionMap;
	if (bSharedInputsExternalized)
	{
		FString FormatVersionMapPath;
		InputFile << FormatVersionMapPath;
		TArray<uint8> Blob = LoadSharedInputFile(FormatVersionMapPath);
		if (Blob.IsEmpty())
		{
			FSCWErrorCode::Report(FSCWErrorCode::MissingVirtualInputFile, FString::Printf(TEXT("Failed to load shared format version map file '%s'."), *FormatVersionMapPath));
			return;
		}
		if (!ValidateExternalizedSharedInput(Blob, FExternalizedSharedInputHeader::FormatVersionMapMagic, FormatVersionMapPath))
		{
			return;
		}
		FMemoryReader Reader(Blob);
		Reader.Seek(FExternalizedSharedInputHeader::SerializedSize);
		Reader << ReceivedFormatVersionMap;
	}
	else
	{
		InputFile << ReceivedFormatVersionMap;
	}

	const TMap<FName, uint32>& FormatVersionMap = GetShaderFormatVersionMap();

	const bool bIsDebugCompile = !DebugSourceFiles.IsEmpty();

	// When running a debug compile we are more permissive w.r.t. format versions.
	// Instead of requiring all versions match, we check only the version for the debug compilation that we will execute.
	if (!bIsDebugCompile && !VerifyFormatVersions(FormatVersionMap, ReceivedFormatVersionMap))
	{
		return;
	}

	// Initialize shader hash cache before reading any includes.
	InitializeShaderHashCache();

	// Shared environments
	TArray<FShaderCompilerEnvironment> SharedEnvironments;
	if (!bSharedInputsExternalized)
	{
		int32 NumSharedEnvironments = 0;
		InputFile << NumSharedEnvironments;
		SharedEnvironments.Empty(NumSharedEnvironments);
		SharedEnvironments.AddDefaulted(NumSharedEnvironments);

		for (int32 EnvironmentIndex = 0; EnvironmentIndex < NumSharedEnvironments; EnvironmentIndex++)
		{
			SharedEnvironments[EnvironmentIndex].SerializeCompilationDependencies(InputFile);
		}
	}

	// Environments loaded by virtual path when shared inputs are externalized, populated lazily on first reference.
	// Unlike parameter structures, environments are unbounded over a reused worker's lifetime (roughly one per
	// material), so this map lives per input file rather than per process.
	TMap<FString, TUniquePtr<FShaderCompilerEnvironment>> LoadedSharedEnvironments;
	auto LoadSharedEnvironment = [&LoadedSharedEnvironments, &LoadSharedInputFile](const FString& VirtualPath) -> const FShaderCompilerEnvironment*
	{
		if (TUniquePtr<FShaderCompilerEnvironment>* Existing = LoadedSharedEnvironments.Find(VirtualPath))
		{
			return Existing->Get();
		}

		TArray<uint8> Blob = LoadSharedInputFile(VirtualPath);
		if (Blob.IsEmpty())
		{
			FSCWErrorCode::Report(FSCWErrorCode::MissingVirtualInputFile, FString::Printf(TEXT("Failed to load shared environment file '%s'."), *VirtualPath));
			return nullptr;
		}
		if (!ValidateExternalizedSharedInput(Blob, FExternalizedSharedInputHeader::EnvironmentMagic, VirtualPath))
		{
			return nullptr;
		}

		FMemoryReader Reader(Blob);
		Reader.Seek(FExternalizedSharedInputHeader::SerializedSize);
		TUniquePtr<FShaderCompilerEnvironment> Environment = MakeUnique<FShaderCompilerEnvironment>();
		Environment->SerializeCompilationDependencies(Reader);
		return LoadedSharedEnvironments.Add(VirtualPath, MoveTemp(Environment)).Get();
	};

	auto LoadParameterStructure = [&LoadSharedInputFile](const FString& VirtualPath) -> const FShaderParametersMetadata*
	{
		return LoadExternalizedParameterStructure(VirtualPath, LoadSharedInputFile);
	};

	// All the shader parameter structures
	// Note: string storage is kept separate to avoid switching const TCHAR* to FString in runtime FShaderParametersMetadata,
	// and must outlive ParameterStructures.
	TArray<TUniquePtr<FString>> AllocatedStrings;
	TArray<TUniquePtr<FAnsiString>> AllocatedAnsiStrings;
	TArray<TUniquePtr<FShaderParametersMetadata>> ParameterStructures;
	if (!bSharedInputsExternalized)
	{
		int32 NumParameterStructures = 0;
		InputFile << NumParameterStructures;
		ParameterStructures.Reserve(NumParameterStructures);

		for (int32 StructIndex = 0; StructIndex < NumParameterStructures; StructIndex++)
		{
			ParameterStructures.Add(ReadParameterStructure(InputFile, AllocatedStrings, AllocatedAnsiStrings,
				[&ParameterStructures](FArchive& Ar) -> const FShaderParametersMetadata*
				{
					int32 StructMetadataIndex;
					Ar << StructMetadataIndex;
					return StructMetadataIndex == INDEX_NONE ? nullptr : ParameterStructures[StructMetadataIndex].Get();
				}));
		}
	}

	OutNumProcessedJobs = 0;

	auto SetupDebugCompile = [&FormatVersionMap, &ReceivedFormatVersionMap, &DumpDebugInfoPathOverride](FShaderCompileJob& Job, const TCHAR* SourcePath, const TCHAR* SecondarySourcePath = nullptr)
	{
		Job.Input.DebugInfoFlags |= EShaderDebugInfoFlags::CompileFromDebugUSF;

		checkf(FormatVersionMap.FindRef(Job.Input.ShaderFormat, 0) == ReceivedFormatVersionMap.FindRef(Job.Input.ShaderFormat, 0),
			TEXT("Format mismatch for shader format %s: this worker has version %u, the build which generated this debug compile input had %u (0 means that build recorded no version for the format).\n")
			TEXT("Ensure SDK/tools for this platform match that build.\n")
			TEXT("This check is skippable, with the caveat that this debug compilation may fail for unexpected reasons and/or results may be different."),
			*Job.Input.ShaderFormat.ToString(),
			FormatVersionMap.FindRef(Job.Input.ShaderFormat, 0),
			ReceivedFormatVersionMap.FindRef(Job.Input.ShaderFormat, 0));

		if (!DumpDebugInfoPathOverride.IsEmpty())
		{
			Job.Input.DumpDebugInfoPath = DumpDebugInfoPathOverride;
		}

		auto LoadDebugSource = [](const TCHAR* Path, FShaderPreprocessOutput& Output)
		{
			if (FString DebugSource; FFileHelper::LoadFileToString(DebugSource, Path))
			{
				// Strip comments from source when loading from a debug source file. Some backends don't handle the comments that the debug dump inserts properly.
				FAnsiString Stripped;
				// Since we are directly assigning the stripped result to an FShaderSource object which automatically appends SIMD patting as part of the Set function,
				// we don't need to also add padding during the convert-and-strip operation.
				ShaderConvertAndStripComments(DebugSource, Stripped.GetCharArray(), EConvertAndStripFlags::NoSimdPadding);
				Output.EditSource() = MoveTemp(Stripped);
			}
		};

		LoadDebugSource(SourcePath, Job.PreprocessOutput);

		if (SecondarySourcePath && Job.SecondaryPreprocessOutput)
		{
			LoadDebugSource(SecondarySourcePath, *Job.SecondaryPreprocessOutput);
		}
	};

	auto TryLoadVirtualSourceFile = [LoadVirtualSourceFile, VirtualSourceIndex = 0](FShaderPreprocessOutput* PreprocessOutput) mutable
	{
		if (PreprocessOutput)
		{
			// The virtual file mechanism is used by some build controllers to avoid duplicating source data between the
			// input file and job object. Use of the virtual file mechanism is indicated by the absence of compressed source data.
			if (FShaderSource& Source = PreprocessOutput->EditSource(); Source.GetCompressed().IsEmpty())
			{
				TArray<uint8> Compressed = LoadVirtualSourceFile(VirtualSourceIndex);
				if (Compressed.IsEmpty())
				{
					FSCWErrorCode::Report(FSCWErrorCode::MissingVirtualInputFile, FString::Printf(TEXT("Failed to load virtual source file at index %d."), VirtualSourceIndex));
					return false;
				}
				Source.EditCompressed() = MoveTemp(Compressed);
				++VirtualSourceIndex;
			}
		}
		return true;
	};

	// Individual jobs
	{
		int32 SingleJobHeader = ShaderCompileWorkerSingleJobHeader;
		InputFile << SingleJobHeader;
		if (ShaderCompileWorkerSingleJobHeader != SingleJobHeader)
		{
			FSCWErrorCode::Report(FSCWErrorCode::BadSingleJobHeader, FString::Printf(TEXT("Exiting due to ShaderCompilerWorker expecting job header %d, got %d instead! Did you forget to build ShaderCompilerWorker?"), ShaderCompileWorkerSingleJobHeader, SingleJobHeader));
			return;
		}

		int32 NumSingleJobs = 0;
		InputFile << NumSingleJobs;

		FlushShaderFileCache();

		OutSingleJobs.Reserve(NumSingleJobs);
		
		for (int32 BatchIndex = 0; BatchIndex < NumSingleJobs; BatchIndex++)
		{
			FShaderCompileJob& Job = OutSingleJobs.AddDefaulted_GetRef();
			// Deserialize the job's inputs.
			Job.SerializeWorkerInput(InputFile);
			if (bIsDebugCompile)
			{
				bool bHasSecondary = Job.SecondaryPreprocessOutput.IsValid();
				// this should only be used in debug compile mode; in this case we expect either a single job or a single pipeline job
				if (bHasSecondary)
				{
					// jobs with secondary compiles should have two source files
					check(DebugSourceFiles.Num() == 2 && NumSingleJobs == 1);
					SetupDebugCompile(Job, *DebugSourceFiles[0], *DebugSourceFiles[1]);
				}
				else
				{
					// normal jobs should just have a single source file
					check(DebugSourceFiles.Num() == 1 && NumSingleJobs == 1);
					SetupDebugCompile(Job, *DebugSourceFiles[0]);
				}
			}
			else
			{
				if (!TryLoadVirtualSourceFile(&Job.PreprocessOutput) ||
					!TryLoadVirtualSourceFile(Job.SecondaryPreprocessOutput.Get()))
				{
					return;
				}
			}

			if (bSharedInputsExternalized)
			{
				Job.Input.DeserializeSharedInputsExternalized(InputFile, LoadSharedEnvironment, LoadParameterStructure);
				if (FSCWErrorCode::IsSet())
				{
					return;
				}
			}
			else
			{
				Job.Input.DeserializeSharedInputs(InputFile, SharedEnvironments, ParameterStructures);
			}

			// Process the job.
			CompileShader(GetShaderFormats(), Job, &OutNumProcessedJobs);
			if (bIsDebugCompile)
			{
				// if we're in debug compile mode and we have a single job, skip the pipeline job section below so
				// we can check that in either debug compile case we have the correct number of debug source files.
				return;
			}
		}
	}

	// Shader pipeline jobs
	{
		int32 PipelineJobHeader = ShaderCompileWorkerPipelineJobHeader;
		InputFile << PipelineJobHeader;
		if (ShaderCompileWorkerPipelineJobHeader != PipelineJobHeader)
		{
			FSCWErrorCode::Report(FSCWErrorCode::BadPipelineJobHeader, FString::Printf(TEXT("Exiting due to ShaderCompilerWorker expecting pipeline job header %d, got %d instead! Did you forget to build ShaderCompilerWorker?"), ShaderCompileWorkerSingleJobHeader, PipelineJobHeader));
			return;
		}

		int32 NumPipelines = 0;
		InputFile << NumPipelines;

		OutPipelineNames.Reserve(NumPipelines);
		OutPipelineJobs.Reserve(NumPipelines);

		// ensure that we are only compiling a single pipeline if debug source files were specified
		check(!bIsDebugCompile || NumPipelines == 1);

		for (int32 Index = 0; Index < NumPipelines; ++Index)
		{
			FString& PipelineName = OutPipelineNames.AddDefaulted_GetRef();
			InputFile << PipelineName;

			int32 NumStages = 0;
			InputFile << NumStages;
			FShaderPipelineCompileJob& PipelineJob = OutPipelineJobs.Emplace_GetRef(NumStages);

			int32 DebugSourceFileIndex = 0, DebugSourceFileCount = DebugSourceFiles.Num();
			for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
			{
				// Deserialize the job's inputs.
				FShaderCompileJob* Job = PipelineJob.StageJobs[StageIndex]->GetSingleShaderJob();
				Job->SerializeWorkerInput(InputFile);
				if (bIsDebugCompile)
				{
					const TCHAR* DebugSourceFile = DebugSourceFileIndex < DebugSourceFileCount ? *DebugSourceFiles[DebugSourceFileIndex++] : nullptr;
					const TCHAR* DebugSecondarySourceFile = (Job->SecondaryPreprocessOutput.IsValid() && (DebugSourceFileIndex < DebugSourceFileCount)) ? *DebugSourceFiles[DebugSourceFileIndex++] : nullptr;
					SetupDebugCompile(*Job, DebugSourceFile, DebugSecondarySourceFile);
				}
				else
				{
					if (!TryLoadVirtualSourceFile(&Job->PreprocessOutput) ||
						!TryLoadVirtualSourceFile(Job->SecondaryPreprocessOutput.Get()))
					{
						return;
					}
				}
				if (bSharedInputsExternalized)
				{
					Job->Input.DeserializeSharedInputsExternalized(InputFile, LoadSharedEnvironment, LoadParameterStructure);
					if (FSCWErrorCode::IsSet())
					{
						return;
					}
				}
				else
				{
					Job->Input.DeserializeSharedInputs(InputFile, SharedEnvironments, ParameterStructures);
				}

				// SCW doesn't run DDPI, GShaderHasCache Initialize is run at start with no knowledge of the CustomPlatforms
				// CustomPlatforms are known when we parse the WorkerInput so we populate the Directory here
				if (IsCustomPlatform((EShaderPlatform)Job->Input.Target.Platform))
				{
					const EShaderPlatform ShaderPlatform = ShaderFormatNameToShaderPlatform(Job->Input.ShaderFormat);
					UpdateIncludeDirectoryForPreviewPlatform((EShaderPlatform)Job->Input.Target.Platform, ShaderPlatform);
				}
			}

			CompileShaderPipeline(GetShaderFormats(), &PipelineJob, &OutNumProcessedJobs);
		}
	}
}

void FShaderCompileWorkerUtil::UpdateFileSize(FArchive& OutputFile, int64 FileSizePosition)
{
	int64 Current = OutputFile.Tell();
	OutputFile.Seek(FileSizePosition);
	OutputFile << Current;
	OutputFile.Seek(Current);
}

int64 FShaderCompileWorkerUtil::WriteOutputFileHeader(
	FArchive& OutputFile,
	const FString& HostName,
	FShaderCompileWorkerDiagnostics& WorkerDiagnostics,
	int32 NumProcessedJobs,
	int32 CallstackLength,
	const TCHAR* Callstack,
	int32 ExceptionInfoLength,
	const TCHAR* ExceptionInfo)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WriteOutputFileHeader);

	int64 FileSizePosition = 0;
	int32 OutputVersion = ShaderCompileWorkerOutputVersion;
	OutputFile << OutputVersion;

	int64 FileSize = 0;
	// Get the position of the Size value to be patched in as the shader progresses
	FileSizePosition = OutputFile.Tell();
	OutputFile << FileSize;

	OutputFile << WorkerDiagnostics;

	OutputFile << NumProcessedJobs;

	// Note: Can't use FStrings here as SEH can't be used with destructors
	OutputFile << CallstackLength;

	OutputFile << ExceptionInfoLength;

	int32 HostNameLength = HostName.Len();
	OutputFile << HostNameLength;

	if (WorkerDiagnostics.ErrorCode != FSCWErrorCode::Success)
	{
		if (CallstackLength > 0)
		{
			OutputFile.Serialize((void*)Callstack, CallstackLength * sizeof(TCHAR));
		}

		if (ExceptionInfoLength > 0)
		{
			OutputFile.Serialize((void*)ExceptionInfo, ExceptionInfoLength * sizeof(TCHAR));
		}

		if (HostNameLength > 0)
		{
			OutputFile.Serialize((void*)*HostName, HostNameLength * sizeof(TCHAR));
		}

		// Store available and used physical memory of host machine on OOM error
		if (WorkerDiagnostics.ErrorCode == FSCWErrorCode::OutOfMemory)
		{
			FPlatformMemoryStats MemoryStats = FPlatformMemory::GetStats();

			OutputFile
				<< MemoryStats.AvailablePhysical
				<< MemoryStats.AvailableVirtual
				<< MemoryStats.UsedPhysical
				<< MemoryStats.PeakUsedPhysical
				<< MemoryStats.UsedVirtual
				<< MemoryStats.PeakUsedVirtual
				;
		}
	}

	FShaderCompileWorkerUtil::UpdateFileSize(OutputFile, FileSizePosition);
	return FileSizePosition;
}

void FShaderCompileWorkerUtil::WriteToOutputArchive(
	FArchive& OutputFile,
	const FString& HostName,
	FShaderCompileWorkerDiagnostics& WorkerDiagnostics,
	int32 NumProcessedJobs,
	TArray<FShaderCompileJob>& SingleJobs,
	TArray<FShaderPipelineCompileJob>& PipelineJobs,
	TArray<FString>& PipelineNames)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WriteToOutputArchive);

	const int64 FileSizePosition = FShaderCompileWorkerUtil::WriteOutputFileHeader(OutputFile, HostName, WorkerDiagnostics, NumProcessedJobs, 0, nullptr, FSCWErrorCode::GetInfo().Len(), *FSCWErrorCode::GetInfo());

	{
		int32 SingleJobHeader = ShaderCompileWorkerSingleJobHeader;
		OutputFile << SingleJobHeader;

		int32 NumBatches = SingleJobs.Num();
		OutputFile << NumBatches;

		for (int32 JobIndex = 0; JobIndex < SingleJobs.Num(); JobIndex++)
		{
			SingleJobs[JobIndex].SerializeWorkerOutput(OutputFile);
			FShaderCompileWorkerUtil::UpdateFileSize(OutputFile, FileSizePosition);
		}
	}

	{
		int32 PipelineJobHeader = ShaderCompileWorkerPipelineJobHeader;
		OutputFile << PipelineJobHeader;
		int32 NumBatches = PipelineJobs.Num();
		OutputFile << NumBatches;

		for (int32 JobIndex = 0; JobIndex < PipelineJobs.Num(); JobIndex++)
		{
			auto& PipelineJob = PipelineJobs[JobIndex];
			OutputFile << PipelineNames[JobIndex];
			bool bSucceeded = (bool)PipelineJob.bSucceeded;
			OutputFile << bSucceeded;
			int32 NumStageJobs = PipelineJob.StageJobs.Num();
			OutputFile << NumStageJobs;

			for (int32 Index = 0; Index < NumStageJobs; ++Index)
			{
				PipelineJob.StageJobs[Index]->SerializeWorkerOutput(OutputFile);
				FShaderCompileWorkerUtil::UpdateFileSize(OutputFile, FileSizePosition);
			}
		}
	}
}
