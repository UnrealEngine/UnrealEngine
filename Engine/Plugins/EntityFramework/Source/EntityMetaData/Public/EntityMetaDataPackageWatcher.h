// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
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

	/** A package whose file changed: saved (Filename set) or deleted (Filename empty). Named by GetPackageIdentityName. */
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
	 * change the file the package loads from (procedural saves, autosaves and other saves to another location) are ignored.
	 * Changes are delivered in event order on the next tick, once the save is complete. Game thread only. The filter and handler are only called while the watcher listens: stop or
	 * destroy it before what they capture goes away.
	 */
	class FPackageWatcher
	{
	public:
		/** Whether the owner cares about a package; asked when the event fires. */
		using FFilter = TFunction<bool(FName PackageName)>;
		using FHandler = TFunction<void(TConstArrayView<FPackageChange> Changes)>;

		FPackageWatcher() = default;
		FPackageWatcher(const FPackageWatcher&) = delete;
		FPackageWatcher& operator=(const FPackageWatcher&) = delete;
		UE_API ~FPackageWatcher();

		/** Starts listening; restarts if already listening. */
		UE_API void Start(FFilter InFilter, FHandler InHandler);

		/** Stops listening and drops the pending changes. */
		UE_API void Stop();

		/** Delivers the pending changes now instead of on the next tick. */
		UE_API void Flush();

		/** Drops the pending changes, e.g. when the owner is about to reread everything anyway. */
		UE_API void DiscardPending();

	private:
		void OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context);
		void OnPackageDeleted(UPackage* Package);
		void Queue(FName PackageName, const FString& Filename);
		bool Tick(float DeltaTime);

		FFilter Filter;
		FHandler Handler;
		TArray<FPackageChange> Pending;
		FTSTicker::FDelegateHandle TickHandle;
		FDelegateHandle PackageSavedHandle;
		FDelegateHandle PackageDeletedHandle;
	};
}

#undef UE_API
