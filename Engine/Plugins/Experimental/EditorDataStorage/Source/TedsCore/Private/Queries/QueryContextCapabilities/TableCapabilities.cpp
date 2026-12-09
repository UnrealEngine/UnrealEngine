// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/QueryContextCapabilities/TableCapabilities.h"

#include "Mass/ArchetypeTypes.h"
#include "Mass/ExecutionContext.h"
#include "Queries/DirectContextEnvironment.h"
#include "Queries/ProcessorContextEnvironment.h"
#include "TypedElementDatabaseEnvironment.h"

namespace UE::Editor::DataStorage::Queries
{
	// 
	// FTableInfoContextCapability
	//

	bool FTableInfoContextCapability::IsTableValid(const IContextEnvironment& Environment, TableHandle Table)
	{
		return Environment.GetEnvironment()->GetTableManager().IsTableValid(Table);
	}

	TableHandle FTableInfoContextCapability::FindTable(const IContextEnvironment& Environment, const FName& TableName)
	{
		return Environment.GetEnvironment()->GetTableManager().Find(TableName);
	}

	TableHandle FTableInfoContextCapability::FindTable(const IContextEnvironment& Environment, RowHandle Row)
	{
		return Environment.GetEnvironment()->GetTableManager().Find(Row);
	}

	void FTableInfoContextCapability::ListTables(
		const IContextEnvironment& Environment, TFunctionRef<void(TableHandle)> Callback)
	{
		return Environment.GetEnvironment()->GetTableManager().List(Callback);
	}

	void FTableInfoContextCapability::ListTables(
		const IContextEnvironment& Environment, ETableType TableType, TFunctionRef<void(TableHandle)> Callback)
	{
		return Environment.GetEnvironment()->GetTableManager().List(TableType, Callback);
	}

	void FTableInfoContextCapability::ListTableColumns(
		const IContextEnvironment& Environment, TableHandle Table, TFunctionRef<bool(const UScriptStruct*)> Callback)
	{
		return Environment.GetEnvironment()->GetTableManager().ListColumns(Table, Callback);
	}

	bool FTableInfoContextCapability::TableHasColumns(
		const IContextEnvironment& Environment, TableHandle Table, TConstArrayView<const UScriptStruct*> Columns)
	{
		return Environment.GetEnvironment()->GetTableManager().HasColumns(Table, Columns);
	}

	FTableInfoView FTableInfoContextCapability::GetTableInfo(const IContextEnvironment& Environment, TableHandle Table)
	{
		return Environment.GetEnvironment()->GetTableManager().GetInfo(Table);
	}

	FTableInfoView FTableInfoContextCapability::GetTableInfo(const IContextEnvironment& Environment, const FName& TableName)
	{
		return GetTableInfo(Environment, FindTable(Environment, TableName));
	}

	void FTableInfoContextCapability::ListTableRows(
		const IContextEnvironment& Environment, TableHandle Table, TFunctionRef<void(FRowHandleArrayView)> Callback)
	{
		return Environment.GetEnvironment()->GetTableManager().ListRows(Table, Callback);
	}

	void FTableInfoContextCapability::ListTableForeignKeyDomains(
		const IContextEnvironment& Environment, TableHandle Table, bool bIncludeSources, TFunctionRef<void(const FName&)> Callback)
	{
		return Environment.GetEnvironment()->GetTableManager().ListForeignKeyDomains(Table, bIncludeSources, Callback);
	}

	bool FTableInfoContextCapability::IsInTable(const IContextEnvironment& Environment, RowHandle Row, TableHandle Table)
	{
		// Dynamic variants share the same id tag as the base table, so rows in any variant match. Derivative tables
		// (FTableRegistrationOptions::SourceTable) carry a distinct id tag and will correctly return false.
		return IsInTableByTag(Environment, Row, GetTableInfo(Environment, Table).IdTag);
	}

	bool FTableInfoContextCapability::IsInTable(const IContextEnvironment& Environment, RowHandle Row, const FName& TableName)
	{
		return IsInTableByTag(Environment, Row, GetTableInfo(Environment, TableName).IdTag);
	}

	bool FTableInfoContextCapability::IsDerivedFromTable(const IContextEnvironment& Environment, RowHandle Row, TableHandle Table)
	{
		// DerivativeTag is carried by the table, its variants, and every table derived from it, so this
		// matches rows in derivative tables too (the table itself included), unlike IsInTable.
		return IsInTableByTag(Environment, Row, GetTableInfo(Environment, Table).DerivativeTag);
	}

	bool FTableInfoContextCapability::IsDerivedFromTable(const IContextEnvironment& Environment, RowHandle Row, const FName& TableName)
	{
		return IsInTableByTag(Environment, Row, GetTableInfo(Environment, TableName).DerivativeTag);
	}

	bool FTableInfoContextCapability::IsInTableByTag(const IContextEnvironment& Environment, RowHandle Row, const UScriptStruct* Tag)
	{
		if (Tag)
		{
			return TableHasColumns(Environment, FindTable(Environment, Row), TConstArrayView<const UScriptStruct*>({Tag}));
		}
		return false;
	}



	//
	// FCurrentTableInfoContextCapability
	//

