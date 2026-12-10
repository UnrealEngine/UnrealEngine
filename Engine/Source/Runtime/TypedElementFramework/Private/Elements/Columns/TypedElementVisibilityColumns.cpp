// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"

#if WITH_EDITOR
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#endif //WITH_EDITOR

#if WITH_EDITOR
namespace UE::Editor::DataStorage
{
	FVisibilityColumnChange::FVisibilityColumnChange(FRowHandleArray&& ChangedRowsIn, bool bVisibleOnApplyIn)
		: Rows(MoveTemp(ChangedRowsIn))
		, bVisibleOnApply(bVisibleOnApplyIn)
	{
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!ensure(DataStorage))
		{
			return;
		}

		// For any UObject backed rows, keep a map from row handle -> object so we can update the rowhandle if the object gets reinstanced 
		for (RowHandle Row : Rows.GetRows())
		{
			if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				if (UObject* Object = ObjectColumn->Object.Get())
				{
					RowToObject.Add(Row, Object);
				}
			}
		}
	}
	

void FVisibilityColumnChange::Apply(UObject* Object)
{
	SetVisibility(bVisibleOnApply);
}

void FVisibilityColumnChange::Revert(UObject* Object)
{
	SetVisibility(!bVisibleOnApply);
}

void FVisibilityColumnChange::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<RowHandle, TObjectPtr<UObject>>& Pair : RowToObject)
	{
		// The reference collector will update our object ptrs to the new object if it gets reinstanced
		Collector.AddReferencedObject(Pair.Value);
	}
}

void FVisibilityColumnChange::SetVisibility(bool bVisible)
{
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!ensure(DataStorage))
	{
		return;
	}

	ReconcileRows();

	for (RowHandle Row : Rows.GetRows())
	{
		if (FVisibleInEditorColumn* VisibilityColumn = DataStorage->GetColumn<FVisibleInEditorColumn>(Row))
		{
			if (VisibilityColumn->bIsVisibleInEditor != bVisible)
			{
				VisibilityColumn->bIsVisibleInEditor = bVisible;
				DataStorage->AddColumn<FVisibilityChangedTag>(Row);
			}
		}
	}
}

void FVisibilityColumnChange::ReconcileRows()
{
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	
	if (!ensure(DataStorage && Compatibility))
	{
		return;
	}

	// Collect first: re-keying RowToObject while iterating it is not safe.
	TMap<RowHandle, RowHandle> Remapped;

	for (const TPair<RowHandle, TObjectPtr<UObject>>& Pair : RowToObject)
	{
		if (DataStorage->IsRowAvailable(Pair.Key))
		{
			continue; // Handle is still live, nothing was reinstanced out from under it.
		}

		// Already retargeted to the new instance by UTransBuffer::OnObjectsReinstanced. 
		// Can be null if the object was force-collected rather than reinstanced.
		UObject* Object = Pair.Value;
		if (!Object)
		{
			continue;
		}

		const RowHandle NewRow = Compatibility->FindRowWithCompatibleObject(Object);
		if (NewRow != Pair.Key && DataStorage->IsRowAvailable(NewRow))
		{
			Remapped.Emplace(Pair.Key, NewRow);
		}
	}

	for (const TPair<RowHandle, RowHandle>& Pair : Remapped)
	{
		// Update the actual row list used to apply undo/redo
		Rows.Remove(Pair.Key);
		Rows.Add(Pair.Value);

		TObjectPtr<UObject> Object;
		RowToObject.RemoveAndCopyValue(Pair.Key, Object);
		RowToObject.Add(Pair.Value, Object); // Re-key so later undo/redo passes are a cheap no-op walk.
	}
}
}//end UE::Editor::DataStorage

#endif // WITH_EDITOR
