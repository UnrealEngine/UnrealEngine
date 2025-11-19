// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "IDirectoryWatcher.h"
#include "SandboxedPlatformFilePath.h"

class ISourceControlProvider;

namespace UE::FileSandboxCore
{
struct FPersistResult;
struct FPersistArgs;
	
DECLARE_MULTICAST_DELEGATE_TwoParams(FDeletionStateChanged, const FSandboxedPlatformFilePath&, bool /* bIsDeleted */);
	
class FSandboxPlatformFile : public IPlatformFile
{
public:

	explicit FSandboxPlatformFile(const FString& InSandboxRootPath);
	virtual ~FSandboxPlatformFile() override;
	
	//~ For visibility of overloads we don't override
	using IPlatformFile::IterateDirectory;
	using IPlatformFile::IterateDirectoryStat;
	
	//~ begin IPlatformFile overrides
	virtual void SetSandboxEnabled(bool bInEnabled) override;
	virtual bool IsSandboxEnabled() const override;
	virtual bool Initialize(IPlatformFile* Inner, const TCHAR* CmdLine) override;
	virtual void Tick() override;
	virtual IPlatformFile* GetLowerLevel() override;
	virtual void SetLowerLevel(IPlatformFile* NewLowerLevel) override;
	virtual const TCHAR* GetName() const override;
	virtual bool FileExists(const TCHAR* Filename) override;
	virtual int64 FileSize(const TCHAR* Filename) override;
	virtual bool DeleteFile(const TCHAR* Filename) override;
	virtual bool IsReadOnly(const TCHAR* Filename) override;
	virtual bool SetReadOnly(const TCHAR* Filename, bool bNewReadOnlyValue) override;
	virtual bool MoveFile(const TCHAR* To, const TCHAR* From) override;
	virtual FDateTime GetTimeStamp(const TCHAR* Filename) override;
	virtual void SetTimeStamp(const TCHAR* Filename, FDateTime DateTime) override;
	virtual FDateTime GetAccessTimeStamp(const TCHAR* Filename) override;
	virtual FString GetFilenameOnDisk(const TCHAR* Filename) override;
	virtual IFileHandle* OpenRead(const TCHAR* Filename, bool bAllowWrite = false) override;
	virtual IFileHandle* OpenReadNoBuffering(const TCHAR* Filename, bool bAllowWrite = false) override;
	virtual IFileHandle* OpenWrite(const TCHAR* Filename, bool bAppend = false, bool bAllowRead = false) override;
	virtual bool DirectoryExists(const TCHAR* Directory) override;
	virtual bool CreateDirectory(const TCHAR* Directory) override;
	virtual bool DeleteDirectory(const TCHAR* Directory) override;
	virtual FFileStatData GetStatData(const TCHAR* FilenameOrDirectory) override;
	virtual bool IterateDirectory(const TCHAR* Directory, FDirectoryVisitor& Visitor) override;
	virtual bool IterateDirectoryStat(const TCHAR* Directory, FDirectoryStatVisitor& Visitor) override;
	virtual IAsyncReadFileHandle* OpenAsyncRead(const TCHAR* Filename, bool bAllowWrite = false) override;
	virtual void SetAsyncMinimumPriority(EAsyncIOPriorityAndFlags MinPriority) override;
	virtual FString ConvertToAbsolutePathForExternalAppForRead(const TCHAR* Filename) override;
	virtual FString ConvertToAbsolutePathForExternalAppForWrite(const TCHAR* Filename) override;
	//~ end IPlatformFile overrides

	enum class EPersistedFileType : uint8 { Deleted, Moved };
	/**
	 *	Persist the file list from the sandbox state onto the real files Will mark files for which the operation was
	 *	successful as persisted.
	 *	@param InSourceControlProvider The source control provider to register the changes with
	 *	@param InParams	Parameters controlling the persist options specified by the user.
	 *	@param InOnPersistFile Invoked for each file successfully persisted.
	 *	@return Returns a persist result object that contains result status.
	 */
	FPersistResult PersistSandbox(ISourceControlProvider& InSourceControlProvider, FPersistArgs InParams, TFunctionRef<void(const FSandboxedPlatformFilePath&, EPersistedFileType)> InOnPersistFile);

	/** 
	 *	Discard the sandbox state
	 *	This will trigger directory watcher notifications for files that are restored.
	 *	This will also gather packages that need to be hot reloaded or purge from memory
	 *	@param OutPackagePendingHotReload	Array to be filled with package name that need to be hot reloaded
	 *	@param OutPackagesPendingPurge		Array to be filled with package name that need to be purged
	 *	@param OutFileChanges				Array to be filled with changes made to the filesystem
	 */
	void DiscardSandbox(TArray<FName>& OutPackagesPendingHotReload, TArray<FName>& OutPackagesPendingPurge, TArray<FFileChangeData>* OutFileChanges = nullptr);

	/** 
	 * Gather all files changes that are currently in the sandbox.
	 * @return Array of filepaths in no particular order.
	 */
	TArray<FString> GatherSandboxChangedFilenames() const;
	
	/** @return Whether the given package file was deleted and exists on non sandbox path. */
	bool DeletedPackageExistsInNonSandbox(FString InFilename) const;