	TableHandle FCurrentTableInfoContextCapability::GetCurrentTable(const IContextEnvironment& Environment)
	{
		FRowHandleArrayView Rows = Environment.GetBatchRows();
		return !Rows.IsEmpty()
			? FTableInfoContextCapability::FindTable(Environment, Rows.First())
			: InvalidTableHandle;
	}

	TableHandle FCurrentTableInfoContextCapability::GetCurrentTable(const FProcessorContextEnvironment& Environment)
	{
		return Environment.GetEnvironment()->GetTableManager().Find(Environment.MassContext.GetEntityCollection().GetArchetype());
	}

	TableHandle FCurrentTableInfoContextCapability::GetCurrentTable(const FConstProcessorContextEnvironment& Environment)
	{
		return Environment.GetEnvironment()->GetTableManager().Find(Environment.MassContext.GetEntityCollection().GetArchetype());
	}

	bool FCurrentTableInfoContextCapability::CurrentTableHasColumns(
		const IContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		TableHandle Table = GetCurrentTable(Environment);
		return Table != InvalidTableHandle ? FTableInfoContextCapability::TableHasColumns(Environment, Table, Columns) : false;
	}

	bool FCurrentTableInfoContextCapability::CurrentTableHasColumns(
		const FProcessorContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		const FMassExecutionContext& Context = Environment.MassContext;
		for (const UScriptStruct* Column : Columns)
		{
			if (!Context.DoesArchetypeHaveElement(Column))
			{
				return false;
			}
		}
		return true;
	}

	bool FCurrentTableInfoContextCapability::CurrentTableHasColumns(
		const FConstProcessorContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns)
	{
		const FMassExecutionContext& Context = Environment.MassContext;
		for (const UScriptStruct* Column : Columns)
		{
			if (!Context.DoesArchetypeHaveElement(Column))
			{
				return false;
			}
		}
		return true;
	}



	// 
	// FTableManagementContextCapability
	//

	TableHandle FTableManagementContextCapability::RegisterTable(IContextEnvironment& Environment,
		TConstArrayView<const UScriptStruct*> Columns, const FName& TableName)
	{
		return Environment.GetEnvironment()->GetTableManager().Register(Columns, TableName);
	}

	TableHandle FTableManagementContextCapability::RegisterTable(IContextEnvironment& Environment,
		TConstArrayView<const UScriptStruct*> Columns, const FName& TableName, FTableRegistrationOptions Options)
	{
		return Environment.GetEnvironment()->GetTableManager().Register(Columns, TableName, Options);
	}

	TableHandle FTableManagementContextCapability::RegisterTable(IContextEnvironment& Environment,
		TConstArrayView<const UScriptStruct*> Columns, TConstArrayView<TRelation<ERelationMatch::IsIn>> Relations,
		const FName& TableName, FTableRegistrationOptions Options)
	{
		return Environment.GetEnvironment()->GetTableManager().Register(Columns, Relations, TableName, Options);
	}

	void FTableManagementContextCapability::RegisterTableForeignKey(IContextEnvironment& Environment,
		TableHandle Table, const FName& Domain, const Queries::TConstQueryFunction<FForeignKey>& KeyConstructor)
	{
		return Environment.GetEnvironment()->GetTableManager().RegisterForeignKey(Table, Domain, KeyConstructor);
	}

	void FTableManagementContextCapability::RegisterTableForeignKey(IContextEnvironment& Environment,
		TableHandle Table, const FName& Domain, Queries::TConstQueryFunction<FForeignKey>&& KeyConstructor)
	{
		return Environment.GetEnvironment()->GetTableManager().RegisterForeignKey(Table, Domain, MoveTemp(KeyConstructor));
	}

	void FTableManagementContextCapability::RemoveAllRowsInTable(IContextEnvironment& Environment, TableHandle Table)
	{
		Environment.GetEnvironment()->GetTableManager().RemoveAllRows(Table);
	}

	FForeignKey FTableManagementContextCapability::BuildForeignKey(
		const FConstDirectContextEnvironment& Environment, const FName& Domain, RowHandle Row)
	{
		return BuildForeignKey(Environment.GetEnvironment(), Environment.DirectContext, Domain, Row);
	}

	FForeignKey FTableManagementContextCapability::BuildForeignKey(
		const FDirectContextEnvironment& Environment, const FName& Domain, RowHandle Row)
	{
		return BuildForeignKey(Environment.GetEnvironment(), Environment.DirectContext, Domain, Row);
	}

	FForeignKey FTableManagementContextCapability::BuildForeignKey(
		const FEnvironment* Environment, const UEditorDataStorage* DirectContext, const FName& Domain, RowHandle Row)
	{
		checkf(Environment, TEXT("Unable to build foreign key because the TEDS environment doesn't exist."));
		checkf(DirectContext, TEXT("Unable to build foreign key because TEDS Core hasn't been instantiated."));

		FConstDirectContextEnvironment LocalContextEnvironment(*Environment, *DirectContext);
		QueryContext_ConstDirectApi Context(LocalContextEnvironment);
		LocalContextEnvironment.SetBatch(FRowHandleArrayView(&Row, 1, FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));

		FForeignKey Result;
		Environment->GetTableManager().BuildForeignKeys(TArrayView<FForeignKey>(&Result, 1), Domain, Context, LocalContextEnvironment);
		return Result;
	}
} // namespace UE::Editor::DataStorage::Queries
