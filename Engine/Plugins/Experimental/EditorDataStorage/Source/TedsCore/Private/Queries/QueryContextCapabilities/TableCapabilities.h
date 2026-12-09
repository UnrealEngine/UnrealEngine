// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Queries/Types.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Queries/QueryContextCapabilities/ContextEnvironment.h"
#include "Templates/UnrealTypeTraits.h"

class FName;
class UScriptStruct;
class UEditorDataStorage;

namespace UE::Editor::DataStorage::Queries
{
	struct IContextEnvironment;
	struct FConstDirectContextEnvironment;
	struct FConstProcessorContextEnvironment;
	struct FDirectContextEnvironment;
	struct FProcessorContextEnvironment;
	
	class FTableInfoContextCapability : public ImplementsContextCapability<TableInfo>
	{
	public:
		static bool IsTableValid(const IContextEnvironment& Environment, TableHandle Table);
		static TableHandle FindTable(const IContextEnvironment& Environment, const FName& TableName);
		static TableHandle FindTable(const IContextEnvironment& Environment, RowHandle Row);
		static void ListTables(const IContextEnvironment& Environment, TFunctionRef<void(TableHandle)> Callback);
		static void ListTables(const IContextEnvironment& Environment, ETableType TableType, TFunctionRef<void(TableHandle)> Callback);
		static void ListTableColumns(
			const IContextEnvironment& Environment, TableHandle Table, TFunctionRef<bool(const UScriptStruct*)> Callback);

		static bool TableHasColumns(
			const IContextEnvironment& Environment, TableHandle Table, TConstArrayView<const UScriptStruct*> Columns);
		static FTableInfoView GetTableInfo(const IContextEnvironment& Environment, TableHandle Table);
		static FTableInfoView GetTableInfo(const IContextEnvironment& Environment, const FName& TableName);
		static void ListTableRows(
			const IContextEnvironment& Environment, TableHandle Table, TFunctionRef<void(FRowHandleArrayView)> Callback);
		
		static void ListTableForeignKeyDomains(
			const IContextEnvironment& Environment, TableHandle Table, bool bIncludeSources, TFunctionRef<void(const FName&)> Callback);

		static bool IsInTable(const IContextEnvironment& Environment, RowHandle Row, TableHandle Table);
		static bool IsInTable(const IContextEnvironment& Environment, RowHandle Row, const FName& TableName);

		static bool IsDerivedFromTable(const IContextEnvironment& Environment, RowHandle Row, TableHandle Table);
		static bool IsDerivedFromTable(const IContextEnvironment& Environment, RowHandle Row, const FName& TableName);

	private:
		static bool IsInTableByTag(const IContextEnvironment& Environment, RowHandle Row, const UScriptStruct* Tag);
	};

	class FCurrentTableInfoContextCapability : public ImplementsContextCapability<CurrentTableInfo>
	{
	public:
		static TableHandle GetCurrentTable(const IContextEnvironment& Environment);
		static TableHandle GetCurrentTable(const FProcessorContextEnvironment& Environment);
		static TableHandle GetCurrentTable(const FConstProcessorContextEnvironment& Environment);
		
		static bool CurrentTableHasColumns(
			const IContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns);
		static bool CurrentTableHasColumns(
			const FProcessorContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns);
		static bool CurrentTableHasColumns(
			const FConstProcessorContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns);

		template<UE::CDerivedFrom<IContextEnvironment> EnvironmentContextType>
		static FTableInfoView GetInfoForCurrentTable(const EnvironmentContextType& Environment)
		{
			TableHandle CurrentTable = GetCurrentTable(Environment);
			checkf(CurrentTable != InvalidTableHandle, TEXT("If this function is reachable there should be a valid table."));
			FTableInfoView View = FTableInfoContextCapability::GetTableInfo(Environment, CurrentTable);
			checkf(View.Type != ETableType::Invalid, TEXT("The current table doesn't have info associated with it."));
			return View;
		}
	};
	
	class FTableManagementContextCapability : public ImplementsContextCapability<TableManagement>
	{
	public:
		static TableHandle RegisterTable(IContextEnvironment& Environment,
			TConstArrayView<const UScriptStruct*> Columns, const FName& TableName);
		static TableHandle RegisterTable(IContextEnvironment& Environment,
			TConstArrayView<const UScriptStruct*> Columns, const FName& TableName, FTableRegistrationOptions Options);
		static TableHandle RegisterTable(IContextEnvironment& Environment, TConstArrayView<const UScriptStruct*> Columns,
			TConstArrayView<TRelation<ERelationMatch::IsIn>> Relations, const FName& TableName,
			FTableRegistrationOptions Options);
		static void RegisterTableForeignKey(IContextEnvironment& Environment,
			TableHandle Table, const FName& Domain, const Queries::TConstQueryFunction<FForeignKey>& KeyConstructor);
		static void RegisterTableForeignKey(IContextEnvironment& Environment,
			TableHandle Table, const FName& Domain, Queries::TConstQueryFunction<FForeignKey>&& KeyConstructor);
		static void RemoveAllRowsInTable(IContextEnvironment& Environment, TableHandle Table);
		static FForeignKey BuildForeignKey(const FDirectContextEnvironment& Environment, const FName& Domain, RowHandle Row);
		static FForeignKey BuildForeignKey(const FConstDirectContextEnvironment& Environment, const FName& Domain, RowHandle Row);

	private:
		static FForeignKey BuildForeignKey(
			const FEnvironment* Environment, const UEditorDataStorage* DirectContext, const FName& Domain, RowHandle Row);
	};
} // namespace UE::Editor::DataStorage::Queries
