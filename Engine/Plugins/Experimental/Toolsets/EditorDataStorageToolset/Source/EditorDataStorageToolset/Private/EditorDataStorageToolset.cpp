// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDataStorageToolset.h"

#if !UE_BUILD_SHIPPING

#include "EditorDataStorageColumnSerializer.h"
#include "EditorDataStorageToolsetCommon.h"

#include "DataStorage/MapKey.h"
#include "DataStorage/Queries/Description.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "JsonObjectConverter.h"
#include "Misc/StringOutputDevice.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// ---------------------------------------------------------------------------
// Stats / Debug
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::Stats()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	int32 TableCount = 0;
	CoreProvider->ListTables([&TableCount](TableHandle) { ++TableCount; });

	int32 RelationTypeCount = 0;
	CoreProvider->ListRelationTypes([&RelationTypeCount](RelationTypeHandle, const FName&) { ++RelationTypeCount; });

	int32 HierarchyCount = 0;
	CoreProvider->ListHierarchyNames([&HierarchyCount](const FName&) { ++HierarchyCount; });

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("tableCount"), TableCount);
	Root->SetNumberField(TEXT("relationTypeCount"), RelationTypeCount);
	Root->SetNumberField(TEXT("hierarchyCount"), HierarchyCount);
	Root->SetBoolField(TEXT("available"), CoreProvider->IsAvailable());
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::DebugQueries()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	FStringOutputDevice StrDev;
	CoreProvider->DebugPrintQueryCallbacks(StrDev);
	const FString Output = MoveTemp(static_cast<FString&>(StrDev));

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("queryCallbacks"), Output);
	return JsonToString(Root);
}

// ---------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::ListTables(const FString& Type, bool bIncludeRowCount,
	int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const bool bFilterByType = !Type.IsEmpty();
	ETableType FilterType = ETableType::Invalid;
	if (bFilterByType)
	{
		if (Type == TEXT("Declared"))
		{
			FilterType = ETableType::Declared;
		}
		else if (Type == TEXT("Derivative"))
		{
			FilterType = ETableType::Derivative;
		}
		else if (Type == TEXT("Variant"))
		{
			FilterType = ETableType::Variant;
		}
		else if (Type == TEXT("Relation"))
		{
			FilterType = ETableType::Relation;
		}
		else
		{
			return JsonError(FString::Printf(
				TEXT("Unknown type filter '%s'. Valid: Declared, Derivative, Variant, Relation"), *Type));
		}
	}

	Limit = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	TArray<TableHandle> Filtered;
	CoreProvider->ListTables([CoreProvider, &Filtered, bFilterByType, FilterType](TableHandle TableItem)
	{
		if (!bFilterByType || CoreProvider->GetTableInfo(TableItem).Type == FilterType)
		{
			Filtered.Add(TableItem);
		}
	});

	const int32 Total = Filtered.Num();

	TArray<TSharedPtr<FJsonValue>> TableArr;
	const int32 ClampedOffset = FMath::Max(Offset, static_cast<int32>(0));
	for (int32 i = ClampedOffset; i < Filtered.Num() && TableArr.Num() < Limit; ++i)
	{
		const TableHandle Table = Filtered[i];
		const FTableInfoView Info = CoreProvider->GetTableInfo(Table);

		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("name"), Info.Name.ToString());
		Obj->SetStringField(TEXT("type"), LexTableType(Info.Type));
		Obj->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(Table)));

		if (Info.Source != InvalidTableHandle)
		{
			Obj->SetStringField(TEXT("source"), CoreProvider->GetTableInfo(Info.Source).Name.ToString());
		}
		else
		{
			Obj->SetField(TEXT("source"), MakeShared<FJsonValueNull>());
		}

		int32 ColumnCount = 0;
		CoreProvider->ListTableColumns(Table, [&ColumnCount](const UScriptStruct*) -> bool { ++ColumnCount; return true; });
		Obj->SetNumberField(TEXT("columnCount"), ColumnCount);

		if (bIncludeRowCount)
		{
			int32 RowCount = 0;
			CoreProvider->ListTableRows(Table, [&RowCount](FRowHandleArrayView Chunk) { RowCount += Chunk.Num(); });
			Obj->SetNumberField(TEXT("rowCount"), RowCount);
		}

		TableArr.Add(MakeShared<FJsonValueObject>(Obj));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("tables"), TableArr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::GetTable(const FString& TableName)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TableName.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: TableName"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const TableHandle Table = CoreProvider->FindTable(FName(*TableName));
	if (Table == InvalidTableHandle)
	{
		return JsonError(FString::Printf(TEXT("Table not found: %s"), *TableName));
	}

	const FTableInfoView Info = CoreProvider->GetTableInfo(Table);

	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetStringField(TEXT("name"), Info.Name.ToString());
	Obj->SetStringField(TEXT("type"), LexTableType(Info.Type));
	Obj->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(Table)));

	if (Info.Source != InvalidTableHandle)
	{
		Obj->SetStringField(TEXT("source"), CoreProvider->GetTableInfo(Info.Source).Name.ToString());
	}
	else
	{
		Obj->SetField(TEXT("source"), MakeShared<FJsonValueNull>());
	}

	TArray<TSharedPtr<FJsonValue>> VariantsArr;
	for (const TableHandle VariantTable : Info.Variants)
	{
		VariantsArr.Add(MakeShared<FJsonValueString>(CoreProvider->GetTableInfo(VariantTable).Name.ToString()));
	}
	Obj->SetArrayField(TEXT("variants"), VariantsArr);

	TArray<TSharedPtr<FJsonValue>> DerivativesArr;
	for (const TableHandle DerivativeTable : Info.Derivatives)
	{
		DerivativesArr.Add(MakeShared<FJsonValueString>(CoreProvider->GetTableInfo(DerivativeTable).Name.ToString()));
	}
	Obj->SetArrayField(TEXT("derivatives"), DerivativesArr);

	TArray<TSharedPtr<FJsonValue>> ColArr;
	CoreProvider->ListTableColumns(Table, [&ColArr](const UScriptStruct* ColType) -> bool
	{
		if (ColType)
		{
			ColArr.Add(MakeShared<FJsonValueString>(ColType->GetPathName()));
		}
		return true;
	});
	Obj->SetArrayField(TEXT("columns"), ColArr);

	return JsonToString(Obj);
}

