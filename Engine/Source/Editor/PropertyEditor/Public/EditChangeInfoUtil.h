// Copyright Epic Games, Inc. All Rights Reserved.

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
	 * Can be called before a PreEditChange/PostEditChange pair to add a row to store
	 *  extra information about the change in TEDS. Must be released after PostEditChange
	 *  using ReleaseChangeRow. Safe to call with nullptr, in which case it will return InvalidRowHandle.
	 * @return InvalidRowHandle on failure
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API UE::Editor::DataStorage::RowHandle CreateChangeRow(UObject* Object);

	/**
	 * Get the extra information row for the given object change, if it has been created. Returns 
	 *  InvalidRowHandle if not.
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API UE::Editor::DataStorage::RowHandle GetChangeRow(UObject* Object);

	/**
	 * Remove the row used for storing extra information.
	 * @return false if operation did not succeed (e.g. row didn't exist)
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API bool ReleaseChangeRow(UE::Editor::DataStorage::RowHandle Row);

	/**
	 * Store change type on the row.
	 * @return false if operation did not succeed (e.g. row didn't exist)
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API bool SetChangeType(UE::Editor::DataStorage::RowHandle Row, EPropertyChangeType::Type ChangeType);

	/**
	 * If change type was stored for the given object, return true and output it.
	 * @return false if operation did not succeed (e.g. row or column didn't exist)
	 */
	UE_EXPERIMENTAL(6.0, "This API may change")
	PROPERTYEDITOR_API bool GetChangeType(UObject* Object, EPropertyChangeType::Type& ChangeTypeOut);

	//~ TODO: Additional information can be supported by adding additional optional getters and setters here.
}
