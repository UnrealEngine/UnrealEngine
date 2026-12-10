// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TargetReceiptBuildWorker.h"

#include "Algo/Accumulate.h"
#include "Algo/Replace.h"
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "Compression/CompressedBuffer.h"
#include "Compression/OodleDataCompression.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "DerivedDataBuildWorker.h"
#include "DerivedDataBuildWorkerRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMath.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IO/IoHash.h"
#include "Logging/StructuredLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "String/ParseTokens.h"
#include "TargetReceipt.h"
#include "Tasks/Task.h"
#include "Templates/Projection.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogTargetReceiptBuildWorker, Log, All);

class FTargetReceiptBuildWorkerBuilder
{
	// This needs to match the version exported in DerivedDataBuildWorker.Build.cs.
	inline static const FGuid CurrentWorkerReceiptVersion{TEXT("dab5352e-a5a7-4793-a7a3-1d4acad6aff2")};

	// UnrealBuildTool writes the receipt whenever any output of the target changes, which drops this property.
	// A receipt that has this property has not been rewritten since the package with this hash was created.
	inline static const FStringView WorkerPackagePropertyName = TEXTVIEW("DerivedDataBuildWorkerPackage");

	inline static const FStringView WorkerPackageExtension = TEXTVIEW("worker");
	inline static const FStringView WorkerDescriptorExtension = TEXTVIEW("worker-descriptor");

public:
	[[nodiscard]] inline explicit FTargetReceiptBuildWorkerBuilder(FStringView InTargetReceiptPath, const FTargetReceiptBuildWorkerParams& InParams)
		: TargetReceiptPath(InTargetReceiptPath)
		, Params(InParams)
		, RelativeProjectDir([this]
			{
				FString Path = FPaths::ConvertRelativePathToFull(ProjectDir);
				FString RootDir = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
				if (!FPaths::MakePathRelativeTo(Path, *RootDir))
				{
					Path = TEXTVIEW("Project");
				}
				return Path;
			}())
	{
	}

	[[nodiscard]] TOptional<UE::DerivedData::FBuildWorker> Build(UE::DerivedData::IBuildWorkerRegistry& Registry);

private:
	struct FFileMetaData
	{
		UE::FSharedString LocalPath;
		FString RemotePath;
		FSharedBuffer RawData;
		FCompressedBuffer Data;
		bool bExecutable = false;
	};

	[[nodiscard]] bool TryFindTargetReceipt(FStringBuilderBase& OutActiveTargetReceiptPath);

	[[nodiscard]] FFileMetaData* TryAddFile(FStringView Path);

	[[nodiscard]] bool TryLoadFile(FFileMetaData& File);

	[[nodiscard]] bool TryLoadWorkerVersions();

	[[nodiscard]] bool TryStampTargetReceipt(FStringView ActiveTargetReceiptPath, FStringView WorkerPackagePath, const UE::DerivedData::FBuildWorker& Worker);

private:
	const FStringView TargetReceiptPath;
	const FTargetReceiptBuildWorkerParams Params;

	FString Name;
	FString HostPlatform;
	FString TargetReceiptText;
	FGuid BuildSystemVersion;
	TArray<TTuple<FString, FGuid>> Functions;
	TArray<TTuple<FString, uint32>> Transports;
	TMap<UE::FSharedString, FFileMetaData> LocalPathToMetaData;
	TMap<FString, FString> Environment;

	UE::FSharedString LocalLaunchPath;
	FString RemoteLaunchDirectory;

	IFileManager& FileManager = IFileManager::Get();
	const FString EngineDir = FPaths::EngineDir();
	const FString ProjectDir = FPaths::ProjectDir();
	const FString RelativeProjectDir;
	const FStringView EngineDirPrefix = TEXTVIEW("$(EngineDir)");
	const FStringView ProjectDirPrefix = TEXTVIEW("$(ProjectDir)");
};

