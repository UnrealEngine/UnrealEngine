// Copyright Epic Games, Inc. All Rights Reserved. 

#include "JsonSchema/JsonSchemaGenerator.h"

#include "JsonDomBuilder.h"
#include "JsonObjectConverter.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "JsonSchema/JsonSchemaVisitorStack.h"

#include "JsonUtilitiesModularFeature.h"

using namespace UE::JsonSchema;

// See all NOTE_JSON_SCHEMA_CHECK_FLAGS_NO_PARMS.
// A UStruct may be a UFunction, in which case a caller might have set the filter flags to ignore
// certain types of parameters (properties) of the function. After using the CheckFlags to check
// of a property/parameter should be ignored, we should stop considering flags related to function
// parameters (properties), by clearing all CPF_ParmFlags, so that they don't block schema
// generation (or metadata collection) for substructs/subproperties.

//
// Internal
//

namespace 
{
	template<class CharType, class PrintPolicy>
	FString JsonObjectToJsonObjectString(const TSharedRef<FJsonObject>& JsonObject, const int32 Indent)
	{
		FString OutString;
		
		TSharedRef<TJsonWriter<CharType, PrintPolicy>> JsonWriter = TJsonWriterFactory<CharType, PrintPolicy>::Create(&OutString, Indent);
		const bool bSuccess = FJsonSerializer::Serialize(JsonObject, JsonWriter);
		JsonWriter->Close();
		
		return (bSuccess ? OutString : TEXT(""));
	}
}

//
// Internal FJsonSchemaGeneratorVisitor
//

class FJsonSchemaGeneratorVisitor
{
public:

	explicit FJsonSchemaGeneratorVisitor(FJsonSchemaEditorMetadata& InEditorMetadata) :
		EditorMetadata(InEditorMetadata)
	{
	}
	
	TSharedPtr<FJsonObject> VisitRoot(const FVisitorTarget& VisitorTarget, 
		const FJsonSchemaMemberPath& MemberPath, const FJsonSchemaPropertyFilter& PropertyFilter)
	{
		const EVisitorStackElementFlags Flags = (VisitorTarget.IsType<FValidConstUStruct>() ? 
			EVisitorStackElementFlags::IsRootStruct : EVisitorStackElementFlags::None);
		
		VisitorStack.Empty(); // Precaution.
		
		const FVisitorStackElement RootStackElement(VisitorTarget, Flags, MemberPath, PropertyFilter, MakeShared<FJsonObject>()); 
		VisitorStack.Add(RootStackElement);
		
		while (!VisitorStack.IsEmpty())
		{
			const FVisitorStackElement StackElement = VisitorStack.Pop();
			
			if (StackElement.VisitorTarget.IsType<FValidConstUStruct>())
			{
				VisitUStruct(StackElement.VisitorTarget.Get<FValidConstUStruct>(), 
					StackElement.OutputSchema.ToSharedRef(), StackElement.MemberPath, StackElement.PropertyFilter, 
					StackElement.Flags);
			}
			else if (StackElement.VisitorTarget.IsType<FValidConstFProperty>())
			{
				VisitFProperty(StackElement.VisitorTarget.Get<FValidConstFProperty>(), 
					StackElement.OutputSchema.ToSharedRef(), StackElement.MemberPath, StackElement.PropertyFilter);
			}
		}
	
		return RootStackElement.OutputSchema;
	}
	
