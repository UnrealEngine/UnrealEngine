 // Copyright Epic Games, Inc. All Rights Reserved. 

#include "JsonSchema/JsonSchemaGenerator.h"

#include "JsonDomBuilder.h"
#include "JsonObjectConverter.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"
#include "Policies/CondensedJsonPrintPolicy.h"

#include "JsonUtilitiesModularFeature.h"

// See all NOTE_JSON_SCHEMA_CHECK_FLAGS_NO_PARMS.
// A UStruct may be a UFunction, in which case a caller might have set the filter flags to ignore
// certain types of parameters (properties) of the function. After using the CheckFlags to check
// of a property/parameter should be ignored, we should stop considering flags related to function
// parameters (properties), by clearing all CPF_ParmFlags, so that they don't block schema
// generation (or metadata collection) for sub-structs/sub-properties.

//
// Internal FJsonSchemaGeneratorVisitor
//

class FJsonSchemaGeneratorVisitor
{
public:

	explicit FJsonSchemaGeneratorVisitor(
			FJsonSchemaEditorMetadata& InEditorMetadata,
			const FJsonSchemaPropertyFilter& InPropertyFilter = FJsonSchemaPropertyFilter()) :
		EditorMetadata(InEditorMetadata),
		PropertyFilter(InPropertyFilter)
	{
	}
	