TOptional<UE::DerivedData::FBuildWorker> FTargetReceiptBuildWorkerBuilder::Build(UE::DerivedData::IBuildWorkerRegistry& Registry)
{
	const double StartTime = FPlatformTime::Seconds();

	TStringBuilder<256> ActiveTargetReceiptPath;
	if (!TryFindTargetReceipt(ActiveTargetReceiptPath))
	{
		return {};
	}

	// The package beside the receipt is the only one that the receipt is stamped with.
	const bool bIsDefaultWorkerPackagePath = Params.WorkerPackagePath.IsEmpty();
	const FString WorkerPackagePath = bIsDefaultWorkerPackagePath
		? FPathViews::ChangeExtension(ActiveTargetReceiptPath, WorkerPackageExtension)
		: FPaths::ConvertRelativePathToFull(FString(Params.WorkerPackagePath));

	if (!FileManager.FileExists(*ActiveTargetReceiptPath))
	{
		const FString ExistingPackagePath = bIsDefaultWorkerPackagePath && !FileManager.FileExists(*WorkerPackagePath)
			? FPathViews::ChangeExtension(ActiveTargetReceiptPath, WorkerDescriptorExtension)
			: WorkerPackagePath;
		if (TOptional<UE::DerivedData::FBuildWorker> Worker = Registry.LoadWorker(ExistingPackagePath))
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose,
				"Target receipt does not exist at '{ActiveTargetReceipt}'. "
				"Using existing build worker package at '{Path}' for '{TargetReceipt}'.",
				ActiveTargetReceiptPath, ExistingPackagePath, TargetReceiptPath);
			return Worker;
		}
		return {};
	}

	UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose, "Using target receipt '{TargetReceipt}'", ActiveTargetReceiptPath);

	FTargetReceipt TargetReceipt;
	if (!FFileHelper::LoadFileToString(TargetReceiptText, *ActiveTargetReceiptPath) ||
		!TargetReceipt.Read(FString(ActiveTargetReceiptPath), /*bExpandVariables*/ false))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning, "Failed to parse target receipt '{TargetReceipt}'", TargetReceiptPath);
		return {};
	}

	if (Params.ShouldAbort && Params.ShouldAbort())
	{
		return {};
	}

	// Store the name and platform early to allow their use during loading and logging.
	Name = TargetReceipt.TargetName;
	HostPlatform = TargetReceipt.Platform;

	FGuid BuildWorkerReceiptVersion;
	FString WorkerPackageStamp;

	for (const FReceiptProperty& Property : TargetReceipt.AdditionalProperties)
	{
		if (Property.Name == TEXTVIEW("DerivedDataBuildWorkerReceiptVersion"))
		{
			if (!FGuid::Parse(Property.Value, BuildWorkerReceiptVersion))
			{
				UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
					"Invalid build worker receipt version '{Version}' in target receipt for '{Name}' at path '{TargetReceipt}'.",
					Property.Value, Name, TargetReceiptPath);
				return {};
			}
		}
		else if (Property.Name == WorkerPackagePropertyName)
		{
			WorkerPackageStamp = Property.Value;
		}
	}

	if (BuildWorkerReceiptVersion != CurrentWorkerReceiptVersion)
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose,
			"Ignoring target with no build worker receipt version for '{Name}' at path '{TargetReceipt}'...", Name, TargetReceiptPath);
		return {};
	}

	if (!WorkerPackageStamp.IsEmpty() && !Params.bAlwaysBuild)
	{
		if (TOptional<UE::DerivedData::FBuildWorker> Worker = Registry.LoadWorker(WorkerPackagePath))
		{
			if (WorkerPackageStamp.Equals(LexToString(Worker->GetKey().Hash), ESearchCase::IgnoreCase))
			{
				UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose,
					"Using build worker package at '{Path}' that matches the target receipt for '{Name}' at path '{TargetReceipt}'.",
					WorkerPackagePath, Name, TargetReceiptPath);
				return Worker;
			}
		}
		UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose,
			"Ignoring build worker package at '{Path}' because it is missing or does not match the target receipt "
			"for '{Name}' at path '{TargetReceipt}'.", WorkerPackagePath, Name, TargetReceiptPath);
	}

	if (Params.ShouldAbort && Params.ShouldAbort())
	{
		return {};
	}

	if (FFileMetaData* File = TryAddFile(TargetReceipt.Launch))
	{
		File->bExecutable = true;
		LocalLaunchPath = File->LocalPath;
		RemoteLaunchDirectory = FPathViews::GetPath(File->RemotePath);
	}
	else
	{
		return {};
	}

	for (const FBuildProduct& BuildProduct : TargetReceipt.BuildProducts)
	{
		if (!Params.bIncludeSymbols && BuildProduct.Type == TEXTVIEW("SymbolFile"))
		{
			continue;
		}
		if (FFileMetaData* File = TryAddFile(BuildProduct.Path))
		{
			File->bExecutable = BuildProduct.Type == TEXTVIEW("Executable");
		}
		else
		{
			return {};
		}
	}

	for (const FRuntimeDependency& RuntimeDependency : TargetReceipt.RuntimeDependencies)
	{
		if (RuntimeDependency.Path.EndsWith(TEXT(".uproject")))
		{
			// uproject files are not needed by build workers.
			continue;
		}
		if (!Params.bIncludeDebug && RuntimeDependency.Type == TEXTVIEW("DebugNonUFS"))
		{
			continue;
		}
		if (!TryAddFile(RuntimeDependency.Path))
		{
			return {};
		}
	}

	for (const FReceiptProperty& Property : TargetReceipt.AdditionalProperties)
	{
		if (Property.Name == TEXTVIEW("UnstagedRuntimeDependency") && !TryAddFile(Property.Value))
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
				"Unusable unstaged dependency '{Path}' referenced by '{Name}' at '{TargetReceipt}'.", Property.Value, Name, TargetReceiptPath);
			return {};
		}
	}

	if (Params.ShouldAbort && Params.ShouldAbort())
	{
		return {};
	}

	if (!TryLoadWorkerVersions())
	{
		return {};
	}

	if (Params.ShouldAbort && Params.ShouldAbort())
	{
		return {};
	}

	UE_LOGFMT(LogTargetReceiptBuildWorker, Log, "Building a build worker package from {FileCount} files referenced by '{TargetReceipt}'...",
		LocalPathToMetaData.Num(), TargetReceiptPath);

	// Load the referenced files from disk.
	for (TPair<UE::FSharedString, FFileMetaData>& It : LocalPathToMetaData)
	{
		if (!TryLoadFile(It.Value))
		{
			return {};
		}

		if (Params.ShouldAbort && Params.ShouldAbort())
		{
			return {};
		}
	}
	const uint64 TotalFileSize = Algo::TransformAccumulate(LocalPathToMetaData,
		Projection(&TPair<UE::FSharedString, FFileMetaData>::Value, &FFileMetaData::RawData, &FSharedBuffer::GetSize), uint64(0));

	// Hash and optionally compress the files.
	ParallelFor(TEXT("CompressBuildWorker"), LocalPathToMetaData.Num(), /*MinBatchSize*/ 1, [this](int32 Index)
	{
		FFileMetaData& MetaData = LocalPathToMetaData.Get(FSetElementId::FromInteger(Index)).Value;
		if (Params.bSkipCompression)
		{
			MetaData.Data = FCompressedBuffer::Compress(MetaData.RawData, ECompressedBufferCompressor::NotSet, ECompressedBufferCompressionLevel::None);
		}
		else
		{
			MetaData.Data = FCompressedBuffer::Compress(MetaData.RawData, ECompressedBufferCompressor::Kraken, ECompressedBufferCompressionLevel::Normal);
		}
		MetaData.RawData.Reset();
	});

	// Build the build worker package.
	UE::DerivedData::FBuildWorkerBuilder Builder = Registry.CreateWorker();
	Builder.SetName(WriteToUtf8String<64>(Name));
	Builder.SetPath(WriteToUtf8String<256>(LocalPathToMetaData[LocalLaunchPath].RemotePath));
	Builder.SetHostPlatform(WriteToUtf8String<64>(HostPlatform));
	Builder.SetBuildSystemVersion(BuildSystemVersion);
	for (const TTuple<FString, FGuid>& Function : Functions)
	{
		Builder.AddFunction(WriteToUtf8String<64>(Function.Key), Function.Value);
	}
	for (const TTuple<FString, uint32>& Transport : Transports)
	{
		Builder.AddTransport(WriteToUtf8String<32>(Transport.Key), Transport.Value);
	}
	for (const TPair<UE::FSharedString, FFileMetaData>& It : LocalPathToMetaData)
	{
		if (It.Value.bExecutable)
		{
			Builder.AddExecutable(WriteToUtf8String<256>(It.Value.RemotePath), It.Value.Data);
		}
		else
		{
			Builder.AddFile(WriteToUtf8String<256>(It.Value.RemotePath), It.Value.Data);
		}
	}
	for (const TPair<FString, FString>& Env : Environment)
	{
		Builder.SetEnvironment(WriteToUtf8String<64>(Env.Key), WriteToUtf8String<192>(Env.Value));
	}

	// Build workers require this directory to exist for correct operation.
	Builder.AddDirectory(WriteToUtf8String<64>("Engine/Binaries/", HostPlatform));

	TOptional<UE::DerivedData::FBuildWorker> Worker = Builder.Build(WorkerPackagePath);
	if (!Worker)
	{
		return {};
	}

	if (bIsDefaultWorkerPackagePath)
	{
		(void)TryStampTargetReceipt(ActiveTargetReceiptPath, WorkerPackagePath, *Worker);
	}

	const double EndTime = FPlatformTime::Seconds();

	const int64 PackageSize = FileManager.FileSize(*WorkerPackagePath);
	UE_LOGFMT(LogTargetReceiptBuildWorker, Log, "Created build worker package at '{Path}' from '{TargetReceipt}' in {Time} seconds. "
		"Package is {PackageSizeMB} MiB. Input is {FileSizeMB} MiB in {FileCount} files.",
		WorkerPackagePath, TargetReceiptPath, EndTime - StartTime, PackageSize / 1024 / 1024, TotalFileSize / 1024 / 1024, LocalPathToMetaData.Num());

	return Worker;
}

