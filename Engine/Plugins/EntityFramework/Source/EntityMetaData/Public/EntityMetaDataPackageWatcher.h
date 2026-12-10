// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/RingBuffer.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API ENTITYMETADATA_API

class FObjectPostSaveContext;
class UPackage;

namespace UE::EntityMetaData
{
	/**
	 * Name of the file a package mirrors: its loaded path, which differs from the object name for instanced packages (level
	 * instances, duplicated worlds), or the object name for a package that was never loaded or saved.
	 */
	UE_API FName GetPackageIdentityName(const UPackage& Package);

	/**
	 * A package file the owner must look at again. Filename set: the file exists and is to be read (a save, or a deletion that left the file).
	 * Empty: the file is gone. Named by GetPackageIdentityName.
	 */
	struct FPackageChange
	{
		FName PackageName;
		FString Filename;

		bool IsDeleted() const
		{
			return Filename.IsEmpty();
		}
	};

	/**
	 * Reports the package files the editor writes or deletes, for owners that mirror what is on disk. Saves that do not
	 * change the file the package loads from (procedural saves, autosaves and other saves to another location) are ignored, and so is a save
	 * that fails or is cancelled (the engine does not report its end).
	 * The handler is called once per change. A save is notified at its end (UPackage::PackageSavedWithContextEvent), after the changes still
	 * pending: the owner reads the file the save wrote. A deletion stays unconfirmed until the next core tick and is notified from what is on
	 * disk then: as deleted when its file is gone, as a file to read again when the deletion failed and the file stays. So a deletion of a
	 * package A followed in the same frame by a save of a package B reaches the owner as B's save, then A's deletion.
	 * The end of changes is notified once every pending change is notified (a save with the changes pending before it, or the deletions
	 * confirmed together), so an owner can act once for all of them.
	 * A handler may save or delete packages and flush: a save or a flush from inside a handler first notifies the changes still pending, so the
	 * pending changes keep their order. A handler must not stop, restart or destroy the watcher (Stop checks it).
	 * A save end reported off the game thread is not notified: every engine save path ends its saves on the game thread, and an ensure reports
	 * the exception once. Game thread only. The filter and handlers are only called while the watcher listens: stop or destroy it before what
	 * they capture goes away.
	 */
	class FPackageWatcher
	{
	public:
		/** Whether the owner cares about a package; asked when a save ends and when an unconfirmed deletion is confirmed. */
		using FFilter = TFunction<bool(FName PackageName)>;
		/** One change, in the order the class comment describes. */
		using FHandler = TFunction<void(const FPackageChange& Change)>;
		/** Called after the handler got every pending change: a save with the changes pending before it, or the deletions confirmed together. */
		using FOnEndOfChanges = TFunction<void()>;

		FPackageWatcher() = default;
		FPackageWatcher(const FPackageWatcher&) = delete;
		FPackageWatcher& operator=(const FPackageWatcher&) = delete;
		UE_API ~FPackageWatcher();

		/** Starts listening; restarts if already listening. InOnEndOfChanges may be null. */
		UE_API void Start(FFilter InFilter, FHandler InHandler, FOnEndOfChanges InOnEndOfChanges = nullptr);

		/** Stops listening and drops the pending changes and the unconfirmed deletions. Not from a handler (checked). */
		UE_API void Stop();

		/** Notifies the pending changes now instead of on the next tick, the unconfirmed deletions included, from what is on disk now. */
		UE_API void Flush();

		/**
		 * Drops the pending changes, e.g. when the owner is about to reread everything anyway. The unconfirmed deletions are kept: what the
		 * owner reads now may predate them.
		 */
		UE_API void DiscardPending();

		/** Whether the watcher is inside one of the owner's callbacks (the handler or the end of changes). Stop asserts then, so an owner asks this first to refuse or defer whatever would stop or destroy the watcher. */
		bool IsNotifying() const
		{
			return bIsNotifying;
		}

	private:
		void OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context);
		/** Keeps the deletion unconfirmed until the next core tick (Tick). */
		void OnPackageDeleted(UPackage* Package);
		bool Tick(float DeltaTime);

		/** Reads from disk what became of each unconfirmed deletion the filter accepts and adds it to Pending. */
		void ConfirmDeletions();
		/** Notifies Pending one change at a time, taken from the queue itself, then the end of changes; nothing when Pending is empty. */
		void ProcessPendingChanges();
		/** Calls the handler (NotifyChange) or the end-of-changes callback (NotifyEndOfChanges) with bIsNotifying set. */
		void NotifyChange(const FPackageChange& Change);
		void NotifyEndOfChanges();

		FFilter Filter;
		FHandler Handler;
		FOnEndOfChanges OnEndOfChanges;
		/** The changes waiting to be notified, oldest first: the confirmed deletions, and a save from its end until it is notified, in the same call. */
		TRingBuffer<FPackageChange> Pending;
		/**
		 * Deletions the editor announced (UE::Editor::Assets::OnPackageDeleted) whose outcome is not known yet, oldest first. The event fires before the
		 * editor unloads the package and deletes its file, and that file deletion can fail. No event reports the result, so the watcher waits for the
		 * next core tick, which runs after the editor's delete call has returned, and looks at the disk then (ConfirmDeletions).
		 */
		TArray<FName> UnconfirmedDeletions;
		FTSTicker::FDelegateHandle TickHandle;
		FDelegateHandle PackageSavedHandle;
		FDelegateHandle PackageDeletedHandle;
		/** True while the handler or the end-of-changes callback is on the stack. Stop asserts on it: it would reset what the notify loop is still running. */
		bool bIsNotifying = false;
	};
}

#undef UE_API
