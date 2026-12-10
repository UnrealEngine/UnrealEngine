// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Engine/CurveTable.h"
#include "ListenerManager.h"
#include "UObject/NameTypes.h"

class UCurveTable;

struct FCurveTableEditorUtils
{
	enum class ECurveTableChangeInfo
	{
		/** The data corresponding to a single row has been changed */
		RowData,
		/** The data corresponding to the entire list of rows has been changed */
		RowList,
	};

	enum class ERowMoveDirection
	{
		Up,
		Down,
	};

	enum class ERowInsertPosition
	{
		/** Insert the moved rows just before the anchor row */
		Before,
		/** Insert the moved rows just after the anchor row */
		After,
	};

	class FCurveTableEditorManager : public FListenerManager < UCurveTable, ECurveTableChangeInfo >
	{
		FCurveTableEditorManager() {}
	public:
		UNREALED_API static FCurveTableEditorManager& Get();

		class ListenerType : public InnerListenerType<FCurveTableEditorManager>
		{
		public:
			virtual void SelectionChange(const UCurveTable* CurveTable, FName RowName) { }
		};
	};

	typedef FCurveTableEditorManager::ListenerType INotifyOnCurveTableChanged;

	static UNREALED_API void BroadcastPreChange(UCurveTable* DataTable, ECurveTableChangeInfo Info);
	static UNREALED_API void BroadcastPostChange(UCurveTable* DataTable, ECurveTableChangeInfo Info);

	/**
	 * Move rows as a block next to an anchor row, as a single undoable transaction.
	 * The moved rows keep the relative order they have in the table, whatever their order in RowNames.
	 *
	 * @param CurveTable		The table to reorder
	 * @param RowNames			The rows to move
	 * @param AnchorRowName		The row the moved rows are placed next to. It cannot be one of the moved rows.
	 * @param InsertPosition	Whether the moved rows go before or after the anchor row
	 * @return true if the rows are at the requested position, including when they were already there
	 */
	static UNREALED_API bool MoveRows(UCurveTable* CurveTable, TConstArrayView<FName> RowNames, FName AnchorRowName, ERowInsertPosition InsertPosition);
};