bool FTargetReceiptBuildWorkerBuilder::TryFindTargetReceipt(FStringBuilderBase& OutActiveTargetReceiptPath)
{
	if (TargetReceiptPath.StartsWith(EngineDirPrefix))
	{
		// A target that is expected to be in the engine directory will be found in the project
		// directory if a project was provided at build time. Check both targets and take the one
		// with the more recent modification time.
		const FStringView TargetReceiptRelativePath = TargetReceiptPath.RightChop(EngineDirPrefix.Len() + 1);
		const FString EngineReceiptPath = FPaths::ConvertRelativePathToFull(EngineDir + TargetReceiptRelativePath);
		const FString ProjectReceiptPath = FPaths::ConvertRelativePathToFull(ProjectDir + TargetReceiptRelativePath);
		FDateTime EngineReceiptModTime;
		FDateTime ProjectReceiptModTime;
		FileManager.GetTimeStampPair(*EngineReceiptPath, *ProjectReceiptPath, EngineReceiptModTime, ProjectReceiptModTime);

		if (EngineReceiptModTime == FDateTime::MinValue() && ProjectReceiptModTime == FDateTime::MinValue())
		{
			// When neither target receipt exists, check which build worker package is newer.
			FDateTime EngineWorkerPackageModTime;
			FDateTime ProjectWorkerPackageModTime;
			FileManager.GetTimeStampPair(
				*FPathViews::ChangeExtension(EngineReceiptPath, WorkerPackageExtension),
				*FPathViews::ChangeExtension(ProjectReceiptPath, WorkerPackageExtension),
				EngineWorkerPackageModTime, ProjectWorkerPackageModTime);
			if (EngineWorkerPackageModTime == FDateTime::MinValue() || ProjectWorkerPackageModTime == FDateTime::MinValue())
			{
				FDateTime EngineWorkerDescriptorModTime;
				FDateTime ProjectWorkerDescriptorModTime;
				FileManager.GetTimeStampPair(
					*FPathViews::ChangeExtension(EngineReceiptPath, WorkerDescriptorExtension),
					*FPathViews::ChangeExtension(ProjectReceiptPath, WorkerDescriptorExtension),
					EngineWorkerDescriptorModTime, ProjectWorkerDescriptorModTime);
				if (EngineWorkerPackageModTime == FDateTime::MinValue())
				{
					EngineWorkerPackageModTime = EngineWorkerDescriptorModTime;
				}
				if (ProjectWorkerPackageModTime == FDateTime::MinValue())
				{
					ProjectWorkerPackageModTime = ProjectWorkerDescriptorModTime;
				}
			}
			OutActiveTargetReceiptPath = ProjectWorkerPackageModTime > EngineWorkerPackageModTime ? ProjectReceiptPath : EngineReceiptPath;
		}
		else
		{
			OutActiveTargetReceiptPath = ProjectReceiptModTime > EngineReceiptModTime ? ProjectReceiptPath : EngineReceiptPath;
		}
		return true;
	}

	if (TargetReceiptPath.StartsWith(ProjectDirPrefix))
	{
		const FStringView TargetReceiptRelativePath = TargetReceiptPath.RightChop(ProjectDirPrefix.Len() + 1);
		OutActiveTargetReceiptPath = FPaths::ConvertRelativePathToFull(ProjectDir + TargetReceiptRelativePath);
		return true;
	}

	if (TargetReceiptPath.StartsWith(TEXTVIEW("$(")))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning, "Unknown prefix for target receipt path '{TargetReceipt}'.", TargetReceiptPath);
		return false;
	}

	OutActiveTargetReceiptPath = FPaths::ConvertRelativePathToFull(FString(TargetReceiptPath));
	return true;
}