	TSharedPtr<FJsonObject> VisitFProperty(TNotNull<const FProperty*> Property)
	{
		FJsonDomBuilder::FObject PropertyJson;
		
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			BuildJsonForOptionalProperty(*OptionalProperty, PropertyJson);
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			BuildJsonForStructProperty(*StructProperty, PropertyJson);
		}
		else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			BuildJsonForArrayProperty(*ArrayProperty, PropertyJson);
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			BuildJsonForSetProperty(*SetProperty, PropertyJson);
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
		{
			BuildJsonForMapProperty(*MapProperty, PropertyJson);
		}
		else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			if (EnumProperty->GetEnum())
			{
				BuildJsonForEnumDefinition(*EnumProperty->GetEnum(), PropertyJson);
			}
		}
		else if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			BuildJsonForNumericProperty(*NumericProperty, PropertyJson);
		}
		else if (CastField<FBoolProperty>(Property))
		{
			BuildJsonForBoolProperty(PropertyJson);
		}
		else if (CastField<FStrProperty>(Property) || CastField<FTextProperty>(Property) || CastField<FNameProperty>(Property))
		{
			BuildJsonForStringProperty(PropertyJson);
		}
		else
		{
			// Fall back to string for unhandled property types.
			BuildJsonForStringProperty(PropertyJson);
		}

		// Add all property metadata, if any.
		if (const TSharedPtr<FJsonObject> PropertyMetadata = EditorMetadata.GetPropertyMetadataForCurrentPropertyMemberPath())
		{
			for (const TTuple<FString, TSharedPtr<FJsonValue>>& Tuple : PropertyMetadata->Values)
			{
				const FString JsonMemberName = PropertyFilter.PropertyAuthoredNameToJsonKey(Tuple.Key);
				PropertyJson.Set(JsonMemberName, Tuple.Value);
			}
		}
		
		return PropertyJson.AsJsonObject();
	}
	
	TSharedPtr<FJsonObject> VisitUStruct(TNotNull<const UStruct*> Struct, const bool bIsRootStruct)
	{
		FJsonDomBuilder::FObject OutStructJson;

		OutStructJson.Set(TEXT("type"), TEXT("object"));

		// Special case handling for FJsonObjectWrapper, where we know this must be a Json object.   
		if (Struct == FJsonObjectWrapper::StaticStruct())
		{
			return OutStructJson.AsJsonObject();
		}

		// Add all struct metadata.
		if (bIsRootStruct && EditorMetadata.RootStructMetadata)
		{
			for (const TTuple<FString, TSharedPtr<FJsonValue>>& Tuple : EditorMetadata.RootStructMetadata->Values)
			{
				const FString JsonMemberName = PropertyFilter.PropertyAuthoredNameToJsonKey(Tuple.Key);
				OutStructJson.Set(JsonMemberName, Tuple.Value);
			}
		}

		// Adds property to JSON and possibly the require list. Returns whether the property was added to the JSON object.
		auto MaybeAddPropertyToJson = [this](const FProperty* Property,
			FJsonDomBuilder::FObject& PropertiesJson, FJsonDomBuilder::FArray& RequiredPropertiesArray) -> bool
			{
				const FString PropertyName = Property->GetAuthoredName();
			
				UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(EditorMetadata.CurrentPropertyMemberPath, PropertyName, false);

				if (PropertyFilter.IsPropertyIgnored(Property) || 
					PropertyFilter.IsPropertyMemberPathSkipped(*EditorMetadata.CurrentPropertyMemberPath))
				{
					return false;
				}

				// See all NOTE_JSON_SCHEMA_CHECK_FLAGS_NO_PARMS.
				TGuardValue CheckFlagsGuard(PropertyFilter.CheckFlags, PropertyFilter.CheckFlags & ~CPF_ParmFlags);
			
				if (const TSharedPtr<FJsonObject> PropertySchema = VisitFProperty(Property);
					PropertySchema && PropertySchema->Values.Num())
				{
					const FString JsonMemberName = PropertyFilter.PropertyAuthoredNameToJsonKey(PropertyName); 

					PropertiesJson.Set(JsonMemberName, PropertySchema);

					const TSharedPtr<FJsonObject> PropertyMetadata = EditorMetadata.GetPropertyMetadataForCurrentPropertyMemberPath();

					if (PropertyFilter.IsPropertyMemberPathRequired(*EditorMetadata.CurrentPropertyMemberPath))
					{
						// Property has been explicitly required.
						RequiredPropertiesArray.Add(JsonMemberName);
					}
					else if (!(PropertyMetadata && PropertyMetadata->HasField(TEXT("defaultValue"))) &&
						!Property->IsA<FOptionalProperty>())
					{
						// Property has not been explicitly required.
						// Only require non-optional properties that don't have default values.
						RequiredPropertiesArray.Add(JsonMemberName);
					}
					
					return true;
				}
				
				return false;
			};
		
		// Properties & required.
		// If this struct is a function, use JSON RPC format (with inputSchema/outputSchema). Otherwise, use standard format.
		if (Struct->IsA(UFunction::StaticClass()))
		{
			// If struct is a function, output JSON RPC -
			// https://github.com/modelcontextprotocol/modelcontextprotocol/blob/main/schema/2025-06-18/schema.ts#L928
			// Extension for 'name' -
			// https://github.com/modelcontextprotocol/modelcontextprotocol/blob/main/schema/2025-06-18/schema.ts#L312
			
			// NOTE - We know we are a UFunction, so will have a valid Outer.
			OutStructJson.Set(TEXT("name"), *(Struct->GetOuter()->GetName() + "." + Struct->GetAuthoredName()));
			
			// Collect input and output properties.
			FJsonDomBuilder::FObject InputSchemaPropertiesJson, OutputSchemaPropertiesJson;
			FJsonDomBuilder::FArray InputSchemaRequiredPropertiesArray, OutputSchemaRequiredPropertiesArray;
			for (const FProperty* Property : TFieldRange<FProperty>(Struct))
			{
				if (Property->HasAnyPropertyFlags(CPF_ReturnParm))
				{
					MaybeAddPropertyToJson(Property, OutputSchemaPropertiesJson, OutputSchemaRequiredPropertiesArray);
				}
				else
				{
					MaybeAddPropertyToJson(Property, InputSchemaPropertiesJson, InputSchemaRequiredPropertiesArray);
				}
			}
	
			// Input schema is not optional.
			{
				FJsonDomBuilder::FObject InputSchemaJson;
				InputSchemaJson.Set(TEXT("type"), TEXT("object"));
				OutStructJson.Set(TEXT("inputSchema"), InputSchemaJson);
				
				if (InputSchemaPropertiesJson.Num() > 0)
				{
					InputSchemaJson.Set(TEXT("properties"), InputSchemaPropertiesJson);

					if (InputSchemaRequiredPropertiesArray.Num() > 0)
					{
						InputSchemaJson.Set(TEXT("required"), InputSchemaRequiredPropertiesArray);
					}
				}
			}
	
			// Output schema is optional.
			if (OutputSchemaPropertiesJson.Num() > 0)
			{
				FJsonDomBuilder::FObject OutputSchemaJson;
				OutputSchemaJson.Set(TEXT("type"), TEXT("object"));
				OutStructJson.Set(TEXT("outputSchema"), OutputSchemaJson);
				
				// We have OutputSchemaPropertiesJson (see above)
				{
					OutputSchemaJson.Set(TEXT("properties"), OutputSchemaPropertiesJson);
					
					if (OutputSchemaRequiredPropertiesArray.Num() > 0)
					{
						OutputSchemaJson.Set(TEXT("required"), OutputSchemaRequiredPropertiesArray);
					}
				}
			}
		}
		else
		{
			// If struct is not a function.
				
			bool bDidAddProperties = false;
			FJsonDomBuilder::FObject PropertiesJson;
			FJsonDomBuilder::FArray RequiredPropertiesArray;
			for (const FProperty* Property : TFieldRange<FProperty>(Struct))
			{
				bDidAddProperties |= MaybeAddPropertyToJson(Property, PropertiesJson, RequiredPropertiesArray);
			}
	
			if (bDidAddProperties)
			{
				OutStructJson.Set(TEXT("properties"), PropertiesJson);
				if (RequiredPropertiesArray.Num() > 0)
				{
					OutStructJson.Set(TEXT("required"), RequiredPropertiesArray);
				}
			}
		}

		return OutStructJson.AsJsonObject();
	}
	
