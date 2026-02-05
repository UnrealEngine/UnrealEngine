// Copyright Epic Games, Inc. All Rights Reserved.

#include "TargetReceiptBuildWorker.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "Async/TaskGraphInterfaces.h"
#include "Compression/CompressedBuffer.h"
#include "Compression/OodleDataCompression.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "DerivedDataBuildWorker.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "HAL/Platform.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IO/IoHash.h"
#include "Logging/StructuredLog.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "TargetReceipt.h"
#include "Templates/Tuple.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogTargetReceiptBuildWorker, Log, All);

class FTargetReceiptBuildWorkerLoader
{
	// This needs to match the version exported in DerivedDataBuildWorker.Build.cs.
	inline static const FGuid WorkerReceiptVersion{TEXT("dab5352e-a5a7-4793-a7a3-1d4acad6aff2")};

public:
	bool Load(FStringView TargetReceiptFilePath);
	void AbortLoad();

	UE::DerivedData::FBuildWorker Build(UE::DerivedData::FBuildWorkerBuilder& Builder) const;

private:
	bool TryAddExecutablePath(FStringView WidePath);

	/**
	 * Encapsulates a path used by the worker that has both a local and remote representation.
	 */
	struct FWorkerPath
	{
		explicit FWorkerPath(FUtf8StringView InLocalPathRoot, FUtf8StringView InLocalPathSuffix, FUtf8StringView InRemotePathRoot = {}, FUtf8StringView InRemotePathSuffix = {});

		FUtf8String LocalPath;
		FUtf8String RemotePath;
	};

	FUtf8String Name;
	FUtf8String Platform;
	FGuid BuildSystemVersion;
	TArray<TTuple<FUtf8String, FGuid>> FunctionVersions;
	using FWorkerPathMeta = TTuple<FIoHash, uint64>;
	TArray<FWorkerPathMeta> ExecutableMeta;
	TArray<FWorkerPath> ExecutablePaths;
	TMap<FUtf8String, FUtf8String> EnvironmentVariables;
	std::atomic<bool> bAbortRequested = false;
};

FTargetReceiptBuildWorkerLoader::FWorkerPath::FWorkerPath(FUtf8StringView InLocalPathRoot, FUtf8StringView InLocalPathSuffix, FUtf8StringView InRemotePathRoot, FUtf8StringView InRemotePathSuffix)
{
	TUtf8StringBuilder<128> PathBuilder;
	FPathViews::Append(PathBuilder, InLocalPathRoot, InLocalPathSuffix);
	LocalPath = PathBuilder;

	PathBuilder.Reset();
	FPathViews::Append(PathBuilder,
		InRemotePathRoot.IsEmpty() ? InLocalPathRoot : InRemotePathRoot,
		InRemotePathSuffix.IsEmpty() ? InLocalPathSuffix : InRemotePathSuffix);
	RemotePath = PathBuilder;
}

#if WITH_EDITOR
class FTargetReceiptBuildWorkerFactory final : public UE::DerivedData::IBuildWorkerFactory
{
public:
	explicit FTargetReceiptBuildWorkerFactory(FStringView TargetReceiptFilePath);

	~FTargetReceiptBuildWorkerFactory()
	{
		Loader.AbortLoad();
		if (LoadTargetReceiptTask.IsValid())
		{
			LoadTargetReceiptTask->Wait();
		}

		if (bRegistered)
		{
			IModularFeatures::Get().UnregisterModularFeature(UE::DerivedData::IBuildWorkerFactory::FeatureName, this);
		}
	}

	void LoadAndRegister(FStringView TargetReceiptFilePath)
	{
		if (Loader.Load(TargetReceiptFilePath))
		{
			check(!bRegistered);
			bRegistered = true;
			IModularFeatures::Get().RegisterModularFeature(UE::DerivedData::IBuildWorkerFactory::FeatureName, this);
		}
	}

	TOptional<UE::DerivedData::FBuildWorker> Build(UE::DerivedData::FBuildWorkerBuilder& Builder) final
	{
		return Loader.Build(Builder);
	}

private:
	FGraphEventRef LoadTargetReceiptTask;
	FTargetReceiptBuildWorkerLoader Loader;
	bool bRegistered = false;
};

