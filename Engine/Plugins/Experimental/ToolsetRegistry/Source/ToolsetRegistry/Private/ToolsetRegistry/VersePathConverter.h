// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolsetJsonConverter.h"

namespace UE::ToolsetRegistry
{
	/**
	 * Converts UE::Core::FVersePath to/from a JSON string holding the Verse path, empty when it holds no path.
	 *
	 * Without it, the default FJsonObjectConverter would expose the mirrored PathString field as an object. The schema
	 * states the Verse path grammar as a "pattern", and strings that do not follow it are rejected with the reason.
	 */
	class FToolsetVersePathConverter : public FToolsetJsonConverter
	{
	public:
		virtual FString GetName() const override;

		virtual bool CanConvertProperty(TNotNull<const FProperty*> Property) override;

		virtual TSharedPtr<FJsonObject> PropertyToJsonSchema(
			TNotNull<const FProperty*> Property) override;

		virtual TSharedPtr<FJsonValue> PropertyToDefault(
			TNotNull<const FProperty*> Property, const FString& DefaultString) override;

		virtual TSharedPtr<FJsonValue> PropertyToJsonData(
			TNotNull<FProperty*> Property, const void* Value) override;

		virtual bool JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue, const FToolsetJsonImportContext& Context) override;
	};
}