private:
	
	static void BuildJsonForEnumDefinition(const UEnum& EnumDef,
		FJsonDomBuilder::FObject& OutJson)
	{
		FJsonDomBuilder::FArray EnumNames;
		const int32 NumEnum = EnumDef.NumEnums();
		for (int32 EnumIndex = 0; EnumIndex < NumEnum; ++EnumIndex)
		{
			const FString StringValue = EnumDef.GetAuthoredNameStringByIndex(EnumIndex);
			if (StringValue.EndsWith(TEXT("_MAX"), ESearchCase::CaseSensitive))
			{
				continue;
			}
			EnumNames.Add(StringValue);
		}

		OutJson.Set(TEXT("type"), TEXT("string"));
		OutJson.Set(TEXT("enum"), EnumNames.AsJsonValue());
	}

	void BuildJsonForOptionalProperty(const FOptionalProperty& OptionalProperty,
		FJsonDomBuilder::FObject& OutJson)
	{
		OutJson = VisitFProperty(OptionalProperty.GetValueProperty());
	}

	void BuildJsonForStructProperty(const FStructProperty& StructProperty,
		FJsonDomBuilder::FObject& OutJson)
	{
		UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(EditorMetadata.CurrentPropertyMemberPath, FJsonSchemaMemberPath::Delimiter, false);

		OutJson = VisitUStruct(StructProperty.Struct, false);
	}

	void BuildJsonForArrayProperty(const FArrayProperty& ArrayProperty,
		FJsonDomBuilder::FObject& OutJson)
	{
		const TSharedPtr<FJsonObject> ItemsJson = VisitFProperty(ArrayProperty.Inner);
		
		// Don't double-up the description for the inner items. Especially as the description will be written for the container e.g: "A list of ..."
		ItemsJson->RemoveField(TEXT("description"));
		
		OutJson.Set(TEXT("type"), TEXT("array"));
		OutJson.Set(TEXT("items"), ItemsJson);
	}

	void BuildJsonForSetProperty(const FSetProperty& SetProperty,
		FJsonDomBuilder::FObject& OutJson)
	{
		const TSharedPtr<FJsonObject> ItemsJson = VisitFProperty(SetProperty.ElementProp);
		
		// Don't double-up the description for the inner items. Especially as the description will be written for the container e.g: "A list of ..."
		ItemsJson->RemoveField(TEXT("description"));

		OutJson.Set(TEXT("type"), TEXT("array"));
		OutJson.Set(TEXT("uniqueItems"), true);
		OutJson.Set(TEXT("items"), ItemsJson);
	}

	void BuildJsonForMapProperty(const FMapProperty& MapProperty,
		FJsonDomBuilder::FObject& OutJson)
	{
		if (ensureMsgf(MapProperty.KeyProp->IsA<FStrProperty>(), 
			TEXT("BuildJsonForMapProperty() - Unsupported map key type for %s. JSON-compatible map keys must be FString. Map will be skipped."), 
			*EditorMetadata.CurrentPropertyMemberPath))
		{
			const TSharedPtr<FJsonObject> MapValuesJson = VisitFProperty(MapProperty.ValueProp);

			// Don't double-up the description for the map values. Especially as the description will be written for the container e.g: "A map of ..."
			MapValuesJson->RemoveField(TEXT("description"));

			OutJson.Set(TEXT("type"), TEXT("object"));
			OutJson.Set(TEXT("additionalProperties"), MapValuesJson);
		}
	}

	static void BuildJsonForNumericProperty(const FNumericProperty& NumericProperty,
		FJsonDomBuilder::FObject& OutJson)
	{
		if (const UEnum* EnumDef = NumericProperty.GetIntPropertyEnum())
		{
			BuildJsonForEnumDefinition(*EnumDef, OutJson);
		}
		else if (NumericProperty.IsFloatingPoint())
		{
			OutJson.Set(TEXT("type"), TEXT("number"));
		}
		else if (NumericProperty.IsInteger())
		{
			OutJson.Set(TEXT("type"), TEXT("integer"));
		}
	}

	static void BuildJsonForBoolProperty(FJsonDomBuilder::FObject& OutJson)
	{
		OutJson.Set(TEXT("type"), TEXT("boolean"));
	}

	static void BuildJsonForStringProperty(FJsonDomBuilder::FObject& OutJson)
	{
		OutJson.Set(TEXT("type"), TEXT("string"));
	}

	FJsonSchemaEditorMetadata& EditorMetadata; 
	
	FJsonSchemaPropertyFilter PropertyFilter;
};