class FPopulateWorkerFromTargetReceiptTask
{
public:
	explicit FPopulateWorkerFromTargetReceiptTask(FStringView InTargetReceiptFilePath, FTargetReceiptBuildWorkerFactory* InFactory)
		: TargetReceiptFilePath(InTargetReceiptFilePath)
		, Factory(InFactory)
	{
	}

	inline TStatId GetStatId() const { RETURN_QUICK_DECLARE_CYCLE_STAT(FPopulateWorkerFromTargetReceiptTask, STATGROUP_TaskGraphTasks); }
	constexpr ENamedThreads::Type GetDesiredThread() { return ENamedThreads::Type::AnyThread; }
	constexpr static ESubsequentsMode::Type GetSubsequentsMode() { return ESubsequentsMode::FireAndForget; }

	void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
	{
		Factory->LoadAndRegister(TargetReceiptFilePath);
	}

private:
	const FString TargetReceiptFilePath;
	FTargetReceiptBuildWorkerFactory* Factory;
};

FTargetReceiptBuildWorkerFactory::FTargetReceiptBuildWorkerFactory(FStringView TargetReceiptFilePath)
{
	LoadTargetReceiptTask = TGraphTask<FPopulateWorkerFromTargetReceiptTask>::CreateTask().ConstructAndDispatchWhenReady(TargetReceiptFilePath, this);
}
#endif // WITH_EDITOR

FTargetReceiptBuildWorker::FTargetReceiptBuildWorker(FStringView TargetReceiptFilePath)
{
#if WITH_EDITOR
	Factory = MakePimpl<FTargetReceiptBuildWorkerFactory>(TargetReceiptFilePath);
#endif
}

FTargetReceiptBuildWorker::~FTargetReceiptBuildWorker() = default;

bool FTargetReceiptBuildWorkerLoader::TryAddExecutablePath(FStringView WidePath)
{
	TUtf8StringBuilder<256> Path(InPlace, WidePath);

	if (Path.ToView().IsEmpty())
	{
		UE_LOGF(LogTargetReceiptBuildWorker, Warning, "Empty executable path encountered while populating worker '%s': '%s'", *Name, *Path);
		return false;
	}

	if (!Path.ToView().StartsWith(ANSITEXTVIEW("$(")))
	{
		UE_LOGF(LogTargetReceiptBuildWorker, Warning, "Absolute or unprefixed executable path variable encountered while populating worker '%s': '%s'", *Name, *Path);
		return false;
	}

	int32 EndVariableIndex = Path.ToView().Find(ANSITEXTVIEW(")"));
	if (EndVariableIndex == INDEX_NONE)
	{
		UE_LOGF(LogTargetReceiptBuildWorker, Warning, "Malformed executable path variable encountered while populating worker '%s': '%s'", *Name, *Path);
		return false;
	}

	FUtf8StringView PrefixVariable = Path.ToView().Mid(2, EndVariableIndex - 2);
	if (PrefixVariable == ANSITEXTVIEW("EngineDir"))
	{
		ExecutablePaths.Emplace(FUtf8String(FPaths::EngineDir()), Path.ToView().RightChop(EndVariableIndex + 2), ANSITEXTVIEW("Engine"));
	}
	else if (PrefixVariable == ANSITEXTVIEW("ProjectDir"))
	{
		FString ProjectDir = FPaths::ProjectDir();
		FString RelativeProjectDir = FPaths::ConvertRelativePathToFull(ProjectDir);
		FString RootDir = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
		if (FPaths::MakePathRelativeTo(RelativeProjectDir, *RootDir))
		{
			ExecutablePaths.Emplace(FUtf8String(ProjectDir), Path.ToView().RightChop(EndVariableIndex + 2), WriteToUtf8String<64>(RelativeProjectDir));
		}
		else
		{
			ExecutablePaths.Emplace(FUtf8String(ProjectDir), Path.ToView().RightChop(EndVariableIndex + 2), ANSITEXTVIEW("Project"));
		}
	}
	else
	{
		FString TempVariableName(PrefixVariable);
		FString EnvironmentVariableValue = FPlatformMisc::GetEnvironmentVariable(*TempVariableName);
		if (EnvironmentVariableValue.IsEmpty())
		{
			UE_LOGF(LogTargetReceiptBuildWorker, Warning, "Unknown executable path variable encountered while populating worker '%s': '%ls'", *Name, *TempVariableName);
			return false;
		}
		ExecutablePaths.Emplace(FUtf8String(EnvironmentVariableValue), Path.ToView().RightChop(EndVariableIndex + 2), PrefixVariable);
		// By having a dependency that starts with an environment variable, we implicitly create an environment variable to be remoted.
		// The variable will have the same name as the variable we used, and its value will be a path relative to the platform specific binaries directory with the same name as the variable.
		EnvironmentVariables.FindOrAdd(FUtf8String(PrefixVariable), FUtf8String(ANSITEXTVIEW("..\\..\\..\\")) + PrefixVariable);
	}

	return true;
}

