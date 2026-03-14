// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECADataTableCommands.h"
#include "Commands/ECACommand.h"
#include "Engine/DataTable.h"
#include "UObject/UnrealType.h"
#include "UObject/TextProperty.h"
#include "UObject/EnumProperty.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "DataTableEditorUtils.h"

// Register all DataTable commands
REGISTER_ECA_COMMAND(FECACommand_GetDataTableSchema)
REGISTER_ECA_COMMAND(FECACommand_GetDataTableRows)
REGISTER_ECA_COMMAND(FECACommand_SetDataTableRow)
REGISTER_ECA_COMMAND(FECACommand_DeleteDataTableRow)
//------------------------------------------------------------------------------
// GetDataTableSchema
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetDataTableSchema::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	UDataTable* DataTable = LoadObject<UDataTable>(nullptr, *AssetPath);
	if (!DataTable)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("DataTable not found: %s"), *AssetPath));
	}

	const UScriptStruct* RowStruct = DataTable->GetRowStruct();
	if (!RowStruct)
	{
		return FECACommandResult::Error(TEXT("DataTable has no row structure defined"));
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("row_struct_name"), RowStruct->GetName());
	Result->SetStringField(TEXT("row_struct_path"), RowStruct->GetPathName());
	Result->SetNumberField(TEXT("row_count"), DataTable->GetRowMap().Num());

	// Serialize a default-initialized row to show the schema
	// Uses the same serializer as get_datatable_rows so formats always match
	uint8* DefaultData = (uint8*)FMemory::Malloc(RowStruct->GetStructureSize(), RowStruct->GetMinAlignment());
	RowStruct->InitializeStruct(DefaultData);

	FString SchemaJson;
	TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&SchemaJson);
	JsonWriter->WriteObjectStart();
	DataTable->WriteRowAsJSON(JsonWriter, DefaultData, EDataTableExportFlags::UseJsonObjectsForStructs);
	JsonWriter->WriteObjectEnd();
	JsonWriter->Close();

	RowStruct->DestroyStruct(DefaultData);
	FMemory::Free(DefaultData);

	Result->SetStringField(TEXT("default_row"), SchemaJson);

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// GetDataTableRows
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetDataTableRows::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	UDataTable* DataTable = LoadObject<UDataTable>(nullptr, *AssetPath);
	if (!DataTable)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("DataTable not found: %s"), *AssetPath));
	}

	const UScriptStruct* RowStruct = DataTable->GetRowStruct();
	if (!RowStruct)
	{
		return FECACommandResult::Error(TEXT("DataTable has no row structure defined"));
	}

	// Check for row_names filter
	const TArray<TSharedPtr<FJsonValue>>* RowNamesArray = nullptr;
	TSet<FName> RequestedRowNames;
	bool bFilterByName = GetArrayParam(Params, TEXT("row_names"), RowNamesArray, false) && RowNamesArray && RowNamesArray->Num() > 0;
	if (bFilterByName)
	{
		for (const TSharedPtr<FJsonValue>& Value : *RowNamesArray)
		{
			RequestedRowNames.Add(FName(*Value->AsString()));
		}
	}

	// Pagination
	int32 Limit = -1;
	int32 Offset = 0;
	GetIntParam(Params, TEXT("limit"), Limit, false);
	GetIntParam(Params, TEXT("offset"), Offset, false);

	const TMap<FName, uint8*>& RowMap = DataTable->GetRowMap();

	// Write filtered rows using engine's per-row JSON export (handles all property types)
	FString JsonExport;
	TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&JsonExport);
	JsonWriter->WriteArrayStart();

	int32 CurrentIndex = 0;
	int32 ReturnedCount = 0;

	for (const auto& Pair : RowMap)
	{
		// Apply name filter
		if (bFilterByName && !RequestedRowNames.Contains(Pair.Key))
		{
			continue;
		}

		// Apply offset
		if (CurrentIndex < Offset)
		{
			CurrentIndex++;
			continue;
		}

		// Apply limit
		if (Limit > 0 && ReturnedCount >= Limit)
		{
			break;
		}

		// Write this row using engine's native JSON serialization
		JsonWriter->WriteObjectStart();
		JsonWriter->WriteValue(TEXT("Name"), Pair.Key.ToString());
		DataTable->WriteRowAsJSON(JsonWriter, Pair.Value, EDataTableExportFlags::UseJsonObjectsForStructs);
		JsonWriter->WriteObjectEnd();

		CurrentIndex++;
		ReturnedCount++;
	}

	JsonWriter->WriteArrayEnd();
	JsonWriter->Close();

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("row_struct_name"), RowStruct->GetName());
	Result->SetNumberField(TEXT("total_row_count"), RowMap.Num());
	Result->SetStringField(TEXT("json_export"), JsonExport);
	Result->SetNumberField(TEXT("returned_count"), ReturnedCount);

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SetDataTableRow
//------------------------------------------------------------------------------

