// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Queries/Types.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityManager.h"

namespace UE::Editor::DataStorage
{
	class FScratchBuffer;
}

namespace UE::Editor::DataStorage::Queries
{
	/** Whether an operation may consume the caller's column data. */
	enum class EDataColumnOwnership : uint8
	{
		MayConsume,
		SourceShared
	};

	/** Splits a row view into active and deferred sets and precomputes the FRowHandleArrayView EFlags both sets inherit. */
	template<int32 InlineSize = 32>
	struct FRowSplit
	{
		TArray<RowHandle, TInlineAllocator<InlineSize>> ActiveRows;
		TArray<RowHandle, TInlineAllocator<InlineSize>> DeferredRows;
		FRowHandleArrayView::EFlags Flags;

		FRowSplit(const FMassEntityManager& EntityManager, FRowHandleArrayView Rows);
		FRowHandleArrayView GetActiveView() const;
		FRowHandleArrayView GetDeferredView() const;
	};

	/** Converts a column type list into a unified element bitset for Mass archetype operations. */
	void ColumnsToBitSets(FMassElementBitSet& Elements, TConstArrayView<const UScriptStruct*> Columns);
	/** Folds data column types from FColumnCreationInfo entries into a bitset. */
	void ColumnsToBitSets(FMassElementBitSet& Elements, TConstArrayView<FColumnCreationInfo> Columns);

	/** Writes fragment data from DataColumns over the live fragments Entity already holds, destroying each resident value first. */
	void InitializeFragmentData(FMassEntityManager& EntityManager, FMassEntityHandle Entity, TArrayView<FColumnCreationInfo> DataColumns);
	/**
	 * Destroys the live value in Fragment, then constructs over it from Source with Constructor. Mass fragment storage always
	 * holds a live object while the callbacks construct into uninitialized memory, so the resident value has to go first.
	 */
	void ConstructOverFragment(const UScriptStruct& ColumnType, ColumnCopyOrMoveCallback Constructor, void* Fragment, void* Source);

	/**
	 * Secures each unsecured DataColumn in-place: copies only the pointed-to data into the scratch
	 * buffer and updates each ColumnData pointer. Entries already marked bDataSecured = true are
	 * skipped. Use when the FColumnCreationInfo structs themselves are already stable (e.g. owned by
	 * a TArray in FColumnOperationState) and only the data pointers need to outlive the caller's frame.
	 */
	void SecureDataColumnsToScratch(UE::Editor::DataStorage::FScratchBuffer& Scratch, TArrayView<FColumnCreationInfo> DataColumns);

	/**
	 * Copies both the FColumnCreationInfo metadata structs and their pointed-to data into the scratch
	 * buffer. Returns a fully scratch-resident TArrayView where every entry has bDataSecured = true.
	 * Use when the metadata array itself is also ephemeral (e.g. a TArrayView on the caller's stack).
	 */
	TArrayView<FColumnCreationInfo> CopyDataColumnsToScratch(
		UE::Editor::DataStorage::FScratchBuffer& Scratch, TConstArrayView<FColumnCreationInfo> DataColumns);
	/** Copies row handles into the scratch buffer; returns a scratch-resident array. */
	TArrayView<RowHandle> CopyRowHandlesToScratch(
		UE::Editor::DataStorage::FScratchBuffer& Scratch, FRowHandleArrayView Rows);
	/** Copies column types into the scratch buffer; returns a scratch-resident array, or an empty one without allocating. */
	TConstArrayView<const UScriptStruct*> CopyColumnTypesToScratch(
		UE::Editor::DataStorage::FScratchBuffer& Scratch, TConstArrayView<const UScriptStruct*> ColumnTypes);

	// Execute-level free functions: authoritative column mutation implementations consumed by the
	// command buffer, capability API, and processor adaptors.
	void ExecuteAddColumns(FMassEntityManager& EntityManager, RowHandle Row, FMassElementBitSet ElementsToAdd);
	void ExecuteAddColumns(FMassEntityManager& EntityManager, FRowHandleArrayView Rows, FMassElementBitSet ElementsToAdd);

	void ExecuteAddColumnsWithData(FMassEntityManager& EntityManager, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumns, FMassElementBitSet ZeroInitializedElements);

	void ExecuteAddColumnsWithData(FMassEntityManager& EntityManager, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumns, FMassElementBitSet ZeroInitializedElements,
		EDataColumnOwnership Ownership);

	void ExecuteRemoveColumns(FMassEntityManager& EntityManager, RowHandle Row, FMassElementBitSet ElementsToRemove);
	void ExecuteRemoveColumns(FMassEntityManager& EntityManager, FRowHandleArrayView Rows, FMassElementBitSet ElementsToRemove);

	void ExecuteAddRemoveColumns(FMassEntityManager& EntityManager, RowHandle Row,
		FMassElementBitSet ElementsToAdd, FMassElementBitSet ElementsToRemove);
	void ExecuteAddRemoveColumns(FMassEntityManager& EntityManager, FRowHandleArrayView Rows,
		FMassElementBitSet ElementsToAdd, FMassElementBitSet ElementsToRemove);

	void ExecuteAddRemoveColumnsWithData(FMassEntityManager& EntityManager, RowHandle Row,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd,
		FMassElementBitSet ZeroInitializedElements, FMassElementBitSet ElementsToRemove);
	void ExecuteAddRemoveColumnsWithData(FMassEntityManager& EntityManager, FRowHandleArrayView Rows,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd,
		FMassElementBitSet ZeroInitializedElements, FMassElementBitSet ElementsToRemove,
		EDataColumnOwnership Ownership);

} // namespace UE::Editor::DataStorage::Queries

#include "Queries/QueryContextCapabilities/ColumnOperations.inl"
