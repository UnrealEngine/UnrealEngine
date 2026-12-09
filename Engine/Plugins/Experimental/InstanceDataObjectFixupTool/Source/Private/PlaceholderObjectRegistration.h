// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Queue.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/NotNull.h"
#include "UObject/WeakObjectPtr.h"

class FTransactionObjectEvent;
class UObject;

namespace UE::Editor::DataStorage
{
	class ICompatibilityProvider;
	class ICoreProvider;
}

/**
 * Registers every placeholder object that is user-actionable in the editor with TEDS.
 * Placeholders are only ever created as new objects, so UObject construction is the sole discovery point.
 * This registration is type-agnostic; there are no special cases for Actors or Entities etc...
 * This registration owns the placeholder tag and not the row; it only adds rows idempotently when the 
 * compatibility object row is not found and it never removes rows, only tags.
 */
class FPlaceholderObjectRegistration
{
public:
	bool IsRegistered() const { return bIsRegistered; }

	void Register(UE::Editor::DataStorage::ICoreProvider& InDataStorage, UE::Editor::DataStorage::ICompatibilityProvider& InDataStorageCompatibility);
	void Unregister();
	
private:
	void RegisterQueries();

	void OnObjectConstructed(UObject* Object);
	void OnObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event);
	void OnObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);
	void OnDataStorageUpdate();

	void TagPlaceholder(TNotNull<UObject*> PlaceholderObject);
	void TagPlaceholderOrDeferIfLoading(TNotNull<UObject*> Object);
	void TagExistingPlaceholders();

	bool bIsRegistered = false;
	UE::Editor::DataStorage::ICoreProvider* DataStorage = nullptr;
	UE::Editor::DataStorage::ICompatibilityProvider* DataStorageCompatibility = nullptr;

	FDelegateHandle ObjectConstructedHandle;
	FDelegateHandle ObjectTransactedHandle;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle DataStorageUpdateHandle;

	UE::Editor::DataStorage::QueryHandle TaggedRowsQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle UntagRowsQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;

	// Placeholders constructed since the last update or that are still loading.
	TQueue<FWeakObjectPtr, EQueueMode::Mpsc> PendingPlaceholderObjects;

	// Objects an undo brought back to life; their placeholder subobjects need re-tagging.
	TQueue<FWeakObjectPtr, EQueueMode::Spsc> PendingUndoneObjects;
};
