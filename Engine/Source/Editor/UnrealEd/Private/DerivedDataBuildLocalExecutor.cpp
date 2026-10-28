// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildLocalExecutor.h"

#include "Algo/Find.h"
#include "Async/ManualResetEvent.h"
#include "Async/Mutex.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Compression/CompressedBuffer.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildInputs.h"
#include "DerivedDataBuildOutput.h"
#include "DerivedDataBuildTypes.h"
#include "DerivedDataBuildWorker.h"
#include "DerivedDataRequestTypes.h"
#include "DerivedDataValue.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoHash.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/SharedBuffer.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "Serialization/Archive.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Detail/Channel.h"
#include "UObject/NameTypes.h"

#if PLATFORM_WINDOWS
#include "Algo/Sort.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#include <atomic>

namespace UE::DerivedData
{

DEFINE_LOG_CATEGORY_STATIC(LogDerivedDataBuildLocalExecutor, Log, All);

/** Launches the worker with its environment variables added to the environment of this process. */
static FProcHandle CreateWorkerProc(const TCHAR* WorkerPath, const TCHAR* Params, const TCHAR* WorkingDirectory, const TMap<FString, FString>& Environment)
{
#if PLATFORM_WINDOWS
	if (!Environment.IsEmpty())
	{
		// FString comparison and hashing ignore case, as do environment variable names on Windows.
		TArray<FString> Variables;
		if (WCHAR* ParentVariables = ::GetEnvironmentStringsW())
		{
			for (const WCHAR* Variable = ParentVariables; *Variable; Variable += FCStringWide::Strlen(Variable) + 1)
			{
				const FStringView VariableView(Variable);
				// Skip the first character to keep per-drive variables such as "=C:=C:\".
				const int32 NameLen = VariableView.Find(TEXTVIEW("="), 1);
				if (!Environment.Contains(FString(NameLen == INDEX_NONE ? VariableView : VariableView.Left(NameLen))))
				{
					Variables.Emplace(VariableView);
				}
			}
			::FreeEnvironmentStringsW(ParentVariables);
		}
		for (const TPair<FString, FString>& Variable : Environment)
		{
			Variables.Emplace(WriteToString<256>(Variable.Key, TEXT('='), Variable.Value));
		}
		Algo::Sort(Variables);

		TArray<WCHAR> EnvironmentBlock;
		for (const FString& Variable : Variables)
		{
			EnvironmentBlock.Append(*Variable, Variable.Len() + 1);
		}
		EnvironmentBlock.Add(TEXT('\0'));

		STARTUPINFOW StartupInfo{.cb = sizeof(STARTUPINFOW)};
		PROCESS_INFORMATION ProcessInfo{};
		for (int32 Attempt = 1;; ++Attempt)
		{
			// CreateProcessW may modify the command line.
			FString CommandLine = FString::Printf(TEXT("\"%s\" %s"), WorkerPath, Params);
			if (::CreateProcessW(nullptr, CommandLine.GetCharArray().GetData(), nullptr, nullptr, /*bInheritHandles*/ false,
				NORMAL_PRIORITY_CLASS | CREATE_UNICODE_ENVIRONMENT, EnvironmentBlock.GetData(), WorkingDirectory, &StartupInfo, &ProcessInfo))
			{
				break;
			}

			// Launching many processes at once fails intermittently with these errors.
			const uint32 Error = ::GetLastError();
			if ((Error == ERROR_NOT_ENOUGH_MEMORY || Error == ERROR_OUTOFMEMORY) && Attempt < 10)
			{
				FPlatformProcess::Sleep(0.1f * Attempt);
				continue;
			}

			UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
				"Failed to launch '{WorkerPath}' with error {Error} after {Attempts} attempts.", WorkerPath, Error, Attempt);
			return FProcHandle();
		}
		::CloseHandle(ProcessInfo.hThread);
		return FProcHandle(ProcessInfo.hProcess);
	}
#endif

	const bool bLaunchDetached = false;
	const bool bLaunchHidden = false;
	const bool bLaunchReallyHidden = false;
	const int PriorityModifier = 0;
	return FPlatformProcess::CreateProc(
		WorkerPath,
		Params,
		bLaunchDetached,
		bLaunchHidden,
		bLaunchReallyHidden,
		nullptr,
		PriorityModifier,
		WorkingDirectory,
		nullptr,
		nullptr);
}

/**
 * This implements a simple local build worker executor which spawns all jobs
 * as local processes. This is intentionally as simple as possible and
 * everything is synchronous. This is not meant to be used in production,
 * and is perhaps primarily useful as a debugging aid.
 */
