// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxPlatformFile.h"

#include "Containers/UnrealString.h"
#include "Engine/GameEngine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "JsonObjectConverter.h"
#include "LogFileSandbox.h"
#include "Logging/LogVerbosity.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "SourceControlOperations.h"
#include "Templates/UniquePtr.h"
#include "Types/Sandbox/PersistArgs.h"
#include "Types/Sandbox/PersistResult.h"
#include "UObject/Linker.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "Utils/PackageSandboxUtils.h"
#include "Utils/SandboxUtils.h"

#if WITH_EDITOR
#include "DirectoryWatcherModule.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "FileHelpers.h"
#include "GameMapsSettings.h"
#include "IDirectoryWatcher.h"
#include "PackageTools.h"
#include "Selection.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Subsystems/EditorActorSubsystem.h"
#endif

class IDirectoryWatcher;

namespace UE::FileSandboxCore
{
FSandboxPlatformFile::FSandboxPlatformFile(const FString& InSandboxRootPath)
	: RootPath(InSandboxRootPath)
	, LowerLevel(nullptr)
	, bSandboxEnabled(false)
{
}

FSandboxPlatformFile::~FSandboxPlatformFile()
{
	IPlatformFile& CurrentPlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (LowerLevel && this == &CurrentPlatformFile)
	{
		FPlatformFileManager::Get().SetPlatformFile(*LowerLevel);
	}

	FPackageName::OnContentPathMounted().RemoveAll(this);
	FPackageName::OnContentPathDismounted().RemoveAll(this);

#if WITH_EDITOR
	if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcherIfLoaded())
	{
		for (FSandboxMountPoint& SandboxMountPoint : SandboxMountPoints)
		{
			if (SandboxMountPoint.OnDirectoryChangedHandle.IsValid())
			{
				DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(SandboxMountPoint.Path.GetSandboxPath(), SandboxMountPoint.OnDirectoryChangedHandle);
				SandboxMountPoint.OnDirectoryChangedHandle.Reset();
			}
		}
	}
#endif
}

FString FSandboxPlatformFile::GetSandboxRootPath() const
{
	return RootPath / TEXT("Sandbox");
}

void FSandboxPlatformFile::SetSandboxEnabled(bool bInEnabled)
{
	bSandboxEnabled = bInEnabled;
}

bool FSandboxPlatformFile::IsSandboxEnabled() const
{
	return bSandboxEnabled;
}

bool FSandboxPlatformFile::Initialize(IPlatformFile* Inner, const TCHAR* CmdLine)
{
	SetLowerLevel(Inner);
	
	LowerLevel->CreateDirectoryTree(*GetSandboxRootPath());

	// Set-up the initial set of content mount paths
	TArray<FString> RootPaths;
	FPackageName::QueryRootContentPaths(RootPaths);
	for (const FString& Path : RootPaths)
	{
		RegisterContentMountPath(Path, FPackageName::LongPackageNameToFilename(Path));
	}

	// Watch for new content mount paths
	FPackageName::OnContentPathMounted().AddRaw(this, &FSandboxPlatformFile::OnContentPathMounted);
	FPackageName::OnContentPathDismounted().AddRaw(this, &FSandboxPlatformFile::OnContentPathDismounted);

	bSandboxEnabled = true;
	FPlatformFileManager::Get().SetPlatformFile(*this);

#if WITH_EDITOR
	SynchronizeAssetRegistry();
#endif

	return true;
}

void FSandboxPlatformFile::Tick()
{
}

IPlatformFile* FSandboxPlatformFile::GetLowerLevel()
{
	return LowerLevel;
}

void FSandboxPlatformFile::SetLowerLevel(IPlatformFile* NewLowerLevel)
{
	check(NewLowerLevel && NewLowerLevel != this);
	LowerLevel = NewLowerLevel;
}

const TCHAR* FSandboxPlatformFile::GetName() const
{
	return TEXT("FSandboxPlatformFile");
}

bool FSandboxPlatformFile::FileExists(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return true;
		}
	}

	return LowerLevel->FileExists(*ResolvedPath.GetNonSandboxPath());
}

int64 FSandboxPlatformFile::FileSize(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return -1;
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->FileSize(*ResolvedPath.GetSandboxPath());
		}
	}

	return LowerLevel->FileSize(*ResolvedPath.GetNonSandboxPath());
}

bool FSandboxPlatformFile::DeleteFile(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		// Cannot delete again.
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		// Is file present outside of sandbox? E.g. existed before we entered sandbox. If so, mark as deleted.
		const bool bIsDeletingNonSandboxFile = !LowerLevel->FileExists(*ResolvedPath.GetSandboxPath());
		if (bIsDeletingNonSandboxFile)
		{
			MarkPathDeleted(ResolvedPath);
		}
		
		// File only present in sandbox? E.g. file created during sandbox, but then deleted again.
		const bool bIsDeletingFileCreatedInSandbox = LowerLevel->DeleteFile(*ResolvedPath.GetSandboxPath()); 
		
		const bool bPerformedDeleteOp = bIsDeletingNonSandboxFile || bIsDeletingFileCreatedInSandbox;
		if (bPerformedDeleteOp)
		{
			NotifyFileDeleted(ResolvedPath);
		}
		
		return bPerformedDeleteOp; 
	}

	return LowerLevel->DeleteFile(*ResolvedPath.GetNonSandboxPath());
}

bool FSandboxPlatformFile::IsReadOnly(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->IsReadOnly(*ResolvedPath.GetSandboxPath());
		}

		return false; // Can always overwrite missing sandbox files
	}

	return LowerLevel->IsReadOnly(*ResolvedPath.GetNonSandboxPath());
}

bool FSandboxPlatformFile::SetReadOnly(const TCHAR* Filename, bool bNewReadOnlyValue)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			if (bNewReadOnlyValue)
			{
				return true; // Do not allow sandbox files to be made read-only, but don't report failure
			}

			return LowerLevel->SetReadOnly(*ResolvedPath.GetSandboxPath(), bNewReadOnlyValue);
		}

		return false; // Do not attempt to modify the non-sandbox file
	}

	return LowerLevel->SetReadOnly(*ResolvedPath.GetNonSandboxPath(), bNewReadOnlyValue);
}

