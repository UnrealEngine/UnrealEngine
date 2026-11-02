// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResultJsonConverter.h"

namespace UE::ToolsetRegistry::Internal
{
	// Adapts ToolsetJson's property-to-JSON conversion for UAsyncFunctionResult's default Value
	// conversion, registered as the IAsyncFunctionResultJsonConverter modular feature so that
	// ToolsetRegistry's UObject*/UClass* reference conventions apply to any UAsyncFunctionResult,
	// not just tool call results.
	class FToolsetAsyncFunctionResultJsonConverter
		: public UE::AsyncFunctionResult::IAsyncFunctionResultJsonConverter
	{
	public:
		virtual TSharedRef<FJsonObject> PropertyToJsonSchema(
			TNotNull<const FProperty*> Property) const override;
		virtual TSharedPtr<FJsonValue> PropertyToJsonData(
			TNotNull<FProperty*> Property, TNotNull<const void*> Value) const override;
	};
}