FString UEditorDataStorageToolset::ListTableColumns(const FString& TableName)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TableName.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: TableName"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const TableHandle Table = CoreProvider->FindTable(FName(*TableName));
	if (Table == InvalidTableHandle)
	{
		return JsonError(FString::Printf(TEXT("Table not found: %s"), *TableName));
	}

	TArray<TSharedPtr<FJsonValue>> ColArr;
	CoreProvider->ListTableColumns(Table, [&ColArr](const UScriptStruct* ColType) -> bool
	{
		if (!ColType)
		{
			return true;
		}
		const int32 StructSize = ColType->GetStructureSize();
		TSharedPtr<FJsonObject> ColumnEntry = MakeShared<FJsonObject>();
		ColumnEntry->SetStringField(TEXT("typePath"), ColType->GetPathName());
		ColumnEntry->SetBoolField(TEXT("isTag"), StructSize == 0);
		ColumnEntry->SetNumberField(TEXT("size"), StructSize);
		ColArr.Add(MakeShared<FJsonValueObject>(ColumnEntry));
		return true;
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("columns"), ColArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::ListTableRows(const FString& TableName, const FString& Variants,
	int32 Offset, int32 Limit, bool bExpand)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TableName.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: TableName"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const TableHandle Table = CoreProvider->FindTable(FName(*TableName));
	if (Table == InvalidTableHandle)
	{
		return JsonError(FString::Printf(TEXT("Table not found: %s"), *TableName));
	}

	const bool bDeclaredOnly = (Variants == TEXT("declared"));
	const int32 MaxLimit = bExpand ? ExpandedRowsPageLimit : PaginationMaxLimit;
	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, MaxLimit);

	TArray<TableHandle> TablesToQuery;
	TablesToQuery.Add(Table);
	if (!bDeclaredOnly)
	{
		const FTableInfoView DeclaredInfo = CoreProvider->GetTableInfo(Table);
		for (const TableHandle VariantTable : DeclaredInfo.Variants)
		{
			TablesToQuery.Add(VariantTable);
		}
	}

	int32 Total = 0, Collected = 0;
	TArray<RowHandle> Page;
	Page.Reserve(Limit);

	for (const TableHandle TableToQuery : TablesToQuery)
	{
		CoreProvider->ListTableRows(TableToQuery, [Offset, Limit, &Total, &Collected, &Page](FRowHandleArrayView Chunk)
		{
			for (int32 i = 0; i < Chunk.Num(); ++i)
			{
				if (Total >= Offset && Collected < Limit)
				{
					Page.Add(Chunk[i]);
					++Collected;
				}
				++Total;
			}
		});
	}

	TArray<TSharedPtr<FJsonValue>> RowArr;
	RowArr.Reserve(Page.Num());
	Toolset::FEditorDataStorageColumnSerializer& Serializer = GetSerializer();

	for (const RowHandle PageRow : Page)
	{
		if (bExpand)
		{
			TSharedPtr<FJsonObject> RowObj = MakeShared<FJsonObject>();
			RowObj->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(PageRow)));

			TArray<TSharedPtr<FJsonValue>> ColDataArr;
			CoreProvider->ListColumns(PageRow, [&ColDataArr, &Serializer](void* ColData, const UScriptStruct& ColType)
			{
				ColDataArr.Add(MakeShared<FJsonValueObject>(MakeColumnDataEntry(ColType, ColData, Serializer)));
			});
			RowObj->SetArrayField(TEXT("columns"), ColDataArr);
			RowArr.Add(MakeShared<FJsonValueObject>(RowObj));
		}
		else
		{
			RowArr.Add(MakeShared<FJsonValueString>(HandleToStr(static_cast<uint64>(PageRow))));
		}
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("rows"), RowArr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

