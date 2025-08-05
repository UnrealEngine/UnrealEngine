// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Online/NestedVariant.h"

// TODO: Update the JSON module to handle nested variants of any type directly so this file is not needed.

using FNestedVariantJson = TNestedVariant<FString, bool, int64, double, FString>;
class FJsonObject;
class FJsonValue;

COREONLINE_API FString NestedVariantToJson(const FNestedVariantJson::FMapPtr& Map);
COREONLINE_API TSharedRef<FJsonObject> NestedVariantToJsonObject(const FNestedVariantJson::FMapRef& Map);
COREONLINE_API TSharedPtr<FJsonValue> NestedVariantToJsonValue(const FNestedVariantJson::FValue& Value);

COREONLINE_API void NestedVariantFromJson(const char* InJson, FNestedVariantJson::FMapRef& Map);
COREONLINE_API void NestedVariantFromJsonObject(const TSharedPtr<FJsonObject>& JsonObject, FNestedVariantJson::FMapRef& Map);
COREONLINE_API void NestedVariantFromJsonArray(const TArray<TSharedPtr<FJsonValue>>& JsonArray, FNestedVariantJson::FArrayRef& Array);

COREONLINE_API void LexFromString(FNestedVariantJson::FMap& OutValue, const TCHAR* InString);