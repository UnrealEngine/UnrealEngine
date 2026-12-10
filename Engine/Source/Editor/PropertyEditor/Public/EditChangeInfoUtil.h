// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "UObject/UnrealType.h"

class UObject;

/**
 * These functions are a way to carry optional information about a change through Pre/PostEditChange
 */
namespace UE::Editor::EditChangeInfoUtil
{
	/**
	 * Note: consider using FScopedChangeRow and scoping your row to be tight around Pre/PostEditChange.
	 * 
	 * Can be called before a PreEditChange/PostEditChange call to add a row to store extra information
	 *  about the change in TEDS. Must be released after each call. Safe to call with nullptr, in
	 *  which case it will return InvalidRowHandle. 
	 * Note: this function will fire an ensure and return the existing row if it is called while an unreleased
	 *  row already exists for the object, as we do not currently expect reentrant PreEditChange calls on the
	 *  same object. 
	 * 
	 * @return InvalidRowHandle on failure
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API UE::Editor::DataStorage::RowHandle CreateChangeRow(const UObject* Object);

	/**
	 * Get the extra information row for the given object change, if it has been created. Returns 
	 *  InvalidRowHandle if not.
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API UE::Editor::DataStorage::RowHandle GetChangeRow(const UObject* Object);

	/**
	 * Remove the row used for storing extra information.
	 * @return false if operation did not succeed (e.g. row didn't exist)
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API bool ReleaseChangeRow(UE::Editor::DataStorage::RowHandle Row);

	/**
	 * Helper that calls CreateChangeRow on construction and ReleaseChangeRow on destruction.
	 *  Safe to be initialized with nullptr, in which case it won't do anything.
	 */
	class UE_EXPERIMENTAL(6.0, "This API may change") FScopedChangeRow
	{
	public:
		PROPERTYEDITOR_API explicit FScopedChangeRow(const UObject* Object);
		PROPERTYEDITOR_API ~FScopedChangeRow();

		UE_NONCOPYABLE(FScopedChangeRow)
		
		DataStorage::RowHandle GetRow() const { return Row; }

	private:
		DataStorage::RowHandle Row = DataStorage::InvalidRowHandle;
		// Used for a bit of robustness, see constructor/destructor.
		bool bOwned = true;
	};

	/**
	 * Store change type on the change row, if it exists.
	 * @return false if operation did not succeed (e.g. row didn't exist)
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API bool SetChangeType(UE::Editor::DataStorage::RowHandle Row, EPropertyChangeType::Type ChangeType);
	UE_EXPERIMENTAL(6.0, "This API may change")
	inline bool SetChangeType(const FScopedChangeRow& ScopedRow, EPropertyChangeType::Type ChangeType)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return SetChangeType(ScopedRow.GetRow(), ChangeType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	/**
	 * If change type was stored for the given object, return true and output it.
	 * @return false if operation did not succeed (e.g. row or column didn't exist)
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API bool GetChangeType(const UObject* Object, EPropertyChangeType::Type& ChangeTypeOut);

	//~ TODO: Additional information can be supported by adding additional optional getters and setters here.
}