// ---------------------------------------------------------------------------
// Rows
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::GetRow(const FString& RowHandleString)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (RowHandleString.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: RowHandleString"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle Row = ParseRowHandle(RowHandleString);
	if (!CoreProvider->IsRowAvailable(Row))
	{
		return JsonError(FString::Printf(TEXT("Row not found: %s"), *RowHandleString));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(Row)));

	const TableHandle Table = CoreProvider->FindTable(Row);
	if (Table != InvalidTableHandle)
	{
		Root->SetStringField(TEXT("table"), CoreProvider->GetTableInfo(Table).Name.ToString());
	}
	else
	{
		Root->SetField(TEXT("table"), MakeShared<FJsonValueNull>());
	}

	TArray<TSharedPtr<FJsonValue>> ColDataArr;
	Toolset::FEditorDataStorageColumnSerializer& Serializer = GetSerializer();
	CoreProvider->ListColumns(Row, [&ColDataArr, &Serializer](void* ColData, const UScriptStruct& ColType)
	{
		ColDataArr.Add(MakeShared<FJsonValueObject>(MakeColumnDataEntry(ColType, ColData, Serializer)));
	});
	Root->SetArrayField(TEXT("columns"), ColDataArr);

	return JsonToString(Root);
}

FString UEditorDataStorageToolset::ListRowColumns(const FString& RowHandleString)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (RowHandleString.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: RowHandleString"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle Row = ParseRowHandle(RowHandleString);
	if (!CoreProvider->IsRowAvailable(Row))
	{
		return JsonError(FString::Printf(TEXT("Row not found: %s"), *RowHandleString));
	}

	TArray<TSharedPtr<FJsonValue>> ColArr;
	CoreProvider->ListColumns(Row, [&ColArr](void* /*ColData*/, const UScriptStruct& ColType)
	{
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("typePath"), ColType.GetPathName());
		Entry->SetBoolField(TEXT("isTag"), ColType.GetStructureSize() == 0);
		ColArr.Add(MakeShared<FJsonValueObject>(Entry));
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("columns"), ColArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::CreateRow(const FString& TableName)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TableName.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: TableName"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const TableHandle Table = CoreProvider->FindTable(FName(*TableName));
	if (Table == InvalidTableHandle)
	{
		return JsonError(FString::Printf(TEXT("Table not found: %s"), *TableName));
	}

	const RowHandle NewRow = CoreProvider->AddRow(Table);
	if (NewRow == InvalidRowHandle)
	{
		return JsonError(TEXT("Failed to create row"));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(NewRow)));
	Root->SetStringField(TEXT("table"), TableName);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::DeleteRow(const FString& RowHandleString)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (RowHandleString.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: RowHandleString"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle Row = ParseRowHandle(RowHandleString);
	if (!CoreProvider->IsRowAvailable(Row))
	{
		return JsonError(FString::Printf(TEXT("Row not found: %s"), *RowHandleString));
	}

	CoreProvider->RemoveRow(Row);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("deleted"), HandleToStr(static_cast<uint64>(Row)));
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::ModifyRowColumns(const FString& RowHandleString,
	const TArray<FString>& Add, const TArray<FString>& Remove)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (RowHandleString.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: RowHandleString"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle Row = ParseRowHandle(RowHandleString);
	if (!CoreProvider->IsRowAvailable(Row))
	{
		return JsonError(FString::Printf(TEXT("Row not found: %s"), *RowHandleString));
	}

	Toolset::FEditorDataStorageColumnSerializer& Serializer = GetSerializer();

	TArray<const UScriptStruct*> ToAdd;
	for (const FString& TypePath : Add)
	{
		const UScriptStruct* ColumnType = Serializer.ResolveColumnType(TypePath);
		if (!ColumnType)
		{
			return JsonError(FString::Printf(TEXT("Unknown column type in Add: %s"), *TypePath));
		}
		ToAdd.Add(ColumnType);
	}

	TArray<const UScriptStruct*> ToRemove;
	for (const FString& TypePath : Remove)
	{
		const UScriptStruct* ColumnType = Serializer.ResolveColumnType(TypePath);
		if (!ColumnType)
		{
			return JsonError(FString::Printf(TEXT("Unknown column type in Remove: %s"), *TypePath));
		}
		ToRemove.Add(ColumnType);
	}

	if (!ToAdd.IsEmpty() || !ToRemove.IsEmpty())
	{
		CoreProvider->AddRemoveColumns(Row, ToAdd, ToRemove);
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(Row)));
	Root->SetNumberField(TEXT("added"), ToAdd.Num());
	Root->SetNumberField(TEXT("removed"), ToRemove.Num());
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::SetColumnData(const FString& RowHandleString,
	const FString& ColumnTypePath, const FString& JsonData)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (RowHandleString.IsEmpty()) { return JsonError(TEXT("Missing argument: RowHandleString")); }
	if (ColumnTypePath.IsEmpty())  { return JsonError(TEXT("Missing argument: ColumnTypePath")); }
	if (JsonData.IsEmpty())        { return JsonError(TEXT("Missing argument: JsonData")); }

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle Row = ParseRowHandle(RowHandleString);
	if (!CoreProvider->IsRowAvailable(Row))
	{
		return JsonError(FString::Printf(TEXT("Row not found: %s"), *RowHandleString));
	}

	FEditorDataStorageColumnSerializer& Serializer = GetSerializer();
	const UScriptStruct* ColumnType = Serializer.ResolveColumnType(ColumnTypePath);
	if (!ColumnType)
	{
		return JsonError(FString::Printf(TEXT("Unknown column type: %s"), *ColumnTypePath));
	}

	if (ColumnType->GetStructureSize() == 0)
	{
		return JsonError(TEXT("Cannot set data on a tag column"));
	}

	void* ColumnData = CoreProvider->GetColumnData(Row, ColumnType);
	if (!ColumnData)
	{
		return JsonError(FString::Printf(
			TEXT("Row does not have column '%s'. Use ModifyRowColumns to add it first."),
			*ColumnTypePath));
	}

	// Snapshot the current value first so the caller can roundtrip.
	TSharedPtr<FJsonValue> PreviousValue = Serializer.SerializeColumn(ColumnType, ColumnData);

	// Parse incoming JSON.
	TSharedPtr<FJsonObject> InputObject;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonData);
	if (!FJsonSerializer::Deserialize(Reader, InputObject) || !InputObject.IsValid())
	{
		return JsonError(TEXT("JsonData is not a valid JSON object"));
	}

	// Apply via UE reflection. Non-UPROPERTY fields are silently skipped.
	if (!FJsonObjectConverter::JsonObjectToUStruct(InputObject.ToSharedRef(), ColumnType, ColumnData))
	{
		return JsonError(TEXT("Failed to apply JSON to column struct"));
	}

	TSharedPtr<FJsonValue> NewValue = Serializer.SerializeColumn(ColumnType, ColumnData);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("rowHandle"), HandleToStr(static_cast<uint64>(Row)));
	Root->SetStringField(TEXT("columnTypePath"), ColumnTypePath);
	Root->SetField(TEXT("previousData"), PreviousValue.IsValid() ? PreviousValue : MakeShared<FJsonValueNull>());
	Root->SetField(TEXT("newData"), NewValue.IsValid() ? NewValue  : MakeShared<FJsonValueNull>());
	return JsonToString(Root);
}

