// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetJson.h"

#include "Editor.h"
#include "JsonObjectConverter.h"
#include "JsonObjectStructInterface.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Modules/ModuleManager.h"
#include "Misc/AssertionMacros.h"

#include "ToolsetRegistry/PropertyAccessors.h"
#include "ToolsetRegistry/ToolCallAsyncResult.h"

namespace
{
	// Use RequiredModules::EnsureLoaded() to lazily load required modules.
	class RequiredModules
	{
	private:
		RequiredModules()
		{
			FModuleManager::Get().LoadModuleChecked(TEXT("JsonUtilitiesEditor"));
		}

	public:
		static void EnsureLoaded()
		{
			// Construct a singleton to ensure required modules are loaded for methods
			// in this class.
			static RequiredModules Load;
		}
	};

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
		if (CastField<FObjectProperty>(Property) &&
			!Property->HasAnyPropertyFlags(CPF_PersistentInstance))
		{
			return true;
		}
		else if (
			CastField<FSoftObjectProperty>(Property) ||
			CastField<FWeakObjectProperty>(Property))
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

	const FStructProperty* AsColorProperty(
		TNotNull<const FProperty*> Property, bool AllowLinearColor = false)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			const FName StructName = StructProperty->Struct->GetFName();
			if (StructName == NAME_Color || (AllowLinearColor && StructName == NAME_LinearColor))
			{
				return StructProperty;
			}
		}
		return nullptr;
	}
}

