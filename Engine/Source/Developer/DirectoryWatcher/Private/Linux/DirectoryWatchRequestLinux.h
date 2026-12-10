// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IDirectoryWatcher.h"
#include <sys/inotify.h>

class FDirectoryWatchRequestLinux;

/** Requests are keyed by directory and the IgnoreChangesInSubtree flag, so recursive and non-recursive registrations of one directory get separate requests */
typedef TPair<FString, uint32> FDirectoryWatchRequestKey;
typedef TMap<FDirectoryWatchRequestKey, FDirectoryWatchRequestLinux*> FDirectoryWatchRequestMap;

class FDirectoryWatchRequestLinux
{
public:

	FDirectoryWatchRequestLinux();
	virtual ~FDirectoryWatchRequestLinux();

	/** Sets up the directory handle and request information */
	bool Init(const FString& InDirectory, uint32 Flags);

	/** Adds a delegate to get fired when the directory changes */
	FDelegateHandle AddDelegate( const IDirectoryWatcher::FDirectoryChanged& InDelegate, uint32 Flags );
	/** Removes a delegate to get fired when the directory changes */
	bool RemoveDelegate( FDelegateHandle InHandle );
	/** Returns true if this request has any delegates listening to directory changes */
	bool HasDelegates() const;
	/** Prepares the request for deletion */
	void EndWatchRequest();

	/** Call ProcessPendingNotifications on each delegate */
	static void ProcessNotifications(FDirectoryWatchRequestMap& RequestMap);

	/** Dump inotify stats */
	static void DumpStats(FDirectoryWatchRequestMap& RequestMap);

private:

	friend class FDirectoryWatcherLinux;

	/** Drops every inotify watch at once by closing the inotify descriptor; only for FDirectoryWatcherLinux's destructor, which deletes every request right after */
	static void ReleaseAllWatches();

	enum class EAddWatchResult : uint8
	{
		Watched,
		AlreadyWatched,
		OutOfWatches,
		Failed,
	};

	/** A directory that still needs an inotify watch, and whether its subdirectories still need to be found and watched */
	struct FUnwatchedDirectory
	{
		FString Path;
		bool bWatchSubdirectories;
	};

	/** Triggers all pending file change notifications */
	void ProcessPendingNotifications();

	/** Adds watches for all files (and subdirectories) in a directory. */
	void WatchDirectoryTree(const FString& RootAbsolutePath, TArray<TPair<FFileChangeData, bool>>* FileChanges);

	/** Adds an inotify watch for a single directory */
	EAddWatchResult AddWatch(const FString& FolderName);

	/**
	 * Watches directories from the end of InOutDirectories until it is empty, EndTime passes or inotify watches run out.
	 * Directories that were not watched stay in InOutDirectories. Returns false if inotify watches ran out.
	 * InOutQueuedPathNameHashes, if given, is kept in sync with the paths in InOutDirectories.
	 */
	bool WatchDirectories(TArray<FUnwatchedDirectory>& InOutDirectories, double EndTime, TSet<uint64>* InOutQueuedPathNameHashes);

	/** Keeps directories that could not be watched for a later retry */
	void DeferUnwatchedDirectories(TArray<FUnwatchedDirectory>& Directories);

	/** Removes all watches for path */
	void UnwatchDirectoryTree(const FString& RootAbsolutePath);

	void Shutdown();

	void ProcessNotifyChanges(const FString& FolderName, const struct inotify_event* Event);

	static bool InitFileDescriptor();

	static void ProcessAllINotifyChanges(FDirectoryWatchRequestMap& RequestMap);

	/** Retries watching directories that were left unwatched after inotify watches ran out */
	static void RetryUnwatchedDirectories(const TArray<FDirectoryWatchRequestLinux*>& WatchRequests);

	static void SetINotifyErrorMsg(const FString &ErrorMsg);
	static void DumpINotifyErrorDetails(FDirectoryWatchRequestMap& RequestMap);

private:

	/** Whether or not watch subtree. */
	bool bWatchSubtree;

	/** EndWatchRequest called? */
	bool bEndWatchRequestInvoked;

	/** Absolute path to our root watch directory */
	FString WatchDirectory;

	/** Set of hashed directory names we're watching */
	TSet<uint64> PathNameHashSet;

	/** Number of failed inotify_add_watch calls for directories in this request, so diagnostics can report unwatched directories without rescanning */
	uint32 NumFailedWatches;

	/** Directories that could not be watched because inotify watches ran out; their subtrees have not been walked yet */
	TArray<FUnwatchedDirectory> UnwatchedDirectories;

	/** Hashes of the paths in UnwatchedDirectories, so a directory recreated while out of watches is not queued twice */
	TSet<uint64> UnwatchedPathNameHashes;

	/** A delegate with its corresponding IDirectoryWatcher::WatchOptions flags */
	typedef TPair<IDirectoryWatcher::FDirectoryChanged, uint32> FWatchDelegate;
	TArray<FWatchDelegate> Delegates;

	TArray<TPair<FFileChangeData, bool>> FileChanges;

private:

	/** INotify file descriptor */
	static int GFileDescriptor;

	/** Mapping from inotify watch descriptors to watched directory names + watch request */
	struct FWatchInfo
	{
		FString FolderName;
		FDirectoryWatchRequestLinux &WatchRequest;
	};
	static TMultiMap<int32, FWatchInfo> GWatchDescriptorsToWatchInfo;
};
