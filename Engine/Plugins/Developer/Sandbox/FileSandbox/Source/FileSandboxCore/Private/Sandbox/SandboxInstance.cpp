// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxInstance.h"

#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Types/Sandbox/PersistArgs.h"
#include "Types/Manager/SandboxInitArgs.h"
#include "Types/Sandbox/DiscardResult.h"
#include "Utils/PackageSandboxUtils.h"
#include "Utils/FileSandboxUtils.h"
#include "Utils/SandboxDirectoryUtils.h"
#include "Utils/SandboxUtils.h"

namespace UE::FileSandboxCore
{
namespace Private
{
static void SetManifestFileFromRevertedFileChanges(FFileSandboxCore_ManifestData& OutManifestData, TConstArrayView<FFileChangeData> InFileChanges)
{
	OutManifestData.Empty();

	for (const FFileChangeData& Change : InFileChanges)
	{
		switch (Change.Action)
		{
		case FFileChangeData::FCA_Added: OutManifestData.DeletedFiles.Add(Change.Filename); break;
		case FFileChangeData::FCA_Modified: OutManifestData.ModifiedFiles.Add(Change.Filename); break;
		case FFileChangeData::FCA_Removed: OutManifestData.AddedFiles.Add(Change.Filename); break;
		default: break;
		}
	}
}
}
	
TUniquePtr<FSandboxInstance> FSandboxInstance::CreateNewSandbox(
	FString InRootDirectory, const FSandboxInitArgs& InInitArgs, const FFileSandboxCore_SandboxMetaData& InMetaData
	)
{
	FFileSandboxCore_ManifestData ManifestData;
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
{
	PlatformFile->Initialize(&InitArgs.GetPlatformFile(), TEXT(""));
	ReplayChanges(ManifestContent.DeletedFiles.GetFiles(), ManifestContent.ModifiedFiles.GetFiles(), ManifestContent.AddedFiles.GetFiles());
	PlatformFile->OnDeletionStateChanged().AddRaw(this, &FSandboxInstance::OnFileDeletionStateChanged);
}
	
FSandboxInstance::~FSandboxInstance()
{
	TArray<FName> PackagesPendingHotReload, PackagesPendingPurge;
	TArray<FFileChangeData> FileChanges;
	PlatformFile->DiscardSandbox(PackagesPendingHotReload, PackagesPendingPurge, &FileChanges);
	PlatformFile.Reset();

	// Save the data before hot reloading or purging: in case that causes a crash we'll have an update to manifest file. 
	Private::SetManifestFileFromRevertedFileChanges(ManifestContent, FileChanges);
	SaveManifest();
	// This just exists to handle e.g. the user having deleted the file manually during the sandbox. Normally, the metadata file should still be there.
	if (!FPaths::FileExists(RootDirectory / GetMetadataFileName()))
	{
		SaveMetaData(MetaData, RootDirectory);
	}

	if (!IsEngineExitRequested())
	{
		// Hot reload after unregistering from most delegates to prevent events triggered by hot-reloading (such as asset deleted) to be recorded as transaction.
		PurgePackages(PackagesPendingPurge);
		HotReloadPackages(PackagesPendingHotReload);
	}
}

FPersistResult FSandboxInstance::PersistSandbox(const FPersistArgs& InArgs)
{
	bool bManifestNeedsSave = false;
	const FPersistResult Result = PlatformFile->PersistSandbox(InArgs,
		[this, &bManifestNeedsSave](const FSandboxedPlatformFilePath& InPath, FSandboxPlatformFile::EPersistedFileType InPersistType)
		{
			switch (InPersistType)
			{
			case FSandboxPlatformFile::EPersistedFileType::Deleted:
				bManifestNeedsSave |= ManifestContent.DeletedFiles.Remove(InPath.GetNonSandboxPath());
				break;
			case FSandboxPlatformFile::EPersistedFileType::Moved:
				bManifestNeedsSave |= ManifestContent.ModifiedFiles.Remove(InPath.GetNonSandboxPath());
				bManifestNeedsSave |= ManifestContent.AddedFiles.Remove(InPath.GetNonSandboxPath());
				break;
				
			default: checkNoEntry(); break;
			}
		});

	if (bManifestNeedsSave)
	{
		SaveManifest();
	}

	return Result;
}

FDiscardResult FSandboxInstance::DiscardSandbox(const FDiscardArgs& InArgs)
{
	FDiscardResult Result;
	PlatformFile->DiscardSandbox(Result.PackagesPendingHotReload, Result.PackagesPendingPurge);
	
	ManifestContent.Empty();
	SaveManifest();

	return Result;
}

TArray<FString> FSandboxInstance::GatherChangedFiles() const
{
	return PlatformFile->GatherSandboxChangedFilenames([this](const FSandboxedPlatformFilePath& InFilePath)
	{
		// TODO DP: Do we need this?
		/*const FString& NonSandboxPath = InFilePath.GetNonSandboxPath();
		const FDateTime* ModifiedTime = ManifestContent.PersistedFiles.Find(NonSandboxPath);
		const bool bHasBeenPersisted = ModifiedTime && PlatformFile->GetTimeStamp(*NonSandboxPath) <= *ModifiedTime;
		return !bHasBeenPersisted;*/
		return false;
	});
}

bool FSandboxInstance::DeletedPackageExistsInNonSandbox(const FString& InFilename) const
{
	return PlatformFile->DeletedPackageExistsInNonSandbox(InFilename);
}

void FSandboxInstance::OnFileDeletionStateChanged(const FSandboxedPlatformFilePath& InFile, bool bIsDeleted)
{
	const bool bNeedsSave = (bIsDeleted && ManifestContent.DeletedFiles.Add(InFile.GetNonSandboxPath()))
		|| (!bIsDeleted && ManifestContent.DeletedFiles.Remove(InFile.GetNonSandboxPath()));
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