// ---------------------------------------------------------------------------
// Query
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::Query(const TArray<FString>& Select,
	const TArray<FString>& All, const TArray<FString>& Any,
	const TArray<FString>& None, int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	Limit = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	FQueryDescription Desc;
	Desc.Action = FQueryDescription::EActionType::Select;

	Toolset::FEditorDataStorageColumnSerializer& Serializer = GetSerializer();

	for (const FString& TypePath : Select)
	{
		const UScriptStruct* ColumnType = Serializer.ResolveColumnType(TypePath);
		if (!ColumnType)
		{
			return JsonError(FString::Printf(TEXT("Unknown select type: %s"), *TypePath));
		}
		// Tags (FEditorDataStorageTag subclasses) and other non-column types are not selectable.
		// Passing them to RegisterQuery causes a crash in SetupSelectedColumns. Return a clear
		// error instead. Use All/Any/None for filtering by tag.
		if (!ColumnType->IsChildOf(FEditorDataStorageColumn::StaticStruct()))
		{
			return JsonError(FString::Printf(
				TEXT("Select type '%s' is not a data column and cannot be used in Select. Tags are filter-only: use All/Any/None instead."),
				*TypePath));
		}
		// Duplicates in Select (or a type already present as a condition) cause a crash in
		// NativeQuery.AddRequirement. Skip silently to match the dedup logic in AddConditions.
		bool bAlreadySelected = false;
		for (const TWeakObjectPtr<const UScriptStruct>& Existing : Desc.SelectionTypes)
		{
			if (Existing.Get() == ColumnType)
			{
				bAlreadySelected = true;
				break;
			}
		}
		if (bAlreadySelected)
		{
			continue;
		}
		Desc.SelectionTypes.Add(ColumnType);
		Desc.SelectionAccessTypes.Add(EQueryAccessType::ReadOnly);
		Desc.SelectionMetaData.AddDefaulted();
	}

	auto AddConditions = [&Serializer, &Desc](const TArray<FString>& TypePaths,
		FQueryDescription::EOperatorType OperatorType) -> bool
	{
		for (const FString& TypePath : TypePaths)
		{
			const UScriptStruct* ColumnType = Serializer.ResolveColumnType(TypePath);
			if (!ColumnType)
			{
				return false;
			}
			bool bAlreadyPresent = false;
			for (const TWeakObjectPtr<const UScriptStruct>& Selection : Desc.SelectionTypes)
			{
				if (Selection.Get() == ColumnType) { bAlreadyPresent = true; break; }
			}
			if (!bAlreadyPresent)
			{
				for (const FQueryDescription::FOperator& Existing : Desc.ConditionOperators)
				{
					if (Existing.Type.Get() == ColumnType) { bAlreadyPresent = true; break; }
				}
			}
			if (!bAlreadyPresent)
			{
				Desc.ConditionTypes.Add(OperatorType);
				FQueryDescription::FOperator Operator{ .Type = TWeakObjectPtr<const UScriptStruct>(ColumnType) };
				Desc.ConditionOperators.Add(Operator);
			}
		}
		return true;
	};

	if (!AddConditions(All,  FQueryDescription::EOperatorType::SimpleAll))
	{
		return JsonError(TEXT("Unknown type in 'All' condition"));
	}
	if (!AddConditions(Any,  FQueryDescription::EOperatorType::SimpleAny))
	{
		return JsonError(TEXT("Unknown type in 'Any' condition"));
	}
	if (!AddConditions(None, FQueryDescription::EOperatorType::SimpleNone))
	{
		return JsonError(TEXT("Unknown type in 'None' condition"));
	}

	FScopedQuery QueryScope(CoreProvider, CoreProvider->RegisterQuery(MoveTemp(Desc)));
	if (!QueryScope.IsValid())
	{
		return JsonError(TEXT("Failed to register query"));
	}

	int32 Total = 0, Collected = 0;
	TArray<TSharedPtr<FJsonValue>> Rows;
	Rows.Reserve(Limit);

	CoreProvider->RunQuery(QueryScope.Handle,
		[CoreProvider, &Serializer, &Total, &Collected, Offset, Limit, &Rows]
		(const FQueryDescription& /*QDesc*/, IDirectQueryContext& Ctx)
	{
		for (const RowHandle Row : Ctx.GetRowHandles())
		{
			if (Total >= Offset && Collected < Limit)
			{
				TSharedPtr<FJsonObject> RowObj = MakeShared<FJsonObject>();
				RowObj->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(Row)));

				TArray<TSharedPtr<FJsonValue>> ColDataArr;
				CoreProvider->ListColumns(Row, [&ColDataArr, &Serializer](void* ColData, const UScriptStruct& ColType)
				{
					ColDataArr.Add(MakeShared<FJsonValueObject>(MakeColumnDataEntry(ColType, ColData, Serializer)));
				});
				RowObj->SetArrayField(TEXT("columns"), ColDataArr);

				Rows.Add(MakeShared<FJsonValueObject>(RowObj));
				++Collected;
			}
			++Total;
		}
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("rows"), Rows);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

