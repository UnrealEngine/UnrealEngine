// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <type_traits>
#include "DataStorage/Handles.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Mass/ArchetypeTypes.h"
#include "Misc/TVariant.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtrTemplates.h"

struct FMassEntityManager;
struct FMassProcessingPhaseManager;

namespace UE::Editor::DataStorage
{
	class FEnvironment;

	namespace Legacy
	{
		class FCommandBuffer final
		{
		public:
			explicit FCommandBuffer(FEnvironment& InEnvironment);
	
			/** Returns a pointer to the queued data column, if it exists and hasn't been processed yet. Otherwise null is returned. */
			void* GetQueuedDataColumn(RowHandle Row, const UScriptStruct* ColumnType);
			/** Returns if the column on the provided row is pending processing. */
			bool HasColumn(RowHandle Row, const UScriptStruct* ColumnType) const;
			/** Returns a list of columns pending processing for a row.. */
			void ListColumns(RowHandle Row, ColumnListCallbackRef Callback) const;
			/** Returns a list of columns and their data addresses (can be null for tags) pending processing for a row.. */
			void ListColumns(RowHandle Row, ColumnListWithDataCallbackRef Callback);
			
			/**
			 * @section Queue_* functions create a command that can be stored for later execution in the provided command buffer.
			 * Typically the Execute_* counter part will be called for execution.
			 */
			void Queue_AddColumnCommand(RowHandle Row, const UScriptStruct* ColumnType);
			void* Queue_AddDataColumnCommandUnitialized(RowHandle Row, const UScriptStruct* ColumnType,
				ColumnCopyOrMoveCallback Relocator);
			void Queue_AddColumnsCommand(RowHandle Row, FMassElementBitSet ElementsToAdd);
			/** Queues a single command that adds all columns and initializes their data at execution. */
			void Queue_AddColumnsWithDataCommand(RowHandle Row,
				TArrayView<FColumnCreationInfo> DataColumns,
				FMassElementBitSet ZeroInitializedElements);
			/**
			 * Multi-row variant. At execution the value is constructed into the first row, moved when ownership
			 * allows it, and the remaining rows are copy-constructed from that row's fragment.
			 */
			void Queue_AddColumnsWithDataCommand(FRowHandleArrayView Rows,
				TArrayView<FColumnCreationInfo> DataColumns,
				FMassElementBitSet ZeroInitializedElements);

			void Queue_RemoveColumnCommand(RowHandle Row, const UScriptStruct* ColumnType);
			void Queue_RemoveColumnsCommand(RowHandle Row, FMassElementBitSet ElementsToRemove);

			void Queue_AddRemoveColumnsCommand(TConstArrayView<RowHandle> Rows, FMassElementBitSet ColumnsToAdd, FMassElementBitSet ColumnsToRemove);
			/** Single deferred command combining data-column adds, zero-init adds, and removes for multiple rows. */
			void Queue_AddRemoveColumnsWithDataCommand(FRowHandleArrayView Rows,
				TArrayView<FColumnCreationInfo> DataColumns,
				FMassElementBitSet ZeroInitializedElements,
				FMassElementBitSet ElementsToRemove);
	
			/**
			 * @section Execute_* functions directly execute a command with limited validation checks.
			 */
	
			static bool Execute_IsRowAvailable(const FMassEntityManager& MassEntityManager, RowHandle Row);
			static bool Execute_IsRowAssigned(const FMassEntityManager& MassEntityManager, RowHandle Row);
	
			static void Execute_AddColumnCommand(
				FMassEntityManager& MassEntityManager, RowHandle Row, const UScriptStruct* ColumnType);
			static void Execute_AddDataColumnCommand(
				FMassEntityManager& MassEntityManager, RowHandle Row, const UScriptStruct* ColumnType,
				void* Data, ColumnCopyOrMoveCallback Relocator);
			static void Execute_AddSharedColumnCommand(
				FMassEntityManager& MassEntityManager, RowHandle Row, const FConstSharedStruct& SharedColumn);
			static void Execute_RemoveSharedColumnCommand(
				FMassEntityManager& MassEntityManager, RowHandle Row, const UScriptStruct& ColumnType);
			static void Execute_RemoveColumnCommand(
				FMassEntityManager& MassEntityManager, RowHandle Row, const UScriptStruct* ColumnType);
			void ProcessCommands();
			void ClearCommands();

		private:
			struct FAddDataColumnCommand
			{
				RowHandle Row;
				TWeakObjectPtr<const UScriptStruct> ColumnType;
				ColumnCopyOrMoveCallback Relocator;
				void* Data;
			};
			struct FAddColumnsCommand
			{
				RowHandle Row;
				FMassElementBitSet ElementsToAdd;
			};
			struct FRemoveColumnsCommand
			{
				RowHandle Row;
				FMassElementBitSet ElementsToRemove;
			};
			struct FAddRemoveColumnsCommand
			{
				FRowHandleArrayView Rows;  // points into scratch buffer
				FMassElementBitSet ElementsToAdd;
				FMassElementBitSet ElementsToRemove;
			};
			struct FAddRemoveColumnsWithDataCommand
			{
				FRowHandleArrayView Rows;                          // points into scratch buffer
				TArrayView<FColumnCreationInfo> DataColumnsToAdd;  // points into scratch buffer
				FMassElementBitSet ZeroInitializedElements;
				FMassElementBitSet ElementsToRemove;

				FAddRemoveColumnsWithDataCommand() = default;
				FAddRemoveColumnsWithDataCommand(FAddRemoveColumnsWithDataCommand&& Other) = default;
				FAddRemoveColumnsWithDataCommand(const FAddRemoveColumnsWithDataCommand&) = delete;
				FAddRemoveColumnsWithDataCommand& operator=(FAddRemoveColumnsWithDataCommand&& Other) = default;
				FAddRemoveColumnsWithDataCommand& operator=(const FAddRemoveColumnsWithDataCommand&) = delete;
			};
			using CommandData = TVariant<
				FAddDataColumnCommand,
				FAddColumnsCommand,
				FRemoveColumnsCommand,
				FAddRemoveColumnsCommand,
				FAddRemoveColumnsWithDataCommand>;

			template<typename T>
			void AddCommand(T&& Args);
	
			struct FPendingColumn
			{
				/** Null when the column was queued without a value. */
				void* Data = nullptr;
				/** True when Data is a single value queued for several rows, so it can't be written to for one of them. */
				bool bShared = false;
			};

			using PendingColumnMappingKey = TPair<RowHandle, TWeakObjectPtr<const UScriptStruct>>;
			TMap<PendingColumnMappingKey, FPendingColumn> PendingColumns;
			TArray<CommandData> Commands;
			FEnvironment& Environment;
		};
	} // namespace Legacy
} // namespace UE::Editor::DataStorage
