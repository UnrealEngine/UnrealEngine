// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#include "JsonSchema/JsonSchemaPropertyFilter.h"

class FProperty;
class UStruct;
class UFunction;

namespace UE::JsonSchema::Metadata
{
	JSONUTILITIES_API TSharedRef<FJsonObject> GetPropertyMetadata(TNotNull<const FProperty*> Property, const FJsonSchemaPropertyFilter& PropertyFilter);
	JSONUTILITIES_API TSharedRef<FJsonObject> GetStructMetadata(TNotNull<const UStruct*> Struct);
}