	void VisitFProperty(const FValidConstFProperty Property, const TSharedRef<FJsonObject>& OutputSchema, 
		const FJsonSchemaMemberPath& MemberPath, const FJsonSchemaPropertyFilter& PropertyFilter)
	{
		EditorMetadata.CurrentPropertyMemberPath = MemberPath;
		
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			BuildJsonForOptionalProperty(*OptionalProperty, PropertyFilter, OutputSchema);
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			BuildJsonForStructProperty(*StructProperty, PropertyFilter, OutputSchema);
		}
		else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			BuildJsonForArrayProperty(*ArrayProperty, PropertyFilter, OutputSchema);
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			BuildJsonForSetProperty(*SetProperty, PropertyFilter, OutputSchema);
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
		{
			BuildJsonForMapProperty(*MapProperty, PropertyFilter, OutputSchema);
		}
		else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			if (EnumProperty->GetEnum())
			{
				BuildJsonForEnumDefinition(*EnumProperty->GetEnum(), OutputSchema);
			}
		}
		else if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			BuildJsonForNumericProperty(*NumericProperty, OutputSchema);
		}
		else if (CastField<FBoolProperty>(Property))
		{
			BuildJsonForBoolProperty(OutputSchema);
		}
		else if (CastField<FStrProperty>(Property) || CastField<FTextProperty>(Property) || CastField<FNameProperty>(Property))
		{
			BuildJsonForStringProperty(OutputSchema);
		}
		else
		{
			// Fall back to string for unhandled property types.
			BuildJsonForStringProperty(OutputSchema);
		}

		// Add all property metadata, if any.
		if (const TSharedPtr<FJsonObject> PropertyMetadataJson = EditorMetadata.GetPropertyMetadataForCurrentPropertyMemberPath())
		{
			for (const TTuple<FString, TSharedPtr<FJsonValue>>& Tuple : PropertyMetadataJson->Values)
			{
				const FString JsonMemberName = PropertyFilter.PropertyAuthoredNameToJsonKey(Tuple.Key);
				OutputSchema->SetField(*JsonMemberName, Tuple.Value);
			}
		}
	}
	
	void VisitUStruct(const FValidConstUStruct Struct, const TSharedRef<FJsonObject>& OutputSchema, 
		const FJsonSchemaMemberPath& MemberPath, const FJsonSchemaPropertyFilter& PropertyFilter,
		const EVisitorStackElementFlags Flags)
	{
		EditorMetadata.CurrentPropertyMemberPath = MemberPath;

		const bool bUseJsonRpcFormat = Struct->IsA(UFunction::StaticClass());

		// Only include "type": "object" in this top-level schema if it's not a function, and so not following JSON RPC format.
		if (!bUseJsonRpcFormat)
		{
			OutputSchema->SetStringField(TEXT("type"), TEXT("object"));
		}

		// Special case handling for FJsonObjectWrapper, where we know this must be a Json object.   
		if (Struct == FJsonObjectWrapper::StaticStruct())
		{
			return;
		}

		// Add all struct metadata.
		if (EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsRootStruct) && EditorMetadata.RootStructMetadata)
		{
			for (const TTuple<FString, TSharedPtr<FJsonValue>>& Tuple : EditorMetadata.RootStructMetadata->Values)
			{
				const FString JsonMemberName = PropertyFilter.PropertyAuthoredNameToJsonKey(Tuple.Key);
				OutputSchema->SetField(JsonMemberName, Tuple.Value);
			}
		}

		// If property is to be included - Adds property to JSON and possibly the required list, and also adds to the visitor stack for processing.
		// Returns whether the property was included.
		auto MaybeIncludeProperty = [this, PropertyFilter, Flags](const FProperty* Property,
			const TSharedRef<FJsonObject>& PropertiesSchema, TArray<TSharedPtr<FJsonValue>>& RequiredPropertiesArray) -> bool
			{
				const FString PropertyName = Property->GetAuthoredName();
			
				UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(EditorMetadata.CurrentPropertyMemberPath, PropertyName, 
					!EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsRootStruct));

				if (PropertyFilter.IsPropertyIgnored(Property) || 
					PropertyFilter.IsPropertyMemberPathSkipped(*EditorMetadata.CurrentPropertyMemberPath))
				{
					return false;
				}

				// See all NOTE_JSON_SCHEMA_CHECK_FLAGS_NO_PARMS.
				FJsonSchemaPropertyFilter NewPropertyFilter = PropertyFilter;
				NewPropertyFilter.CheckFlags &= ~CPF_ParmFlags;
			
				const TSharedRef<FJsonObject> PropertySchema = MakeShared<FJsonObject>();
				
				const FString JsonMemberName = PropertyFilter.PropertyAuthoredNameToJsonKey(PropertyName); 
				PropertiesSchema->SetObjectField(JsonMemberName, PropertySchema);
				
				VisitorStack.Emplace(
					FVisitorTarget(TInPlaceType<FValidConstFProperty>(), Property), 
					EVisitorStackElementFlags::None, 
					EditorMetadata.CurrentPropertyMemberPath, 
					NewPropertyFilter,
					PropertySchema);

				const TSharedPtr<FJsonObject> PropertyMetadata = EditorMetadata.GetPropertyMetadataForCurrentPropertyMemberPath();

				if (PropertyFilter.IsPropertyMemberPathRequired(*EditorMetadata.CurrentPropertyMemberPath))
				{
					// Property has been explicitly required.
					RequiredPropertiesArray.Add(MakeShared<FJsonValueString>(JsonMemberName));
				}
				else if (!(PropertyMetadata && PropertyMetadata->HasField(TEXT("default"))) &&
					!Property->IsA<FOptionalProperty>())
				{
					// Property has not been explicitly required.
					// Only require non-optional properties that don't have default values.
					RequiredPropertiesArray.Add(MakeShared<FJsonValueString>(JsonMemberName));
				}
				
				return true;
			};
		
		// Properties & required.
		// If this struct is a function, use JSON RPC format (with inputSchema/outputSchema). 
		// Otherwise, use standard format.
		if (bUseJsonRpcFormat)
		{
			// If struct is a function, output JSON RPC -
			// https://github.com/modelcontextprotocol/modelcontextprotocol/blob/main/schema/2025-06-18/schema.ts#L928
			// Extension for 'name' -
			// https://github.com/modelcontextprotocol/modelcontextprotocol/blob/main/schema/2025-06-18/schema.ts#L312
			
			// NOTE - We know we are a UFunction, so will have a valid Outer.
			OutputSchema->SetStringField(TEXT("name"), *(Struct->GetOuter()->GetName() + "." + Struct->GetAuthoredName()));
			
			// Collect input and output properties.
			const TSharedRef<FJsonObject> FunctionInputPropertiesSchema = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> FunctionInputRequiredPropertiesArray;
			const TSharedRef<FJsonObject> FunctionOutputPropertiesSchema = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> FunctionOutputRequiredPropertiesArray;
			for (const FProperty* Property : TFieldRange<FProperty>(Struct))
			{
				if (Property->HasAnyPropertyFlags(CPF_ReturnParm))
				{
					MaybeIncludeProperty(Property, FunctionOutputPropertiesSchema, FunctionOutputRequiredPropertiesArray);
				}
				else
				{
					MaybeIncludeProperty(Property, FunctionInputPropertiesSchema, FunctionInputRequiredPropertiesArray);
				}
			}
	
			// Input schema is not optional.
			{
				const TSharedPtr<FJsonObject> FunctionInputSchema = MakeShared<FJsonObject>();
				FunctionInputSchema->SetStringField(TEXT("type"), TEXT("object"));
				OutputSchema->SetObjectField(TEXT("inputSchema"), FunctionInputSchema);
				
				if (FunctionInputPropertiesSchema->Values.Num() > 0)
				{
					FunctionInputSchema->SetObjectField(TEXT("properties"), FunctionInputPropertiesSchema);

					if (FunctionInputRequiredPropertiesArray.Num() > 0)
					{
						FunctionInputSchema->SetArrayField(TEXT("required"), FunctionInputRequiredPropertiesArray);
					}
				}
			}
	
			// Output schema is optional.
			if (FunctionOutputPropertiesSchema->Values.Num() > 0)
			{
				const TSharedPtr<FJsonObject> FunctionOutputSchema = MakeShared<FJsonObject>();
				FunctionOutputSchema->SetStringField(TEXT("type"), TEXT("object"));
				OutputSchema->SetObjectField(TEXT("outputSchema"), FunctionOutputSchema);
				
				// We have OutputSchemaPropertiesJson (see above)
				{
					FunctionOutputSchema->SetObjectField(TEXT("properties"), FunctionOutputPropertiesSchema);
					
					if (FunctionOutputRequiredPropertiesArray.Num() > 0)
					{
						FunctionOutputSchema->SetArrayField(TEXT("required"), FunctionOutputRequiredPropertiesArray);
					}
				}
			}
		}
		else
		{
			// If struct is not a function, output standard format.
				
			const TSharedRef<FJsonObject> PropertiesSchema = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> RequiredPropertiesArray;
			for (const FProperty* Property : TFieldRange<FProperty>(Struct))
			{
				MaybeIncludeProperty(Property, PropertiesSchema, RequiredPropertiesArray);
			}
	
			if (PropertiesSchema->Values.Num() > 0)
			{
				OutputSchema->SetObjectField(TEXT("properties"), PropertiesSchema);
				if (RequiredPropertiesArray.Num() > 0)
				{
					OutputSchema->SetArrayField(TEXT("required"), RequiredPropertiesArray);
				}
			}
		}
	}
	
