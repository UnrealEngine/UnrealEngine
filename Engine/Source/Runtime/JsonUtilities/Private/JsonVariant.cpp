// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat edition (MCP-1). UE6's JsonVariant.cpp (59383736) converts FVariant through the reflected FVariant
// struct of 59381994 (UObject/VariantStruct.h), which UE 5.9 does not port (PY-32, Could). In 5.9 no struct or
// property is an FVariant one, so FJsonObjectConverter and JsonSchemaGenerator never reach the converters below.

#include "JsonVariant.h"

#include "Internationalization/Text.h"
#include "Misc/Variant.h"

#define LOCTEXT_NAMESPACE "JsonVariant"

namespace UE::Json::Private
{
	bool IsVariantStruct(const UScriptStruct* InStruct)
	{
		return false;
	}

	bool IsVariantProperty(const FProperty* InProperty)
	{
		return false;
	}

	TSharedPtr<FJsonValue> VariantToJsonValue(const FVariant& InVariant,
		TFunctionRef<bool(const UScriptStruct*, const void*, TSharedRef<FJsonObject>)> InStructToJson)
	{
		return nullptr;
	}

	bool JsonValueToVariant(const TSharedPtr<FJsonValue>& InJsonValue, const FProperty& InProperty, FVariant& OutVariant, FText* OutFailReason,
		TFunctionRef<bool(const TSharedRef<FJsonObject>&, const UScriptStruct*, void*)> InJsonToStruct)
	{
		if (OutFailReason)
		{
			*OutFailReason = LOCTEXT("VariantNotReflected", "FVariant has no JSON form in this engine version.");
		}
		return false;
	}

	void MakeVariantSchema(const TSharedRef<FJsonObject>& OutSchema)
	{
	}
}

#undef LOCTEXT_NAMESPACE