FTargetReceiptBuildWorkerBuilder::FFileMetaData* FTargetReceiptBuildWorkerBuilder::TryAddFile(FStringView Path)
{
	if (Path.IsEmpty())
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Empty path found in target receipt for '{Name}' at path '{TargetReceipt}'.", Name, TargetReceiptPath);
		return {};
	}

	TStringBuilder<256> LocalPath;
	TStringBuilder<256> RemotePath;

	if (Path.StartsWith(EngineDirPrefix))
	{
		FPathViews::Append(LocalPath, EngineDir, Path.RightChop(EngineDirPrefix.Len() + 1));
		FPathViews::Append(RemotePath, ANSITEXTVIEW("Engine"), Path.RightChop(EngineDirPrefix.Len() + 1));
	}
	else if (Path.StartsWith(ProjectDirPrefix))
	{
		FPathViews::Append(LocalPath, ProjectDir, Path.RightChop(ProjectDirPrefix.Len() + 1));
		FPathViews::Append(RemotePath, RelativeProjectDir, Path.RightChop(ProjectDirPrefix.Len() + 1));
	}
	else
	{
		if (!Path.StartsWith(TEXTVIEW("$(")))
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
				"Absolute or unprefixed path '{Path}' found in target receipt for '{Name}' at path '{TargetReceipt}'.",
				Path, Name, TargetReceiptPath);
			return {};
		}

		const int32 EndVariableIndex = Path.Find(TEXTVIEW(")"));
		if (EndVariableIndex == INDEX_NONE)
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
				"Expected ')' following '$(' in path '{Path}' in target receipt for '{Name}' at path '{TargetReceipt}'.",
				Path, Name, TargetReceiptPath);
			return {};
		}

		const FStringView RelativePath = Path.RightChop(EndVariableIndex + 2);
		const FStringView EnvVarName = Path.Mid(2, EndVariableIndex - 2);
		const FString EnvVarValue = FPlatformMisc::GetEnvironmentVariable(*WriteToString<64>(EnvVarName));
		if (EnvVarValue.IsEmpty())
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
				"Unknown environment variable '{EnvVar}' in path '{Path}' in target receipt for '{Name}' at path '{TargetReceipt}'.",
				EnvVarName, Path, Name, TargetReceiptPath);
			return {};
		}

		// Depending on an environment variable to locate the file now creates an implicit
		// dependency on the environment variable when executing the worker later.
		// Files within this local directory are remapped to a directory within the worker root
		// that is named the same as the environment variable. That path needs to be added to the
		// environment of the worker to allow it to resolve these files when it executes.
		// The path in the environment is relative to the directory that contains the worker executable.
		TStringBuilder<64> EnvVarPath;
		UE::String::ParseTokensMultiple(RemoteLaunchDirectory, {TEXT('/'), TEXT('\\')},
			[&EnvVarPath](FStringView) { FPathViews::Append(EnvVarPath, TEXTVIEW("..")); },
			UE::String::EParseTokensOptions::SkipEmpty);
		FPathViews::Append(EnvVarPath, EnvVarName);
		Environment.Emplace(EnvVarName, EnvVarPath);
		FPathViews::Append(LocalPath, EnvVarValue, RelativePath);
		FPathViews::Append(RemotePath, EnvVarName, RelativePath);
		Algo::Replace(RemotePath, TEXT('\\'), TEXT('/'));
	}

	if (!FileManager.FileExists(*LocalPath))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Missing file '{LocalPath}' referenced by target receipt for '{Name}' at path '{TargetReceipt}'.", LocalPath, Name, TargetReceiptPath);
		return {};
	}

	FFileMetaData MetaData;
	MetaData.LocalPath = LocalPath;
	MetaData.RemotePath = RemotePath;
	return &LocalPathToMetaData.FindOrAdd(MetaData.LocalPath, MetaData);
}

