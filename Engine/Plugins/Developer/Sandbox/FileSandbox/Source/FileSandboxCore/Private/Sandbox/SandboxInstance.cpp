// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxInstance.h"

#include "Interface/Feedback/AggregatePersistFeedback.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Persist/DiffUtils.h"
#include "Persist/LogPersistFeedback.h"
#include "Types/Manager/SandboxInitArgs.h"
#include "Types/Sandbox/DiscardResult.h"
#include "Types/SandboxFileChange.h"
#include "UObject/Package.h"
#include "Utils/AssetUtils.h"
#include "Utils/FileChange/FileChange.h"
#include "Utils/PackageSandboxUtils.h"
#include "Utils/SandboxDirectoryUtils.h"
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

static void TrackFileChangeInManifest(FFileSandboxCore_ManifestData& OutManifestData, const FSandboxedFileChangeInfo& InChange)
{
	switch (InChange.Action)
	{
	case ESandboxFileChange::Added: OutManifestData.AddedFiles.Add(InChange.Path); break;
	case ESandboxFileChange::Edited: OutManifestData.ModifiedFiles.Add(InChange.Path); break;
	case ESandboxFileChange::Removed:
	{
		FDateTime Timestamp = InChange.Timestamp != FDateTime::MinValue() ? InChange.Timestamp : FDateTime::UtcNow();
		OutManifestData.DeletedFiles.Add(InChange.Path, Timestamp);
		break;
	}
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
	
	PlatformFile->OnFileStateChanged().AddRaw(this, &FSandboxInstance::OnFileDeletionStateChanged);
	
	FCoreDelegates::OnEndFrame.AddRaw(this, &FSandboxInstance::OnEndOfFrame);
}
	
FSandboxInstance::~FSandboxInstance()
{
	FCoreDelegates::OnEndFrame.RemoveAll(this);
	
	ManifestContent.Empty();
	TArray<FName> PackagesPendingHotReload, PackagesPendingPurge;
	PlatformFile->DiscardSandbox(PackagesPendingHotReload, PackagesPendingPurge, [this](const FFileChange& Change)
	{
		Private::TrackRevertedFileChangeInManifest(ManifestContent, Change); 
	});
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
	
	FLogPersistFeedback ErrorLogger;
	FAggregatePersistFeedback Aggregate({ InArgs.Feedback, &ErrorLogger });
	const bool bFullSuccess = PlatformFile->PersistSandbox(
		SourceControlSandbox.GetProxiedSourceControl(), InArgs, HandleFileOp, Aggregate
		);

	if (bManifestNeedsSave)
	{
		SaveManifest();
		
		// Persisting has removed some file states, so inform anyone that cares about it.
		OnSandboxedFilesChangedDelegate.Broadcast();
	}

	return FPersistResult
	{ 
		bFullSuccess ? EPersistStatus::Success : EPersistStatus::Failure 
	};
}

FDiscardResult FSandboxInstance::DiscardSandbox(const FDiscardArgs& InArgs)
{
	FDiscardResult Result;
	PlatformFile->DiscardSandbox(Result.PackagesPendingHotReload, Result.PackagesPendingPurge);
	
	ManifestContent.Empty();
	SaveManifest();
	
	// Discarding has removed all file states, so inform anyone that cares about it.
	OnSandboxedFilesChangedDelegate.Broadcast();

	if (!IsEngineExitRequested())
	{
		Private::AppendPackagesWithInMemoryChanges(Result.PackagesPendingHotReload);
	}
	return Result;
}

void FSandboxInstance::EnumerateFileChanges(TFunctionRef<FProcessFileChangeSignature> InProcess, EFileEnumerationFlags InFlags) const
{
	FileSandboxCore::EnumerateFileChanges(*PlatformFile->GetLowerLevel(), GetRootDirectory(), ManifestContent, InProcess, InFlags);
}

TOptional<FDateTime> FSandboxInstance::GetSandboxedFileTimestamp(const FString& InFilePath) const
{
	return GetSandboxTimestamp(InFilePath, GetRootDirectory(), ManifestContent);
}

bool FSandboxInstance::DeletedPackageExistsInNonSandbox(const FString& InFilename) const
{
	return PlatformFile->DeletedPackageExistsInNonSandbox(InFilename);
}

void FSandboxInstance::OnFileDeletionStateChanged(const FSandboxedPlatformFilePath& InFile, ESandboxFileChange InOldState, ESandboxFileChange InNewState)
{
	const FNonSandboxPath NonSandboxPath = InFile.GetNonSandboxPath();
	
	const bool bWasDeleted = InNewState == ESandboxFileChange::Removed;
	if (bWasDeleted)
	{
		ManifestContent.ModifiedFiles.Remove(NonSandboxPath);
		ManifestContent.DeletedFiles.Add(NonSandboxPath);
		ManifestContent.AddedFiles.Remove(NonSandboxPath);
		SaveManifest();
		
		// The manifest was updated already. Only need to broadcast at end of tick.
		const ESandboxRefreshFlags CurrentFlags = RefreshFlags.load();
		RefreshFlags = CurrentFlags | ESandboxRefreshFlags::BroadcastChanges;
	}
	
	const bool bClearedDeleted = InOldState == ESandboxFileChange::Removed;
	if (bClearedDeleted)
	{
		ManifestContent.DeletedFiles.Remove(NonSandboxPath);
		// At the end of tick, check whether the file was marked for add or edit
		RefreshFlags = ESandboxRefreshFlags::BroadcastChanges | ESandboxRefreshFlags::UpdateManifest;
	}
	else
	{
		// At end of tick, rebuild the manifest based on the files in the sandbox directory.
		RefreshFlags = ESandboxRefreshFlags::BroadcastChanges | ESandboxRefreshFlags::UpdateManifest;
	}
}

bool FSandboxInstance::SaveManifest() const
{
	return FileSandboxCore::SaveManifest(ManifestContent, GetRootDirectory());
}

void FSandboxInstance::OnEndOfFrame()
{
	const ESandboxRefreshFlags CurrentFlags = RefreshFlags.exchange(ESandboxRefreshFlags::None);
	if (CurrentFlags == ESandboxRefreshFlags::None)
	{
		return;
	}
	
	// We update the manifest every time an update happens.
	// This is important as during the sandbox a crash could happen.
	// This way, when the sandbox is loaded again after a crash it's up to date. 
	if (EnumHasAnyFlags(CurrentFlags, ESandboxRefreshFlags::UpdateManifest))
	{
		FFileSandboxCore_ManifestData NewManifest;
		NewManifest.VersionInfo.Initialize();
		EnumerateFileChanges([&NewManifest](const FSandboxedFileChangeInfo& Change)
		{
			Private::TrackFileChangeInManifest(NewManifest, Change);
			return EBreakBehavior::Continue;
		}, EFileEnumerationFlags::IncludeTimestamps);
		
		ManifestContent = MoveTemp(NewManifest);
		SaveManifest();
	}
	
	if (EnumHasAnyFlags(CurrentFlags, ESandboxRefreshFlags::BroadcastChanges))
	{
		OnSandboxedFilesChangedDelegate.Broadcast();
	}
}
}
