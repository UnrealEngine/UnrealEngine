// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataPackageWatcher.h"

#include "Editor/EditorEngineDelegates.h"
#include "Misc/PackageName.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

namespace UE::EntityMetaData
{

FName GetPackageIdentityName(const UPackage& Package)
{
	const FName LoadedPackageName = Package.GetLoadedPath().GetPackageFName();
	return LoadedPackageName.IsNone() ? Package.GetFName() : LoadedPackageName;
}

FPackageWatcher::~FPackageWatcher()
{
	// Checks that no handler destroys the watcher while it notifies
	Stop();
}

void FPackageWatcher::Start(FFilter InFilter, FHandler InHandler, FOnEndOfChanges InOnEndOfChanges)
{
	Stop();
	Filter = MoveTemp(InFilter);
	Handler = MoveTemp(InHandler);
	OnEndOfChanges = MoveTemp(InOnEndOfChanges);
	PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddRaw(this, &FPackageWatcher::OnPackageSaved);
	PackageDeletedHandle = UE::Editor::Assets::OnPackageDeleted.AddRaw(this, &FPackageWatcher::OnPackageDeleted);
}

void FPackageWatcher::Stop()
{
	// A handler that stopped, restarted or destroyed the watcher would leave the notify loop reading what Stop reset
	checkf(!bIsNotifying, TEXT("Entity metadata: a package watcher was stopped, restarted or destroyed by one of its handlers, which it does not support."));
	UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
	UE::Editor::Assets::OnPackageDeleted.Remove(PackageDeletedHandle);
	PackageSavedHandle.Reset();
	PackageDeletedHandle.Reset();
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	UnconfirmedDeletions.Reset();
	DiscardPending();
	Filter.Reset();
	Handler.Reset();
	OnEndOfChanges.Reset();
}

void FPackageWatcher::Flush()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	ConfirmDeletions();
	ProcessPendingChanges();
}

void FPackageWatcher::DiscardPending()
{
	Pending.Reset();
}

void FPackageWatcher::OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context)
{
	// Every save reports its end on the game thread (PostSavePackage: after the concurrent part of UPackage::SaveConcurrent, and from
	// the ticking save pipe for UPackage::SaveAsync); the pending changes and the filter are the game thread's. Checked before anything
	// else, the filter included: the event fires for every package saved, in every editor session. A save whose end is reported off the
	// game thread is not notified: the package that save wrote may read stale until the owner reads everything again
	if (!ensureMsgf(IsInGameThread(), TEXT("Entity metadata: a package save end reported off the game thread; the save is not notified and its package may read stale until the metadata is read again.")))
	{
		return;
	}

	// Autosaves and other saves to another location do not change the file the package loads from
	if (!Package || Context.IsProceduralSave() || !Context.IsUpdatingLoadedPath() || PackageFilename.IsEmpty())
	{
		return;
	}

	const FName PackageName = GetPackageIdentityName(*Package);
	if (Filter && !Filter(PackageName))
	{
		return;
	}

	// Added behind the changes still pending and notified with them now, in event order: a package deleted and then saved again ends up
	// saved. The unconfirmed deletions are not among them: they are notified at the next core tick, from what is then on disk
	Pending.Add(FPackageChange{ PackageName, PackageFilename });
	ProcessPendingChanges();
}

void FPackageWatcher::OnPackageDeleted(UPackage* Package)
{
	if (!Package)
	{
		return;
	}

	// The editor reports a deletion (UE::Editor::Assets::OnPackageDeleted) before it unloads the package and deletes its file, and the file
	// deletion can fail (source control, a read-only file). The whole cleanup (ObjectTools::CleanupAfterSuccessfulDeleteOrRename) runs to
	// completion in one call, and the core ticker is ticked by FEngineLoop::Tick, never from inside that cleanup, so at the next core tick
	// the file is in its final state: the deletion stays unconfirmed until then and is notified from what is on disk. The filter is asked
	// then too, so a package the owner starts caring about during the deletion is notified
	UnconfirmedDeletions.Add(GetPackageIdentityName(*Package));
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPackageWatcher::Tick));
	}
}

bool FPackageWatcher::Tick(float DeltaTime)
{
	// The handle is dropped first: returning false removes the ticker, and Flush must not remove it again
	TickHandle.Reset();
	Flush();
	return false;
}

void FPackageWatcher::ConfirmDeletions()
{
	if (UnconfirmedDeletions.IsEmpty())
	{
		return;
	}
	UPackage::WaitForAsyncFileWrites();
	const TArray<FName> Deletions = MoveTemp(UnconfirmedDeletions);
	UnconfirmedDeletions.Reset();
	for (const FName PackageName : Deletions)
	{
		if (Filter && !Filter(PackageName))
		{
			continue;
		}
		// Gone for a deletion that succeeded; still there for one that failed (a source control failure, a read-only file kept), which
		// the owner reads again from the file
		FString Filename;
		const bool bFileStillExists = FPackageName::DoesPackageExist(PackageName.ToString(), &Filename);
		Pending.Add(FPackageChange{ PackageName, bFileStillExists ? Filename : FString() });
	}
}

void FPackageWatcher::ProcessPendingChanges()
{
	if (Pending.IsEmpty())
	{
		return;
	}

	// In event order: a package deleted then saved again in the same frame ends up saved, and the reverse ends up deleted. One change at a
	// time, taken from the queue itself: a save or a flush from inside the handler notifies the changes still queued first, then that save
	while (!Pending.IsEmpty())
	{
		const FPackageChange Change = Pending.PopFrontValue();
		NotifyChange(Change);
	}
	NotifyEndOfChanges();
}

void FPackageWatcher::NotifyChange(const FPackageChange& Change)
{
	if (Handler)
	{
		TGuardValue<bool> NotifyingGuard(bIsNotifying, true);
		Handler(Change);
	}
}

void FPackageWatcher::NotifyEndOfChanges()
{
	if (OnEndOfChanges)
	{
		TGuardValue<bool> NotifyingGuard(bIsNotifying, true);
		OnEndOfChanges();
	}
}

} // namespace UE::EntityMetaData
