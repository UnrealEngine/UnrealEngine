// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Containers/Array.h"
#include "VerseString.h"
#include "VerseType.h"
#include "VerseValue.h"

class FJsonValue;
class UStruct;

namespace verse::Persona
{
using FCustomFromJson = TFunctionRef<UObject* (const FJsonValue&, const UClass&)>;

// Override how a Verse struct/class is represented in the generated JSON Schema.
// Return a JSON Schema fragment (expected to be an object value) to use in place of
// the default schema for `Struct`, or nullptr to fall back to default generation.
using FCustomToJson = TFunctionRef<TSharedPtr<FJsonObject>(const UStruct& Struct)>;

VERSENATIVE_API TOptional<string> ToJson(type);
VERSENATIVE_API TOptional<string> ToJson(TArray<type> const&);
VERSENATIVE_API TOptional<string> ToJson(FCustomToJson, type);
VERSENATIVE_API TOptional<string> ToJson(FCustomToJson, const TArray<type>&);

VERSENATIVE_API TOptional<FVerseValue> FromJson(const string&, type);
VERSENATIVE_API TOptional<TArray<TOptional<FVerseValue>>> FromJson(const string&, const TArray<type>&);
VERSENATIVE_API TOptional<FVerseValue> FromJson(FCustomFromJson, const string&, type);
VERSENATIVE_API TOptional<TArray<TOptional<FVerseValue>>> FromJson(FCustomFromJson, const string&, const TArray<type>&);

VERSENATIVE_API TOptional<FVerseValue> Cast(FVerseValue const&, verse::type t);
}