bool FSandboxPlatformFile::MoveFile(const TCHAR* To, const TCHAR* From)
{
	const FSandboxedPlatformFilePath ResolvedToPath = ToSandboxPath(To);
	const FSandboxedPlatformFilePath ResolvedFromPath = ToSandboxPath(From);

	if (ResolvedToPath.HasSandboxPath())
	{
		// Migrate any existing target file from outside the sandbox so the lower-level will fail to overwrite the existing file
		MigrateFileToSandbox(ResolvedToPath);

		if (ResolvedFromPath.HasSandboxPath())
		{
			// Sandbox -> Sandbox
			if (IsPathDeleted(ResolvedFromPath))
			{
				// Cannot move a deleted file
				return false;
			}

			bool bSuccess = false;
			if (LowerLevel->FileExists(*ResolvedFromPath.GetSandboxPath()))
			{
				// Moving an internal sandbox file - can move
				bSuccess = LowerLevel->MoveFile(*ResolvedToPath.GetSandboxPath(), *ResolvedFromPath.GetSandboxPath());
			}
			else
			{
				// Moving an external sandbox file - must copy
				bSuccess = LowerLevel->CopyFile(*ResolvedToPath.GetSandboxPath(), *ResolvedFromPath.GetNonSandboxPath());
			}

			if (bSuccess)
			{
				ClearPathDeleted(ResolvedToPath);
				MarkPathDeleted(ResolvedFromPath);
				NotifyFileDeleted(ResolvedFromPath);
			}

			return bSuccess;
		}
		else
		{
			// Non-sandbox -> Sandbox
			if (LowerLevel->MoveFile(*ResolvedToPath.GetSandboxPath(), *ResolvedFromPath.GetNonSandboxPath()))
			{
				ClearPathDeleted(ResolvedToPath);
				return true;
			}
			return false;
		}
	}
	else if (ResolvedFromPath.HasSandboxPath())
	{
		// Sandbox -> Non-sandbox
		if (IsPathDeleted(ResolvedFromPath))
		{
			// Cannot move a deleted file
			return false;
		}

		bool bSuccess = false;
		if (LowerLevel->FileExists(*ResolvedFromPath.GetSandboxPath()))
		{
			// Moving an internal sandbox file - can move
			bSuccess = LowerLevel->MoveFile(*ResolvedToPath.GetNonSandboxPath(), *ResolvedFromPath.GetSandboxPath());
		}
		else
		{
			// Moving an external sandbox file - must copy
			bSuccess = LowerLevel->CopyFile(*ResolvedToPath.GetNonSandboxPath(), *ResolvedFromPath.GetNonSandboxPath());
		}

		// ResolvedFromPath may be a file that was added in the sandbox, so the non-sandbox counterpart may not exist.
		// We can get into this path when From = new .uasset, and To = a .temp file (some engine ops create temp, backup files of assets).
		const bool bNeedsMarkForRemove = LowerLevel->FileExists(*ResolvedFromPath.GetNonSandboxPath());
		if (bSuccess && bNeedsMarkForRemove)
		{
			MarkPathDeleted(ResolvedFromPath);
			NotifyFileDeleted(ResolvedFromPath);
		}

		return bSuccess;
	}

	// Non-sandbox -> Non-sandbox
	return LowerLevel->MoveFile(*ResolvedToPath.GetNonSandboxPath(), *ResolvedFromPath.GetNonSandboxPath());
}

FDateTime FSandboxPlatformFile::GetTimeStamp(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return FDateTime::MinValue();
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->GetTimeStamp(*ResolvedPath.GetSandboxPath());
		}
	}

	return LowerLevel->GetTimeStamp(*ResolvedPath.GetNonSandboxPath());
}

void FSandboxPlatformFile::SetTimeStamp(const TCHAR* Filename, FDateTime DateTime)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return;
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->SetTimeStamp(*ResolvedPath.GetSandboxPath(), DateTime);
		}

		return; // Do not attempt to modify the non-sandbox file
	}

	return LowerLevel->SetTimeStamp(*ResolvedPath.GetNonSandboxPath(), DateTime);
}

FDateTime FSandboxPlatformFile::GetAccessTimeStamp(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return FDateTime::MinValue();
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->GetAccessTimeStamp(*ResolvedPath.GetSandboxPath());
		}
	}

	return LowerLevel->GetAccessTimeStamp(*ResolvedPath.GetNonSandboxPath());
}

FString FSandboxPlatformFile::GetFilenameOnDisk(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);
	return LowerLevel->GetFilenameOnDisk(*ResolvedPath.GetNonSandboxPath());
}

IFileHandle* FSandboxPlatformFile::OpenRead(const TCHAR* Filename, bool bAllowWrite)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return nullptr;
		}

		if (bAllowWrite)
		{
			MigrateFileToSandbox(ResolvedPath);
		}

		if (bAllowWrite || LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->OpenRead(*ResolvedPath.GetSandboxPath(), bAllowWrite);
		}
	}

	return LowerLevel->OpenRead(*ResolvedPath.GetNonSandboxPath(), bAllowWrite);
}

IFileHandle* FSandboxPlatformFile::OpenReadNoBuffering(const TCHAR* Filename, bool bAllowWrite)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return nullptr;
		}

		if (bAllowWrite)
		{
			MigrateFileToSandbox(ResolvedPath);
		}

		if (bAllowWrite || LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->OpenReadNoBuffering(*ResolvedPath.GetSandboxPath(), bAllowWrite);
		}
	}

	return LowerLevel->OpenReadNoBuffering(*ResolvedPath.GetNonSandboxPath(), bAllowWrite);
}

