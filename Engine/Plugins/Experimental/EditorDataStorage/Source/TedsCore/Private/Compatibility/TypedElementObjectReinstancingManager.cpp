// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TypedElementObjectReinstancingManager.h"

#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "HAL/IConsoleManager.h"
#include "Memento/TypedElementMementoRowTypes.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseCompatibility.h"
#include "TypedElementDatabaseEnvironment.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TypedElementObjectReinstancingManager)

DECLARE_LOG_CATEGORY_CLASS(LogTedsObjectReinstancing, Log, Log)

UTedsObjectReinstancingManager::UTedsObjectReinstancingManager()
	: MementoRowBaseTable(UE::Editor::DataStorage::InvalidTableHandle)
{
}

void UTedsObjectReinstancingManager::Initialize(UEditorDataStorage& InDataStorage, UEditorDataStorageCompatibility& InDataStorageCompatibility)
{
	using namespace UE::Editor::DataStorage;

	DataStorage = &InDataStorage;
	DataStorageCompatibility = &InDataStorageCompatibility;
	
	UpdateCompletedCallbackHandle = 
		DataStorage->OnUpdateCompleted().AddUObject(this, &UTedsObjectReinstancingManager::UpdateCompleted);
	ReinstancingCallbackHandle = 
		FCoreUObjectDelegates::OnObjectsReinstanced.AddUObject(this, &UTedsObjectReinstancingManager::HandleOnObjectsReinstanced);
	ObjectRemovedCallbackHandle = DataStorageCompatibility->RegisterObjectRemovedCallback(
		[this](const void* Object, const FObjectTypeInfo& TypeInfo, RowHandle Row)
		{
			HandleOnObjectPreRemoved(Object, TypeInfo, Row);
		});
}

void UTedsObjectReinstancingManager::Deinitialize()
 {
 	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ReinstancingCallbackHandle);
 	DataStorageCompatibility->UnregisterObjectRemovedCallback(ObjectRemovedCallbackHandle);
 	DataStorage->OnUpdateCompleted().Remove(UpdateCompletedCallbackHandle);
 
 	DataStorageCompatibility = nullptr;
 	DataStorage = nullptr;
 }

void UTedsObjectReinstancingManager::UpdateCompleted()
{
	using namespace UE::Editor::DataStorage;

	FMementoSystem& MementoSystem = DataStorage->GetEnvironment().GetMementoSystem();
	for (TMap<const void*, RowHandle>::TConstIterator It = OldObjectToMementoMap.CreateConstIterator(); It; ++It)
	{
		MementoSystem.DestroyMemento(It.Value());
	}
	OldObjectToMementoMap.Reset();
}

void UTedsObjectReinstancingManager::HandleOnObjectPreRemoved(
	const void* Object, 
	const UE::Editor::DataStorage::FObjectTypeInfo& TypeInfo, 
	UE::Editor::DataStorage::RowHandle ObjectRow)
{
	// HandleOnObjectsReinstanced may already have captured a memento for this object when the row removal is
	// deferred until after the reinstancing broadcast. Keep that earlier one; it was taken from the same row and
	// re-capturing here would orphan it, as nothing would destroy the first memento row.
	if (OldObjectToMementoMap.Contains(Object))
	{
		return;
	}
	
	// This is the chance to record the old object to memento
	UE::Editor::DataStorage::RowHandle Memento = DataStorage->GetEnvironment().GetMementoSystem().CreateMemento(ObjectRow);
	OldObjectToMementoMap.Add(Object, Memento);
}

void UTedsObjectReinstancingManager::HandleOnObjectsReinstanced(
	const FCoreUObjectDelegates::FReplacementObjectMap& ObjectReplacementMap)
{
	using namespace UE::Editor::DataStorage;

	for (FCoreUObjectDelegates::FReplacementObjectMap::TConstIterator Iter = ObjectReplacementMap.CreateConstIterator(); Iter; ++Iter)
	{
		UObject* PreDeleteObject = Iter->Key;
		if (!PreDeleteObject)
		{
			continue;
		}
		
		UObject* NewInstanceObject = Iter->Value;
		if (NewInstanceObject == nullptr)
        {
        	continue;
        }
		
		RowHandle Memento = InvalidRowHandle;
		
		// If we have a memento for this object, use it directly
		if (const RowHandle* MementoRowPtr = OldObjectToMementoMap.Find(PreDeleteObject))
		{
			Memento = *MementoRowPtr;
		}
		else if (RowHandle OldObjectRow = DataStorageCompatibility->FindRowWithCompatibleObjectExplicit(PreDeleteObject);
			DataStorage->IsRowAvailable(OldObjectRow))
		{
			// The old object still has a row, so HandleOnObjectPreRemoved has not run for it yet. 
			// OnObjectsReinstanced is broadcast in reverse registration order, so any system that
			// removes the old row from its own OnObjectsReinstanced handler could be invoked after this call.
			
			// In that case, create a memento for it here and restore the data onto the new row immediately
			Memento = DataStorage->GetEnvironment().GetMementoSystem().CreateMemento(OldObjectRow);
			OldObjectToMementoMap.Add(PreDeleteObject, Memento);
		}
		
		// Do the restore only if there's a memento. Having a memento implies the object was previously registered and
		// there's still an interest in it. Any other objects can therefore be ignored.
		if (!DataStorage->IsRowAvailable(Memento))
		{
			continue;
		}
		
		RowHandle NewObjectRow = DataStorageCompatibility->FindRowWithCompatibleObjectExplicit(NewInstanceObject);
		if (!DataStorage->IsRowAvailable(NewObjectRow))
		{
			NewObjectRow = DataStorageCompatibility->AddCompatibleObjectExplicit(NewInstanceObject);
		}
		
		// Kick off re-instantiation of NewObjectRow from the Memento
		DataStorage->GetEnvironment().GetMementoSystem().RestoreMemento(Memento, NewObjectRow);
	}
}
