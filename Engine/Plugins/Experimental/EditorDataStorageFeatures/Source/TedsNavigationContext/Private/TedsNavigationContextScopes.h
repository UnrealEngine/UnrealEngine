// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::DataStorage::NavigationContext
{

/**
 * Finds the closest column of ColumnType that answers a configuration question, starting at Row and walking up the scope
 * hierarchy. Unlike ICoreProvider::GetScopeData, a column that doesn't answer (Predicate returns false, typically because
 * the value asked about is unset) doesn't hide the columns of the scopes above it.
 *
 * This lets a navigation context's configuration come from the context row itself or from any scope it's parented to.
 * @return The closest matching column, or nullptr if no row in the hierarchy has one.
 */
template <typename ColumnType, typename PredicateType>
const ColumnType* FindScopeColumn(ICoreProvider& DataStorage, RowHandle Row, PredicateType&& Predicate)
{
	for (RowHandle Current = Row; DataStorage.IsRowAvailable(Current); Current = DataStorage.GetParentScope(Current))
	{
		if (const ColumnType* Column = DataStorage.GetColumn<ColumnType>(Current); Column && Predicate(*Column))
		{
			return Column;
		}
	}

	return nullptr;
}

}