// ---------------------------------------------------------------------------
// Relations
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::ListRelationTypes()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	TArray<TSharedPtr<FJsonValue>> TypeArr;
	CoreProvider->ListRelationTypes([&TypeArr](RelationTypeHandle Handle, const FName& Name)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("name"), Name.ToString());
		Obj->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(Handle)));
		TypeArr.Add(MakeShared<FJsonValueObject>(Obj));
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("relationTypes"), TypeArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::GetRelationType(const FString& TypeName)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TypeName.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: TypeName"));
	}

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RelationTypeHandle Handle = CoreProvider->FindRelationType(FName(*TypeName));
	if (!CoreProvider->IsValidRelationType(Handle))
	{
		return JsonError(FString::Printf(TEXT("Relation type not found: %s"), *TypeName));
	}

	const FTedsRelationTraits* Traits = CoreProvider->GetRelationTypeTraits(Handle);

	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetStringField(TEXT("name"), TypeName);
	Obj->SetStringField(TEXT("handle"), HandleToStr(static_cast<uint64>(Handle)));

	auto LexDestructionPolicy = [](FTedsRelationRoleTraits::EDestructionPolicy Policy) -> const TCHAR*
	{
		switch (Policy)
		{
		case FTedsRelationRoleTraits::EDestructionPolicy::CleanUp: return TEXT("CleanUp");
		case FTedsRelationRoleTraits::EDestructionPolicy::Cascade: return TEXT("Cascade");
		case FTedsRelationRoleTraits::EDestructionPolicy::Orphan:  return TEXT("Orphan");
		default:                                                    return TEXT("Unknown");
		}
	};

	if (Traits)
	{
		TSharedPtr<FJsonObject> TraitsObj = MakeShared<FJsonObject>();

		TSharedPtr<FJsonObject> SubjectObj = MakeShared<FJsonObject>();
		SubjectObj->SetBoolField(TEXT("exclusive"), Traits->Subject.bExclusive);
		SubjectObj->SetStringField(TEXT("destructionPolicy"), LexDestructionPolicy(Traits->Subject.DestructionPolicy));
		TraitsObj->SetObjectField(TEXT("subject"), SubjectObj);

		TSharedPtr<FJsonObject> ObjectObj = MakeShared<FJsonObject>();
		ObjectObj->SetBoolField(TEXT("exclusive"), Traits->Object.bExclusive);
		ObjectObj->SetStringField(TEXT("destructionPolicy"), LexDestructionPolicy(Traits->Object.DestructionPolicy));
		TraitsObj->SetObjectField(TEXT("object"), ObjectObj);

		const TCHAR* HierarchyModeStr = TEXT("Disabled");
		switch (Traits->HierarchyMode)
		{
		case EHierarchyMode::WalkOnly:        HierarchyModeStr = TEXT("WalkOnly");        break;
		case EHierarchyMode::IntervalEncoded: HierarchyModeStr = TEXT("IntervalEncoded"); break;
		default: break;
		}
		TraitsObj->SetStringField(TEXT("hierarchyMode"), HierarchyModeStr);

		Obj->SetObjectField(TEXT("traits"), TraitsObj);
	}
	else
	{
		Obj->SetField(TEXT("traits"), MakeShared<FJsonValueNull>());
	}

	return JsonToString(Obj);
}

