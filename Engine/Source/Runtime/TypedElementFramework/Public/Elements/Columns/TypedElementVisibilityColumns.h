// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#if WITH_EDITOR
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Misc/Change.h"
#endif

#include "TypedElementVisibilityColumns.generated.h"

/**
 * VisibleInEditor column that signifies whether or not this row's object should be visible in view ports
 */
USTRUCT(meta = (DisplayName = "Visibility"))
struct FVisibleInEditorColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

public:
	UPROPERTY(meta = (Sortable))
	bool bIsVisibleInEditor = true;
};

/**
 * Tag added to rows for a frame when their visibility value changes. 
 * This tag is required to be added for any changes you make to the TEDS column to be propagated back to the world, and is then removed at the end
 * of the frame.
 */
USTRUCT(meta = (DisplayName = "Visibility Changed"))
struct UE_EXPERIMENTAL(5.8, "This tag might be changed into a column if extra context is needed.") FVisibilityChangedTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

#if WITH_EDITOR
namespace UE::Editor::DataStorage
{
	/** Change object for undo/redo of TEDS visibility column modifications. */
	class UE_EXPERIMENTAL(5.8, "Undo handling of rows may change.") FVisibilityColumnChange : public FCommandChange
	{
	public:
		/**
		 * Note that ChangedRowsIn should only include rows whose visibilty state actually changed. Including
		 *  rows whose visibility was already bVisibleOnApply before the transaction will cause undo to place
		 *  the rows in unmatching state on undo. 
		 */
		TYPEDELEMENTFRAMEWORK_API FVisibilityColumnChange(FRowHandleArray&& ChangedRowsIn, bool bVisibleOnApplyIn);

		TYPEDELEMENTFRAMEWORK_API virtual void Apply(UObject* Object) override;
		TYPEDELEMENTFRAMEWORK_API virtual void Revert(UObject* Object) override;
		TYPEDELEMENTFRAMEWORK_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString ToString() const override 
		{
			return TEXT("Change In-Editor Visibility");
		}
		
	private:
		void SetVisibility(bool bVisible);
		
		// Update the row handles for any UObject backed rows that might have been re-instanced since the command change was created
		void ReconcileRows();
		
	private:
		FRowHandleArray Rows;
		bool bVisibleOnApply;
		// Row to object map for any rows captured by this command change that are UObject backed
		TMap<RowHandle, TObjectPtr<UObject>> RowToObject;
	};
}//end UE::Editor::DataStorage
#endif // WITH_EDITOR