bool FTargetReceiptBuildWorkerLoader::Load(FStringView TargetReceiptFilePath)
{
	IFileManager& FileManager = IFileManager::Get();
	FString FinalTargetReceiptFilePath;
	FString FinalPublishedVersionFilePath;
	FString FinalGeneratedVersionFilePath;
	const FStringView EngineDirPrefix = TEXTVIEW("$(EngineDir)");
	const FStringView ProjectDirPrefix = TEXTVIEW("$(ProjectDir)");
	if (TargetReceiptFilePath.StartsWith(ProjectDirPrefix))
	{
		const FStringView TargetReceiptSuffix = TargetReceiptFilePath.RightChop(ProjectDirPrefix.Len());
		FinalTargetReceiptFilePath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() + TargetReceiptSuffix);
		FinalPublishedVersionFilePath = FinalTargetReceiptFilePath + TEXT(".BuildVersion");
		FinalGeneratedVersionFilePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GeneratedWorkerBuildVersions")) + TargetReceiptSuffix + TEXT(".BuildVersion"));
	}
	else if (TargetReceiptFilePath.StartsWith(EngineDirPrefix))
	{
		// Target receipts declared to be in the engine directory may end up in the project directory if they were compiled
		// with a uproject file on the commandline.  For this reason we allow for the possibility that the target receipt path
		// can be tried with both the true engine directory or the engine directory treated as the project directory.
		// Pick whichever is newer (more recently modified).
		const FStringView TargetReceiptSuffix = TargetReceiptFilePath.RightChop(EngineDirPrefix.Len());
		FString ReceiptEnginePath = FPaths::EngineDir() + TargetReceiptSuffix;
		FString ReceiptProjectPath = FPaths::ProjectDir() + TargetReceiptSuffix;
		FDateTime ReceiptEngineTimeStamp;
		FDateTime ReceiptProjectTimeStamp;
		FileManager.GetTimeStampPair(*ReceiptEnginePath, *ReceiptProjectPath, ReceiptEngineTimeStamp, ReceiptProjectTimeStamp);
		if (ReceiptProjectTimeStamp > ReceiptEngineTimeStamp)
		{
			FinalTargetReceiptFilePath = FPaths::ConvertRelativePathToFull(ReceiptProjectPath);
			FinalPublishedVersionFilePath = FinalTargetReceiptFilePath + TEXT(".BuildVersion");
			FinalGeneratedVersionFilePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GeneratedWorkerBuildVersions")) + TargetReceiptSuffix + TEXT(".BuildVersion"));
		}
		else
		{
			FinalTargetReceiptFilePath = FPaths::ConvertRelativePathToFull(ReceiptEnginePath);
			FinalPublishedVersionFilePath = FinalTargetReceiptFilePath + TEXT(".BuildVersion");
			FinalGeneratedVersionFilePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineSavedDir(), TEXT("GeneratedWorkerBuildVersions")) + TargetReceiptSuffix + TEXT(".BuildVersion"));
		}
	}
	else
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning, "Unknown prefix for target receipt path: '{TargetReceipt}'", TargetReceiptFilePath);
		return false;
	}
	
	if (!FPaths::FileExists(FinalTargetReceiptFilePath))
	{
		// This case should return without emitting a warning.
		return false;
	}

	FTargetReceipt TargetReceipt;
	if (!TargetReceipt.Read(FinalTargetReceiptFilePath, false))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning, "Target receipt failed to parse: '{TargetReceipt}'", TargetReceiptFilePath);
		return false;
	}

	if (bAbortRequested.load(std::memory_order_relaxed))
	{
		return false;
	}

	Name = FUtf8String(TargetReceipt.TargetName);
	Platform = FUtf8String(TargetReceipt.Platform);
	if (!TryAddExecutablePath(TargetReceipt.Launch))
	{
		return false;
	}

	FGuid ReceiptInlineBuildSystemVersion;
	TArray<TPair<FUtf8String, FGuid>> ReceiptInlineFunctionVersions;
	bool bUsableBuildWorker = false;
	for (const FReceiptProperty& Property : TargetReceipt.AdditionalProperties)
	{
		if (Property.Name == TEXT("DerivedDataBuildWorkerReceiptVersion"))
		{
			bUsableBuildWorker = FGuid(Property.Value) == WorkerReceiptVersion;
		}
		else if (Property.Name == TEXT("DerivedDataBuildWorkerBuildSystemVersion"))
		{
			if (!FGuid::Parse(Property.Value, ReceiptInlineBuildSystemVersion))
			{
				UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Target receipt contains inline build system version guid that could not be parsed: '%s'"), *Property.Value);
				return false;
			}
		}
		else if (Property.Name == TEXT("DerivedDataBuildWorkerFunctionVersion"))
		{
			TArray<FString> FunctionComponents;
			if (2 != Property.Value.ParseIntoArray(FunctionComponents, TEXT(":")))
			{
				UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Target receipt contains inline function version declaration that could not be parsed: '%s'"), *Property.Value);
				return false;
			}

			FGuid VersionGuid;
			if (!FGuid::Parse(FunctionComponents[1], VersionGuid))
			{
				UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Target receipt contains inline function version guid that could not be parsed: '%s'"), *Property.Value);
				return false;
			}

			ReceiptInlineFunctionVersions.Emplace(FunctionComponents[0], MoveTemp(VersionGuid));
		}
		else if (Property.Name == TEXT("UnstagedRuntimeDependency"))
		{
			if (!TryAddExecutablePath(Property.Value))
			{
				UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Target receipt referenced an unstaged dependency that was not usable: '%s'"), *Property.Value);
				return false;
			}
		}
	}

	if (!bUsableBuildWorker)
	{
		return false;
	}

	for (const FBuildProduct& BuildProduct : TargetReceipt.BuildProducts)
	{
		if (BuildProduct.Type == TEXTVIEW("SymbolFile") ||
			BuildProduct.Path == TargetReceipt.Launch)
		{
			continue;
		}
		if (!TryAddExecutablePath(BuildProduct.Path))
		{
			UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Target receipt referenced a build product that was not usable: '%s'"), *BuildProduct.Path);
			return false;
		}
	}

	for (const FRuntimeDependency& RuntimeDependency : TargetReceipt.RuntimeDependencies)
	{
		if (RuntimeDependency.Path.EndsWith(TEXT(".uproject")))
		{
			// uproject files are not needed for build workers
			continue;
		}
		if (!TryAddExecutablePath(RuntimeDependency.Path))
		{
			UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Target receipt referenced a runtime dependency that was not usable: '%s'"), *RuntimeDependency.Path);
			return false;
		}
	}
	
	if (bAbortRequested.load(std::memory_order_relaxed))
	{
		return false;
	}

	// Build a sorted list of unique paths because the target receipt may reference the same file in multiple places.
	// Skip the first path because it is assumed elsewhere to be the launch path.
	Algo::SortBy(MakeArrayView(ExecutablePaths).RightChop(1), &FWorkerPath::LocalPath);
	const int32 KeepPaths = Algo::UniqueBy(ExecutablePaths, &FWorkerPath::LocalPath);
	ExecutablePaths.RemoveAt(KeepPaths, ExecutablePaths.Num() - KeepPaths, EAllowShrinking::No);

	// Open executable files to check for existence and gather hash info for them
	int32 MetaIndex = 0;
	ExecutableMeta.AddDefaulted(ExecutablePaths.Num());
	// Consider the receipt file when computing newest executable modification time
	FDateTime NewestExecutableModificationTime = FileManager.GetTimeStamp(*FinalTargetReceiptFilePath);
	for (const FWorkerPath& ExecutablePath : ExecutablePaths)
	{
		FWorkerPathMeta& Meta = ExecutableMeta[MetaIndex];

		TStringBuilder<256> LocalExecutablePath(InPlace, ExecutablePath.LocalPath);

		if (TUniquePtr<FArchive> Ar{FileManager.CreateFileReader(*LocalExecutablePath, FILEREAD_Silent)})
		{
			FDateTime ModificationTime = FileManager.GetTimeStamp(*LocalExecutablePath);
			if (ModificationTime > NewestExecutableModificationTime)
			{
				NewestExecutableModificationTime = ModificationTime;
			}
			const int64 TotalSize = Ar->TotalSize();
			FUniqueBuffer MutableBuffer = FUniqueBuffer::Alloc(uint64(TotalSize));
			Ar->Serialize(MutableBuffer.GetData(), TotalSize);
			Meta.Key = FIoHash::HashBuffer(MutableBuffer.GetView());
			Meta.Value = uint64(TotalSize);
			Ar->Close();
		}
		else
		{
			UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Executable file not present: '%s'"), *LocalExecutablePath);
			return false;
		}
		++MetaIndex;
	}

	if (ReceiptInlineBuildSystemVersion.IsValid())
	{
		// Accept version information declared inline in the target receipt.
		BuildSystemVersion = MoveTemp(ReceiptInlineBuildSystemVersion);
		FunctionVersions = MoveTemp(ReceiptInlineFunctionVersions);
	}
	else
	{
		// Gather system and function version information from the process
		FString VersionFilePath;
		FCbObject VersionObject;
		if (FPaths::FileExists(FinalPublishedVersionFilePath))
		{
			VersionFilePath = FinalPublishedVersionFilePath;

			if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(*FinalPublishedVersionFilePath, FILEREAD_Silent)})
			{
				*Ar << VersionObject;
			}
			else
			{
				UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Could not read published version file: '%s'"), *TargetReceipt.Launch);
				return false;
			}
		}
		else
		{
			VersionFilePath = FinalGeneratedVersionFilePath;

			if (TargetReceipt.Platform != FPlatformProcess::GetBinariesSubdirectory())
			{
				UE_LOG(LogTargetReceiptBuildWorker, Log, TEXT("Target lacked published version information and isn't made for the current platform: '%s'"), *TargetReceipt.Launch);
				return false;
			}

			FDateTime VersionFileModificationTime = FileManager.GetTimeStamp(*FinalGeneratedVersionFilePath);
			if (VersionFileModificationTime < NewestExecutableModificationTime)
			{
				FString CommandLine = TEXT("-Version=\"") + FinalGeneratedVersionFilePath + TEXT("\"");
				FProcHandle WorkerProcHandle = FPlatformProcess::CreateProc(*FPaths::ConvertRelativePathToFull(FString(ExecutablePaths[0].LocalPath)), *CommandLine, true, true, true, nullptr, 0, nullptr, nullptr);
				if (!WorkerProcHandle.IsValid())
				{
					UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Failed to launch worker: '%s'"), *TargetReceipt.Launch);
					return false;
				}

				uint64 WorkerStartTime = FPlatformTime::Cycles64();
				while (FPlatformProcess::IsProcRunning(WorkerProcHandle))
				{
					FPlatformProcess::Sleep(0.1f);
					if (bAbortRequested.load(std::memory_order_relaxed) || (FPlatformTime::ToSeconds64(FPlatformTime::Cycles64()-WorkerStartTime) > 10))
					{
						UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Aborted launch of worker: '%s'"), *TargetReceipt.Launch);
						FPlatformProcess::TerminateProc(WorkerProcHandle, true);
						FPlatformProcess::CloseProc(WorkerProcHandle);
						return false;
					}
				}

				FPlatformProcess::CloseProc(WorkerProcHandle);

				if (!FPaths::FileExists(FinalGeneratedVersionFilePath) || (FileManager.GetTimeStamp(*FinalGeneratedVersionFilePath) < NewestExecutableModificationTime))
				{
					UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Worker did not produce version file: '%s'"), *TargetReceipt.Launch);
					return false;
				}
			}

			if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(*FinalGeneratedVersionFilePath, FILEREAD_Silent)})
			{
				*Ar << VersionObject;
			}
			else
			{
				UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Worker did not produce readable version file: '%s'"), *TargetReceipt.Launch);
				return false;
			}
		}

		BuildSystemVersion = VersionObject["BuildSystemVersion"].AsUuid();
		if (!BuildSystemVersion.IsValid())
		{
			UE_LOG(LogTargetReceiptBuildWorker, Warning, TEXT("Invalid build system version in version file: '%s'"), *VersionFilePath);
			return false;
		}

		FCbArrayView FunctionsArrayView = VersionObject["Functions"].AsArrayView();
		for (FCbFieldView FunctionFieldView : FunctionsArrayView)
		{
			FCbObjectView FunctionObjectView = FunctionFieldView.AsObjectView();
			FunctionVersions.Emplace(FunctionObjectView["Name"].AsString(), FunctionObjectView["Version"].AsUuid());
		}
	}

	return true;
}