FString UEditorDataStorageToolset::GetRelationObjects(const FString& TypeName, const FString& Subject)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TypeName.IsEmpty()) { return JsonError(TEXT("Missing argument: TypeName")); }
	if (Subject.IsEmpty())  { return JsonError(TEXT("Missing argument: Subject")); }

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider) { return JsonError(TEXT("TEDS not available")); }

	const RelationTypeHandle TypeHandle = CoreProvider->FindRelationType(FName(*TypeName));
	if (!CoreProvider->IsValidRelationType(TypeHandle))
	{
		return JsonError(FString::Printf(TEXT("Relation type not found: %s"), *TypeName));
	}

	const RowHandle SubjectRow = ParseRowHandle(Subject);
	if (!CoreProvider->IsRowAvailable(SubjectRow))
	{
		return JsonError(FString::Printf(TEXT("Subject row not found: %s"), *Subject));
	}

	TArray<TSharedPtr<FJsonValue>> ObjectArr;
	CoreProvider->ForEachRelationObject(TypeHandle, SubjectRow, [&ObjectArr](RowHandle ObjectRow)
	{
		ObjectArr.Add(MakeShared<FJsonValueString>(HandleToStr(static_cast<uint64>(ObjectRow))));
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("subject"), HandleToStr(static_cast<uint64>(SubjectRow)));
	Root->SetArrayField(TEXT("objects"), ObjectArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::GetRelationSubjects(const FString& TypeName, const FString& Object)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TypeName.IsEmpty()) { return JsonError(TEXT("Missing argument: TypeName")); }
	if (Object.IsEmpty())   { return JsonError(TEXT("Missing argument: Object")); }

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider) { return JsonError(TEXT("TEDS not available")); }

	const RelationTypeHandle TypeHandle = CoreProvider->FindRelationType(FName(*TypeName));
	if (!CoreProvider->IsValidRelationType(TypeHandle))
	{
		return JsonError(FString::Printf(TEXT("Relation type not found: %s"), *TypeName));
	}

	const RowHandle ObjectRow = ParseRowHandle(Object);
	if (!CoreProvider->IsRowAvailable(ObjectRow))
	{
		return JsonError(FString::Printf(TEXT("Object row not found: %s"), *Object));
	}

	TArray<TSharedPtr<FJsonValue>> SubjectArr;
	CoreProvider->ForEachRelationSubject(TypeHandle, ObjectRow, [&SubjectArr](RowHandle SubjectRow)
	{
		SubjectArr.Add(MakeShared<FJsonValueString>(HandleToStr(static_cast<uint64>(SubjectRow))));
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("object"), HandleToStr(static_cast<uint64>(ObjectRow)));
	Root->SetArrayField(TEXT("subjects"), SubjectArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::CreateRelation(const FString& TypeName,
	const FString& Subject, const FString& Object)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TypeName.IsEmpty()) { return JsonError(TEXT("Missing argument: TypeName")); }
	if (Subject.IsEmpty())  { return JsonError(TEXT("Missing argument: Subject")); }
	if (Object.IsEmpty())   { return JsonError(TEXT("Missing argument: Object")); }

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider) { return JsonError(TEXT("TEDS not available")); }

	const RelationTypeHandle TypeHandle = CoreProvider->FindRelationType(FName(*TypeName));
	if (!CoreProvider->IsValidRelationType(TypeHandle))
	{
		return JsonError(FString::Printf(TEXT("Relation type not found: %s"), *TypeName));
	}

	const RowHandle SubjectRow = ParseRowHandle(Subject);
	const RowHandle ObjectRow  = ParseRowHandle(Object);
	if (!CoreProvider->IsRowAvailable(SubjectRow))
	{
		return JsonError(FString::Printf(TEXT("Subject row not found: %s"), *Subject));
	}
	if (!CoreProvider->IsRowAvailable(ObjectRow))
	{
		return JsonError(FString::Printf(TEXT("Object row not found: %s"), *Object));
	}

	const RowHandle RelationRow = CoreProvider->CreateRelation(TypeHandle, SubjectRow, ObjectRow);
	if (RelationRow == InvalidRowHandle)
	{
		return JsonError(TEXT("Failed to create relation"));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("relationRow"), HandleToStr(static_cast<uint64>(RelationRow)));
	Root->SetStringField(TEXT("subject"), Subject);
	Root->SetStringField(TEXT("object"), Object);
	Root->SetStringField(TEXT("type"), TypeName);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::DestroyRelation(const FString& TypeName,
	const FString& Subject, const FString& Object)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (TypeName.IsEmpty()) { return JsonError(TEXT("Missing argument: TypeName")); }
	if (Subject.IsEmpty())  { return JsonError(TEXT("Missing argument: Subject")); }
	if (Object.IsEmpty())   { return JsonError(TEXT("Missing argument: Object")); }

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider) { return JsonError(TEXT("TEDS not available")); }

	const RelationTypeHandle TypeHandle = CoreProvider->FindRelationType(FName(*TypeName));
	if (!CoreProvider->IsValidRelationType(TypeHandle))
	{
		return JsonError(FString::Printf(TEXT("Relation type not found: %s"), *TypeName));
	}

	const RowHandle SubjectRow = ParseRowHandle(Subject);
	const RowHandle ObjectRow  = ParseRowHandle(Object);

	const bool bDestroyed = CoreProvider->DestroyRelation(TypeHandle, SubjectRow, ObjectRow);
	if (!bDestroyed)
	{
		return JsonError(TEXT("Relation not found"));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("subject"), Subject);
	Root->SetStringField(TEXT("object"), Object);
	Root->SetStringField(TEXT("type"), TypeName);
	Root->SetBoolField(TEXT("destroyed"), true);
	return JsonToString(Root);
}