	/**
	 * Invoked when a file from a non-sandbox path is deleted, i.e. a file that existed before the sandbox is deleted.
	 * Specifically: NOT invoked for files that were added during sandbox, and then deleted again.
	 */
	FDeletionStateChanged& OnNonSandboxFileDeleted() { return OnNonSandboxFileDeletedDelegate; }
	
private:
	
	struct FDirectoryItem
	{
		FString Path;
		FFileStatData StatData;
	};

	struct FSandboxMountPoint
	{
		/** Sandbox path */
		FSandboxedPlatformFilePath Path;

		/** Sandbox directory watcher delegate handle (if any) */
		FDelegateHandle OnDirectoryChangedHandle;
	};
	
	/** Callback when a new content path is mounted */
	void OnContentPathMounted(const FString& InAssetPath, const FString& InFilesystemPath);
	/** Callback when an existing content path is unmounted */
	void OnContentPathDismounted(const FString& InAssetPath, const FString& InFilesystemPath);

	/** Register a mount path from a source content path */
	void RegisterContentMountPath(const FString& InAssetPath, const FString& InFilesystemPath);
	/** Unregister a mount path from a source content path */
	void UnregisterContentMountPath(const FString& InAssetPath, const FString& InFilesystemPath);

	/** Resolve the given path to its sandbox path (if any) */
	FSandboxedPlatformFilePath ToSandboxPath(FString InFilename, const bool bEvenIfDisabled = false) const;
	/** Resolve the given path to its sandbox path (if any) from an absolute filename */
	FSandboxedPlatformFilePath ToSandboxPath_Absolute(FString InFilename, const bool bEvenIfDisabled = false) const;
	/** Resolve the given path to its non-sandbox path (if any) */
	FSandboxedPlatformFilePath FromSandboxPath(FString InFilename) const;
	/** Resolve the given path to its non-sandbox path (if any) from an absolute filename */
	FSandboxedPlatformFilePath FromSandboxPath_Absolute(FString InFilename) const;

	/** @return Whether a file or directory that existed in the non-sandbox has been explicitly deleted by the sandbox. */
	bool IsPathDeleted(const FSandboxedPlatformFilePath& InPath) const;
	/** Set that the non-sandbox file or directory is explicitly deleted by the sandbox. */
	void MarkPathDeleted(const FSandboxedPlatformFilePath& InPath);
	/** Clears the deletion state. The file or directory is no longer explicitly deleted by the sandbox. */
	void ClearPathDeleted(const FSandboxedPlatformFilePath& InPath);

	/** Notify that a file has been explicitly deleted from the sandbox */
	void NotifyFileDeleted(const FSandboxedPlatformFilePath& InPath);

	/** Helper function to ensure that a sandbox contains a copy of the non-sandbox file (eg, prior to opening an existing file for writing) - does nothing if the sandbox already has the file, or if there is no non-sandbox file to copy */
	void MigrateFileToSandbox(const FSandboxedPlatformFilePath& InPath) const;

	/** Helper function to get the contents of a directory, taking into account the sandbox state - paths are returned relative to InDirBase */
	TArray<FDirectoryItem> GetDirectoryContents(const FSandboxedPlatformFilePath& InPath, const TCHAR* InDirBase) const;

#if WITH_EDITOR
	/** Called when a file in a sandbox directory changes on disk */
	void OnSandboxDirectoryChanged(const TArray<FFileChangeData>& FileChanges, FSandboxedPlatformFilePath MountPath);
#endif

	/** Copy file using source control (if enabled) */
	bool CopyFileWithSCC(ISourceControlProvider& InSourceControlProvider, const TCHAR* InToFilename, const TCHAR* InFromFilename, const FPersistArgs& InParam, FPersistResult& OutResult);
	/** Delete file using source control (if enabled) */
	bool DeleteFileWithSCC(ISourceControlProvider& InSourceControlProvider, const TCHAR* InFilename, FPersistResult& OutResult);

	FString GetSandboxRootPath() const;
		
	/** Root path of this sandbox */
	const FString RootPath;

	/** Underlying platform file that we're wrapping */
	IPlatformFile* LowerLevel;

	/** Is this sandbox currently enabled? */
	TAtomic<bool> bSandboxEnabled;

	/** Array of sandbox mount points */
	TArray<FSandboxMountPoint> SandboxMountPoints;
	/** Critical section protecting concurrent access to SandboxMountPoints */
	mutable FCriticalSection SandboxMountPointsCS;

	/**
	 * Set of absolute paths (file or directory) that have been explicitly deleted by the sandbox, 
	 * i.e. when persisting these files should be deleted from the non-sandbox.
	 * 
	 * This contains the absolute path to the non-sandbox file or directory.
	 */
	TSet<FSandboxPath> DeletedSandboxPaths;
	/** Critical section protecting concurrent access to DeletedSandboxPaths */
	mutable FCriticalSection DeletedSandboxPathsCS;
	
	/**
	 * Invoked when a file from a non-sandbox path is deleted, i.e. a file that existed before the sandbox is deleted.
	 * Specifically: NOT invoked for files that were added during sandbox, and then deleted again.
	 */
	FDeletionStateChanged OnNonSandboxFileDeletedDelegate;
};
}