void FTargetReceiptBuildWorkerLoader::AbortLoad()
{
	bAbortRequested.store(true, std::memory_order_relaxed);
}

class FTargetReceiptBuildWorkerResolver final : public UE::DerivedData::IBuildWorkerResolver
{
public:
	explicit FTargetReceiptBuildWorkerResolver(TMap<FIoHash, FString>&& InHashToPath)
		: HashToPath(MoveTemp(InHashToPath))
	{
	}

	void Resolve(TConstArrayView<FIoHash> RawHashes, UE::DerivedData::IRequestOwner& Owner, UE::DerivedData::FOnBuildWorkerResolved&& OnResolved) final
	{
		TArray<FCompressedBuffer> Files;
		for (const FIoHash& RawHash : RawHashes)
		{
			if (const FString* Path = HashToPath.Find(RawHash))
			{
				if (TUniquePtr<FArchive> Ar{IFileManager::Get().CreateFileReader(**Path, FILEREAD_Silent)})
				{
					const int64 TotalSize = Ar->TotalSize();
					FUniqueBuffer MutableBuffer = FUniqueBuffer::Alloc(uint64(TotalSize));
					Ar->Serialize(MutableBuffer.GetData(), TotalSize);
					if (Ar->Close())
					{
						Files.Emplace(FCompressedBuffer::Compress(
							MutableBuffer.MoveToShared(),
							ECompressedBufferCompressor::NotSet,
							ECompressedBufferCompressionLevel::None));
					}
				}
			}
		}
		OnResolved({Files, Files.Num() == RawHashes.Num() ? UE::DerivedData::EStatus::Ok : UE::DerivedData::EStatus::Error});
	}

private:
	TMap<FIoHash, FString> HashToPath;
};

