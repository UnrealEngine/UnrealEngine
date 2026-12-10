// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "EntityMetaDataStore.h"
#include "Misc/DateTime.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FObjectPostSaveContext;
class UEntityClassMetaData;
class UEntityWorldMetaData;
class UPackage;

namespace UE::EntityMetaData::Editor::Viewer
{
	enum class EEntityMetaDataEventKind : uint8
	{
		/** A package of the editor world was saved. */
		PackageSaved,
		/** A package of the editor world was deleted. */
		PackageDeleted,
		/** Prefab classes were dropped from the class metadata cache. */
		ClassesInvalidated,
		/** Entities of the store were added, updated, reparented or removed. */
		StoreChanged,
		/** The store was read again from disk: a Refresh, or another editor world. */
		StoreRebuilt,
	};

	const TCHAR* LexToString(EEntityMetaDataEventKind Kind);

	/** One line of an event, about one entity when EntityPath is set. */
	struct FEntityMetaDataEventLine
	{
		FString Text;
		FSoftObjectPath EntityPath;
	};

	struct FEntityMetaDataEvent
	{
		FDateTime Time;
		EEntityMetaDataEventKind Kind = EEntityMetaDataEventKind::StoreChanged;
		FString Summary;
		TArray<FEntityMetaDataEventLine> Lines;
	};

	/**
	 * What the editor world's entity metadata reacted to, oldest first and capped at MaxEvents: the saves and deletes of the world's
	 * packages, class invalidations, and each change of the store with the entities it touched. A store change is described from a
	 * copy of every record it is about to change, taken when the store announces it (OnStoreChanging), compared with the record once
	 * changed (OnStoreChanged): class, package, parent, and metadata fields before and after. Additions are not announced, and store
	 * changes do not carry their cause: the trigger is the event logged before them.
	 */
	class FEntityMetaDataEventLog
	{
	public:
		DECLARE_MULTICAST_DELEGATE(FOnEventsChanged);

		static constexpr int32 MaxEvents = 1000;

		FEntityMetaDataEventLog() = default;
		~FEntityMetaDataEventLog();
		FEntityMetaDataEventLog(const FEntityMetaDataEventLog&) = delete;
		FEntityMetaDataEventLog& operator=(const FEntityMetaDataEventLog&) = delete;

		/** The editor's log, recording between Start and Stop. */
		static FEntityMetaDataEventLog& Get();

		/** Follows the editor world's metadata, across map changes, and the package and class events it reacts to. */
		void Start();
		void Stop();

		/**
		 * Follows the metadata subsystems as they are now, when started: they can be created after Start, when a test turns
		 * SceneGraph.EntityMetaData.Enabled on. Called on map changes, package saves and deletes, and by the viewer.
		 */
		void Rebind();

		/** The store's notifications; public so a hand-made store can be fed to a log of its own. */
		void HandleStoreChanging(const FEntityMetaDataStore& Store, const FEntityMetaDataPendingChanges& Pending);
		void HandleStoreChanged(const FEntityMetaDataStore& Store, const FEntityMetaDataChanges& Changes);
		void HandleStoreRebuilt(const FEntityMetaDataStore& Store);

		/** Records that the store was read again, with its size; Store may be null when the world has no metadata. */
		void RecordStoreRebuilt(const FString& Reason, const FEntityMetaDataStore* Store);

		void Add(FEntityMetaDataEvent&& Event);
		void Clear();

		const TArray<TSharedRef<const FEntityMetaDataEvent>>& GetEvents() const
		{
			return Events;
		}

		FOnEventsChanged& OnEventsChanged()
		{
			return EventsChangedEvent;
		}

	private:
		/** A record as it was before a change. */
		struct FSnapshot
		{
			FSoftObjectPath Path;
			FTopLevelAssetPath ClassPath;
			FName PackageName;
			FSoftObjectPath ParentPath;
			TArray<FInstancedStruct> Metadata;
		};

		static FSnapshot TakeSnapshot(const FEntityMetaDataStore& Store, FEntityMetaDataId Id);

		void BindToClassMetaData();
		void UnbindClassMetaData();
		void BindToEditorWorld();
		void Unbind();
		void OnMapChange(uint32 MapChangeFlags);
		void OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context);
		void OnPackageDeleted(UPackage* Package);
		void OnClassesInvalidated(TConstArrayView<FTopLevelAssetPath> ClassPaths);

		TArray<TSharedRef<const FEntityMetaDataEvent>> Events;
		TMap<FEntityMetaDataId, FSnapshot> Snapshots;
		FOnEventsChanged EventsChangedEvent;

		TWeakObjectPtr<UEntityClassMetaData> ClassMetaData;
		TWeakObjectPtr<UEntityWorldMetaData> WorldMetaData;
		FDelegateHandle StoreChangingHandle;
		FDelegateHandle StoreChangedHandle;
		FDelegateHandle StoreRebuiltHandle;
		FDelegateHandle PackageSavedHandle;
		FDelegateHandle PackageDeletedHandle;
		FDelegateHandle MapChangeHandle;
		FDelegateHandle ClassesInvalidatedHandle;
		bool bStarted = false;
	};
}