// ---------------------------------------------------------------------------
// Hierarchies
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::ListHierarchies()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	TArray<TSharedPtr<FJsonValue>> NameArr;
	CoreProvider->ListHierarchyNames([&NameArr](const FName& HierarchyName)
	{
		NameArr.Add(MakeShared<FJsonValueString>(HierarchyName.ToString()));
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("hierarchies"), NameArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::HierarchyParent(const FString& Name, const FString& Row)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	FHierarchyArgs Args;
	FString Err;
	if (!ResolveHierarchy(Name, Row, Args, Err))
	{
		return JsonError(Err);
	}

	const RowHandle Parent = Args.Storage->GetParentRow(Args.Handle, Args.Row);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(Args.Row)));
	if (Parent != InvalidRowHandle)
	{
		Root->SetStringField(TEXT("parent"), HandleToStr(static_cast<uint64>(Parent)));
	}
	else
	{
		Root->SetField(TEXT("parent"), MakeShared<FJsonValueNull>());
	}
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::HierarchyChildren(const FString& Name, const FString& Row,
	int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	FHierarchyArgs Args;
	FString Err;
	if (!ResolveHierarchy(Name, Row, Args, Err))
	{
		return JsonError(Err);
	}

	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	int32 Total = 0, Collected = 0;
	TArray<TSharedPtr<FJsonValue>> ChildArr;
	ChildArr.Reserve(Limit);

	Args.Storage->IterateChildren(Args.Handle, Args.Row,
		[&ChildArr, &Total, &Collected, Offset, Limit](const ICoreProvider& /*Ctx*/, RowHandle Child) -> bool
		{
			if (Total >= Offset && Collected < Limit)
			{
				ChildArr.Add(MakeShared<FJsonValueString>(HandleToStr(static_cast<uint64>(Child))));
				++Collected;
			}
			++Total;
			return true;
		});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(Args.Row)));
	Root->SetArrayField(TEXT("children"), ChildArr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::HierarchyAncestors(const FString& Name, const FString& Row)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	FHierarchyArgs Args;
	FString Err;
	if (!ResolveHierarchy(Name, Row, Args, Err))
	{
		return JsonError(Err);
	}

	TArray<TSharedPtr<FJsonValue>> AncestorArr;
	RowHandle Current = Args.Storage->GetParentRow(Args.Handle, Args.Row);
	int32 AncestorCount = 0;
	while (Current != InvalidRowHandle && AncestorCount < AncestorWalkCap)
	{
		AncestorArr.Add(MakeShared<FJsonValueString>(HandleToStr(static_cast<uint64>(Current))));
		Current = Args.Storage->GetParentRow(Args.Handle, Current);
		++AncestorCount;
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(Args.Row)));
	Root->SetArrayField(TEXT("ancestors"), AncestorArr);
	return JsonToString(Root);
}

