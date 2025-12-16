// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxInstance.h"

#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Persist/AggregatePersistErrorHandler.h"
#include "Persist/AppendTextErrorHandler.h"
#include "Persist/DiffUtils.h"
#include "Persist/LogPersistErrorHandler.h"
#include "Types/Manager/SandboxInitArgs.h"
#include "Types/Sandbox/DiscardResult.h"
#include "Types/SandboxFileChange.h"
#include "UObject/Package.h"
#include "Utils/PackageSandboxUtils.h"
#include "Utils/SandboxFileUtils.h"
#include "Utils/SandboxDirectoryUtils.h"
#include "Utils/AssetUtils.h"
#include "Utils/FileChange/FileChange.h"
#include "Utils/SandboxFileUtils.h"

namespace UE::FileSandboxCore
{
namespace Private
{
static void TrackRevertedFileChangeInManifest(FFileSandboxCore_ManifestData& OutManifestData, const FFileChange& InChange)
{
	switch (InChange.Action)
	{
	case EFileChangeAction::Added: OutManifestData.DeletedFiles.Add(InChange.Filename); break;
	case EFileChangeAction::Modified: OutManifestData.ModifiedFiles.Add(InChange.Filename); break;
	case EFileChangeAction::Removed: OutManifestData.AddedFiles.Add(InChange.Filename); break;
	default: break;
	}
}

/** 
 * Adds packages with in-memory changes. 
 * 
 * These packages must be reverted in order to discard their in-memory changed.
 * Revert effectively happens by doing a hot reload.
 */
static void AppendPackagesWithInMemoryChanges(TArray<FName>& OutPackagesPendingHotReload)
{
	const TArray<UPackage*> DirtyPackages = GetDirtyPackages();
	Algo::TransformIf(DirtyPackages, OutPackagesPendingHotReload, 
		[&](UPackage* Package) { return !OutPackagesPendingHotReload.Contains(Package->GetFName()); },
		[&](UPackage* Package) { return Package->GetFName(); }
		);
}
}
	
TUniquePtr<FSandboxInstance> FSandboxInstance::CreateNewSandbox(
	FString InRootDirectory, const FSandboxInitArgs& InInitArgs, const FFileSandboxCore_SandboxMetaData& InMetaData
	)
{
	FFileSandboxCore_ManifestData ManifestData;
	ManifestData.VersionInfo.Initialize();
	
	const bool bSuccess = FileSandboxCore::SaveManifest(ManifestData, *InRootDirectory) && SaveMetaData(InMetaData, InRootDirectory);
	return bSuccess ? MakeUnique<FSandboxInstance>(MoveTemp(InRootDirectory), InInitArgs, ManifestData, InMetaData) : nullptr;
}

TUniquePtr<FSandboxInstance> FSandboxInstance::LoadSandbox(FString InRootDirectory, const FSandboxInitArgs& InInitArgs)
{
	TOptional<FFileSandboxCore_ManifestData> ManifestData = LoadManifest(InRootDirectory);
	TOptional<FFileSandboxCore_SandboxMetaData> MetaData = LoadMetaData(InRootDirectory);
	const bool bSuccess = ManifestData && MetaData;
	return bSuccess ? MakeUnique<FSandboxInstance>(MoveTemp(InRootDirectory), InInitArgs, MoveTemp(*ManifestData), MoveTemp(*MetaData)) : nullptr;
}

FSandboxInstance::FSandboxInstance(
	FString InRootDirectory, const FSandboxInitArgs& InitArgs,
	FFileSandboxCore_ManifestData InManifestData, FFileSandboxCore_SandboxMetaData InMetaData
	)
	: RootDirectory(FPaths::ConvertRelativePathToFull(MoveTemp(InRootDirectory)))
	, ManifestContent(MoveTemp(InManifestData))
	, MetaData(MoveTemp(InMetaData))
	, PlatformFile(MakeUnique<FSandboxPlatformFile>(RootDirectory))
	, SourceControlSandbox(*this, MakeConfigFromInitArgs(InitArgs))
{
	PlatformFile->Initialize(&InitArgs.GetPlatformFile(), TEXT(""));
	ReplayChanges(ManifestContent.DeletedFiles.GetFiles(), ManifestContent.ModifiedFiles.GetFiles(), ManifestContent.AddedFiles.GetFiles());
	PlatformFile->OnNonSandboxFileDeleted().AddRaw(this, &FSandboxInstance::OnFileDeletionStateChanged);
}
	
FSandboxInstance::~FSandboxInstance()
{
	// TODO DP UE-353328: In the future, we should save these changes out as the happen. Otherwise, we cannot recover from crashes that happen during sandbox.
	ManifestContent.Empty();
	const auto ProcessRevertedChange = [this](const FFileChange& Change)
	{
		Private::TrackRevertedFileChangeInManifest(ManifestContent, Change); 
	};
	
	TArray<FName> PackagesPendingHotReload, PackagesPendingPurge;
	PlatformFile->DiscardSandbox(PackagesPendingHotReload, PackagesPendingPurge, ProcessRevertedChange);
	PlatformFile.Reset();

	// Save the data before hot reloading or purging: in case that causes a crash we'll have an update to manifest file. 
	SaveManifest();
	// This just exists to handle e.g. the user having deleted the file manually during the sandbox. Normally, the metadata file should still be there.
	if (!FPaths::FileExists(RootDirectory / GetMetadataFileName()))
	{
		SaveMetaData(MetaData, RootDirectory);
	}

	if (!IsEngineExitRequested())
	{
		Private::AppendPackagesWithInMemoryChanges(PackagesPendingHotReload);
		
		// Hot reload after unregistering from most delegates to prevent events triggered by hot-reloading (such as asset deleted) to be recorded as transaction.
		PurgePackages(PackagesPendingPurge);
		HotReloadPackages(PackagesPendingHotReload);
	}
}

FPersistResult FSandboxInstance::PersistSandbox(const FPersistArgs& InArgs)
{
	bool bManifestNeedsSave = false;
	const auto HandleFileOp = [this, &bManifestNeedsSave](const FSandboxedPlatformFilePath& InPath, ESandboxFileChange InPersistType)
	{
		switch (InPersistType)
		{
		case ESandboxFileChange::Removed:
			bManifestNeedsSave |= ManifestContent.DeletedFiles.Remove(InPath.GetNonSandboxPath());
			break;
		case ESandboxFileChange::Added:
			bManifestNeedsSave |= ManifestContent.AddedFiles.Remove(InPath.GetNonSandboxPath());
			break;
		case ESandboxFileChange::Edited:
			bManifestNeedsSave |= ManifestContent.ModifiedFiles.Remove(InPath.GetNonSandboxPath());
			break;
			
		default: checkNoEntry(); break;
		}
	};
	
	FAppendTextPersistErrorHandler ErrorsAsReasons;
	FLogPersistErrorHandler ErrorLogger;
	FAggregatePersistErrorHandler Aggregate({ &ErrorsAsReasons, &ErrorLogger });
	const bool bFullSuccess = PlatformFile->PersistSandbox(
		SourceControlSandbox.GetProxiedSourceControl(), InArgs, HandleFileOp, Aggregate
		);

	if (bManifestNeedsSave)
	{
		SaveManifest();
	}

	return FPersistResult
	{ 
		MoveTemp(ErrorsAsReasons.AllErrors),
		bFullSuccess ? EPersistStatus::Success : EPersistStatus::Failure 
	};
}

FDiscardResult FSandboxInstance::DiscardSandbox(const FDiscardArgs& InArgs)
{
	FDiscardResult Result;
	PlatformFile->DiscardSandbox(Result.PackagesPendingHotReload, Result.PackagesPendingPurge);
	
	ManifestContent.Empty();
	SaveManifest();
	
	Private::AppendPackagesWithInMemoryChanges(Result.PackagesPendingHotReload);
	return Result;
}

void FSandboxInstance::EnumerateFileChanges(TFunctionRef<FProcessFileChangeSignature> InProcess) const
{
	FileSandboxCore::EnumerateFileChanges(*PlatformFile->GetLowerLevel(), GetRootDirectory(), ManifestContent, InProcess);
}

bool FSandboxInstance::DeletedPackageExistsInNonSandbox(const FString& InFilename) const
{
	return PlatformFile->DeletedPackageExistsInNonSandbox(InFilename);
}

void FSandboxInstance::OnFileDeletionStateChanged(const FSandboxedPlatformFilePath& InFile, bool bIsDeleted)
{
	const FNonSandboxPath NonSandboxPath = InFile.GetNonSandboxPath();
	
	bool bNeedsSave = false;
	bNeedsSave |= bIsDeleted && ManifestContent.ModifiedFiles.Remove(NonSandboxPath);
	bNeedsSave |= bIsDeleted && ManifestContent.DeletedFiles.Add(NonSandboxPath);
	bNeedsSave |= !bIsDeleted && ManifestContent.DeletedFiles.Remove(NonSandboxPath);
	
	if (bNeedsSave)
	{
		SaveManifest();
	}
}

bool FSandboxInstance::SaveManifest() const
{
	return FileSandboxCore::SaveManifest(ManifestContent, GetRootDirectory());
}
}
