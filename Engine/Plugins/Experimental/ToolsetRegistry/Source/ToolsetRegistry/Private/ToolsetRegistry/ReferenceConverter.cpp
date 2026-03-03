// Copyright Epic Games, Inc. All Rights Reserved.

#include "ReferenceConverter.h"

#include "JsonObjectConverter.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/StringOutputDevice.h"

#include "ToolsetRegistry/PropertyAccessors.h"
#include "ToolsetRegistry/JsonConversion.h"

namespace
{
	bool StringMeansNull(const FString& String)
	{
		return String.IsEmpty() || String.Equals("None", ESearchCase::IgnoreCase) || String.Equals("null", ESearchCase::IgnoreCase);
	}
}

namespace UE::ToolsetRegistry
{
	FString FToolsetReferenceConverter::GetName() const
	{
		static FString Name(TEXT("ReferenceConverter"));
		return Name;
	}

	bool FToolsetReferenceConverter::CanConvertProperty(TNotNull<const FProperty*> Property)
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

	TSharedPtr<FJsonObject> FToolsetReferenceConverter::PropertyToJsonSchema(
		TNotNull<const FProperty*> Property)
	{
		TSharedPtr<FJsonObject> Schema = MakeShared< FJsonObject>();
		FJsonObject::Duplicate(
			FJsonSchemaGenerator::UStructToJsonSchemaObject<FToolsetReference>(), Schema);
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
		else
		{
			check(false);
		}
		check(ClassType);
		FString TypeInfo = IsClass ? FString(TEXT("Class@")) : FString();
		TypeInfo += ClassType->GetPathName();
		Schema->SetStringField(TEXT("title"), TypeInfo);
		return Schema;
	}

	TSharedPtr<FJsonValue> FToolsetReferenceConverter::PropertyToDefault(
		TNotNull<const FProperty*> Property, const FString& DefaultString)
	{
		if (StringMeansNull(DefaultString))
		{
			return MakeShared<FJsonValueNull>();
		}
		else
		{
			FToolsetReference Reference;
			Reference.RefPath = DefaultString;
			TSharedPtr<FJsonObject> DefaultObject = MakeShared<FJsonObject>();
			DefaultObject = FJsonObjectConverter::UStructToJsonObject(Reference);
			return MakeShared<FJsonValueObject>(DefaultObject);
		}
	}

	TSharedPtr<FJsonValue> FToolsetReferenceConverter::PropertyToJsonData(
		TNotNull<FProperty*> Property, const void* Value)
	{
		FToolsetReference Reference;
		if (auto MaybeObject = Internal::PropertyValueAsObject<UObject>(Property, Value);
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

	bool FToolsetReferenceConverter::JsonDataToProperty(
		const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
		void* OutValue)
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

		if (JsonValue->Type == EJson::Null || StringMeansNull(RefPath))
		{
			RefPath = "None";
		}

		FStringOutputDevice ImportError;
		Property->ImportText_Direct(*RefPath, OutValue, nullptr, 0, &ImportError);
		if (!ImportError.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s is not valid JSON for Property %s"),
				*Internal::JsonToString(JsonValue.ToSharedRef()), *Property->GetName()));
		}
		return true;
	}
}