//
// Internal
//

namespace 
{
	template<class CharType, class PrintPolicy>
	FString JsonObjectToJsonObjectString(const TSharedRef<FJsonObject>& JsonObject, const int32 Indent)
	{
		FString OutString;
		
		TSharedRef<TJsonWriter<CharType, PrintPolicy> > JsonWriter = TJsonWriterFactory<CharType, PrintPolicy>::Create(&OutString, Indent);
		const bool bSuccess = FJsonSerializer::Serialize(JsonObject, JsonWriter);
		JsonWriter->Close();
		
		return (bSuccess ? OutString : TEXT(""));
	}
}

//
// FJsonSchemaGenerator
//
// See all NOTE_JSON_UTILITIES_SCHEMA_GENERATOR_METADATA_MODULAR_FEATURE.
// If a Modular Feature is registered, for collecting struct metadata, call it to get
// metadata. Collecting metadata from structs and their properties can happen in the
// Editor context, where the Modular Feature will be registered. (If not running in
// Editor context, no metadata can be collected, and the Modular Feature will not be
// registered.)
//

/*static*/ TSharedPtr<FJsonObject> FJsonSchemaGenerator::FPropertyToJsonSchemaObject(TNotNull<const FProperty*> Property,
	const FJsonSchemaPropertyFilter& PropertyFilter, 
	const FJsonSchemaEditorMetadata* CachedEditorMetadata)
{
	// See all NOTE_JSON_UTILITIES_SCHEMA_GENERATOR_METADATA_MODULAR_FEATURE.
	FJsonSchemaEditorMetadata EditorMetadata;
	if (CachedEditorMetadata)
	{
		EditorMetadata = *const_cast<FJsonSchemaEditorMetadata*>(CachedEditorMetadata);
	}
	else if (IJsonUtilitiesModularFeature* ModuleFeature = IJsonUtilitiesModularFeature::Get())
	{
		ModuleFeature->FPropertyToJsonSchemaMetadata(Property,
			EditorMetadata,
			PropertyFilter);
	}
	
	UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(EditorMetadata.CurrentPropertyMemberPath, *Property->GetAuthoredName(), false);
	
	FJsonSchemaGeneratorVisitor JsonSchemaGeneratorVisitor(EditorMetadata, PropertyFilter);
	
	return JsonSchemaGeneratorVisitor.VisitFProperty(Property);
}

