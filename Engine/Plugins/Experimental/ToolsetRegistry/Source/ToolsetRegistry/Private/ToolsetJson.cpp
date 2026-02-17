// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetJson.h"

#include "Editor.h"
#include "JsonObjectConverter.h"
#include "JsonObjectStructInterface.h"
#include "JsonSchema/JsonSchemaGenerator.h"

EPropertyFlags GetCheckFlags(bool UserVisiblePropertiesOnly)
{
	EPropertyFlags CheckFlags = CPF_None;
	if (UserVisiblePropertiesOnly)
	{
		CheckFlags = CPF_BlueprintVisible | CPF_BlueprintAssignable;
		if (GEditor)
		{
			CheckFlags |= CPF_Edit;
		}
	}
	return CheckFlags;
}

bool IsReferenceLikeProperty(TNotNull<const FProperty*> Property)
{
	if (CastField<FObjectProperty>(Property) && !Property->HasAnyPropertyFlags(CPF_PersistentInstance))
	{
		return true;
	}
	else if (CastField<FSoftObjectProperty>(Property) || CastField<FWeakObjectProperty>(Property))
	{
		return true;
	}
	else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		const UScriptStruct* ScriptStruct = StructProperty->Struct;
		if (ScriptStruct == FSoftObjectPath::StaticStruct() ||
			ScriptStruct == FSoftClassPath::StaticStruct())
		{
			return true;
		}
	}

	return false;
}

const FStructProperty* AsColorProperty(TNotNull<const FProperty*> Property)
{
	if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
	{
		if (StructProperty->Struct->GetFName() == NAME_Color)
		{
			return StructProperty;
		}
	}
	return nullptr;
}

bool CustomJsonSchema(
	const FProperty* Property, const FString& ParameterDefaultString, const TSharedRef<FJsonObject>& OutputSchema)
{
	if (IsReferenceLikeProperty(Property))
	{
		if (ParameterDefaultString.IsEmpty())
		{
			FJsonObject::Duplicate(
				FJsonSchemaGenerator::UStructToJsonSchemaObject<FToolsetReference>(), OutputSchema);
			UClass* ClassType = nullptr;
			bool IsClass = false;
			if (const FClassProperty* ClassProperty = CastField<FClassProperty>(Property))
			{
				ClassType = ClassProperty->MetaClass;
				IsClass = true;
			}
			else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
			{
				ClassType = ObjectProperty->PropertyClass;
			}
			else if (const FSoftObjectProperty* SoftProperty = CastField<FSoftObjectProperty>(Property))
			{
				ClassType = SoftProperty->PropertyClass;
			}
			else if (const FWeakObjectProperty* WeakProperty = CastField<FWeakObjectProperty>(Property))
			{
				ClassType = WeakProperty->PropertyClass;
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				const UScriptStruct* ScriptStruct = StructProperty->Struct;
				if (ScriptStruct == FSoftObjectPath::StaticStruct())
				{
					ClassType = UObject::StaticClass();
				}
				else if (ScriptStruct == FSoftClassPath::StaticStruct())
				{
					ClassType = UObject::StaticClass();
					IsClass = true;
				}
			}
			check(ClassType);
			FString TypeInfo = IsClass ? FString(TEXT("Class@")) : FString();
			TypeInfo += ClassType->GetPathName();
			OutputSchema->SetStringField(TEXT("title"), TypeInfo);
		}
		else
		{
			if (ParameterDefaultString == FString(TEXT("None")))
			{
				OutputSchema->SetField(TEXT("default"), MakeShared<FJsonValueNull>());
			}
			else
			{
				FToolsetReference Reference;
				Reference.RefPath = ParameterDefaultString;
				OutputSchema->SetObjectField(
					TEXT("default"),
					FJsonObjectConverter::UStructToJsonObject(Reference));
			}
		}
		return true;
	}
	return false;
}

bool CustomImport(const TSharedPtr<FJsonValue>& JsonValue, FProperty* Property, void* Value)
{	
	if (IsReferenceLikeProperty(Property))
	{
		FString RefPath;
		if (JsonValue->Type == EJson::Object)
		{						
			JsonValue->AsObject()->TryGetStringField(TEXT("refPath"), RefPath);						
		}
		else if (JsonValue->Type == EJson::String)
		{
			RefPath = JsonValue->AsString();
		}
		if (!RefPath.IsEmpty() && Property->ImportText_Direct(*RefPath, Value, nullptr, 0))
		{
			return true;
		}
	}
	return false;
}