bool FTargetReceiptBuildWorkerBuilder::TryLoadFile(FFileMetaData& File)
{
	UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose, "Loading file '{Path}' for '{Name}' at path '{TargetReceipt}'...",
		File.LocalPath, Name, TargetReceiptPath);
	if (TUniquePtr<FArchive> Ar{FileManager.CreateFileReader(*File.LocalPath, FILEREAD_Silent)})
	{
		const int64 TotalSize = FPlatformMath::Max(0, Ar->TotalSize());
		FUniqueBuffer Data = FUniqueBuffer::Alloc(uint64(TotalSize));
		Ar->Serialize(Data.GetData(), TotalSize);
		if (!Ar->Close())
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Warning, "Failed to read file '{Path}' for '{Name}' at path '{TargetReceipt}'.",
				File.LocalPath, Name, TargetReceiptPath);
			return false;
		}
		File.RawData = Data.MoveToShared();
		return true;
	}

	UE_LOGFMT(LogTargetReceiptBuildWorker, Warning, "Failed to open file '{Path}' for '{Name}' at path '{TargetReceipt}'.",
		File.LocalPath, Name, TargetReceiptPath);
	return false;
}

bool FTargetReceiptBuildWorkerBuilder::TryLoadWorkerVersions()
{
	if (FPlatformProcess::GetBinariesSubdirectory() != HostPlatform)
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Log,
			"The build worker is for platform '{HostPlatform}' and has no build worker package that matches its target receipt "
			"for '{Name}' at path '{TargetReceipt}'.", HostPlatform, Name, TargetReceiptPath);
		return false;
	}

	const FString VersionPath = FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("BuildWorkerVersion"), TEXT(".ucb"));
	ON_SCOPE_EXIT
	{
		FileManager.Delete(*VersionPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ false, /*bQuiet*/ true);
	};

	UE_LOGFMT(LogTargetReceiptBuildWorker, Verbose,
		"Launching '{LaunchPath}' to report versions for '{Name}'...", LocalLaunchPath, Name);

	TStringBuilder<256> CommandLineParams(InPlace, TEXTVIEW("-Version=\""), VersionPath, TEXTVIEW("\""));
	FProcHandle WorkerProcHandle = FPlatformProcess::CreateProc(
		*FPaths::ConvertRelativePathToFull(FString(LocalLaunchPath)),
		*CommandLineParams,
		/*bLaunchDetached*/ true,
		/*bLaunchHidden*/ true,
		/*bLaunchReallyHidden*/ true,
		/*OutProcessID*/ nullptr,
		/*PriorityModifier*/ 0,
		/*OptionalWorkingDirectory*/ nullptr,
		/*PipeWriteChild*/ nullptr);
	if (!WorkerProcHandle.IsValid())
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Failed to launch build worker '{LaunchPath}' to report versions for '{Name}'.", LocalLaunchPath, Name);
		return false;
	}

	uint64 WorkerStartTime = FPlatformTime::Cycles64();
	while (FPlatformProcess::IsProcRunning(WorkerProcHandle))
	{
		FPlatformProcess::Sleep(0.1f);
		if ((Params.ShouldAbort && Params.ShouldAbort()) || (FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - WorkerStartTime) > 10))
		{
			UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
				"Aborted build worker '{LaunchPath}' version reporting for '{Name}'.", LocalLaunchPath, Name);
			FPlatformProcess::TerminateProc(WorkerProcHandle, /*bKillTree*/ true);
			FPlatformProcess::CloseProc(WorkerProcHandle);
			return false;
		}
	}

	FPlatformProcess::CloseProc(WorkerProcHandle);

	FCbObject VersionObject;

	if (TUniquePtr<FArchive> Ar{FileManager.CreateFileReader(*VersionPath, FILEREAD_Silent)})
	{
		*Ar << VersionObject;
	}
	else
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"The build worker '{LaunchPath}' did not produce a version file for '{Name}'.", LocalLaunchPath, Name);
		return false;
	}

	BuildSystemVersion = VersionObject["BuildSystemVersion"].AsUuid();
	if (!BuildSystemVersion.IsValid())
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Invalid build worker build system version in the versions reported by '{LaunchPath}' for '{Name}'.", LocalLaunchPath, Name);
		return false;
	}

	for (FCbFieldView FunctionField : VersionObject["Functions"])
	{
		Functions.Emplace(FunctionField["Name"].AsString(), FunctionField["Version"].AsUuid());
	}

	for (FCbFieldView TransportField : VersionObject["Transports"])
	{
		Transports.Emplace(TransportField["Kind"].AsString(), TransportField["Api"].AsUInt32());
	}

	return true;
}