FString UEditorDataStorageToolset::HierarchyDescendants(const FString& Name, const FString& Row,
	int32 MaxDepth, int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	FHierarchyArgs Args;
	FString Err;
	if (!ResolveHierarchy(Name, Row, Args, Err))
	{
		return JsonError(Err);
	}

	MaxDepth = FMath::Clamp(MaxDepth, DescendantDepthMin, DescendantDepthMax);
	Offset   = FMath::Max(0, Offset);
	Limit    = FMath::Clamp(Limit, PaginationMinLimit, DescendantHardCap);

	TMap<RowHandle, int32> DepthMap;
	DepthMap.Add(Args.Row, 0);

	int32 Total = 0, Collected = 0;
	TArray<TSharedPtr<FJsonValue>> DescArr;
	DescArr.Reserve(Limit);

	Args.Storage->WalkDepthFirst(Args.Handle, Args.Row,
		[&Args, &DepthMap, &DescArr, &Total, &Collected, MaxDepth, Offset, Limit]
		(const ICoreProvider& /*Ctx*/, RowHandle Owner, RowHandle Target)
		{
			if (Target == Args.Row) { return; }
			const int32* ParentDepthPtr = DepthMap.Find(Owner);
			const int32 Depth = (ParentDepthPtr ? *ParentDepthPtr : 0) + 1;
			DepthMap.Add(Target, Depth);
			if (Depth > MaxDepth) { return; }
			if (Total >= DescendantHardCap) { return; }
			if (Total >= Offset && Collected < Limit)
			{
				DescArr.Add(MakeShared<FJsonValueString>(HandleToStr(static_cast<uint64>(Target))));
				++Collected;
			}
			++Total;
		},
		ICoreProvider::ETraversalOrder::PreOrder
	);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(Args.Row)));
	Root->SetArrayField(TEXT("descendants"), DescArr);
	Root->SetNumberField(TEXT("total"), FMath::Min(Total, DescendantHardCap));
	Root->SetNumberField(TEXT("offset"), Offset);
	Root->SetNumberField(TEXT("limit"), Limit);
	Root->SetNumberField(TEXT("maxDepth"), MaxDepth);
	return JsonToString(Root);
}

// ---------------------------------------------------------------------------
// Mappings
// ---------------------------------------------------------------------------

FString UEditorDataStorageToolset::LookupMapping(const FString& Domain, const FString& Key)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;

	if (Domain.IsEmpty()) { return JsonError(TEXT("Missing argument: Domain")); }
	if (Key.IsEmpty())    { return JsonError(TEXT("Missing argument: Key")); }

	ICoreProvider* CoreProvider = GetCoreProvider();
	if (!CoreProvider) { return JsonError(TEXT("TEDS not available")); }

	const FName DomainName(*Domain);
	const FMapKeyView KeyView(FStringView(*Key, Key.Len()));
	const RowHandle Row = CoreProvider->LookupMappedRow(DomainName, KeyView);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("domain"), Domain);
	Root->SetStringField(TEXT("key"), Key);
	if (Row != InvalidRowHandle)
	{
		Root->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(Row)));
	}
	else
	{
		Root->SetField(TEXT("row"), MakeShared<FJsonValueNull>());
	}
	return JsonToString(Root);
}

#endif // !UE_BUILD_SHIPPING