/*static*/ FString FJsonSchemaGenerator::FPropertyToJsonSchemaString(TNotNull<const FProperty*> Property,
	const FJsonSchemaPropertyFilter& PropertyFilter,
	const FJsonSchemaEditorMetadata* CachedEditorMetadata,
	const int32 Indent, const bool bPrettyPrint)
{
	FString OutString;
	
	if (const TSharedPtr<FJsonObject> JsonSchema = FPropertyToJsonSchemaObject(Property, PropertyFilter, CachedEditorMetadata))
	{
		if (bPrettyPrint)
		{
			OutString = JsonObjectToJsonObjectString<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
		else
		{
			OutString = JsonObjectToJsonObjectString<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
	}

	return OutString;
}

/*static*/ TSharedPtr<FJsonObject> FJsonSchemaGenerator::UStructToJsonSchemaObject(TNotNull<const UStruct*> Struct,
	const FJsonSchemaPropertyFilter& PropertyFilter,
	const FJsonSchemaEditorMetadata* CachedEditorMetadata)
{
	// See all NOTE_JSON_UTILITIES_SCHEMA_GENERATOR_METADATA_MODULAR_FEATURE.
	FJsonSchemaEditorMetadata EditorMetadata;
	if (CachedEditorMetadata)
	{
		EditorMetadata = *const_cast<FJsonSchemaEditorMetadata*>(CachedEditorMetadata);
	}
	else if (IJsonUtilitiesModularFeature* ModuleFeature = IJsonUtilitiesModularFeature::Get())
	{
		ModuleFeature->UStructToJsonSchemaMetadata(Struct, 
			EditorMetadata,
			PropertyFilter);
	}
	
	FJsonSchemaGeneratorVisitor JsonSchemaGeneratorVisitor(EditorMetadata, PropertyFilter);
	return JsonSchemaGeneratorVisitor.VisitUStruct(Struct, true);
}

/*static*/ FString FJsonSchemaGenerator::UStructToJsonSchemaString(TNotNull<const UStruct*> Struct,
	const FJsonSchemaPropertyFilter& PropertyFilter,
	const FJsonSchemaEditorMetadata* CachedEditorMetadata,
	const int32 Indent, const bool bPrettyPrint)
{
	FString OutString;
	
	if (const TSharedPtr<FJsonObject> JsonSchema = UStructToJsonSchemaObject(Struct, PropertyFilter, CachedEditorMetadata))
	{
		if (bPrettyPrint)
		{
			OutString = JsonObjectToJsonObjectString<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
		else
		{
			OutString = JsonObjectToJsonObjectString<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
	}

	return OutString;
}
