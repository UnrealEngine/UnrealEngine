// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UE::Editor::DataStorage::Queries
{
	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::AddColumnsToCurrentRow(
		TEnvironment& Environment, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FColumnManagementContextCapability::AddColumns(Environment, Environment.CurrentRow, ZeroInitializedColumns);
	}

	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::AddColumnsToCurrentRow(
		TEnvironment& Environment, TArrayView<FColumnCreationInfo> DataColumns)
	{
		FColumnManagementContextCapability::AddColumns(Environment, Environment.CurrentRow, DataColumns);
	}

	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::AddColumnsToCurrentRow(TEnvironment& Environment,
		TArrayView<FColumnCreationInfo> DataColumns, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FColumnManagementContextCapability::AddColumns(Environment, Environment.CurrentRow, DataColumns, ZeroInitializedColumns);
	}

	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::RemoveColumnsFromCurrentRow(
		TEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		FColumnManagementContextCapability::RemoveColumns(Environment, Environment.CurrentRow, Columns);
	}

	template<typename TEnvironment>
	FBuilderScope FCurrentRowColumnManagementContextCapability::CreateBuilderScopeForCurrentRow(TEnvironment& Environment)
	{
		return FColumnManagementContextCapability::CreateBuilderScope(Environment, Environment.CurrentRow);
	}

	template<typename TEnvironment>
	FBuilderScope FCurrentRowColumnManagementContextCapability::CreateStagedBuilderScopeForCurrentRow(TEnvironment& Environment)
	{
		return FColumnManagementContextCapability::CreateStagedBuilderScope(Environment, Environment.CurrentRow);
	}

	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::AddRemoveColumnsOnCurrentRow(TEnvironment& Environment,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FColumnManagementContextCapability::AddRemoveColumns(
			Environment, Environment.CurrentRow, ZeroInitializedColumnsToAdd, ColumnsToRemove);
	}

	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::AddRemoveColumnsOnCurrentRow(TEnvironment& Environment,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FColumnManagementContextCapability::AddRemoveColumns(Environment, Environment.CurrentRow, DataColumnsToAdd, ColumnsToRemove);
	}

	template<typename TEnvironment>
	void FCurrentRowColumnManagementContextCapability::AddRemoveColumnsOnCurrentRow(TEnvironment& Environment,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FColumnManagementContextCapability::AddRemoveColumns(
			Environment, Environment.CurrentRow, DataColumnsToAdd, ZeroInitializedColumnsToAdd, ColumnsToRemove);
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::AddColumnsToCurrentBatch(
		TEnvironment& Environment, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FColumnManagementContextCapability::AddColumns(Environment, Environment.GetBatchRows(), ZeroInitializedColumns);
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::AddColumnsToCurrentBatch(
		TEnvironment& Environment, TArrayView<FColumnCreationInfo> DataColumns)
	{
		FColumnManagementContextCapability::AddColumns(Environment, Environment.GetBatchRows(), DataColumns);
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::AddColumnsToCurrentBatch(TEnvironment& Environment,
		TArrayView<FColumnCreationInfo> DataColumns, TConstArrayView<const UScriptStruct*> ZeroInitializedColumns)
	{
		FColumnManagementContextCapability::AddColumns(Environment, Environment.GetBatchRows(), DataColumns, ZeroInitializedColumns);
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::RemoveColumnsFromCurrentBatch(
		TEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		FColumnManagementContextCapability::RemoveColumns(Environment, Environment.GetBatchRows(), Columns);
	}

	template<typename TEnvironment>
	FBatchBuilderScope FCurrentBatchColumnManagementContextCapability::CreateBuilderScopeForCurrentBatch(TEnvironment& Environment)
	{
		return FColumnManagementContextCapability::CreateBuilderScope(Environment, Environment.GetBatchRows());
	}

	template<typename TEnvironment>
	FBatchBuilderScope FCurrentBatchColumnManagementContextCapability::CreateStagedBuilderScopeForCurrentBatch(TEnvironment& Environment)
	{
		return FColumnManagementContextCapability::CreateStagedBuilderScope(Environment, Environment.GetBatchRows());
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::AddRemoveColumnsOnCurrentBatch(TEnvironment& Environment,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FColumnManagementContextCapability::AddRemoveColumns(
			Environment, Environment.GetBatchRows(), ZeroInitializedColumnsToAdd, ColumnsToRemove);
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::AddRemoveColumnsOnCurrentBatch(TEnvironment& Environment,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FColumnManagementContextCapability::AddRemoveColumns(Environment, Environment.GetBatchRows(), DataColumnsToAdd, ColumnsToRemove);
	}

	template<typename TEnvironment>
	void FCurrentBatchColumnManagementContextCapability::AddRemoveColumnsOnCurrentBatch(TEnvironment& Environment,
		TArrayView<FColumnCreationInfo> DataColumnsToAdd,
		TConstArrayView<const UScriptStruct*> ZeroInitializedColumnsToAdd, TConstArrayView<const UScriptStruct*> ColumnsToRemove)
	{
		FColumnManagementContextCapability::AddRemoveColumns(
			Environment, Environment.GetBatchRows(), DataColumnsToAdd, ZeroInitializedColumnsToAdd, ColumnsToRemove);
	}

	template<typename TEnvironment>
	void FColumnManagementContextCapability::AddColumns(TEnvironment& Environment, TConstArrayView<RowHandle> Rows,
		TConstArrayView<FDynamicColumnDescription> DynamicColumnDescriptions)
	{
		TArray<const UScriptStruct*, TInlineAllocator<8>> ColumnTypes;
		ColumnTypes.Reserve(DynamicColumnDescriptions.Num());
		for (const FDynamicColumnDescription& Description : DynamicColumnDescriptions)
		{
			if (const UScriptStruct* ColumnType = FDynamicColumnInfoContextCapability::GenerateDynamicColumnType(
				Environment, *Description.TemplateType, Description.Identifier))
			{
				ColumnTypes.Add(ColumnType);
			}
		}
		AddColumns(Environment, FRowHandleArrayView(Rows, FRowHandleArrayView::EFlags::None), ColumnTypes);
	}

	// Routes a fully accumulated FColumnOperationState to the matching Add/Remove/AddRemoveColumns
	// overload for the given environment and row target. Each flag is tested exactly once.
	template<typename TEnvironment, typename TTarget>
	void ApplyColumnOpsImpl(TEnvironment& Environment, TTarget Target, FColumnOperationState& State)
	{
		const bool bHasData = EnumHasAnyFlags(State.OperationFlags, EColumnOperationFlags::HasData);
		const bool bHasZeroInit = EnumHasAnyFlags(State.OperationFlags, EColumnOperationFlags::HasZeroInit);
		const bool bHasRemoves = EnumHasAnyFlags(State.OperationFlags, EColumnOperationFlags::HasRemoves);
		if (!bHasRemoves)
		{
			if (bHasData)
			{
				FColumnManagementContextCapability::AddColumns(Environment, Target, State.DataColumns, State.ZeroInitColumns);
			}
			else if (bHasZeroInit)
			{
				FColumnManagementContextCapability::AddColumns(Environment, Target, State.ZeroInitColumns);
			}
		}
		else
		{
			if (bHasData)
			{
				FColumnManagementContextCapability::AddRemoveColumns(
					Environment, Target, State.DataColumns, State.ZeroInitColumns, State.RemoveColumns);
			}
			else if (bHasZeroInit)
			{
				FColumnManagementContextCapability::AddRemoveColumns(Environment, Target, State.ZeroInitColumns, State.RemoveColumns);
			}
			else
			{
				FColumnManagementContextCapability::RemoveColumns(Environment, Target, State.RemoveColumns);
			}
		}
	}

	template<typename TEnvironment>
	void FColumnManagementContextCapability::ApplyColumnOps(TEnvironment& Environment, RowHandle Row, FColumnOperationState& State)
	{
		ApplyColumnOpsImpl(Environment, Row, State);
	}

	template<typename TEnvironment>
	void FColumnManagementContextCapability::ApplyColumnOps(TEnvironment& Environment, FRowHandleArrayView Rows, FColumnOperationState& State)
	{
		ApplyColumnOpsImpl(Environment, Rows, State);
	}

	template<typename TEnvironment>
	FBuilderScope FColumnManagementContextCapability::CreateBuilderScope(TEnvironment& Environment, RowHandle Row)
	{
		auto DispatchFn = [](void* ContextPtr, const RowHandle& TargetRow, FColumnOperationState& State)
		{
			TEnvironment* Env = static_cast<TEnvironment*>(ContextPtr);
			ApplyColumnOps(*Env, TargetRow, State);
		};
		auto SecureFn = [](void* ContextPtr, FColumnOperationState& State)
		{
			TEnvironment* Env = static_cast<TEnvironment*>(ContextPtr);
			SecureDataColumnsToScratch(Env->GetEnvironment()->GetScratchBuffer(), State.DataColumns);
		};
		return FBuilderScope{&Environment, DispatchFn, Row, SecureFn};
	}

	template<typename TEnvironment>
	FBatchBuilderScope FColumnManagementContextCapability::CreateBuilderScope(TEnvironment& Environment, FRowHandleArrayView Rows)
	{
		auto DispatchFn = [](void* ContextPtr, const FRowHandleArrayView& TargetRows, FColumnOperationState& State)
		{
			TEnvironment* Env = static_cast<TEnvironment*>(ContextPtr);
			ApplyColumnOps(*Env, TargetRows, State);
		};
		auto SecureFn = [](void* ContextPtr, FColumnOperationState& State)
		{
			TEnvironment* Env = static_cast<TEnvironment*>(ContextPtr);
			SecureDataColumnsToScratch(Env->GetEnvironment()->GetScratchBuffer(), State.DataColumns);
		};
		return FBatchBuilderScope{&Environment, DispatchFn, Rows, SecureFn};
	}

} // namespace UE::Editor::DataStorage::Queries