IFileHandle* FSandboxPlatformFile::OpenWrite(const TCHAR* Filename, bool bAppend, bool bAllowRead)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		MigrateFileToSandbox(ResolvedPath);

		IFileHandle* Handle = LowerLevel->OpenWrite(*ResolvedPath.GetSandboxPath(), bAppend, bAllowRead);
		if (Handle)
		{
			ClearPathDeleted(ResolvedPath);
		}
		return Handle;
	}

	return LowerLevel->OpenWrite(*ResolvedPath.GetNonSandboxPath(), bAppend, bAllowRead);
}

bool FSandboxPlatformFile::DirectoryExists(const TCHAR* Directory)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Directory);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		if (LowerLevel->DirectoryExists(*ResolvedPath.GetSandboxPath()))
		{
			return true;
		}
	}

	return LowerLevel->DirectoryExists(*ResolvedPath.GetNonSandboxPath());
}

bool FSandboxPlatformFile::CreateDirectory(const TCHAR* Directory)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Directory);

	if (ResolvedPath.HasSandboxPath())
	{
		if (LowerLevel->CreateDirectory(*ResolvedPath.GetSandboxPath()))
		{
			ClearPathDeleted(ResolvedPath);
			return true;
		}

		return false; // Do not attempt to create the non-sandbox directory
	}

	return LowerLevel->CreateDirectory(*ResolvedPath.GetNonSandboxPath());
}

bool FSandboxPlatformFile::DeleteDirectory(const TCHAR* Directory)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Directory);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return true;
		}

		// Iterate the directory to validate that it is really empty before deleting it
		const TArray<FDirectoryItem> DirectoryItems = GetDirectoryContents(ResolvedPath, Directory);
		if (DirectoryItems.Num() == 0 && (!LowerLevel->DirectoryExists(*ResolvedPath.GetSandboxPath()) || LowerLevel->DeleteDirectory(*ResolvedPath.GetSandboxPath())))
		{
			MarkPathDeleted(ResolvedPath);
			return true;
		}

		return false; // Do not attempt to create the non-sandbox directory
	}

	return LowerLevel->DeleteDirectory(*ResolvedPath.GetNonSandboxPath());
}

FFileStatData FSandboxPlatformFile::GetStatData(const TCHAR* FilenameOrDirectory)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(FilenameOrDirectory);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return FFileStatData();
		}

		if (LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->GetStatData(*ResolvedPath.GetSandboxPath());
		}

		FFileStatData StatData = LowerLevel->GetStatData(*ResolvedPath.GetNonSandboxPath());
		// Sandbox files are always writeable.
		StatData.bIsReadOnly = false;
		return StatData;
	}

	return LowerLevel->GetStatData(*ResolvedPath.GetNonSandboxPath());
}

bool FSandboxPlatformFile::IterateDirectory(const TCHAR* Directory, FDirectoryVisitor& Visitor)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Directory);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		const TArray<FDirectoryItem> DirectoryItems = GetDirectoryContents(ResolvedPath, Directory);
		for (const FDirectoryItem& DirectoryItem : DirectoryItems)
		{
			if (!Visitor.CallShouldVisitAndVisit(*DirectoryItem.Path, DirectoryItem.StatData.bIsDirectory))
			{
				return false;
			}
		}

		return true;
	}

	return LowerLevel->IterateDirectory(Directory, Visitor); // Note: Using the path we were given here to ensure the calling code gets the expected path
}

bool FSandboxPlatformFile::IterateDirectoryStat(const TCHAR* Directory, FDirectoryStatVisitor& Visitor)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Directory);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath))
		{
			return false;
		}

		const TArray<FDirectoryItem> DirectoryItems = GetDirectoryContents(ResolvedPath, Directory);
		for (const FDirectoryItem& DirectoryItem : DirectoryItems)
		{
			if (!Visitor.CallShouldVisitAndVisit(*DirectoryItem.Path, DirectoryItem.StatData))
			{
				return false;
			}
		}

		return true;
	}

	return LowerLevel->IterateDirectoryStat(Directory, Visitor); // Note: Using the path we were given here to ensure the calling code gets the expected path
}

IAsyncReadFileHandle* FSandboxPlatformFile::OpenAsyncRead(const TCHAR* Filename, bool bAllowWrite /*= false*/)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath) || LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->OpenAsyncRead(*ResolvedPath.GetSandboxPath(), bAllowWrite);
		}
	}

	return LowerLevel->OpenAsyncRead(*ResolvedPath.GetNonSandboxPath(), bAllowWrite);
}

void FSandboxPlatformFile::SetAsyncMinimumPriority(EAsyncIOPriorityAndFlags MinPriority)
{
	LowerLevel->SetAsyncMinimumPriority(MinPriority);
}

FString FSandboxPlatformFile::ConvertToAbsolutePathForExternalAppForRead(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		if (IsPathDeleted(ResolvedPath) || LowerLevel->FileExists(*ResolvedPath.GetSandboxPath()))
		{
			return LowerLevel->ConvertToAbsolutePathForExternalAppForRead(*ResolvedPath.GetSandboxPath());
		}
	}

	return LowerLevel->ConvertToAbsolutePathForExternalAppForRead(*ResolvedPath.GetNonSandboxPath());
}

FString FSandboxPlatformFile::ConvertToAbsolutePathForExternalAppForWrite(const TCHAR* Filename)
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(Filename);

	if (ResolvedPath.HasSandboxPath())
	{
		return LowerLevel->ConvertToAbsolutePathForExternalAppForWrite(*ResolvedPath.GetSandboxPath());
	}

	return LowerLevel->ConvertToAbsolutePathForExternalAppForWrite(*ResolvedPath.GetNonSandboxPath());
}


