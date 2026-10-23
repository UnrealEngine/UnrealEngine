// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePathConverter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/RaiseScriptError.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Verse/VersePathLibrary.h"

namespace UE::ToolsetRegistry
{
	namespace
	{
		bool IsVersePathProperty(TNotNull<const FProperty*> Property)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
			return StructProperty && StructProperty->Struct == TBaseStructure<UE::Core::FVersePath>::Get();
		}
	}

	FString FToolsetVersePathConverter::GetName() const
	{
		static FString Name(TEXT("VersePathConverter"));
		return Name;
	}

	bool FToolsetVersePathConverter::CanConvertProperty(TNotNull<const FProperty*> Property)
	{
		return IsVersePathProperty(Property);
	}

	TSharedPtr<FJsonObject> FToolsetVersePathConverter::PropertyToJsonSchema(TNotNull<const FProperty*> Property)
	{
		TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("string"));
		// No "description": the pattern states the grammar machine-readably, and this schema sits in a property's
		// slot, where prose would shadow what that property documents about itself. The empty alternative is a
		// Verse path that holds no path, which optional parameters default to.
		Schema->SetStringField(TEXT("pattern"),
			TEXT("^$|^/[A-Za-z0-9_][A-Za-z0-9_.-]*(@[A-Za-z0-9_][A-Za-z0-9_.-]*)?(/[A-Za-z_][A-Za-z0-9_]*)*$"));
		return Schema;
	}

	TSharedPtr<FJsonValue> FToolsetVersePathConverter::PropertyToDefault(TNotNull<const FProperty*> Property, const FString& DefaultString)
	{
		UE::Core::FVersePath DefaultVersePath;
		if (!DefaultString.IsEmpty())
		{
			if (Property->ImportText_Direct(*DefaultString, &DefaultVersePath, nullptr, PPF_None) == nullptr)
			{
				UE_LOGF(LogToolsetRegistry, Warning,
					"Failed to parse default Verse path '%ls' for property '%ls'; using an empty Verse path.",
					*DefaultString, *Property->GetName());
			}
		}
		return MakeShared<FJsonValueString>(DefaultVersePath.ToString());
	}

	TSharedPtr<FJsonValue> FToolsetVersePathConverter::PropertyToJsonData(TNotNull<FProperty*> Property, const void* Value)
	{
		const UE::Core::FVersePath& VersePath = *static_cast<const UE::Core::FVersePath*>(Value);
		return MakeShared<FJsonValueString>(VersePath.ToString());
	}

	bool FToolsetVersePathConverter::JsonDataToProperty(const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property, void* OutValue, const FToolsetJsonImportContext& Context)
	{
		if (!JsonValue.IsValid())
		{
			UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
				TEXT("null JSON value for property '%s'"), *Property->GetName()));
			return false;
		}

		UE::Core::FVersePath& OutVersePath = *static_cast<UE::Core::FVersePath*>(OutValue);
		if (JsonValue->Type == EJson::String)
		{
			const FString String = JsonValue->AsString();
			if (String.IsEmpty())
			{
				OutVersePath = UE::Core::FVersePath();
				return true;
			}

			FText ErrorMessage;
			if (UE::Core::FVersePath::TryMake(OutVersePath, String, &ErrorMessage))
			{
				return true;
			}

			UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a valid Verse path for property '%s': %s"),
				*String, *Property->GetName(), *ErrorMessage.ToString()));
			return false;
		}

		UE::ToolsetRegistry::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a Verse path string for property '%s'"),
			*Internal::JsonToString(JsonValue.ToSharedRef()), *Property->GetName()));
		// Returning false marks the import as rejected. It does not fall through to FJsonObjectConverter's default
		// struct handling: the caller reports a converter's property as handled either way.
		return false;
	}
}