namespace UE::ToolsetRegistry::Internal::ToolsetJson
{

// This method generates customizes the default JSON schema generation logic in a way that is easier for an
// LLM to use reliably. The primary motivation for this method is converting UObject* and UClass* from
// "string" types to a distinct reference type.
bool CustomJsonSchema(
	const FProperty* Property, const FString& ParameterDefaultString, const TSharedRef<FJsonObject>& OutputSchema)
{
	RequiredModules::EnsureLoaded();
	if (UClass* Class = UToolCallAsyncResult::MatchesProperty(Property))
	{
		FJsonObject::Duplicate(UToolCallAsyncResult::GetValueJsonSchema(Class), OutputSchema);
		return true;
	}
	else if (IsReferenceLikeProperty(Property))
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
			else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
			{
				ClassType = ObjectProperty->PropertyClass;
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
	else if (const FStructProperty* ColorProperty = AsColorProperty(Property, true))
	{
		bool IsLinear = ColorProperty->Struct->GetFName() == NAME_LinearColor;
		if (ParameterDefaultString.IsEmpty())
		{
			TSharedPtr Schema = FJsonSchemaGenerator::UStructToJsonSchemaObject(
				TBaseStructure<FLinearColor>::Get());
			TSharedPtr<FJsonObject> Properties = Schema->GetObjectField(TEXT("properties"));
			TArray<FString> PropertyNames({ "r", "g", "b", "a" });
			for (const auto& Name : PropertyNames)
			{
				TSharedPtr<FJsonObject> Component = Properties->GetObjectField(Name);
				Component->SetNumberField(FString(TEXT("minimum")), 0.f);
				if (!IsLinear)
				{
					Component->SetNumberField(FString(TEXT("maximum")), 1.f);
				}
			}
			// The default description isn't very useful and includes a source code reference,
			// so we just remove it to save some tokens.
			Schema->RemoveField(FString(TEXT("description")));
			FJsonObject::Duplicate(Schema, OutputSchema);
			return true;
		}
		else if (!IsLinear)
		{
			FColor DefaultColor = FColor::Black;
			Property->ImportText_Direct(*ParameterDefaultString, &DefaultColor, nullptr, PPF_None);
			FLinearColor DefaultLinearColor = DefaultColor.ReinterpretAsLinear();
			TSharedPtr<FJsonObject> OutJson = MakeShared<FJsonObject>();
			FJsonObjectConverter::UStructToJsonObject(
				TBaseStructure<FLinearColor>::Get(), &DefaultLinearColor, OutJson.ToSharedRef());
			OutputSchema->SetObjectField(TEXT("default"), OutJson);
			return true;
		}
	}
	return false;
}

// This method customizes the default JSON data import logic to match the custom schema and
// data export logic in this file.
bool CustomImport(const TSharedPtr<FJsonValue>& JsonValue, FProperty* Property, void* Value)
{
	ensureAlways(JsonValue.IsValid());
	RequiredModules::EnsureLoaded();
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
	else if (AsColorProperty(Property))
	{
		TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
		if (JsonObject.IsValid())
		{
			FLinearColor LinearColor;
			if (FJsonObjectConverter::JsonObjectToUStruct(
				JsonObject.ToSharedRef(), TBaseStructure<FLinearColor>::Get(), &LinearColor))
			{
				FColor& ColorOut = *(static_cast<FColor*>(Value));
				ColorOut = LinearColor.ToFColor(false);
				return true;
			}
		}
	}
	return false;
}

// This method customizes the default JSON data export behavior to align with the
// custom schema generated by CustomJsonSchema().
TSharedPtr<FJsonValue> CustomExport(FProperty* Property, const void* Value)
{
	RequiredModules::EnsureLoaded();
	if (auto Result = PropertyValueAsObject<UToolCallAsyncResult>(Property, Value);
		Result.IsSet())
	{
		return *Result ? (*Result)->GetValueAsJson() : nullptr;
	}
	else if (IsReferenceLikeProperty(Property))
	{
		FToolsetReference Reference;
		if (auto MaybeObject = PropertyValueAsObject<UObject>(Property, Value);
			MaybeObject.IsSet())
		{
			if (*MaybeObject)
			{
				Reference.RefPath = (*MaybeObject)->GetPathName();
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
	else if (AsColorProperty(Property))
	{
		const FColor& InColor = *(static_cast<const FColor*>(Value));
		FLinearColor OutColor = InColor.ReinterpretAsLinear();
		TSharedPtr<FJsonObject> OutJson = MakeShared<FJsonObject>();
		FJsonObjectConverter::UStructToJsonObject(
			TBaseStructure<FLinearColor>::Get(), &OutColor, OutJson.ToSharedRef());
		return MakeShared<FJsonValueObject>(OutJson);
	}
	
	return nullptr;
}

TSharedPtr<FJsonObject> PropertyToJsonSchema(TNotNull<const FProperty*> Property)
{
	RequiredModules::EnsureLoaded();
	FJsonSchemaPropertyFilter::CustomCallback CustomCallback;
	CustomCallback.BindStatic(CustomJsonSchema);
	FJsonSchemaPropertyFilter PropertyFilter;
	PropertyFilter.CustomCb = &CustomCallback;
	return FJsonSchemaGenerator::FPropertyToJsonSchemaObject(Property, PropertyFilter);
}

TSharedPtr<FJsonValue> PropertyToJsonData(
	TNotNull<FProperty*> Property, TNotNull<const void*> Value)
{
	RequiredModules::EnsureLoaded();
	FJsonObjectConverter::CustomExportCallback CustomExportCallback;
	CustomExportCallback.BindStatic(CustomExport);
	return FJsonObjectConverter::UPropertyToJsonValue(Property, Value, 0, 0, &CustomExportCallback);
}

bool JsonDataToProperty(
	const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property, TNotNull<void*> OutValue)
{
	RequiredModules::EnsureLoaded();
	FJsonObjectConverter::CustomImportCallback CustomImportCallback;
	CustomImportCallback.BindStatic(CustomImport);
	return FJsonObjectConverter::JsonValueToUProperty(
		JsonValue, Property, OutValue, 0, 0, false, nullptr, &CustomImportCallback);
}

TSharedPtr<FJsonObject> StructToJsonSchema(
	TNotNull<const UStruct*> StructDefinition, bool UserVisiblePropertiesOnly)
{
	RequiredModules::EnsureLoaded();
	FJsonSchemaPropertyFilter::CustomCallback CustomCallback;
	CustomCallback.BindStatic(CustomJsonSchema);
	FJsonSchemaPropertyFilter PropertyFilter;
	PropertyFilter.CustomCb = &CustomCallback;
	PropertyFilter.CheckFlags = GetCheckFlags(UserVisiblePropertiesOnly);
	PropertyFilter.SkipFlags = CPF_Deprecated;
	return FJsonSchemaGenerator::UStructToJsonSchemaObject(StructDefinition, PropertyFilter);
}

TSharedPtr<FJsonObject> StructToJsonData(
	TNotNull<const UStruct*> StructDefinition, TNotNull<const void*> Struct, bool UserVisiblePropertiesOnly)
{
	RequiredModules::EnsureLoaded();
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

bool JsonDataToStruct(
	const TSharedRef<FJsonObject>& JsonObject, TNotNull<const UStruct*> StructDefinition, TNotNull<void*> OutStruct)
{
	RequiredModules::EnsureLoaded();
	FJsonObjectConverter::CustomImportCallback CustomImportCallback;
	CustomImportCallback.BindStatic(CustomImport);
	return FJsonObjectConverter::JsonObjectToUStruct(
		JsonObject, StructDefinition, OutStruct, 0, 0, false, nullptr, &CustomImportCallback);
}

}  // namespace UE::ToolsetRegistry::Internal::ToolsetJson