TSharedPtr<FJsonValue> CustomExport(FProperty* Property, const void* Value)
{
	if (IsReferenceLikeProperty(Property))
	{
		FToolsetReference Reference;
		if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
		{
			if (const UObject* Object = ObjectProperty->GetObjectPropertyValue(Value))
			{
				Reference.RefPath = Object->GetPathName();
			}
			else
			{
				return nullptr;
			}
		}
		else if (FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
		{
			if (const UObject* Object = SoftObjectProperty->GetObjectPropertyValue(Value))
			{
				Reference.RefPath = Object->GetPathName();
			}
			else
			{
				return nullptr;
			}
		}
		else if (FWeakObjectProperty* WeakObjectProperty = CastField<FWeakObjectProperty>(Property))
		{
			if (const UObject* Object = WeakObjectProperty->GetObjectPropertyValue(Value))
			{
				Reference.RefPath = Object->GetPathName();
			}
			else
			{
				return nullptr;
			}
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			const UScriptStruct* ScriptStruct = StructProperty->Struct;
			if (ScriptStruct == FSoftObjectPath::StaticStruct())
			{
				const FSoftObjectPath* SoftObjectPath = reinterpret_cast<const FSoftObjectPath*>(Value);
				Reference.RefPath = SoftObjectPath->ToString();
			}
			else if (ScriptStruct == FSoftClassPath::StaticStruct())
			{
				const FSoftClassPath* SoftClassPath = reinterpret_cast<const FSoftClassPath*>(Value);
				Reference.RefPath = SoftClassPath->ToString();
			}
			else
			{
				check(false);
			}
		}
		else
		{
			check(false);
		}
		return MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(Reference));
	}
	
	return nullptr;
}

TSharedPtr<FJsonObject> FToolsetJson::PropertyToJsonSchema(TNotNull<const FProperty*> Property)
{
	FJsonSchemaPropertyFilter::CustomCallback CustomCallback;
	CustomCallback.BindStatic(CustomJsonSchema);
	FJsonSchemaPropertyFilter PropertyFilter;
	PropertyFilter.CustomCb = &CustomCallback;
	return FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Property, PropertyFilter);
}

TSharedPtr<FJsonValue> FToolsetJson::PropertyToJsonData(
	TNotNull<FProperty*> Property, TNotNull<const void*> Value)
{
	FJsonObjectConverter::CustomExportCallback CustomExportCallback;
	CustomExportCallback.BindStatic(CustomExport);
	return FJsonObjectConverter::UPropertyToJsonValue(Property, Value, 0, 0, &CustomExportCallback);
}

bool FToolsetJson::JsonDataToProperty(
	const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property, TNotNull<void*> OutValue)
{
	FJsonObjectConverter::CustomImportCallback CustomImportCallback;
	CustomImportCallback.BindStatic(CustomImport);
	return FJsonObjectConverter::JsonValueToUProperty(
		JsonValue, Property, OutValue, 0, 0, false, nullptr, &CustomImportCallback);
}

TSharedPtr<FJsonObject> FToolsetJson::StructToJsonSchema(
	TNotNull<const UStruct*> StructDefinition, bool UserVisiblePropertiesOnly)
{
	FJsonSchemaPropertyFilter::CustomCallback CustomCallback;
	CustomCallback.BindStatic(CustomJsonSchema);
	FJsonSchemaPropertyFilter PropertyFilter;
	PropertyFilter.CustomCb = &CustomCallback;
	PropertyFilter.CheckFlags = GetCheckFlags(UserVisiblePropertiesOnly);
	PropertyFilter.SkipFlags = CPF_Deprecated;
	return FJsonSchemaGenerator::UStructToJsonSchemaObject(StructDefinition, PropertyFilter);
}

TSharedPtr<FJsonObject> FToolsetJson::StructToJsonData(
	TNotNull<const UStruct*> StructDefinition, TNotNull<const void*> Struct, bool UserVisiblePropertiesOnly)
{
	FJsonObjectConverter::CustomExportCallback CustomExportCallback;
	CustomExportCallback.BindStatic(CustomExport);
	TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	EPropertyFlags CheckFlags = GetCheckFlags(UserVisiblePropertiesOnly);
	EPropertyFlags SkipFlags = CPF_Deprecated;
	if (FJsonObjectConverter::UStructToJsonObject(
		StructDefinition, Struct, JsonObject.ToSharedRef(), CheckFlags, SkipFlags, &CustomExportCallback))
	{
		return JsonObject;
	}
	return nullptr;
}

bool FToolsetJson::JsonDataToStruct(
	const TSharedRef<FJsonObject>& JsonObject, TNotNull<const UStruct*> StructDefinition, TNotNull<void*> OutStruct)
{
	FJsonObjectConverter::CustomImportCallback CustomImportCallback;
	CustomImportCallback.BindStatic(CustomImport);
	return FJsonObjectConverter::JsonObjectToUStruct(
		JsonObject, StructDefinition, OutStruct, 0, 0, false, nullptr, &CustomImportCallback);
}