class FLocalBuildWorkerExecutor final : public IBuildWorkerExecutor
{
public:
	FLocalBuildWorkerExecutor()
	{
		// Delete previous local execution state from the primary process.
		if (GetMultiprocessId() == 0)
		{
			TStringBuilder<256> DeleteRoot(InPlace, SandboxRoot, '.', FGuid::NewGuid());
			if (IFileManager::Get().DirectoryExists(*SandboxRoot))
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Display, "Deleting existing local execution state from '{SandboxRoot}'.", *SandboxRoot);
				IFileManager::Get().Move(*DeleteRoot, *SandboxRoot);
				IFileManager::Get().DeleteDirectory(*DeleteRoot, /*bRequireExists*/ false, /*bTree*/ true);
			}
		}

		IModularFeatures::Get().RegisterModularFeature(IBuildWorkerExecutor::FeatureName, this);
	}

	~FLocalBuildWorkerExecutor() final
	{
		IModularFeatures::Get().UnregisterModularFeature(IBuildWorkerExecutor::FeatureName, this);
	}

	void AddWorker(TNotNull<const FBuildWorker*> Worker) final
	{
		if (Algo::Find(GetHostPlatforms(), Worker->GetHostPlatform()))
		{
			TUniqueLock Lock(FunctionWorkersMutex);
			Worker->IterateFunctions([this, Worker](FUtf8StringView Name, const FGuid& Version)
			{
				FunctionWorkers.Emplace(MakeTuple(FUtf8SharedString(Name), Version), Worker);
			});
		}
	}

	void RemoveWorker(TNotNull<const FBuildWorker*> Worker) final
	{
		if (Algo::Find(GetHostPlatforms(), Worker->GetHostPlatform()))
		{
			TUniqueLock Lock(FunctionWorkersMutex);
			Worker->IterateFunctions([this, Worker](FUtf8StringView Name, const FGuid& Version)
			{
				FunctionWorkers.Remove(MakeTuple(FUtf8SharedString(Name), Version), Worker);
			});
		}
	}

	[[nodiscard]] const FBuildWorker* FindWorker(const FBuildAction& Action) const
	{
		const TTuple<FUtf8SharedString, FGuid> Key(Action.GetFunction(), Action.GetFunctionVersion());
		TSharedLock Lock(FunctionWorkersMutex);
		for (auto It = FunctionWorkers.CreateConstKeyIterator(Key); It; ++It)
		{
			if (It.Value()->GetBuildSystemVersion() == Action.GetBuildSystemVersion())
			{
				return It.Value();
			}
		}
		return nullptr;
	}

	void Build(
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete) final
	{
		const FBuildWorker* WorkerPtr = FindWorker(Action);
		if (!WorkerPtr)
		{
			return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
		}
		const FBuildWorker& Worker = *WorkerPtr;

		// Review build action inputs to determine if they need to be materialized/propagated
		// (right now, they always will be)

		TArray<FUtf8StringView> MissingInputs;

		Action.IterateInputs([&Inputs, &MissingInputs](FUtf8StringView Key, const FIoHash& RawHash, uint64 RawSize)
		{
			if (Inputs.IsNull() || Inputs.Get().FindInput(Key).IsNull())
			{
				MissingInputs.Emplace(Key);
			}
		});

		if (!MissingInputs.IsEmpty())
		{
			// Report missing inputs
			return OnComplete({Action.GetKey(), {}, MissingInputs, EStatus::Ok});
		}

		// This path will execute the build action synchronously in a scratch directory
		//
		// At this stage, all inputs are available in process
		//
		// Currently no cleanup whatsoever is performed, so inputs/outputs can be inspected
		// this could be problematic for large runs so we should probably add support for
		// configurable cleanup policies

		TStringBuilder<256> WorkerPath;
		if (!ManifestWorker(Worker, WorkerPath))
		{
			return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
		}
		FPathViews::Append(WorkerPath, Worker.GetPath());

		// Create a scratch directory for the build at {SandboxRoot}/Builds/######/####.
		TStringBuilder<256> BuildRoot;
		{
			static std::atomic<int32> SerialNo = 0;
			const int32 BuildSerialNo = ++SerialNo;
			TStringBuilder<8> OuterDir, InnerDir;
			OuterDir.Appendf(TEXT("%02d%04d"), GetMultiprocessId(), BuildSerialNo / 10000);
			InnerDir.Appendf(TEXT("%04d"), BuildSerialNo % 10000);
			FPathViews::Append(BuildRoot, SandboxRoot, TEXTVIEW("Builds"), OuterDir, InnerDir);
		}

		// Manifest inputs under the build root.
		if (!Inputs.IsNull())
		{
			std::atomic<bool> bOk = true;
			Inputs.Get().IterateInputs([&BuildRoot, &Action, &Worker, &bOk](FUtf8StringView Key, const FCompressedBuffer& Buffer)
			{
				TStringBuilder<256> Path;
				FPathViews::Append(Path, BuildRoot, TEXT("Inputs"), FIoHash(Buffer.GetRawHash()));
				if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_Silent)})
				{
					Buffer.Save(*Ar);
				}
				else
				{
					UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
						"Failed to open '{Path}' to write input for build worker {WorkerName} for '{Name}'.",
						Path, Worker.GetName(), Action.GetName());
					bOk = false;
				}
			});
			if (!bOk)
			{
				return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
			}
		}

		// Manifest the action under the build root.
		{
			TStringBuilder<256> Path;
			FPathViews::Append(Path, BuildRoot, TEXT("Build.action"));
			if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_Silent)})
			{
				FCbWriter Writer;
				Action.Save(Writer);
				Writer.Save(*Ar);
			}
			else
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
					"Failed to open '{Path}' to write action for build worker {WorkerName} for '{Name}'.",
					Path, Worker.GetName(), Action.GetName());
				return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
			}
		}

		// Launch the worker process and wait for it to complete.

		// Paths in the worker environment are relative to the directory containing the worker executable.
		TMap<FString, FString> Environment;
		Worker.IterateEnvironment([&Environment, &WorkerPath](FUtf8StringView Name, FUtf8StringView Value)
		{
			FString EnvironmentValue(Value);
			if (EnvironmentValue.StartsWith(TEXT(".")))
			{
				EnvironmentValue = FPaths::ConvertRelativePathToFull(FString(FPathViews::GetPath(WorkerPath)) / EnvironmentValue);
				FPaths::MakePlatformFilename(EnvironmentValue);
			}
			Environment.Emplace(FString(Name), MoveTemp(EnvironmentValue));
		});

		FProcHandle ProcHandle = CreateWorkerProc(*WorkerPath, TEXT("-Build=Build.action"), *BuildRoot, Environment);
		if (!ProcHandle.IsValid())
		{
			UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
				"Failed to launch worker {WorkerName} for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
				Worker.GetName(), Action.GetName(), BuildRoot, WorkerPath);
			return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
		}

		FPlatformProcess::WaitForProc(ProcHandle);

		int32 ExitCode = -1;
		const bool bHasExitCode = FPlatformProcess::GetProcReturnCode(ProcHandle, &ExitCode);
		FPlatformProcess::CloseProc(ProcHandle);
		if (!bHasExitCode || ExitCode != 0)
		{
			UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
				"Worker {WorkerName} exited with code {ExitCode} for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
				Worker.GetName(), ExitCode, Action.GetName(), BuildRoot, WorkerPath);
			return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
		}

		// Load the output object from the build root.
		FOptionalBuildOutput RemoteBuildOutput;
		{
			TStringBuilder<256> Path;
			FPathViews::Append(Path, BuildRoot, TEXT("Build.output"));
			if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)})
			{
				FCbObject BuildOutput = LoadCompactBinary(*Ar).AsObject();
				if (Ar->IsError())
				{
					UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
						"Worker {WorkerName} build output '{Path}' is not valid compact binary for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
						Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath);
					return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
				}
				RemoteBuildOutput = FBuildOutput::Load(Action.GetName(), Action.GetFunction(), BuildOutput);
			}
			if (RemoteBuildOutput.IsNull())
			{
				UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
					"Worker {WorkerName} is missing build output '{Path}' for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
					Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath);
				return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
			}
		}

		// Load the output values from the build root.
		FBuildOutputBuilder OutputBuilder = BuildSystem.CreateOutput(Action.GetName(), Action.GetFunction());
		for (const FValueWithId& Value : RemoteBuildOutput.Get().GetValues())
		{
			if (EnumHasAnyFlags(Policy.GetValuePolicy(Value.GetId()), EBuildPolicy::SkipData))
			{
				OutputBuilder.AddValue(Value.GetId(), Value);
			}
			else
			{
				FCompressedBuffer OutputData;

				TStringBuilder<128> Path;
				FPathViews::Append(Path, BuildRoot, TEXT("Outputs"), FIoHash(Value.GetRawHash()));
				if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent)})
				{
					OutputData = FCompressedBuffer::Load(*Ar);
				}

				if (OutputData.IsNull())
				{
					UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
						"Worker {WorkerName} is missing build output data '{Path}' for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'.",
						Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath);
					return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
				}

				if (OutputData.GetRawHash() != Value.GetRawHash() || OutputData.GetRawSize() != Value.GetRawSize())
				{
					UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Warning,
						"Worker {WorkerName} has mismatched build output data at '{Path}' for '{Name}' at '{BuildRoot}' with worker '{WorkerPath}'. "
						"Expected hash {ExpectedHash} and size {ExpectedSize}. "
						"Received hash {ReceivedHash} and size {ReceivedSize}.",
						Worker.GetName(), Path, Action.GetName(), BuildRoot, WorkerPath,
						Value.GetRawHash(), Value.GetRawSize(),
						OutputData.GetRawHash(), OutputData.GetRawSize());
					return OnComplete({Action.GetKey(), {}, {}, EStatus::Error});
				}

				OutputBuilder.AddValue(Value.GetId(), FValue(MoveTemp(OutputData)));
			}
		}

		FBuildOutput BuildOutput = OutputBuilder.Build();
		return OnComplete({Action.GetKey(), BuildOutput, {}, EStatus::Ok});
	}

	[[nodiscard]] bool ManifestWorker(const FBuildWorker& Worker, FStringBuilderBase& OutPath)
	{
		OutPath.Reset();
		FPathViews::Append(OutPath, SandboxRoot, TEXTVIEW("Workers"), Worker.GetKey().Hash);

		// Return if a worker exists with this worker hash.
		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.DirectoryExists(*OutPath))
		{
			return true;
		}

		// Allow the first thread in this process to manifest the worker and have the others wait.
		// Multiple processes may race to rename their temporary directory.
		bool bWaitForManifest = false;
		FManifestWorkerState* State;
		{
			TUniqueLock Lock(ManifestingWorkersMutex);
			TUniquePtr<FManifestWorkerState>& StatePtr = ManifestingWorkers.FindOrAdd(Worker.GetKey());
			if (StatePtr)
			{
				bWaitForManifest = true;
			}
			else
			{
				StatePtr = MakeUnique<FManifestWorkerState>();
			}
			State = StatePtr.Get();
			++State->RefCount;
		}
		ON_SCOPE_EXIT
		{
			TUniqueLock Lock(ManifestingWorkersMutex);
			if (--State->RefCount == 0)
			{
				ManifestingWorkers.Remove(Worker.GetKey());
			}
		};
		if (bWaitForManifest)
		{
			State->ReadyEvent.Wait();
			return State->bOk;
		}

		UE_LOGFMT(LogDerivedDataBuildLocalExecutor, Display,
			"Manifesting build worker {WorkerName} in '{WorkerPath}'...", Worker.GetName(), OutPath);
		State->bOk = Worker.Extract(OutPath);
		State->ReadyEvent.Notify();
		return State->bOk;
	}

	TConstArrayView<FUtf8StringView> GetHostPlatforms() const final
	{
		static constexpr FUtf8StringView HostPlatforms[]{UTF8TEXTVIEW("Win64")};
		return HostPlatforms;
	}

	void DumpStats()
	{
	}

private:
	struct FManifestWorkerState
	{
		int32 RefCount = 0;
		bool bOk = false;
		FManualResetEvent ReadyEvent;
	};

	FString SandboxRoot = FPaths::EngineSavedDir() / TEXT("LocalExec");
	TMap<FBuildWorkerKey, TUniquePtr<FManifestWorkerState>> ManifestingWorkers;
	FMutex ManifestingWorkersMutex;
	TMultiMap<TTuple<FUtf8SharedString, FGuid>, const FBuildWorker*> FunctionWorkers;
	mutable FSharedMutex FunctionWorkersMutex;
};

} // UE::DerivedData

TOptional<UE::DerivedData::FLocalBuildWorkerExecutor> GLocalBuildWorkerExecutor;

void InitDerivedDataBuildLocalExecutor()
{
	if (!GLocalBuildWorkerExecutor.IsSet())
	{
		GLocalBuildWorkerExecutor.Emplace();
	}
}

void DumpDerivedDataBuildLocalExecutorStats()
{
	static bool bHasRun = false;
	if (GLocalBuildWorkerExecutor.IsSet() && !bHasRun)
	{
		bHasRun = true;
		GLocalBuildWorkerExecutor->DumpStats();
	}
}
