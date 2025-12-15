// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/SandboxDirectoryUtils.h"

#include "CommandLineUtils.h"
#include "Data/ManifestData.h"
#include "Data/SandboxMetaData.h"
#include "Data/VersionInfo.h"
#include "HAL/PlatformFileManager.h"
#include "JsonObjectConverter.h"
#include "LogFileSandbox.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SandboxFileUtils.h"
#include "Templates/Function.h"
#include "Types/EBreakBehavior.h"

#define LOCTEXT_NAMESPACE "SandboxDirectoryUtils"

namespace UE::FileSandboxCore
{
FString GetBaseSandboxDirectory()
{
	const FString CommandLineOverride = ParseDefaultSandboxDirectory();
	return CommandLineOverride.IsEmpty() 
		? FPaths::ProjectIntermediateDir() / TEXT("Sandboxes")
		: CommandLineOverride;
}
	
void ForEachSandbox(
	TFunctionRef<FProcessSandboxDirectorySignature> InProcessSandbox,
	const FString& InBaseDirectory
	)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.IterateDirectory(*InBaseDirectory, [&InProcessSandbox](const TCHAR* FilenameOrDirectory, const bool bIsDirectory)
	{
		if (!bIsDirectory || !IsRootSandboxDirectory(FilenameOrDirectory))
		{
			return true;
		}
			
		return InProcessSandbox(FilenameOrDirectory) == EBreakBehavior::Continue;
	});
}

bool IsRootSandboxDirectory(const FString& InRootDirectory)
{
	return FPaths::DirectoryExists(InRootDirectory)
		&& FPaths::FileExists(InRootDirectory / GetManifestFileName())
		&& FPaths::FileExists(InRootDirectory / GetMetadataFileName());
}

bool SaveMetaData(
	const FFileSandboxCore_SandboxMetaData& NewMetaData, const FString& InSandboxDirectory
	)
{
	FString JSONPayload;
	FJsonObjectConverter::UStructToJsonObjectString(
		NewMetaData,
		JSONPayload, 0, 0
		);
	
	const FString AbsFileName = InSandboxDirectory / GetMetadataFileName();
	const bool bSuccess =  FFileHelper::SaveStringToFile(JSONPayload, *AbsFileName);
	UE_CLOG(!bSuccess, LogFileSandbox, Error, TEXT("Failed to write sandbox metadata file %s"), *AbsFileName);
	return bSuccess;
}
	
TOptional<FFileSandboxCore_SandboxMetaData> LoadMetaData(const FString& InSandboxDirectory)
{
	FFileSandboxCore_SandboxMetaData ManifestPlatformFileState;
	FString JSONPayload;
	
	const FString AbsFileName = InSandboxDirectory / GetMetadataFileName();
	if (FFileHelper::LoadFileToString(JSONPayload, *AbsFileName))
	{
		const bool bParsed = FJsonObjectConverter::JsonObjectStringToUStruct(JSONPayload, &ManifestPlatformFileState, 0, 0);
		UE_CLOG(!bParsed, LogFileSandbox, Error, TEXT("Failed to parse sandbox metadata file %s"), *AbsFileName);
		return bParsed ? ManifestPlatformFileState : TOptional<FFileSandboxCore_SandboxMetaData>{};
	}
	return {};
}

FDateTime GetLastModified(const FString& InSandboxDirectory)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString ManifestFile = FPaths::Combine(InSandboxDirectory, GetManifestFileName());
	return PlatformFile.GetTimeStampLocal(*ManifestFile);
}

FFileSandboxCore_VersionInfo LoadVersionInfo(const FString& InSandboxDirectory)
{
	const TOptional<FFileSandboxCore_ManifestData> Manifest = LoadManifest(InSandboxDirectory);
	return Manifest ? Manifest->VersionInfo : FFileSandboxCore_VersionInfo();
}

TOptional<FString> FindSandboxByName(
	const FString& InSandboxName,
	const FString& InBaseDirectory
	)
{
	TOptional<FString> Result;

	// First we'll look for a directory with the sandbox name and only load that metadata file... because that is the common case...
	ForEachSandbox([&InSandboxName, &Result](const FString& InPath)
	{
		if (FPaths::GetPathLeaf(InPath) != InSandboxName)
		{
			return EBreakBehavior::Continue;
		}

		const TOptional<FFileSandboxCore_SandboxMetaData> MetaData = LoadMetaData(InPath);
		if (MetaData && MetaData->Name == InSandboxName)
		{
			Result = InPath;
		}
			
		return EBreakBehavior::Break;
	}, InBaseDirectory);

	if (Result)
	{
		return Result;
	}

	// ... but somebody may have messed with the file system (user could have renamed folder or edited metadata file directly).
	ForEachSandbox([&InSandboxName, &Result](const FString& InPath)
	{
		const TOptional<FFileSandboxCore_SandboxMetaData> MetaData = LoadMetaData(InPath);
		if (MetaData && MetaData->Name == InSandboxName)
		{
			Result = InPath;
			return EBreakBehavior::Break;
		}
		return EBreakBehavior::Continue;
	}, InBaseDirectory);
	
	return Result;
}

EDirectorySuitability DetermineDirectorySuitability(const FString& InSandboxName, const FString& InBaseDirectory, FText* OutReason)
{
	if (InSandboxName.IsEmpty())
	{
		return EDirectorySuitability::EmptyName;
	}
	
	const FString NewDirectory = FPaths::Combine(InBaseDirectory, InSandboxName);
	if (!FPaths::ValidatePath(NewDirectory))
	{
		return EDirectorySuitability::InvalidPath;
	}

	if (FindSandboxByName(InSandboxName, InBaseDirectory))
	{
		return EDirectorySuitability::DuplicateName;
	}
	
	// We'll require that a sandbox be created in a new directory so we don't have to worry handling pre-existing files in that directory.
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const bool bDirectoryAlreadyExists = PlatformFile.DirectoryExists(*NewDirectory);
	if (bDirectoryAlreadyExists)
	{
		return EDirectorySuitability::DirectoryAlreadyExists;
	}
	
	return EDirectorySuitability::Suitable;
}

FText FormatDirectorySuitabilityAsReason(EDirectorySuitability Suitability, const FString& InSandboxName, const FString& InBaseDirectory)
{
	switch (Suitability)
	{
	case EDirectorySuitability::Suitable: return LOCTEXT("Suitability.Suitable", "Suitable");
	case EDirectorySuitability::EmptyName: return LOCTEXT("Suitability.EmptyName", "Sandbox name cannot be empty");
	case EDirectorySuitability::DuplicateName:
		return FText::Format(LOCTEXT("Suitability.DuplicateName", "Sandbox name {0} already exists"), FText::FromString(InSandboxName));
		
	case EDirectorySuitability::InvalidPath:
		return FText::Format(
			LOCTEXT("Suitability.InvalidPath", "Directory {0} is malformed"),
			FText::FromString(FPaths::Combine(InBaseDirectory, InSandboxName))
			);
		
	case EDirectorySuitability::DirectoryAlreadyExists:
		return FText::Format(
			LOCTEXT("Suitability.DirectoryAlreadyExists", "Directory {0} already exists"),
			FText::FromString(FPaths::Combine(InBaseDirectory, InSandboxName))
			);
		
	default: checkNoEntry(); return FText::GetEmpty();
	}
}
}

#undef LOCTEXT_NAMESPACE