private:
	
	static void BuildJsonForEnumDefinition(const UEnum& EnumDef, const TSharedRef<FJsonObject>& OutputSchema)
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

		OutputSchema->SetStringField(TEXT("type"), TEXT("string"));
		OutputSchema->SetField(TEXT("enum"), EnumNames.AsJsonValue());
	}

	void BuildJsonForOptionalProperty(const FOptionalProperty& OptionalProperty, 
		const FJsonSchemaPropertyFilter& PropertyFilter, const TSharedRef<FJsonObject>& OutputSchema)
	{
		VisitorStack.Emplace(
			FVisitorTarget(TInPlaceType<FValidConstFProperty>(), OptionalProperty.GetValueProperty()), 
			EVisitorStackElementFlags::None, 
			EditorMetadata.CurrentPropertyMemberPath, 
			PropertyFilter,
			OutputSchema);
	}

	void BuildJsonForStructProperty(const FStructProperty& StructProperty, 
		const FJsonSchemaPropertyFilter& PropertyFilter, const TSharedRef<FJsonObject>& OutputSchema)
	{
		VisitorStack.Emplace(
			FVisitorTarget(TInPlaceType<FValidConstUStruct>(), StructProperty.Struct),
			EVisitorStackElementFlags::None,
			EditorMetadata.CurrentPropertyMemberPath, 
			PropertyFilter,
			OutputSchema);
	}

	void BuildJsonForArrayProperty(const FArrayProperty& ArrayProperty, 
		const FJsonSchemaPropertyFilter& PropertyFilter, const TSharedRef<FJsonObject>& OutputSchema)
	{
		const TSharedRef<FJsonObject> ItemsJson = MakeShared<FJsonObject>();
		VisitorStack.Emplace(
			FVisitorTarget(TInPlaceType<FValidConstFProperty>(), ArrayProperty.Inner), 
			EVisitorStackElementFlags::None,
			EditorMetadata.CurrentPropertyMemberPath, 
			PropertyFilter,
			ItemsJson);
		
		// Don't double-up the description for the inner items. Especially as the description will be written for the container e.g: "A list of ..."
		ItemsJson->RemoveField(TEXT("description"));
		
		OutputSchema->SetStringField(TEXT("type"), TEXT("array"));
		OutputSchema->SetObjectField(TEXT("items"), ItemsJson);
	}

	void BuildJsonForSetProperty(const FSetProperty& SetProperty, 
		const FJsonSchemaPropertyFilter& PropertyFilter, const TSharedRef<FJsonObject>& OutputSchema)
	{
		const TSharedRef<FJsonObject> ItemsJson = MakeShared<FJsonObject>();
		VisitorStack.Emplace(
			FVisitorTarget(TInPlaceType<FValidConstFProperty>(), SetProperty.ElementProp), 
			EVisitorStackElementFlags::None, 
			EditorMetadata.CurrentPropertyMemberPath, 
			PropertyFilter,
			ItemsJson);

		// Don't double-up the description for the inner items. Especially as the description will be written for the container e.g: "A list of ..."
		ItemsJson->RemoveField(TEXT("description"));

		OutputSchema->SetStringField(TEXT("type"), TEXT("array"));
		OutputSchema->SetBoolField(TEXT("uniqueItems"), true);
		OutputSchema->SetObjectField(TEXT("items"), ItemsJson);
	}

	void BuildJsonForMapProperty(const FMapProperty& MapProperty, 
		const FJsonSchemaPropertyFilter& PropertyFilter, const TSharedRef<FJsonObject>& OutputSchema)
	{
		if (ensureMsgf(MapProperty.KeyProp->IsA<FStrProperty>(), 
			TEXT("BuildJsonForMapProperty() - Unsupported map key type for %s. JSON-compatible map keys must be FString. Map will be skipped."), 
			*EditorMetadata.CurrentPropertyMemberPath))
		{
			const TSharedRef<FJsonObject> MapValuesJson = MakeShared<FJsonObject>();
			VisitorStack.Emplace(
				FVisitorTarget(TInPlaceType<FValidConstFProperty>(), MapProperty.ValueProp), 
				EVisitorStackElementFlags::None, 
				EditorMetadata.CurrentPropertyMemberPath, 
				PropertyFilter,
				MapValuesJson);

			// Don't double-up the description for the map values. Especially as the description will be written for the container e.g: "A map of ..."
			MapValuesJson->RemoveField(TEXT("description"));

			OutputSchema->SetStringField(TEXT("type"), TEXT("object"));
			OutputSchema->SetObjectField(TEXT("additionalProperties"), MapValuesJson);
		}
	}

	static void BuildJsonForNumericProperty(const FNumericProperty& NumericProperty, const TSharedRef<FJsonObject>& OutputSchema)
	{
		if (const UEnum* EnumDef = NumericProperty.GetIntPropertyEnum())
		{
			BuildJsonForEnumDefinition(*EnumDef, OutputSchema);
		}
		else if (NumericProperty.IsFloatingPoint())
		{
			OutputSchema->SetStringField(TEXT("type"), TEXT("number"));
		}
		else if (NumericProperty.IsInteger())
		{
			OutputSchema->SetStringField(TEXT("type"), TEXT("integer"));
		}
	}

	static void BuildJsonForBoolProperty(const TSharedRef<FJsonObject>& OutputSchema)
	{
		OutputSchema->SetStringField(TEXT("type"), TEXT("boolean"));
	}

	static void BuildJsonForStringProperty(const TSharedRef<FJsonObject>& OutputSchema)
	{
		OutputSchema->SetStringField(TEXT("type"), TEXT("string"));
	}

	FVisitorStack VisitorStack;
	FJsonSchemaEditorMetadata& EditorMetadata; 
};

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
	const FJsonSchemaPropertyFilter& PropertyFilter, const FJsonSchemaEditorMetadata* CachedEditorMetadata)
{
	// See all NOTE_JSON_UTILITIES_SCHEMA_GENERATOR_METADATA_MODULAR_FEATURE.
	FJsonSchemaEditorMetadata EditorMetadata;
	if (CachedEditorMetadata)
	{
		EditorMetadata = *const_cast<FJsonSchemaEditorMetadata*>(CachedEditorMetadata);
	}
	else if (IJsonUtilitiesModularFeature* ModuleFeature = IJsonUtilitiesModularFeature::Get())
	{
		EditorMetadata = ModuleFeature->FPropertyToJsonSchemaMetadata(Property, PropertyFilter);
	}
	
	FJsonSchemaGeneratorVisitor JsonSchemaGeneratorVisitor(EditorMetadata);
	return JsonSchemaGeneratorVisitor.VisitRoot(
		FVisitorTarget(TInPlaceType<FValidConstFProperty>(), Property), 
		FJsonSchemaMemberPath(*Property->GetAuthoredName()),\
		PropertyFilter);
}