bool FSandboxPlatformFile::CopyFileWithSCC(
	ISourceControlProvider& InSourceControlProvider, 
	const TCHAR* InToFilename,
	const TCHAR* InFromFilename,
	const FPersistArgs& InParam,
	FPersistResult& OutResult
	)
{
	// If this file maps to a package then we need to flush its linker so that we can overwrite the file on disk
	FlushPackageFile(InToFilename);

	// Get the source control state of the destination file
	FSourceControlStatePtr ToFileSCCState;
	if (InSourceControlProvider.IsEnabled())
	{
		ToFileSCCState = InSourceControlProvider.GetState(InToFilename, EStateCacheUsage::ForceUpdate);
	}

	// We don't need to do anything with source control if the file is already checked-out or added
	const bool bRequiresSCCAction = ToFileSCCState && !ToFileSCCState->IsCheckedOut() && !ToFileSCCState->IsAdded();

	// If the file can be checked-out, do so now
	if (bRequiresSCCAction && ToFileSCCState->IsSourceControlled())
	{
		if (ToFileSCCState->CanCheckout() && InSourceControlProvider.UsesCheckout())
		{
			TArray<FString> FilesToBeCheckedOut;
			FilesToBeCheckedOut.Add(InToFilename);

			if (InSourceControlProvider.Execute(ISourceControlOperation::Create<FCheckOut>(), FilesToBeCheckedOut) != ECommandResult::Succeeded)
			{
				FText Failure = FText::Format(
					NSLOCTEXT("Concert", "CheckoutFileFailure", "Failed to check-out file '{0}' from revision control when persiting sandbox state!"),
					FText::FromString(InToFilename));
				UE_LOG(LogFileSandbox, Warning, TEXT("%s"),  *Failure.ToString());
				OutResult.FailureReasons.Add(MoveTemp(Failure));
				return false;
			}
		}
		else
		{
			FText Failure = FText::Format(
				NSLOCTEXT("Concert", "CanCheckoutFileFailure", "Can't check-out file '{0}' from revision control when persiting sandbox state!"),
				FText::FromString(InToFilename));
			UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
			OutResult.FailureReasons.Add(MoveTemp(Failure));
			return false;
		}
	}
	else if (InParam.bShouldMakeWritableIfNoSourceControl)
	{
		if (LowerLevel->FileExists(InToFilename) && !LowerLevel->SetReadOnly(InToFilename, false))
		{
			FText Failure = FText::Format(
				NSLOCTEXT("Concert", "CanMakeWritable", "Can't make file '{0}' writable when persiting sandbox state!"),
				FText::FromString(InToFilename));
			UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
			OutResult.FailureReasons.Add(MoveTemp(Failure));
			return false;
		}
	}

	// Copy the on-disk sandbox file
	FString ToFileDir = FPaths::GetPath(InToFilename);
	if (!CreateDirectoryTree(*ToFileDir) || !LowerLevel->CopyFile(InToFilename, InFromFilename, EPlatformFileRead::None, EPlatformFileWrite::AttemptDeleteAndCreate))
	{
		FText Failure = FText::Format(
			NSLOCTEXT("Concert", "CopyFileFailure", "Failed to copy file '{0}' (from '{1}') when persiting sandbox state!"),
			FText::FromString(InToFilename), FText::FromString(InFromFilename));
		UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
		OutResult.FailureReasons.Add(MoveTemp(Failure));
		return false;
	}

		// If the file is new, add it to source control now
	if (bRequiresSCCAction && !ToFileSCCState->IsSourceControlled())
	{
		TArray<FString> FilesToBeAdded;
		FilesToBeAdded.Add(InToFilename);

		if (InSourceControlProvider.Execute(ISourceControlOperation::Create<FMarkForAdd>(), FilesToBeAdded) != ECommandResult::Succeeded)
		{
			FText Failure = FText::Format(
				NSLOCTEXT("Concert", "AddFileFailure", "Failed to add file '{0}' to revision control when persiting sandbox state!"),
				FText::FromString(InToFilename));
			UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
			OutResult.FailureReasons.Add(MoveTemp(Failure));
			return false;
		}
	}
	return true;
}

bool FSandboxPlatformFile::DeleteFileWithSCC(ISourceControlProvider& InSourceControlProvider, const TCHAR* InFilename, FPersistResult& OutResult)
{
	// If this file maps to a package then we need to flush its linker so that we can remove the file from disk
	FlushPackageFile(InFilename);

	// Get the source control state of the file
	const FSourceControlStatePtr FileSCCState = InSourceControlProvider.IsEnabled() 
		? InSourceControlProvider.GetState(InFilename, EStateCacheUsage::ForceUpdate) : nullptr;
	// Try and let source control remove the file first
	if (FileSCCState && FileSCCState->IsSourceControlled())
	{
		const bool bAdded = FileSCCState->IsAdded();

		if (bAdded || FileSCCState->IsCheckedOut())
		{
			if (InSourceControlProvider.Execute(ISourceControlOperation::Create<FRevert>(), InFilename) != ECommandResult::Succeeded)
			{
				FText Failure = FText::Format(NSLOCTEXT("Concert", "RevertFileFailure", "Failed to revert file '{0}' to revision control when persisting sandbox state!"), FText::FromString(InFilename));
				UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
				OutResult.FailureReasons.Add(MoveTemp(Failure));
				return false;
			}
		}
		
		// If the file was marked for add, then revert is guaranteed to remove the file; it is invalid to call delete on that file again.
		if (!bAdded && InSourceControlProvider.Execute(ISourceControlOperation::Create<FDelete>(), InFilename) != ECommandResult::Succeeded)
		{
			FText Failure = FText::Format(NSLOCTEXT("Concert", "DeleteSCCFileFailure", "Failed to delete file '{0}' from revision control when persiting sandbox state!"), FText::FromString(InFilename));
			UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
			OutResult.FailureReasons.Add(MoveTemp(Failure));
			return false;
		}
	}

	// Delete file if it still exists
	if (LowerLevel->FileExists(InFilename) && !LowerLevel->DeleteFile(InFilename))
	{
		FText Failure = FText::Format(NSLOCTEXT("Concert", "DeleteFileFailure", "Failed to delete file '{0}' when persiting sandbox state!"), FText::FromString(InFilename));
		UE_LOG(LogFileSandbox, Warning, TEXT("%s"), *Failure.ToString());
		OutResult.FailureReasons.Add(MoveTemp(Failure));
		return false;
	}
	return true;
}

