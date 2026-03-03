// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Templates/ValueOrError.h"

#define UE_API TOOLSETREGISTRY_API

class FJsonObject;
class FJsonValue;

namespace UE::ToolsetRegistry
{
	/// Base class for custom conversion between FProperty and JSON.
	class FToolsetJsonConverter
	{
	public:
		UE_API FToolsetJsonConverter();
		UE_API virtual ~FToolsetJsonConverter();

		/// Returns the name of the converter
		virtual FString GetName() const = 0;

		/// Determines whether a given property type can be handled by this converter.
		virtual bool CanConvertProperty(TNotNull<const FProperty*> Property) = 0;

		/*
		 * Converts an FProperty to JSON schema.
		 * @param Property The FProperty to convert.
		 * @return JSON schema that represents the FProperty.
		 */
		virtual TSharedPtr<FJsonObject> PropertyToJsonSchema(
			TNotNull<const FProperty*> Property) = 0;

		/*
		 * Generates a default object from the FProperty.
		 * @param Property The FProperty to convert.
		 * @param DefaultString The default value of the property as a string.
		 * @return JSON data that represents the FProperty.
		 */
		virtual TSharedPtr<FJsonValue> PropertyToDefault(
			TNotNull<const FProperty*> Property, const FString& DefaultString) = 0;

		/*
		 * Gets an FProperty on an instance to JSON data.
		 * @param Property The FProperty to convert.
		 * @param Value The object or struct to get the value from.
		 * @return JSON data that represents the value of the FProperty.
		 */
		virtual TSharedPtr<FJsonValue> PropertyToJsonData(
			TNotNull<FProperty*> Property, const void* Value) = 0;
		/*
		 * Set an FProperty on an instance from JSON data.
		 * @param JsonValue The JSON data to convert.
		 * @param Property The FProperty to apply the data to.
		 * @param OutValue The object or struct to modify.
		 * @return True if the data was converted successfully.
		 */
		virtual bool JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue) = 0;
	};
}

#undef UE_API