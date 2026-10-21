// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "JsonObjectConverter.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#define UE_API TOOLSETREGISTRY_API

class FJsonObject;
class FJsonValue;
class FProperty;
class UObject;
class UStruct;
struct FJsonImportDiagnostic;

namespace UE::ToolsetRegistry
{
	/**
	 * Context threaded into FToolsetJsonConverter::JsonDataToProperty. Holds the import Outer plus
	 * an optional diagnostics sink; future fields (path, property chain, element index, old value)
	 * are added here with defaults so converters that don't read them need no signature change.
	 */
	struct FToolsetJsonImportContext
	{
		UObject* Outer = nullptr;
		TArray<FJsonImportDiagnostic>* OutDiagnostics = nullptr;
		/// Import options, e.g. StrictForImmutableStructs when a converter is filling a fresh value that has no
		/// existing one to keep omitted members from (a function parameter), so it should require them.
		EJsonObjectImportFlags ImportFlags = EJsonObjectImportFlags::None;
	};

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
		 * @return JSON data that represents the FProperty, or an invalid pointer if there's no
		 *         valid default; the caller then omits "default" from the schema.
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

		/** Imports JsonValue into OutValue. Context carries the Outer and an optional diagnostics sink. */
		virtual bool JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue, const FToolsetJsonImportContext& Context) = 0;

		UE_DEPRECATED(6.0, "Call the FToolsetJsonImportContext overload of JsonDataToProperty.")
		bool JsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			void* OutValue, UObject* Outer)
		{
			FToolsetJsonImportContext Context;
			Context.Outer = Outer;
			return JsonDataToProperty(JsonValue, Property, OutValue, Context);
		}

	protected:
		/// Converts a property to JSON schema via the full ToolsetJson pipeline.
		static UE_API TSharedPtr<FJsonObject> ToolsetPropertyToJsonSchema(
			TNotNull<const FProperty*> Property);

		/// Converts a property value to JSON data via the full ToolsetJson pipeline.
		static UE_API TSharedPtr<FJsonValue> ToolsetPropertyToJsonData(
			TNotNull<FProperty*> Property, TNotNull<const void*> Value);

		/// Sets a property on an instance from JSON data via the full ToolsetJson pipeline.
		static UE_API bool ToolsetJsonDataToProperty(
			const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
			TNotNull<void*> OutValue);

		/// Converts a UStruct to JSON schema via the full ToolsetJson pipeline.
		static UE_API TSharedPtr<FJsonObject> ToolsetStructToJsonSchema(
			TNotNull<const UStruct*> StructDefinition, bool UserVisiblePropertiesOnly = false);
		
		/// Converts a UStruct instance to JSON data via the full ToolsetJson pipeline.
		static UE_API TSharedPtr<FJsonObject> ToolsetStructToJsonData(
			TNotNull<const UStruct*> StructDefinition, TNotNull<const void*> Struct,
			bool UserVisiblePropertiesOnly = false);
		
		/// Updates a UStruct instance from JSON data via the full ToolsetJson pipeline. Outer is
		/// threaded into nested converters' FToolsetJsonImportContext::Outer.
		static UE_API bool ToolsetJsonDataToStruct(
			const TSharedRef<FJsonObject>& JsonObject, TNotNull<const UStruct*> StructDefinition,
			TNotNull<void*> OutStruct, TArray<FJsonImportDiagnostic>* OutDiagnostics = nullptr,
			UObject* Outer = nullptr,
			EJsonObjectImportFlags ImportFlags = EJsonObjectImportFlags::None, FText* OutFailReason = nullptr);
	};
}

#undef UE_API