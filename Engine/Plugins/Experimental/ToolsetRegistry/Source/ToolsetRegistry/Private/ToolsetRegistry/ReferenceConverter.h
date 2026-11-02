// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolsetJsonConverter.h"
#include "ToolsetRegistry/ToolsetReference.h"

namespace UE::ToolsetRegistry
{
	/// Converts UObject and UClass references.
	class FToolsetReferenceConverter : public FToolsetJsonConverter
	{
	public:
		virtual FString GetName() const  override;

		virtual bool CanConvertProperty(TNotNull<const FProperty*> Property)  override;

		virtual TSharedPtr<FJsonObject> PropertyToJsonSchema(
			TNotNull<const FProperty*> Property)  override;

		virtual TSharedPtr<FJsonValue> PropertyToDefault(
			TNotNull<const FProperty*> Property, const FString& DefaultString)  override;

		virtual TSharedPtr<FJsonValue> PropertyToJsonData(
			TNotNull<FProperty*> Property, const void* Value)  override;

		virtual FToolsetJsonImportResult JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue, const FToolsetJsonImportContext& Context)  override;
	};
}