FPersistResult FSandboxPlatformFile::PersistSandbox(ISourceControlProvider& InSourceControlProvider,
	FPersistArgs InParams, TFunctionRef<void(const FSandboxedPlatformFilePath&, EPersistedFileType)> InOnPersistFile
	)
{
	FPersistResult OutResult;
	// We need to disable the sandbox while we do this
	bool bFullOperationSuccess = true;
	TGuardValue<TAtomic<bool>, bool> DisableSandboxGuard(bSandboxEnabled, false);
	for (const FString& File : InParams.Files)
	{
		const FSandboxedPlatformFilePath FilePath = ToSandboxPath(File, true);
		const EPersistedFileType Type = IsPathDeleted(FilePath) ? EPersistedFileType::Deleted : EPersistedFileType::Moved; 
		const bool bSuccess = Type == EPersistedFileType::Deleted
			? DeleteFileWithSCC(InSourceControlProvider, *FilePath.GetNonSandboxPath(), OutResult)
			: CopyFileWithSCC(InSourceControlProvider, *FilePath.GetNonSandboxPath(), *FilePath.GetSandboxPath(), InParams, OutResult);

		// if the file operation was successful, mark the file as persisted
		if (bSuccess)
		{
			InOnPersistFile(FilePath, Type);
		}

		bFullOperationSuccess &= bSuccess;
	}
	OutResult.PersistStatus = bFullOperationSuccess ? EPersistStatus::Success : EPersistStatus::Failure;
	return OutResult;
}

void FSandboxPlatformFile::DiscardSandbox(
	TArray<FName>& OutPackagesPendingHotReload, TArray<FName>& OutPackagesPendingPurge, TArray<FFileChangeData>* OutFileChanges
	)
{
	// We need to disable the sandbox while we do this
	TGuardValue<TAtomic<bool>, bool> DisableSandboxGuard(bSandboxEnabled, false);

	TArray<FFileChangeData> FileChanges;

	// Add any files that were deleted by the sandbox but exist in the non-sandbox directory
	{
		FScopeLock DeletedSandboxPathsLock(&DeletedSandboxPathsCS);
		for (auto It = DeletedSandboxPaths.CreateIterator(); It; ++It)
		{
			const FNonSandboxPath& NonSandboxPath = *It;
			
			// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
			FName PackageName;
			FlushPackageFile(NonSandboxPath, &PackageName);

			if (LowerLevel->FileExists(*NonSandboxPath))
			{
				if (!PackageName.IsNone())
				{
					OutPackagesPendingHotReload.Add(PackageName);
				}
				FileChanges.Emplace(NonSandboxPath, FFileChangeData::FCA_Added);
			}
			It.RemoveCurrent();
			continue;
		}

		// Clear the deleted path information
		DeletedSandboxPaths.Reset();
	}

	{
		FScopeLock SandboxMountPointsLock(&SandboxMountPointsCS);
		for (const FSandboxMountPoint& SandboxMountPoint : SandboxMountPoints)
		{
			// Modify any files that exist in both the non-sandbox and sandbox directories
			// Delete any files that exist in the sandbox but don't exist in the non-sandbox directory
			LowerLevel->IterateDirectoryRecursively(*SandboxMountPoint.Path.GetSandboxPath(), [this, &SandboxMountPoint, &FileChanges, &OutPackagesPendingHotReload, &OutPackagesPendingPurge](const TCHAR* InFilenameOrDirectory, const bool InIsDirectory) -> bool
			{
				if (!InIsDirectory)
				{
					const FSandboxedPlatformFilePath RemappedFilePath = FSandboxedPlatformFilePath::CreateNonSandboxPath(FPaths::ConvertRelativePathToFull(InFilenameOrDirectory), SandboxMountPoint.Path);

					// If this file maps to a package then we need to flush its linker so that we can remove the file from the sandbox
					FName PackageName;
					FlushPackageFile(RemappedFilePath.GetNonSandboxPath(), &PackageName, false);

					if (LowerLevel->FileExists(*RemappedFilePath.GetNonSandboxPath()))
					{
						if (!PackageName.IsNone())
						{
							OutPackagesPendingHotReload.Add(PackageName);
							OutPackagesPendingPurge.Remove(PackageName);
						}
						
						FileChanges.Emplace(RemappedFilePath.GetNonSandboxPath(), FFileChangeData::FCA_Modified);
					}
					else
					{
						if (!PackageName.IsNone())
						{
							OutPackagesPendingPurge.Add(PackageName);
							OutPackagesPendingHotReload.Remove(PackageName);
						}
						
						FileChanges.Emplace(RemappedFilePath.GetNonSandboxPath(), FFileChangeData::FCA_Removed);
					}
				}
				return true; // Continue iteration
			});

			//FString SandboxRootPath = GetSandboxRootPath();
			//FString Stashed = SandboxRootPath.Replace(TEXT("Sandbox"), TEXT("Stashed"));
			//LowerLevel->MoveFile(SandboxRootPath, Stashed);
			// Delete everything under the mount point
			//LowerLevel->IterateDirectory(*SandboxMountPoint.Path.GetSandboxPath(), [this](const TCHAR* InFilenameOrDirectory, const bool InIsDirectory) -> bool
			//{
			//	if (InIsDirectory)
			//	{
			//		LowerLevel->DeleteDirectoryRecursively(InFilenameOrDirectory);
			//	}
			//	else
			//	{
			//		LowerLevel->DeleteFile(InFilenameOrDirectory);
			//	}
			//	return true; // Continue iteration
			//});
		}
	}

#if WITH_EDITOR
	// Notify that the sandboxed directories have been restored to their original state
	if (FDirectoryWatcherModule* DirectoryWatcherModule = GetDirectoryWatcherModuleIfLoaded())
	{
		if (FileChanges.Num() > 0)
		{
			DirectoryWatcherModule->RegisterExternalChanges(FileChanges);

			// Force a sync of the Asset Registry immediately to process the
			// file changes. This ensures that the Asset Registry is brought
			// up to date especially after file/package deletes, since
			// otherwise it may not get updated before packages are hot
			// reloaded and stale entries could still be present in the
			// registry.
			SynchronizeAssetRegistry();
		}
	}
#endif

	if (OutFileChanges)
	{
		*OutFileChanges = MoveTemp(FileChanges);
	}
}