FECACommandResult FECACommand_SetDataTableRow::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	FString RowName;
	if (!GetStringParam(Params, TEXT("row_name"), RowName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: row_name"));
	}

	const TSharedPtr<FJsonObject>* RowDataObj = nullptr;
	if (!GetObjectParam(Params, TEXT("row_data"), RowDataObj))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: row_data"));
	}

	UDataTable* DataTable = LoadObject<UDataTable>(nullptr, *AssetPath);
	if (!DataTable)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("DataTable not found: %s"), *AssetPath));
	}

	const UScriptStruct* RowStruct = DataTable->GetRowStruct();
	if (!RowStruct)
	{
		return FECACommandResult::Error(TEXT("DataTable has no row structure defined"));
	}

	// Check if row already exists
	FName RowFName(*RowName);
	bool bIsNewRow = (DataTable->GetRowMap().Find(RowFName) == nullptr);

	// For editing, we need to work with the row data
	// If the row exists, we modify it; if not, we add it
	if (bIsNewRow)
	{
		// Add a new row - allocate memory for the struct and initialize it
		uint8* NewRowData = (uint8*)FMemory::Malloc(RowStruct->GetStructureSize());
		RowStruct->InitializeStruct(NewRowData);

		// Set values from JSON
		TArray<FString> FailedProperties;
		for (const auto& JsonField : (*RowDataObj)->Values)
		{
			FProperty* Property = RowStruct->FindPropertyByName(FName(*JsonField.Key));
			if (!Property)
			{
				FailedProperties.Add(FString::Printf(TEXT("%s (not found)"), *JsonField.Key));
				continue;
			}

			void* ValuePtr = Property->ContainerPtrToValuePtr<void>(NewRowData);

			// Convert JSON value to string for ImportText
			FString ValueStr;
			if (JsonField.Value->Type == EJson::Boolean)
			{
				ValueStr = JsonField.Value->AsBool() ? TEXT("True") : TEXT("False");
			}
			else if (JsonField.Value->Type == EJson::Number)
			{
				ValueStr = FString::SanitizeFloat(JsonField.Value->AsNumber());
			}
			else if (JsonField.Value->Type == EJson::String)
			{
				ValueStr = JsonField.Value->AsString();
			}
			else if (JsonField.Value->Type == EJson::Object || JsonField.Value->Type == EJson::Array)
			{
				// For complex types, serialize to JSON string and let ImportText parse it
				TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ValueStr);
				FJsonSerializer::Serialize(JsonField.Value, TEXT(""), Writer);
			}

			if (!ValueStr.IsEmpty())
			{
				const TCHAR* ImportResult = Property->ImportText_Direct(*ValueStr, ValuePtr, nullptr, PPF_None);
				if (!ImportResult)
				{
					FailedProperties.Add(FString::Printf(TEXT("%s (import failed)"), *JsonField.Key));
				}
			}
		}

		// Add the row to the DataTable
		DataTable->AddRow(RowFName, *reinterpret_cast<const FTableRowBase*>(NewRowData));

		// Clean up our temporary allocation
		RowStruct->DestroyStruct(NewRowData);
		FMemory::Free(NewRowData);

		DataTable->HandleDataTableChanged(RowFName);
		DataTable->MarkPackageDirty();
		FDataTableEditorUtils::BroadcastPostChange(DataTable, FDataTableEditorUtils::EDataTableChangeInfo::RowList);

		TSharedPtr<FJsonObject> Result = MakeResult();
		Result->SetStringField(TEXT("asset_path"), AssetPath);
		Result->SetStringField(TEXT("row_name"), RowName);
		Result->SetBoolField(TEXT("created"), true);
		Result->SetBoolField(TEXT("updated"), false);

		if (FailedProperties.Num() > 0)
		{
			TArray<TSharedPtr<FJsonValue>> FailedArray;
			for (const FString& Failed : FailedProperties)
			{
				FailedArray.Add(MakeShared<FJsonValueString>(Failed));
			}
			Result->SetArrayField(TEXT("failed_properties"), FailedArray);
		}

		// Return the row as it was actually stored
		uint8* StoredRow = DataTable->GetRowMap().FindRef(RowFName);
		if (StoredRow)
		{
			FString RowJson;
			TSharedRef<TJsonWriter<>> RowWriter = TJsonWriterFactory<>::Create(&RowJson);
			RowWriter->WriteObjectStart();
			DataTable->WriteRowAsJSON(RowWriter, StoredRow, EDataTableExportFlags::UseJsonObjectsForStructs);
			RowWriter->WriteObjectEnd();
			RowWriter->Close();
			Result->SetStringField(TEXT("row_data"), RowJson);
		}

		return FECACommandResult::Success(Result);
	}
	else
	{
		// Update existing row
		uint8* ExistingRowData = DataTable->GetRowMap().FindRef(RowFName);
		if (!ExistingRowData)
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Failed to find row '%s' for update"), *RowName));
		}

		DataTable->Modify();

		TArray<FString> FailedProperties;
		TArray<FString> UpdatedProperties;

		for (const auto& JsonField : (*RowDataObj)->Values)
		{
			FProperty* Property = RowStruct->FindPropertyByName(FName(*JsonField.Key));
			if (!Property)
			{
				FailedProperties.Add(FString::Printf(TEXT("%s (not found)"), *JsonField.Key));
				continue;
			}

			void* ValuePtr = Property->ContainerPtrToValuePtr<void>(ExistingRowData);

			FString ValueStr;
			if (JsonField.Value->Type == EJson::Boolean)
			{
				ValueStr = JsonField.Value->AsBool() ? TEXT("True") : TEXT("False");
			}
			else if (JsonField.Value->Type == EJson::Number)
			{
				ValueStr = FString::SanitizeFloat(JsonField.Value->AsNumber());
			}
			else if (JsonField.Value->Type == EJson::String)
			{
				ValueStr = JsonField.Value->AsString();
			}
			else if (JsonField.Value->Type == EJson::Object || JsonField.Value->Type == EJson::Array)
			{
				TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ValueStr);
				FJsonSerializer::Serialize(JsonField.Value, TEXT(""), Writer);
			}

			if (!ValueStr.IsEmpty())
			{
				const TCHAR* ImportResult = Property->ImportText_Direct(*ValueStr, ValuePtr, nullptr, PPF_None);
				if (ImportResult)
				{
					UpdatedProperties.Add(FString(*JsonField.Key));
				}
				else
				{
					FailedProperties.Add(FString::Printf(TEXT("%s (import failed)"), *JsonField.Key));
				}
			}
		}

		DataTable->HandleDataTableChanged(RowFName);
		DataTable->MarkPackageDirty();
		FDataTableEditorUtils::BroadcastPostChange(DataTable, FDataTableEditorUtils::EDataTableChangeInfo::RowData);

		TSharedPtr<FJsonObject> Result = MakeResult();
		Result->SetStringField(TEXT("asset_path"), AssetPath);
		Result->SetStringField(TEXT("row_name"), RowName);
		Result->SetBoolField(TEXT("created"), false);
		Result->SetBoolField(TEXT("updated"), true);

		TArray<TSharedPtr<FJsonValue>> UpdatedArray;
		for (const FString& Updated : UpdatedProperties)
		{
			UpdatedArray.Add(MakeShared<FJsonValueString>(Updated));
		}
		Result->SetArrayField(TEXT("updated_properties"), UpdatedArray);

		if (FailedProperties.Num() > 0)
		{
			TArray<TSharedPtr<FJsonValue>> FailedArray;
			for (const FString& Failed : FailedProperties)
			{
				FailedArray.Add(MakeShared<FJsonValueString>(Failed));
			}
			Result->SetArrayField(TEXT("failed_properties"), FailedArray);
		}

		// Return the updated row
		{
			FString RowJson;
			TSharedRef<TJsonWriter<>> RowWriter = TJsonWriterFactory<>::Create(&RowJson);
			RowWriter->WriteObjectStart();
			DataTable->WriteRowAsJSON(RowWriter, ExistingRowData, EDataTableExportFlags::UseJsonObjectsForStructs);
			RowWriter->WriteObjectEnd();
			RowWriter->Close();
			Result->SetStringField(TEXT("row_data"), RowJson);
		}

		return FECACommandResult::Success(Result);
	}
}

//------------------------------------------------------------------------------
// DeleteDataTableRow
//------------------------------------------------------------------------------

FECACommandResult FECACommand_DeleteDataTableRow::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	FString RowName;
	if (!GetStringParam(Params, TEXT("row_name"), RowName))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: row_name"));
	}

	UDataTable* DataTable = LoadObject<UDataTable>(nullptr, *AssetPath);
	if (!DataTable)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("DataTable not found: %s"), *AssetPath));
	}

	FName RowFName(*RowName);

	// Check if row exists
	if (!DataTable->GetRowMap().Contains(RowFName))
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Row '%s' not found in DataTable"), *RowName));
	}

	DataTable->Modify();
	DataTable->RemoveRow(RowFName);
	DataTable->HandleDataTableChanged(NAME_None);
	DataTable->MarkPackageDirty();
	FDataTableEditorUtils::BroadcastPostChange(DataTable, FDataTableEditorUtils::EDataTableChangeInfo::RowList);

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("deleted_row"), RowName);
	Result->SetBoolField(TEXT("success"), true);
	Result->SetNumberField(TEXT("remaining_row_count"), DataTable->GetRowMap().Num());

	return FECACommandResult::Success(Result);
}
