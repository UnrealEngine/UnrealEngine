// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransformConverter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "JsonObjectConverter.h"
#include "Math/Transform.h"

namespace UE::ToolsetRegistry
{
	FString FToolsetTransformConverter::GetName() const
	{
		static FString Name(TEXT("TransformConverter"));
		return Name;
	}

	bool FToolsetTransformConverter::CanConvertProperty(TNotNull<const FProperty*> Property)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			if (StructProperty->Struct == TBaseStructure<FTransform>::Get())
			{
				return true;
			}
		}
		return false;
	}

	TSharedPtr<FJsonObject> FToolsetTransformConverter::PropertyToJsonSchema(
		TNotNull<const FProperty*> Property)
	{
		TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("object"));
		TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
		Properties->SetObjectField(TEXT("location"), VectorJsonSchema());
		Properties->SetObjectField(TEXT("rotation"), RotatorJsonSchema());
		Properties->SetObjectField(TEXT("scale"), VectorJsonSchema());
		Schema->SetObjectField(TEXT("properties"), Properties);
		ApplyPropertyDescription(Schema, Property);
		return Schema;
	}

	TSharedPtr<FJsonValue> FToolsetTransformConverter::PropertyToDefault(
		TNotNull<const FProperty*> Property, const FString& DefaultString)
	{
		FTransform DefaultTransform = FTransform::Identity;
		if (!DefaultString.IsEmpty())
		{
			Property->ImportText_Direct(*DefaultString, &DefaultTransform, nullptr, PPF_None);
		}
		return MakeShared<FJsonValueObject>(BuildJsonObject(FromUE(DefaultTransform)));
	}

	TSharedPtr<FJsonValue> FToolsetTransformConverter::PropertyToJsonData(
		TNotNull<FProperty*> Property, const void* Value)
	{
		const FTransform& Transform = *static_cast<const FTransform*>(Value);
		return MakeShared<FJsonValueObject>(BuildJsonObject(FromUE(Transform)));
	}

	bool FToolsetTransformConverter::JsonDataToProperty(
		const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
		void* OutValue, const FToolsetJsonImportContext& Context)
	{
		const TSharedPtr<FJsonObject>* ParsedObject = nullptr;
		if (!JsonValue->TryGetObject(ParsedObject) || !ParsedObject || !ParsedObject->IsValid())
		{
			if (Context.OutDiagnostics)
			{
				Context.OutDiagnostics->Add(FJsonImportDiagnostic{
					EJsonImportDiagnosticKind::TypeMismatch, FString(), nullptr, Property, FString(), JsonValue->Type });
			}
			return false;
		}

		FToolsetTransform ToolsetTransform;
		if (!ParseJsonObject(*ParsedObject, ToolsetTransform, Context.OutDiagnostics))
		{
			return false;
		}

		FTransform& OutTransform = *static_cast<FTransform*>(OutValue);
		OutTransform = ToUE(ToolsetTransform, OutTransform);
		return true;
	}

	TSharedPtr<FJsonObject> FToolsetTransformConverter::BuildJsonObject(const FToolsetTransform& Transform)
	{
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		if (Transform.Location.IsSet())
		{
			JsonObject->SetField(TEXT("location"), VectorToJson(Transform.Location.GetValue()));
		}
		if (Transform.Rotation.IsSet())
		{
			JsonObject->SetField(TEXT("rotation"), RotatorToJson(Transform.Rotation.GetValue()));
		}
		if (Transform.Scale.IsSet())
		{
			JsonObject->SetField(TEXT("scale"), VectorToJson(Transform.Scale.GetValue(), /*bIsScale=*/true));
		}
		return JsonObject;
	}

	bool FToolsetTransformConverter::ParseJsonObject(
		const TSharedPtr<FJsonObject>& JsonObject, FToolsetTransform& OutTransform,
		TArray<FJsonImportDiagnostic>* OutDiagnostics)
	{
		if (const TSharedPtr<FJsonValue> LocationValue = JsonObject->TryGetField(TEXT("location")))
		{
			FVector Location = FVector::ZeroVector;
			if (!JsonToVector(LocationValue, Location, /*bIsScale=*/false, OutDiagnostics))
			{
				return false;
			}
			OutTransform.Location = Location;
		}
		if (const TSharedPtr<FJsonValue> RotationValue = JsonObject->TryGetField(TEXT("rotation")))
		{
			FRotator Rotation = FRotator::ZeroRotator;
			if (!JsonToRotator(RotationValue, Rotation, OutDiagnostics))
			{
				return false;
			}
			OutTransform.Rotation = Rotation;
		}
		if (const TSharedPtr<FJsonValue> ScaleValue = JsonObject->TryGetField(TEXT("scale")))
		{
			FVector Scale = FVector::ZeroVector;
			if (!JsonToVector(ScaleValue, Scale, /*bIsScale=*/true, OutDiagnostics))
			{
				return false;
			}
			OutTransform.Scale = Scale;
		}

		// The fields above are pulled out by name rather than via generic struct reflection (see the
		// header comment on ParseJsonObject), so anything else in the object was never checked against
		// FToolsetTransform's actual fields; surface it the same way the reflection path would.
		if (OutDiagnostics)
		{
			for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
			{
				const FString Key(Pair.Key.ToView());
				if (Key != TEXT("location") && Key != TEXT("rotation") && Key != TEXT("scale"))
				{
					OutDiagnostics->Add(FJsonImportDiagnostic{
						EJsonImportDiagnosticKind::UnmatchedKey, Key, FToolsetTransform::StaticStruct(),
						nullptr, Key, EJson::None });
				}
			}
		}

		return true;
	}

	FTransform FToolsetTransformConverter::ToUE(
		const FToolsetTransform& Transform, const FTransform& Base)
	{
		// Location/Rotation are already engine (FRU) space here: JsonToVector/JsonToRotator (called
		// by ParseJsonObject) do the LUF conversion when parsing, so no further conversion happens
		// on this side.
		FTransform Result = Base;
		if (Transform.Location.IsSet())
		{
			Result.SetTranslation(Transform.Location.GetValue());
		}
		if (Transform.Rotation.IsSet())
		{
			Result.SetRotation(Transform.Rotation.GetValue().Quaternion());
		}
		if (Transform.Scale.IsSet())
		{
			Result.SetScale3D(Transform.Scale.GetValue());
		}
		return Result;
	}

	FToolsetTransform FToolsetTransformConverter::FromUE(const FTransform& Transform)
	{
		// Kept in engine (FRU) space here; VectorToJson/RotatorToJson (called by BuildJsonObject) do
		// the LUF conversion when building the JSON.
		FToolsetTransform Result;
		Result.Location = Transform.GetTranslation();
		Result.Rotation = Transform.GetRotation().Rotator();
		Result.Scale = Transform.GetScale3D();
		return Result;
	}
}