TArray<FString> FSandboxPlatformFile::GatherSandboxChangedFilenames() const
{
	TArray<FString> ChangedFiles;
	
	// Gather deleted paths
	{
		const FScopeLock DeletedSandboxPathsLock(&DeletedSandboxPathsCS);
		ChangedFiles.Reserve(DeletedSandboxPaths.Num());
		Algo::TransformIf(DeletedSandboxPaths, ChangedFiles,
			[this](const FNonSandboxPath& DeletedPath)
			{
				return LowerLevel->FileExists(*DeletedPath);
			},
			[this](const FNonSandboxPath& DeletedPath)
			{
				return DeletedPath;
			});
	}

	// Gather mounts files
	{
		const FScopeLock SandboxMountPointsLock(&SandboxMountPointsCS);
		for (const FSandboxMountPoint& MountPoint : SandboxMountPoints)
		{
			LowerLevel->IterateDirectoryRecursively(*MountPoint.Path.GetSandboxPath(), [this, &MountPoint, &ChangedFiles](const TCHAR* InFilenameOrDirectory, const bool InIsDirectory) -> bool
			{
				if (InIsDirectory)
				{
					return true;
				}

				const FSandboxedPlatformFilePath Path = FSandboxedPlatformFilePath::CreateNonSandboxPath(
					FPaths::ConvertRelativePathToFull(InFilenameOrDirectory), MountPoint.Path
					);
				ChangedFiles.Add(Path.GetNonSandboxPath());
				return true; // continue iteration
			});
		}
	}

	return ChangedFiles;
}

bool FSandboxPlatformFile::DeletedPackageExistsInNonSandbox(FString InFilename) const
{
	const FSandboxedPlatformFilePath ResolvedPath = ToSandboxPath(MoveTemp(InFilename));
	return ResolvedPath.HasSandboxPath()
		&& IsPathDeleted(ResolvedPath)
		&& LowerLevel->FileExists(*ResolvedPath.GetNonSandboxPath());
}

void FSandboxPlatformFile::OnContentPathMounted(const FString& InAssetPath, const FString& InFilesystemPath)
{
	RegisterContentMountPath(InAssetPath, InFilesystemPath);
}

void FSandboxPlatformFile::OnContentPathDismounted(const FString& InAssetPath, const FString& InFilesystemPath)
{
	UnregisterContentMountPath(InAssetPath, InFilesystemPath);
}

void FSandboxPlatformFile::RegisterContentMountPath(const FString& InAssetPath, const FString& InFilesystemPath)
{
	FString AbsoluteSandboxPath = FPaths::ConvertRelativePathToFull(GetSandboxRootPath() / InAssetPath) / TEXT("");
	FString AbsoluteNonSandboxPath = FPaths::ConvertRelativePathToFull(InFilesystemPath) / TEXT("");
	const bool bCreatedDirectory = LowerLevel->CreateDirectory(*AbsoluteSandboxPath);
	
	UE_CLOG(!bCreatedDirectory, LogFileSandbox, Error,
		TEXT("Failed to create sandboxed mount directory %s for mount point %s"),
		*AbsoluteSandboxPath, *AbsoluteNonSandboxPath
		);
	
	if (bCreatedDirectory)
	{
		const FScopeLock SandboxMountPointsLock(&SandboxMountPointsCS);

		FSandboxMountPoint& SandboxMountPoint = SandboxMountPoints.Add_GetRef(
			FSandboxMountPoint{ FSandboxedPlatformFilePath(MoveTemp(AbsoluteNonSandboxPath), MoveTemp(AbsoluteSandboxPath)) }
			);
#if WITH_EDITOR
		if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcher())
		{
			DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(
				SandboxMountPoint.Path.GetSandboxPath(), 
				IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &FSandboxPlatformFile::OnSandboxDirectoryChanged, SandboxMountPoint.Path), 
				SandboxMountPoint.OnDirectoryChangedHandle, IDirectoryWatcher::IncludeDirectoryChanges
				);
		}
#endif
	}
}

void FSandboxPlatformFile::UnregisterContentMountPath(const FString& InAssetPath, const FString& InFilesystemPath)
{
	const FString AbsoluteSandboxPath = FPaths::ConvertRelativePathToFull(GetSandboxRootPath() / InAssetPath) / TEXT("");
	{
		const FScopeLock DeletedSandboxPathsLock(&DeletedSandboxPathsCS);
		for (auto It = DeletedSandboxPaths.CreateIterator(); It; ++It)
		{
			const FSandboxedPlatformFilePath SandboxPath = ToSandboxPath_Absolute(*It);
			if (SandboxPath.GetSandboxPath().StartsWith(AbsoluteSandboxPath))
			{
				It.RemoveCurrent();
				continue;
			}
		}
	}
	
	{
		const FScopeLock SandboxMountPointsLock(&SandboxMountPointsCS);
		SandboxMountPoints.RemoveAll([&AbsoluteSandboxPath](FSandboxMountPoint& InSandboxMountPoint) -> bool
		{
			const bool bShouldRemove = InSandboxMountPoint.Path.GetSandboxPath() == AbsoluteSandboxPath;
#if WITH_EDITOR
			if (bShouldRemove && InSandboxMountPoint.OnDirectoryChangedHandle.IsValid())
			{
				if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcherIfLoaded())
				{
					DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(InSandboxMountPoint.Path.GetSandboxPath(), InSandboxMountPoint.OnDirectoryChangedHandle);
					InSandboxMountPoint.OnDirectoryChangedHandle.Reset();
				}
			}
#endif
			return bShouldRemove;
		});
	}
	LowerLevel->DeleteDirectoryRecursively(*AbsoluteSandboxPath);
}

