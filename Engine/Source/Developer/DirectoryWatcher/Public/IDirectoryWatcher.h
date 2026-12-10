// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Paths.h"

struct FFileChangeData
{
	enum EFileChangeAction
	{
		FCA_Unknown,
		FCA_Added,
		FCA_Modified,
		FCA_Removed,
		FCA_RescanRequired,
	};

	FFileChangeData(const FString& InFilename, EFileChangeAction InAction)
		: Filename(InFilename)
		, Action(InAction)
	{
		FPaths::MakeStandardFilename(Filename);
	}

	/**
	 * If the Action references a specific file, the name of the file.
	 * Applies To: FCA_Added, FCA_Modified, FCA_Removed, FCA_RescanRequired.
	 * For all other actions value will be emptystring.
	 */
	FString Filename;
	/**
	 * If the Action references a timestamp, the timezone UTC UnixTimeStamp (e.g. FDateTime::ToUnixTimeStamp) of the Action.
	 * Applies to: FCA_RescanRequired.
	 * For all other actions value will be 0.
	 */
	int64 TimeStamp = 0;
	/** The reported Action. */
	EFileChangeAction Action = EFileChangeAction::FCA_Unknown;
};


/** The public interface for the directory watcher singleton. */
class IDirectoryWatcher
{
public:

	/** Options for a single watch (can be combined) */
	enum WatchOptions : uint32
	{
		/** Whether to include notifications for changes to actual directories (such as directories being created or removed). */
		IncludeDirectoryChanges			=		(1<<0),

		/** Whether changes in subdirectories need to be reported. */
		IgnoreChangesInSubtree			=		(1<<1),
	};

	/** A delegate to report directory changes */
	DECLARE_DELEGATE_OneParam(FDirectoryChanged, const TArray<struct FFileChangeData>& /*FileChanges*/);

	/** Virtual destructor */
	virtual ~IDirectoryWatcher() = default;

	/**
	 * Register a callback to fire when directories are changed. Callbacks are always invoked on the game thread.
	 * Can be called from any thread. Off the game thread the registration is applied later on the game thread: this returns
	 * true with a valid handle, a failure is only logged, and changes made before the registration is applied are not reported.
	 * The same applies when called from within a callback, where the registration is applied once all callbacks have been invoked.
	 * If the delegate stops being bound (eg, its object is destroyed) without being unregistered, the registration is removed the next
	 * time a change is reported to it, and unregistering it afterwards returns false.
	 *
	 * @param	Directory to watch
	 * @param	Delegate to add to our callback list
	 * @param	The handle to the registered delegate, if the registration was successful.
	 * @param	Set of options to use when registering the delegates.
	 */
	virtual bool RegisterDirectoryChangedCallback_Handle (const FString& Directory, const FDirectoryChanged& InDelegate, FDelegateHandle& OutHandle, uint32 Flags = 0) = 0;

	/**
	 * Unregisters a callback to fire when directories are changed
	 * Can be called from any thread. Off the game thread the unregistration is applied later on the game thread, in order with
	 * other requests, and this returns true; the callback can still fire until then. When called from within a callback, this also
	 * returns true and the unregistration is applied once all callbacks have been invoked, but the callback isn't invoked again.
	 *
	 * @param	Directory to stop watching
	 * @param	Handle to the delegate to remove from our callback list
	 */
	virtual bool UnregisterDirectoryChangedCallback_Handle (const FString& Directory, FDelegateHandle InHandle) = 0;

	/**
	 * Allows for subclasses to be ticked (by editor or other programs that need to tick the singleton)
	 */
	virtual void Tick(float DeltaSeconds)
	{
	}

	/**
	 * Allows for subclasses to dump notify statistics (returns true if implemented)
	 */
	virtual bool DumpStats()
	{
		return false;
	}
};

