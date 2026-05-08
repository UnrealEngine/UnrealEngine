// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDataStorageColumnSerializer.h"

#if !UE_BUILD_SHIPPING

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "JsonObjectConverter.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace UE::Editor::DataStorage::Toolset
{

TSharedPtr<FJsonValue> FEditorDataStorageColumnSerializer::SerializeColumn(const UScriptStruct* ColumnType, const void* ColumnData)
{
	if (!ColumnType)
	{
		return MakeShared<FJsonValueNull>();
	}

	// Tier 0: tag columns have no data
	if (ColumnType->GetStructureSize() == 0)
	{
		return MakeShared<FJsonValueNull>();
	}

	if (!ColumnData)
	{
		return MakeShared<FJsonValueNull>();
	}

	if (TSharedPtr<FJsonValue> Tier1 = SerializeTier1(ColumnType, ColumnData))
	{
		return Tier1;
	}
	if (TSharedPtr<FJsonValue> Tier2 = SerializeTier2(ColumnType, ColumnData))
	{
		return Tier2;
	}
	return SerializeTier3(ColumnType);
}

TSharedPtr<FJsonValue> FEditorDataStorageColumnSerializer::SerializeTier1(const UScriptStruct* ColumnType, const void* ColumnData)
{
	TSharedRef<FJsonObject> JsonObj = MakeShared<FJsonObject>();
	TArray<FString> Warnings;

	bool bSuccess = true;
	for (TFieldIterator<FProperty> PropIt(ColumnType); PropIt; ++PropIt)
	{
		FProperty* Prop = *PropIt;

		if (Prop->IsA<FDelegateProperty>() || Prop->IsA<FMulticastDelegateProperty>())
		{
			Warnings.Add(FString::Printf(TEXT("Skipped delegate property: %s"), *Prop->GetName()));
			continue;
		}
		if (Prop->IsA<FWeakObjectProperty>() || Prop->IsA<FSoftObjectProperty>())
		{
			Warnings.Add(FString::Printf(TEXT("Skipped weak/soft object property: %s"), *Prop->GetName()));
			continue;
		}

		TSharedPtr<FJsonValue> PropValue = FJsonObjectConverter::UPropertyToJsonValue(Prop, Prop->ContainerPtrToValuePtr<void>(ColumnData));
		if (!PropValue.IsValid())
		{
			bSuccess = false;
			break;
		}
		JsonObj->SetField(Prop->GetName(), PropValue);
	}

	if (!bSuccess)
	{
		return nullptr;
	}

	if (Warnings.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> WarnArr;
		for (const FString& W : Warnings)
		{
			WarnArr.Add(MakeShared<FJsonValueString>(W));
		}
		JsonObj->SetArrayField(TEXT("_warnings"), WarnArr);
	}

	return MakeShared<FJsonValueObject>(JsonObj);
}

TSharedPtr<FJsonValue> FEditorDataStorageColumnSerializer::SerializeTier2(const UScriptStruct* ColumnType, const void* ColumnData)
{
	TSharedRef<FJsonObject> JsonObj = MakeShared<FJsonObject>();
	JsonObj->SetStringField(TEXT("_tier"), TEXT("ExportText"));

	for (TFieldIterator<FProperty> PropIt(ColumnType); PropIt; ++PropIt)
	{
		FProperty* Prop = *PropIt;
		FString ExportedValue;
		Prop->ExportTextItem_Direct(
			ExportedValue,
			Prop->ContainerPtrToValuePtr<void>(ColumnData),
			nullptr,
			nullptr,
			PPF_None
		);
		JsonObj->SetStringField(Prop->GetName(), ExportedValue);
	}

	return MakeShared<FJsonValueObject>(JsonObj);
}

TSharedPtr<FJsonValue> FEditorDataStorageColumnSerializer::SerializeTier3(const UScriptStruct* ColumnType)
{
	TSharedRef<FJsonObject> JsonObj = MakeShared<FJsonObject>();
	JsonObj->SetStringField(TEXT("_typePath"), ColumnType->GetPathName());
	JsonObj->SetNumberField(TEXT("_size"), ColumnType->GetStructureSize());
	JsonObj->SetStringField(TEXT("_note"), TEXT("Opaque column: serialization not supported for this type"));
	return MakeShared<FJsonValueObject>(JsonObj);
}

const UScriptStruct* FEditorDataStorageColumnSerializer::ResolveColumnType(const FString& TypePath)
{
	TWeakObjectPtr<const UScriptStruct>* Cached = TypeCache.Find(TypePath);
	if (Cached && Cached->IsValid())
	{
		return Cached->Get();
	}

	const UScriptStruct* Found = FindFirstObjectSafe<UScriptStruct>(*TypePath);
	if (Found)
	{
		TypeCache.Add(TypePath, Found);
	}
	return Found;
}

} // namespace UE::Editor::DataStorage::Toolset

#endif // !UE_BUILD_SHIPPING
