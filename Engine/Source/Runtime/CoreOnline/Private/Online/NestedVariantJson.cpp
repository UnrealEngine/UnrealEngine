// Copyright Epic Games, Inc. All Rights Reserved.

#include "Online/NestedVariantJson.h"

#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

// TODO: Update the JSON module to handle nested variants of any type directly so this file is not needed.

FString NestedVariantToJson(const FNestedVariantJson::FMapPtr& Map)
{
	FString Result;
	if (!Map)
	{
		return Result;
	}

	using FJsonWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
	using FJsonWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	const FNestedVariantJson::FMapRef MapRef = Map.ToSharedRef();
	TSharedRef<FJsonObject> JsonObject = NestedVariantToJsonObject(MapRef);
	TSharedRef<FJsonWriter> Writer = FJsonWriterFactory::Create(&Result);
	verify(FJsonSerializer::Serialize(JsonObject, Writer));
	return Result;
}

TSharedRef<FJsonObject> NestedVariantToJsonObject(const FNestedVariantJson::FMapRef& Map)
{
	TSharedRef<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	JsonObject->Values.Reserve(Map->Num());

	for (const TPair<FString, FNestedVariantJson::FValue>& Pair : *Map)
	{
		JsonObject->SetField(Pair.Key, NestedVariantToJsonValue(Pair.Value));
	}

	return JsonObject;
}

TSharedPtr<FJsonValue> NestedVariantToJsonValue(const FNestedVariantJson::FValue& Value)
{
	switch (Value.GetIndex())
	{
	case FNestedVariantJson::FValue::IndexOfType<bool>():
		return MakeShared<FJsonValueBoolean>(Value.Get<bool>());
	case FNestedVariantJson::FValue::IndexOfType<int64>():
		return MakeShared<FJsonValueNumber>(Value.Get<int64>());
	case FNestedVariantJson::FValue::IndexOfType<double>():
		return MakeShared<FJsonValueNumber>(Value.Get<double>());
	case FNestedVariantJson::FValue::IndexOfType<FString>():
		return MakeShared<TJsonValueString<TCHAR>>(Value.Get<FString>());
	case FNestedVariantJson::FValue::IndexOfType<FNestedVariantJson::FArrayRef>():
	{
		const FNestedVariantJson::FArrayRef& Array = Value.Get<FNestedVariantJson::FArrayRef>();
		TArray<TSharedPtr<FJsonValue>> JsonArray;
		JsonArray.Reserve(Array->Num());

		for (const FNestedVariantJson::FValue& ArrayValue : *Array)
		{
			JsonArray.Add(NestedVariantToJsonValue(ArrayValue));
		}

		return MakeShared<FJsonValueArray>(MoveTemp(JsonArray));
	}
	case FNestedVariantJson::FValue::IndexOfType<FNestedVariantJson::FMapRef>():
		return MakeShared<FJsonValueObject>(NestedVariantToJsonObject(Value.Get<FNestedVariantJson::FMapRef>()));
	default:
		checkNoEntry();
	}

	return nullptr;
}

void NestedVariantFromJson(const char* InJson, FNestedVariantJson::FMapRef& Map)
{
	if (!InJson || strlen(InJson) == 0)
	{
		return;
	}

	TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
	TSharedRef<TJsonReader<UTF8CHAR>> Reader = TJsonReaderFactory<UTF8CHAR>::Create(InJson);
	verify(FJsonSerializer::Deserialize(Reader, JsonObject));
	if (!JsonObject)
	{
		return;
	}

	NestedVariantFromJsonObject(JsonObject, Map);
}

void NestedVariantFromJsonObject(const TSharedPtr<FJsonObject>& JsonObject, FNestedVariantJson::FMapRef& Map)
{
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : JsonObject->Values)
	{
		switch (Pair.Value->Type)
		{
		case EJson::String:
			Map->AddVariant(Pair.Key, Pair.Value->AsString());
			break;
		case EJson::Number:
		{
			int64 IntValue;
			if (Pair.Value->TryGetNumber(IntValue))
			{
				Map->AddVariant(Pair.Key, IntValue);
			}
			else
			{
				double DoubleValue = 0;
				verify(Pair.Value->TryGetNumber(DoubleValue));
				Map->AddVariant(Pair.Key, DoubleValue);
			}
			break;
		}
		case EJson::Boolean:
			Map->AddVariant(Pair.Key, Pair.Value->AsBool());
			break;
		case EJson::Array:
		{
			FNestedVariantJson::FArrayRef NestedArray = FNestedVariantJson::FArray::CreateVariant();
			NestedVariantFromJsonArray(Pair.Value->AsArray(), NestedArray);
			Map->AddVariant(Pair.Key, NestedArray);
			break;
		}
		case EJson::Object:
		{
			FNestedVariantJson::FMapRef NestedMap = FNestedVariantJson::FMap::CreateVariant();
			NestedVariantFromJsonObject(Pair.Value->AsObject(), NestedMap);
			Map->AddVariant(Pair.Key, NestedMap);
			break;
		}
		default:
			checkNoEntry();
		}
	}
}

void NestedVariantFromJsonArray(const TArray<TSharedPtr<FJsonValue>>& JsonArray, FNestedVariantJson::FArrayRef& Array)
{
	for (const TSharedPtr<FJsonValue>& Value : JsonArray)
	{
		switch (Value->Type)
		{
		case EJson::String:
			Array->AddVariant(Value->AsString());
			break;
		case EJson::Number:
		{
			int64 IntValue;
			if (Value->TryGetNumber(IntValue))
			{
				Array->AddVariant(IntValue);
			}
			else
			{
				double DoubleValue = 0;
				verify(Value->TryGetNumber(DoubleValue));
				Array->AddVariant(DoubleValue);
			}
			break;
		}
		case EJson::Boolean:
			Array->AddVariant(Value->AsBool());
			break;
		case EJson::Array:
		{
			FNestedVariantJson::FArrayRef NestedArray = FNestedVariantJson::FArray::CreateVariant();
			NestedVariantFromJsonArray(Value->AsArray(), NestedArray);
			Array->AddVariant(NestedArray);
			break;
		}
		case EJson::Object:
		{
			FNestedVariantJson::FMapRef NestedMap = FNestedVariantJson::FMap::CreateVariant();
			NestedVariantFromJsonObject(Value->AsObject(), NestedMap);
			Array->AddVariant(NestedMap);
			break;
		}
		default:
			checkNoEntry();
		}
	}
}

void LexFromString(FNestedVariantJson::FMap& OutValue, const TCHAR* InString)
{
	FNestedVariantJson::FMapRef  OutValueRef = FNestedVariantJson::FMap::CreateVariant();
	NestedVariantFromJson(TCHAR_TO_UTF8(InString), OutValueRef);

	OutValue = OutValueRef.Get();
}