FSandboxedPlatformFilePath FSandboxPlatformFile::ToSandboxPath(FString InFilename, const bool bEvenIfDisabled) const
{
	return ToSandboxPath_Absolute(FPaths::ConvertRelativePathToFull(MoveTemp(InFilename)), bEvenIfDisabled);
}

FSandboxedPlatformFilePath FSandboxPlatformFile::ToSandboxPath_Absolute(FString InFilename, const bool bEvenIfDisabled) const
{
	if (bEvenIfDisabled || IsSandboxEnabled())
	{
		FScopeLock SandboxMountPointsLock(&SandboxMountPointsCS);
		for (const FSandboxMountPoint& SandboxMountPoint : SandboxMountPoints)
		{
			// Mount point are stored with a trailing slash to prevent matching mount point with similar names -> (/Bla/Content, /Bla/ContentSupreme)
			// So we test without the slash to make sure with can match mount point directly -> (/Bla/Content match /Bla/Content/)
			const FString& PathStr = SandboxMountPoint.Path.GetNonSandboxPath();
			int32 PathStrNoSlashLength = PathStr.Len() - 1;
			if (FCString::Strnicmp(*InFilename, *PathStr, PathStrNoSlashLength) == 0 && (InFilename.Len() == PathStrNoSlashLength || InFilename[PathStrNoSlashLength] == TEXT('/')))
			{
				return FSandboxedPlatformFilePath::CreateSandboxPath(MoveTemp(InFilename), SandboxMountPoint.Path);
			}
		}
	}

	return FSandboxedPlatformFilePath(MoveTemp(InFilename));
}

FSandboxedPlatformFilePath FSandboxPlatformFile::FromSandboxPath(FString InFilename) const
{
	return FromSandboxPath_Absolute(FPaths::ConvertRelativePathToFull(MoveTemp(InFilename)));
}

FSandboxedPlatformFilePath FSandboxPlatformFile::FromSandboxPath_Absolute(FString InFilename) const
{
	FScopeLock SandboxMountPointsLock(&SandboxMountPointsCS);

	for (const FSandboxMountPoint& SandboxMountPoint : SandboxMountPoints)
	{
		// Mount point are stored with a trailing slash to prevent matching mount point with similar names -> (/Bla/Content, /Bla/ContentSupreme)
		// So we test without the slash to make sure with can match mount point directly -> (/Bla/Content match /Bla/Content/)
		const FString& PathStr = SandboxMountPoint.Path.GetSandboxPath();
		int32 PathStrNoSlashLength = PathStr.Len() - 1;
		if (FCString::Strnicmp(*InFilename, *PathStr, PathStrNoSlashLength) == 0 && (InFilename.Len() == PathStrNoSlashLength || InFilename[PathStrNoSlashLength] == TEXT('/')))
		{
			return FSandboxedPlatformFilePath::CreateNonSandboxPath(MoveTemp(InFilename), SandboxMountPoint.Path);
		}
	}

	return FSandboxedPlatformFilePath(MoveTemp(InFilename));
}

bool FSandboxPlatformFile::IsPathDeleted(const FSandboxedPlatformFilePath& InPath) const
{
	FScopeLock DeletedSandboxPathsLock(&DeletedSandboxPathsCS);
	return DeletedSandboxPaths.Contains(InPath.GetNonSandboxPath());
}

void FSandboxPlatformFile::MarkPathDeleted(const FSandboxedPlatformFilePath& InPath)
{
	const FNonSandboxPath& NonSandboxPath = InPath.GetNonSandboxPath();
	const bool bIsNonSandbox = LowerLevel->FileExists(*NonSandboxPath) || LowerLevel->DirectoryExists(*NonSandboxPath);
	// If the file or directory does not exist, it cannot be marked as deleted. This ensure is a sanity check that our logic is correct.
	if (!ensureAlways(bIsNonSandbox))
	{
		return;
	}
	
	bool bAlreadyInSet = false;
	DeletedSandboxPaths.Add(InPath.GetNonSandboxPath(), &bAlreadyInSet);
	const bool bMadeChanges = !bAlreadyInSet;
	
	if (bMadeChanges)
	{
		OnNonSandboxFileDeletedDelegate.Broadcast(InPath, true);
	}
}

void FSandboxPlatformFile::ClearPathDeleted(const FSandboxedPlatformFilePath& InPath)
{
	const int32 NumRemoved = DeletedSandboxPaths.Remove(InPath.GetNonSandboxPath());
	const bool bMadeChanges = NumRemoved > 0;
	
	if (bMadeChanges)
	{
		OnNonSandboxFileDeletedDelegate.Broadcast(InPath, false);
	}
}

void FSandboxPlatformFile::NotifyFileDeleted(const FSandboxedPlatformFilePath& InPath)
{
	if (!IsSandboxEnabled())
	{
		return;
	}

#if WITH_EDITOR
	if (FDirectoryWatcherModule* DirectoryWatcherModule = GetDirectoryWatcherModuleIfLoaded())
	{
		FFileChangeData FileChange(InPath.GetNonSandboxPath(), FFileChangeData::FCA_Removed);
		DirectoryWatcherModule->RegisterExternalChanges(TArrayView<const FFileChangeData>(&FileChange, 1));
	}
#endif
}

