// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dom/JsonObject.h"
#include "HAL/LowLevelMemTracker.h"
#include "ProfilingDebugging/MetadataTrace.h"
#include "Hash/xxhash.h"

namespace UE::JSON::Private
{
	UE::FSharedString FJsonStringSet::Place(FStringView Text)
	{
		LLM_SCOPE_BYNAME(TEXT("EngineMisc/Json"));
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
		UE_TRACE_METADATA_CLEAR_SCOPE();
		return Strings.FindOrAdd(Text);
	}

	SIZE_T FJsonStringSet::GetAllocatedSize() const
	{
		SIZE_T Size = Strings.GetAllocatedSize();
		for (const UE::FSharedString& String : Strings)
		{
			Size += String.GetAllocatedSize();
		}
		return Size;
	}
	
	uint32 FJsonStringSet::FCaseSensitiveStringKeyFuncs::GetKeyHash(const UE::FSharedString& Key)
	{
		const FXxHash64 Hash = FXxHash64::HashBuffer(*Key, Key.Len());
		return GetTypeHash(Hash.Hash);
	}
}

void FJsonObject::SetField(const UE::FSharedString& FieldName, const TSharedPtr<FJsonValue>& Value) 
{
	TSharedPtr<UE::JSON::Private::FJsonStringSet> SS = GetOrAddStringSet();
	UE::FSharedString Str = SS->Place(FieldName);
	Values.Add(MoveTemp(Str), Value);
}

void FJsonObject::SetField(const FString& FieldName, const TSharedPtr<FJsonValue>& Value)
{
	SetField(UE::FSharedString(FieldName), Value);
}

void FJsonObject::SetField(const TCHAR* FieldName, const TSharedPtr<FJsonValue>& Value)
{
	SetField(UE::FSharedString(FieldName), Value);
}

void FJsonObject::SetField(FStringView FieldName, const TSharedPtr<FJsonValue>& Value)
{
	SetField(UE::FSharedString(FieldName), Value);
}

void FJsonObject::RemoveField(FStringView FieldName)
{
	Values.RemoveByHash(GetTypeHash(FieldName), FieldName);
}

double FJsonObject::GetNumberField(FStringView FieldName) const
{
	return GetField<EJson::None>(FieldName)->AsNumber();
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, float& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, double& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, int8& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, int16& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, int32& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, int64& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, uint8& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, uint16& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, uint32& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

bool FJsonObject::TryGetNumberField(FStringView FieldName, uint64& OutNumber) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetNumber(OutNumber);
}

void FJsonObject::SetNumberField(FString&& FieldName, double Number)
{
	Values.Add(GetOrAddStringSet()->Place(FieldName), MakeShared<FJsonValueNumber>(Number));
}

void FJsonObject::SetNumberField(const FString& FieldName, double Number)
{
	SetNumberField(CopyTemp(FieldName), Number);
}

FString FJsonObject::GetStringField(FStringView FieldName) const
{
	return GetField<EJson::None>(FieldName)->AsString();
}

FUtf8String FJsonObject::GetUtf8StringField(FStringView FieldName) const
{
	return GetField<EJson::None>(FieldName)->AsUtf8String();
}

bool FJsonObject::TryGetStringField(FStringView FieldName, FString& OutString) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetString(OutString);
}

bool FJsonObject::TryGetStringArrayField(FStringView FieldName, TArray<FString>& OutArray) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);

	if (!Field.IsValid())
	{
		return false;
	}

	const TArray< TSharedPtr<FJsonValue> > *Array;

	if (!Field->TryGetArray(Array))
	{
		return false;
	}

	for (int Idx = 0; Idx < Array->Num(); Idx++)
	{
		FString Element;

		if (!(*Array)[Idx]->TryGetString(Element))
		{
			return false;
		}

		OutArray.Add(Element);
	}

	return true;
}

void FJsonObject::SetStringField(FString&& FieldName, FString&& StringValue)
{
	Values.Add(GetOrAddStringSet()->Place(FieldName), MakeShared<TJsonValueString<TCHAR>>(MoveTemp(StringValue)));
}

void FJsonObject::SetStringField(FString&& FieldName, const FString& StringValue)
{
	SetStringField(MoveTemp(FieldName), CopyTemp(StringValue));
}

void FJsonObject::SetStringField(const FString& FieldName, FString&& StringValue)
{
	SetStringField(CopyTemp(FieldName), MoveTemp(StringValue));
}

void FJsonObject::SetStringField(const FString& FieldName, const FString& StringValue)
{
	SetStringField(CopyTemp(FieldName), CopyTemp(StringValue));
}

void FJsonObject::SetStringField(FString&& FieldName, FUtf8String&& StringValue)
{
	Values.Add(GetOrAddStringSet()->Place(FieldName), MakeShared<TJsonValueString<UTF8CHAR>>(MoveTemp(StringValue)));
}