UE::DerivedData::FBuildWorker FTargetReceiptBuildWorkerLoader::Build(UE::DerivedData::FBuildWorkerBuilder& Builder) const
{
	Builder.SetName(Name);
	Builder.SetPath(ExecutablePaths[0].RemotePath);
	Builder.SetHostPlatform(Platform);

	Builder.SetBuildSystemVersion(BuildSystemVersion);

	for (const TPair<FUtf8String, FGuid>& FunctionVersion : FunctionVersions)
	{
		Builder.AddFunction(FunctionVersion.Key, FunctionVersion.Value);
	}

	for (int32 ExecutableIndex = 0; ExecutableIndex < ExecutablePaths.Num(); ++ExecutableIndex)
	{
		Builder.AddExecutable(ExecutablePaths[ExecutableIndex].RemotePath, ExecutableMeta[ExecutableIndex].Key, ExecutableMeta[ExecutableIndex].Value);
	}

	for (const TPair<FUtf8String, FUtf8String>& EnvironmentVariable : EnvironmentVariables)
	{
		Builder.SetEnvironment(EnvironmentVariable.Key, EnvironmentVariable.Value);
	}

	TMap<FIoHash, FString> HashToPath;
	HashToPath.Reserve(ExecutablePaths.Num());
	for (int32 ExecutableIndex = 0; ExecutableIndex < ExecutablePaths.Num(); ++ExecutableIndex)
	{
		HashToPath.Emplace(ExecutableMeta[ExecutableIndex].Get<FIoHash>(), ExecutablePaths[ExecutableIndex].LocalPath);
	}
	return Builder.Build(MakeUnique<FTargetReceiptBuildWorkerResolver>(MoveTemp(HashToPath)));
}
