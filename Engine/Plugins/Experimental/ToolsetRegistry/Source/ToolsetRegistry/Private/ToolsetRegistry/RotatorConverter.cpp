// Copyright Epic Games, Inc. All Rights Reserved.

#include "RotatorConverter.h"

#include "Dom/JsonValue.h"
#include "JsonObjectConverter.h"
#include "Math/Rotator.h"
#include "UObject/UnrealType.h"

namespace UE::ToolsetRegistry
{
	FString FToolsetRotatorConverter::GetName() const
	{
		static FString Name(TEXT("RotatorConverter"));
		return Name;
	}

	bool FToolsetRotatorConverter::CanConvertProperty(TNotNull<const FProperty*> Property)
	{
		const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		return StructProperty && StructProperty->Struct == TBaseStructure<FRotator>::Get();
	}

	TSharedPtr<FJsonObject> FToolsetRotatorConverter::PropertyToJsonSchema(
		TNotNull<const FProperty*> Property)
	{
		return RotatorJsonSchema(Property);
	}

	TSharedPtr<FJsonValue> FToolsetRotatorConverter::PropertyToDefault(
		TNotNull<const FProperty*> Property, const FString& DefaultString)
	{
		FRotator DefaultRotator = FRotator::ZeroRotator;
		if (!DefaultString.IsEmpty())
		{
			Property->ImportText_Direct(*DefaultString, &DefaultRotator, nullptr, PPF_None);
		}
		return RotatorToJson(DefaultRotator);
	}

	TSharedPtr<FJsonValue> FToolsetRotatorConverter::PropertyToJsonData(
		TNotNull<FProperty*> Property, const void* Value)
	{
		return RotatorToJson(*static_cast<const FRotator*>(Value));
	}

	bool FToolsetRotatorConverter::JsonDataToProperty(
		const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
		void* OutValue, const FToolsetJsonImportContext& Context)
	{
		FRotator& InOutRotator = *static_cast<FRotator*>(OutValue);
		if (JsonToRotator(JsonValue, InOutRotator, Context.OutDiagnostics, Context.ImportFlags))
		{
			return true;
		}
		if (Context.OutDiagnostics)
		{
			Context.OutDiagnostics->Add(FJsonImportDiagnostic{
				EJsonImportDiagnosticKind::TypeMismatch, FString(), nullptr, Property, FString(), JsonValue->Type });
		}
		return false;
	}
}