void FJsonObject::SetStringField(FString&& FieldName, const FUtf8String& StringValue)
{
	SetStringField(MoveTemp(FieldName), CopyTemp(StringValue));
}

void FJsonObject::SetStringField(const FString& FieldName, FUtf8String&& StringValue)
{
	SetStringField(CopyTemp(FieldName), MoveTemp(StringValue));
}

void FJsonObject::SetStringField(const FString& FieldName, const FUtf8String& StringValue)
{
	SetStringField(CopyTemp(FieldName), CopyTemp(StringValue));
}

bool FJsonObject::GetBoolField(FStringView FieldName) const
{
	return GetField<EJson::None>(FieldName)->AsBool();
}

bool FJsonObject::TryGetBoolField(FStringView FieldName, bool& OutBool) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetBool(OutBool);
}

void FJsonObject::SetBoolField(FString&& FieldName, bool InValue)
{
	Values.Add(GetOrAddStringSet()->Place(FieldName), MakeShared<FJsonValueBoolean>(InValue));
}

void FJsonObject::SetBoolField(const FString& FieldName, bool InValue)
{
	SetBoolField(CopyTemp(FieldName), InValue);
}

const TArray<TSharedPtr<FJsonValue>>& FJsonObject::GetArrayField(FStringView FieldName) const
{
	return GetField<EJson::Array>(FieldName)->AsArray();
}

bool FJsonObject::TryGetArrayField(FStringView FieldName, const TArray<TSharedPtr<FJsonValue>>*& OutArray) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetArray(OutArray);
}

void FJsonObject::SetArrayField(FString&& FieldName, TArray<TSharedPtr<FJsonValue>>&& Array)
{
	Values.Add(GetOrAddStringSet()->Place(FieldName), MakeShared<FJsonValueArray>(MoveTemp(Array)));
}

void FJsonObject::SetArrayField(FString&& FieldName, const TArray<TSharedPtr<FJsonValue>>& Array)
{
	SetArrayField(MoveTemp(FieldName), CopyTemp(Array));
}

void FJsonObject::SetArrayField(const FString& FieldName, TArray<TSharedPtr<FJsonValue>>&& Array)
{
	SetArrayField(CopyTemp(FieldName), MoveTemp(Array));
}

void FJsonObject::SetArrayField(const FString& FieldName, const TArray<TSharedPtr<FJsonValue>>& Array)
{
	SetArrayField(CopyTemp(FieldName), CopyTemp(Array));
}

const TSharedPtr<FJsonObject>& FJsonObject::GetObjectField(FStringView FieldName) const
{
	return GetField<EJson::Object>(FieldName)->AsObject();
}

bool FJsonObject::TryGetObjectField(FStringView FieldName, const TSharedPtr<FJsonObject>*& OutObject) const
{
	TSharedPtr<FJsonValue> Field = TryGetField(FieldName);
	return Field.IsValid() && Field->TryGetObject(OutObject);
}

void FJsonObject::SetObjectField(FString&& FieldName, TSharedPtr<FJsonObject>&& JsonObject)
{
	if (JsonObject.IsValid())
	{
		Values.Emplace(GetOrAddStringSet()->Place(FieldName), MakeShared<FJsonValueObject>(MoveTemp(JsonObject)));
	}
	else
	{
		Values.Emplace(GetOrAddStringSet()->Place(FieldName), MakeShared<FJsonValueNull>());
	}
}

void FJsonObject::SetObjectField(FString&& FieldName, const TSharedPtr<FJsonObject>& JsonObject)
{
	SetObjectField(MoveTemp(FieldName), TSharedPtr<FJsonObject>(JsonObject));
}

void FJsonObject::SetObjectField(const FString& FieldName, const TSharedPtr<FJsonObject>& JsonObject)
{
	SetObjectField(CopyTemp(FieldName), JsonObject);
}

SIZE_T FJsonObject::GetAllocatedSize() const
{
	SIZE_T SizeBytes = 0;

	SizeBytes += Values.GetAllocatedSize();
	for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& KV : Values)
	{
		SizeBytes += KV.Value.IsValid() ? KV.Value->GetMemoryFootprint() : 0;
	}

	if (StringSet)
	{
		SizeBytes += StringSet->GetAllocatedSize();
	}

	return SizeBytes;
}

void FJsonObject::Duplicate(const TSharedPtr<const FJsonObject>& Source, const TSharedPtr<FJsonObject>& Dest)
{
	if (Source && Dest)
	{
		for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& KV : Source->Values)
		{
			Dest->SetField(KV.Key, FJsonValue::Duplicate(KV.Value));
		}
	}
}

void FJsonObject::Duplicate(const TSharedPtr<FJsonObject>& Source, TSharedPtr<FJsonObject>& Dest)
{
	Duplicate(ConstCastSharedPtr<const FJsonObject>(Source), Dest);
}