bool FTargetReceiptBuildWorkerBuilder::TryStampTargetReceipt(FStringView ActiveTargetReceiptPath, FStringView WorkerPackagePath, const UE::DerivedData::FBuildWorker& Worker)
{
	const FString ReceiptPath(ActiveTargetReceiptPath);

	FString CurrentReceiptText;
	if (!FFileHelper::LoadFileToString(CurrentReceiptText, *ReceiptPath) || !CurrentReceiptText.Equals(TargetReceiptText, ESearchCase::CaseSensitive))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Display,
			"Not marking target receipt at '{TargetReceipt}' with build worker package '{Path}' for '{Name}' because it changed "
			"while the package was being created.", ReceiptPath, WorkerPackagePath, Name);
		return false;
	}

	TSharedPtr<FJsonObject> ReceiptObject;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(CurrentReceiptText), ReceiptObject) || !ReceiptObject)
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Failed to parse target receipt at '{TargetReceipt}' to mark it with its build worker package for '{Name}'.", ReceiptPath, Name);
		return false;
	}

	TArray<TSharedPtr<FJsonValue>> Properties;
	const TArray<TSharedPtr<FJsonValue>>* ExistingProperties = nullptr;
	if (ReceiptObject->TryGetArrayField(TEXTVIEW("AdditionalProperties"), ExistingProperties))
	{
		for (const TSharedPtr<FJsonValue>& Value : *ExistingProperties)
		{
			const TSharedPtr<FJsonObject>* PropertyObject = nullptr;
			FString PropertyName;
			if (!Value->TryGetObject(PropertyObject) ||
				!(*PropertyObject)->TryGetStringField(TEXTVIEW("Name"), PropertyName) ||
				PropertyName != WorkerPackagePropertyName)
			{
				Properties.Add(Value);
			}
		}
	}

	TSharedRef<FJsonObject> StampObject = MakeShared<FJsonObject>();
	StampObject->SetStringField(TEXTVIEW("Name"), FString(WorkerPackagePropertyName));
	StampObject->SetStringField(TEXTVIEW("Value"), LexToString(Worker.GetKey().Hash));
	Properties.Add(MakeShared<FJsonValueObject>(StampObject));
	ReceiptObject->SetArrayField(TEXTVIEW("AdditionalProperties"), MoveTemp(Properties));

	FString StampedReceiptText;
	if (!FJsonSerializer::Serialize(ReceiptObject.ToSharedRef(), TJsonWriterFactory<>::Create(&StampedReceiptText)))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Failed to serialize target receipt at '{TargetReceipt}' to mark it with its build worker package for '{Name}'.", ReceiptPath, Name);
		return false;
	}

	const FString TempReceiptPath = FPaths::CreateTempFilename(
		*FPaths::GetPath(ReceiptPath), *(FPaths::GetCleanFilename(ReceiptPath) + TEXT(".")), TEXT(".tmp"));
	if (!FFileHelper::SaveStringToFile(StampedReceiptText, *TempReceiptPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
		!FileManager.Move(*ReceiptPath, *TempReceiptPath, /*bReplace*/ true))
	{
		UE_LOGFMT(LogTargetReceiptBuildWorker, Warning,
			"Failed to mark target receipt at '{TargetReceipt}' with build worker package '{Path}' for '{Name}'. "
			"The package will be created again the next time it is needed.", ReceiptPath, WorkerPackagePath, Name);
		FileManager.Delete(*TempReceiptPath, /*bRequireExists*/ false, /*bEvenReadOnly*/ false, /*bQuiet*/ true);
		return false;
	}

	return true;
}

