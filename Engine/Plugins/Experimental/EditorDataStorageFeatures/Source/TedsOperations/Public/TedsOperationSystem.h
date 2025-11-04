// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "TedsOperationCallbacks.h"
#include "TedsOperationResult.h"

#include "TedsOperationSystem.generated.h"

#define UE_API TEDSOPERATIONS_API

namespace UE::Editor::DataStorage
{
struct FQueryDescription;
}
namespace UE::Editor::DataStorage::QueryStack
{
class IQueryNode;
class IRowNode;
class FRowFilterNode;
class FExplicitUpdateExecutor;
}

/** 
 * Generic system to provide functionality for the operation columns. Operations
 * that were added to the data storage can be selected and "tested" or "applied"
 * in a consistent way by this system depending on an input row.
 */
UCLASS(MinimalAPI)
class UOperationSystem : public UEditorDataStorageFactory
{
	GENERATED_BODY()
public:
	static constexpr int64 DefaultPriority = 0;
	
	using FFilter = TFunction<bool(const UE::Editor::DataStorage::ICoreProvider&, UE::Editor::DataStorage::RowHandle)>;
	using FLess   = TFunction<bool(const UE::Editor::DataStorage::ICoreProvider&, UE::Editor::DataStorage::RowHandle, UE::Editor::DataStorage::RowHandle)>;

	struct FDefaultLess
	{
		UE_API bool operator()(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle A, UE::Editor::DataStorage::RowHandle B) const;
	};

public:
	UE_API UOperationSystem();
	UE_API virtual ~UOperationSystem() override;

	UE_API virtual void PreRegister(UE::Editor::DataStorage::ICoreProvider& Storage) override;
	UE_API virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage) override;
	UE_API virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& Storage) override;

	/** Utility method to create a row with columns for the given input operation. */
	UE_API UE::Editor::DataStorage::RowHandle AddOperation(FName Name, TNotNull<UE::Editor::DataStorage::Operations::FApplyCallback> Operation,
		UE::Editor::DataStorage::Operations::FTestCallback Test, UE::Editor::DataStorage::Operations::FProbeCallback Probe,
		int64 Priority = DefaultPriority);

	/** Retrieves all operation rows that accept (probe call) the given input row.
	 * @param OutRows The array to fill with the operation rows.
	 * @param InputRow The row that contains input data that will be passed to the operations.
	 * @param Filter [optional] Predicate that can be used to customarily filter the operation rows. False = Skip, True = Keep.
	 * @param Less [optional] Sorter that can be used to customarily sort the operation rows.
	 */
	UE_API void GetOperations(TArray<UE::Editor::DataStorage::RowHandle>& OutRows, UE::Editor::DataStorage::RowHandle InputRow,
		const FFilter& Filter = {}, const FLess& Less = FDefaultLess()) const;

	/** Invokes the Test callback for each input row for all operations that accept (probe call) it and writes the result of the first success to the input row.
	 * @param InputRows The rows that contain input data that will be passed to the operations.
	 * @param Filter [optional] Predicate that can be used to customarily filter the operation rows. False = Skip, True = Keep.
	 * @param Less [optional] Sorter that can be used to customarily sort the operation rows.
	 * @returns The number of successfully tested input rows.
	 */
	UE_API int32 Test(UE::Editor::DataStorage::FRowHandleArrayView InputRows, const FFilter& Filter = {}, const FLess& Less = FDefaultLess()) const;

	/** Invokes the Apply callback for each input row for all operations that accept (probe call) it and writes the result of the first success to the input row.
	 * @param InputRows The rows that contain input data that will be passed to the operations.
	 * @param Filter [optional] Predicate that can be used to customarily filter the operation rows. False = Skip, True = Keep.
	 * @param Less [optional] Sorter that can be used to customarily sort the operation rows.
	 * @returns The number of successfully applied input rows.
	 */
	UE_API int32 Apply(UE::Editor::DataStorage::FRowHandleArrayView InputRows, const FFilter& Filter = {}, const FLess& Less = FDefaultLess()) const;
	
	/** Utility method to create a batch of rows for the given source rows. */
	UE_API bool CreateInputRows(UE::Editor::DataStorage::FRowHandleArray& OutRows, UE::Editor::DataStorage::FRowHandleArrayView SourceRows,
		bool bAddDescription = false) const;
	
	/** Utility method to remove a batch of rows. */
	UE_API void RemoveInputRows(UE::Editor::DataStorage::FRowHandleArrayView RowsToRemove) const;
	
protected:
	UE_API virtual void GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const;
	
protected:
	UE::Editor::DataStorage::ICoreProvider*                     StoragePtr;
	UE::Editor::DataStorage::TableHandle                        OperationTable;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::IQueryNode> QueryNode;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode>   ResultsNode;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FExplicitUpdateExecutor> Executor;

protected:
	UE::Editor::DataStorage::TableHandle InputTable;
	UE::Editor::DataStorage::TableHandle InputTableDescr;
};

#undef UE_API