/*static*/ FString FJsonSchemaGenerator::FPropertyToJsonSchemaString(TNotNull<const FProperty*> Property,
	const FJsonSchemaPropertyFilter& PropertyFilter, const FJsonSchemaEditorMetadata* CachedEditorMetadata,
	const int32 Indent, const bool bPrettyPrint)
{
	FString OutputSchemaString;
	
	if (const TSharedPtr<FJsonObject> JsonSchema = FPropertyToJsonSchemaObject(Property, PropertyFilter, CachedEditorMetadata))
	{
		if (bPrettyPrint)
		{
			OutputSchemaString = JsonObjectToJsonObjectString<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
		else
		{
			OutputSchemaString = JsonObjectToJsonObjectString<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
	}

	return OutputSchemaString;
}

/*static*/ TSharedPtr<FJsonObject> FJsonSchemaGenerator::UStructToJsonSchemaObject(TNotNull<const UStruct*> Struct,
	const FJsonSchemaPropertyFilter& PropertyFilter, const FJsonSchemaEditorMetadata* CachedEditorMetadata)
{
	// See all NOTE_JSON_UTILITIES_SCHEMA_GENERATOR_METADATA_MODULAR_FEATURE.
	FJsonSchemaEditorMetadata EditorMetadata;
	if (CachedEditorMetadata)
	{
		EditorMetadata = *const_cast<FJsonSchemaEditorMetadata*>(CachedEditorMetadata);
	}
	else if (IJsonUtilitiesModularFeature* ModuleFeature = IJsonUtilitiesModularFeature::Get())
	{
		EditorMetadata = ModuleFeature->UStructToJsonSchemaMetadata(Struct, PropertyFilter);
	}
	
	FJsonSchemaGeneratorVisitor JsonSchemaGeneratorVisitor(EditorMetadata);
	return JsonSchemaGeneratorVisitor.VisitRoot(
		FVisitorTarget(TInPlaceType<FValidConstUStruct>(), Struct), 
		FJsonSchemaMemberPath(),
		PropertyFilter);
}

/*static*/ FString FJsonSchemaGenerator::UStructToJsonSchemaString(TNotNull<const UStruct*> Struct,
	const FJsonSchemaPropertyFilter& PropertyFilter, const FJsonSchemaEditorMetadata* CachedEditorMetadata,
	const int32 Indent, const bool bPrettyPrint)
{
	FString OutputSchemaString;
	
	if (const TSharedPtr<FJsonObject> JsonSchema = UStructToJsonSchemaObject(Struct, PropertyFilter, CachedEditorMetadata))
	{
		if (bPrettyPrint)
		{
			OutputSchemaString = JsonObjectToJsonObjectString<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
		else
		{
			OutputSchemaString = JsonObjectToJsonObjectString<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>(JsonSchema.ToSharedRef(), Indent);
		}
	}

	return OutputSchemaString;
}