TOptional<UE::DerivedData::FBuildWorker> CreateBuildWorkerFromTargetReceipt(
	FStringView TargetReceiptPath,
	UE::DerivedData::IBuildWorkerRegistry& Registry,
	const FTargetReceiptBuildWorkerParams& Params)
{
	FTargetReceiptBuildWorkerBuilder Builder(TargetReceiptPath, Params);
	return Builder.Build(Registry);
}

class FTargetReceiptBuildWorkerFactory final : public UE::DerivedData::IBuildWorkerFactory
{
public:
	explicit FTargetReceiptBuildWorkerFactory(FStringView TargetReceiptFilePath)
		: TargetReceiptPath(TargetReceiptFilePath)
	{
		IModularFeatures::Get().RegisterModularFeature(UE::DerivedData::IBuildWorkerFactory::FeatureName, this);
	}

	~FTargetReceiptBuildWorkerFactory() final
	{
		IModularFeatures::Get().UnregisterModularFeature(UE::DerivedData::IBuildWorkerFactory::FeatureName, this);
	}

	void CreateWorkers(UE::DerivedData::IBuildWorkerRegistry& Registry) final
	{
		Registry.BeginAsyncRegister(this);
		CreateWorkerTask = UE::Tasks::Launch(TEXT("TargetReceiptBuildWorkerFactory"), [this, &Registry]
		{
			const auto ShouldAbort = [this] { return bAborted.load(std::memory_order_relaxed); };
			if (TOptional<UE::DerivedData::FBuildWorker> Worker = CreateBuildWorkerFromTargetReceipt(TargetReceiptPath, Registry, {.ShouldAbort = ShouldAbort}))
			{
				Registry.RegisterWorker(MoveTemp(*Worker), this);
			}
			Registry.EndAsyncRegister(this);
		});
	}

	void AbortCreateWorkers() final
	{
		bAborted.store(true, std::memory_order_relaxed);
		CreateWorkerTask.Wait();
	}

private:
	UE::FSharedString TargetReceiptPath;
	UE::Tasks::FTask CreateWorkerTask;
	std::atomic<bool> bAborted = false;
};

FTargetReceiptBuildWorker::FTargetReceiptBuildWorker(FStringView TargetReceiptFilePath)
	: Factory(MakePimpl<FTargetReceiptBuildWorkerFactory>(TargetReceiptFilePath))
{
}

FTargetReceiptBuildWorker::~FTargetReceiptBuildWorker() = default;