void FSandboxPlatformFile::MigrateFileToSandbox(const FSandboxedPlatformFilePath& InPath) const
{
	checkf(InPath.HasSandboxPath(), TEXT("MigrateFileToSandbox requires a sandbox path to be set!"));

	// Migrate the non-sandbox directory structure to the sandbox
	{
		const FString SandboxDirectoryPath = FPaths::GetPath(InPath.GetSandboxPath());

		// We create the directory if no part of it has been explicitly deleted in this sandbox
		bool bCreateDirectory = true;
		{
			// Walk the paths backwards for as long as they match (which is the sandbox relative part of the paths)
			FSandboxedPlatformFilePath TmpSandboxFilePath(FPaths::GetPath(InPath.GetNonSandboxPath()), CopyTemp(SandboxDirectoryPath));
			while (FPaths::GetBaseFilename(TmpSandboxFilePath.GetNonSandboxPath()) == FPaths::GetBaseFilename(TmpSandboxFilePath.GetSandboxPath()))
			{
				if (IsPathDeleted(TmpSandboxFilePath))
				{
					bCreateDirectory = false;
					break;
				}
				TmpSandboxFilePath = FSandboxedPlatformFilePath(FPaths::GetPath(TmpSandboxFilePath.GetNonSandboxPath()), FPaths::GetPath(TmpSandboxFilePath.GetSandboxPath()));
			}
		}
		if (bCreateDirectory)
		{
			LowerLevel->CreateDirectoryTree(*SandboxDirectoryPath);
		}
	}

	if (IsPathDeleted(InPath))
	{
		// Sandbox has explicitly deleted this file - don't resurrect it from the non-sandbox file
		return;
	}

	if (LowerLevel->FileExists(*InPath.GetSandboxPath()))
	{
		UE_LOG(LogFileSandbox, Verbose, TEXT("MigrateFileToSandbox: Sandbox has the file %s already at this location. Nothing to do."), *InPath.GetSandboxPath() );
		// Sandbox already has a file at this location - nothing to do
		return;
	}

	if (!LowerLevel->FileExists(*InPath.GetNonSandboxPath()))
	{
		UE_LOG(LogFileSandbox, Verbose, TEXT("MigrateFileToSandbox: There is no file %s at this location. Nothing to do."), *InPath.GetNonSandboxPath() );
		// Non-sandbox has no file at this location - nothing to do
		return;
	}

	UE_LOG(LogFileSandbox, Verbose, TEXT("MigrateFileToSandbox: Copying file %s into the sandbox."), *InPath.GetNonSandboxPath() );
	// Copy the file into the sandbox
	LowerLevel->CopyFile(*InPath.GetSandboxPath(), *InPath.GetNonSandboxPath());

	// Ensure the migrated file is writable
	LowerLevel->SetReadOnly(*InPath.GetSandboxPath(), false);
}

TArray<FSandboxPlatformFile::FDirectoryItem> FSandboxPlatformFile::GetDirectoryContents(const FSandboxedPlatformFilePath& InPath, const TCHAR* InDirBase) const
{
	checkf(InPath.HasSandboxPath(), TEXT("GetDirectoryContents requires a sandbox path to be set!"));
	TMap<FString, FFileStatData> FoundItems;

	// Gather the items, the sandbox iteration is straightforward
	LowerLevel->IterateDirectoryStat(*InPath.GetSandboxPath(), [&FoundItems](const TCHAR* FilenameOrDirectory, const FFileStatData& StatData)
	{
		FoundItems.Add(FPaths::GetCleanFilename(FilenameOrDirectory), StatData);
		return true;
	});
	// Gather the non-sandbox, validating we haven't already gathered the sandbox equivalent or the file/dir is marked as deleted
	LowerLevel->IterateDirectoryStat(*InPath.GetNonSandboxPath(), [this, &InPath, &FoundItems](const TCHAR* FilenameOrDirectory, const FFileStatData& StatData)
	{
		FString SandboxFilenameOrDirectory = FilenameOrDirectory;
		FString CleanFilenameOrDir = FPaths::GetCleanFilename(SandboxFilenameOrDirectory);

		if (!FoundItems.Contains(CleanFilenameOrDir) &&
			!IsPathDeleted(FSandboxedPlatformFilePath::CreateSandboxPath(MoveTemp(SandboxFilenameOrDirectory), InPath)))
		{
			FoundItems.Add(MoveTemp(CleanFilenameOrDir), StatData);
		}
		return true;
	});

	// Turn the found items in an array and re-base on InDirBase
	FString DirBase(InDirBase);
	TArray<FDirectoryItem> DirectoryContents;
	DirectoryContents.Reserve(FoundItems.Num());
	for (const auto& FoundItemPair : FoundItems)
	{
		DirectoryContents.Add(FDirectoryItem{ DirBase / FoundItemPair.Key, FoundItemPair.Value });
	}

	// Sort the result
	DirectoryContents.Sort([](const FDirectoryItem& InOne, const FDirectoryItem& InTwo) -> bool
	{
		return InOne.Path < InTwo.Path;
	});

	return DirectoryContents;
}

#if WITH_EDITOR

void FSandboxPlatformFile::OnSandboxDirectoryChanged(const TArray<FFileChangeData>& FileChanges, FSandboxedPlatformFilePath MountPath)
{
	if (!IsSandboxEnabled())
	{
		return;
	}

	if (FDirectoryWatcherModule* DirectoryWatcherModule = GetDirectoryWatcherModuleIfLoaded())
	{
		TArray<FFileChangeData> RemappedFileChanges;
		RemappedFileChanges.Reserve(FileChanges.Num());

		// Map the sandbox paths back to their original roots and notify the directory watcher
		for (const FFileChangeData& FileChange : FileChanges)
		{
			const FSandboxedPlatformFilePath RemappedFilePath = FSandboxedPlatformFilePath::CreateNonSandboxPath(
				FPaths::ConvertRelativePathToFull(FileChange.Filename), MountPath
				);
			RemappedFileChanges.Emplace(RemappedFilePath.GetNonSandboxPath(), FileChange.Action);

			// Make sure the deleted state of this item is synchronized correctly
			if (FileChange.Action == FFileChangeData::FCA_Added)
			{
				ClearPathDeleted(RemappedFilePath);
			}
		}

		DirectoryWatcherModule->RegisterExternalChanges(RemappedFileChanges);
	}
}

#endif
}