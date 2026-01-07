// Copyright Epic Games, Inc. All Rights Reserved. 

#include "JsonSchema/JsonSchemaGeneratorEditor.h"

#include "UObject/UnrealType.h"
#include "EdGraphSchema_K2.h"
#include "ObjectTools.h"
#include "UObject/TextProperty.h"
#include "UObject/StrProperty.h"
#include "JsonUtilitiesLog.h"
#include "JsonSchema/JsonSchemaVisitorStack.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Misc/ScopeExit.h"

using namespace UE::JsonSchema;

//
// Internal
//

namespace FJsonSchemaMetadataPropertyDefaults
{
	bool SetNamedNumbersJsonObjectDefaultInPropertyMetadata(
		const FString& PropertyName,
		const FString& ParameterDefaultString, const TSharedRef<FJsonObject>& PropertyMetadata, 
		const TArray<FString>& NumberValueNames)
	{
		TArray<FString> Parts;
		if (ParameterDefaultString.ParseIntoArray(Parts, TEXT(",")) <= 0)
		{
			UE_LOG(LogJsonUtilities, Error, TEXT(
				"Property '%s', default string could not be split into components when delimited by \",\".\n"
				"Default string: \"%s\""), 
				*PropertyName, 
				*ParameterDefaultString);
			
			return false;
		}
		
		if (Parts.Num() != NumberValueNames.Num())
		{
			UE_LOG(LogJsonUtilities, Error, TEXT(
				"Property '%s', default string contains %d values when delimited by \",\", but is expected to contain %d values.\n"
				"Default string: \"%s\""), 
				*PropertyName, 
				Parts.Num(), NumberValueNames.Num(),
				*ParameterDefaultString);
			
			return false;
		}

		const TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		for (int32 I = 0; I < Parts.Num(); I++)
		{
			const FString NumericString = Parts[I].TrimStartAndEnd();
			
			double Value = 0.0;
			if (NumericString.IsEmpty() || !LexTryParseString(Value, *NumericString))
			{
				UE_LOG(LogJsonUtilities, Error, TEXT(
					"Unable to set default value in metadata for Struct Property '%s' when delimited by \",\". "
					"Reason: Default string contains non-numeric or empty component \"%s\" at component %d.\n"
					"Default string: \"%s\""),
					*PropertyName, 
					*NumericString, 
					I,
					*ParameterDefaultString);
				
				return false;
			}
				
			JsonObject->SetNumberField(*NumberValueNames[I], Value);
		}
		PropertyMetadata->SetObjectField(TEXT("default"), JsonObject);
		
		return true;
	}
	
	bool SetFunctionStructPropertyDefaultInPropertyMetadata(
		const FStructProperty* StructProperty, const FString& ParameterDefault, 
		const TSharedRef<FJsonObject>& PropertyMetadata)
	{	
		bool bSuccess = false;
		
		// This is an struct property. This needs to become a JSON object.
		if (const UScriptStruct* ScriptStruct = StructProperty->Struct)
		{
			const int32 StructMemorySize = ScriptStruct->GetStructureSize(); 
			uint8* StructMemory = static_cast<uint8*>(FMemory_Alloca_Aligned(StructMemorySize, 
				ScriptStruct->GetMinAlignment()));
			FMemory::Memzero(StructMemory, StructMemorySize);
			
			ScriptStruct->InitializeStruct(StructMemory);
			
			ON_SCOPE_EXIT -> void
			{
				ScriptStruct->DestroyStruct(StructMemory);
			};
			
			if (StructProperty->ImportText_Direct(*ParameterDefault, StructMemory, nullptr, PPF_None))
			{
				if (const TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
					FJsonObjectConverter::UStructToJsonObject(
						ScriptStruct, StructMemory, JsonObject.ToSharedRef()))
				{
					PropertyMetadata->SetObjectField(TEXT("default"), JsonObject);
					
					bSuccess = true;
				}
				else
				{
					UE_LOG(LogJsonUtilities, Error, TEXT(
						"Unable to set default value in metadata for Struct Property '%s'. "
						"Reason: Property's ScriptStruct type '%s' could not be converted to a JSON object.\n"),
						*StructProperty->GetName(), 
						*ScriptStruct->GetName());
				}
			}
			else
			{
				// ImportText_Direct() failed, usually because the parameter default string is a simple 
				// list of numbers, which some properties like FVector will yield. For example, 
				// FVector's default string will be something like "1.00,2.00,3.00", which 
				// ImportText_Direct() can't handle (see above.) We still want these sorts of defaults 
				// to become JSON objects with named values, so we have to handle these parameter default
				// string manually.
				// NOTE - FTransform does not need to be handled here, it works with ImportText_Direct() above.
				
				if (ScriptStruct == TBaseStructure<FVector>::Get() ||
					ScriptStruct == TBaseStructure<FIntVector>::Get())
				{
					static const TArray<FString> NumberValueNames{"x", "y", "z"}; 
					bSuccess = SetNamedNumbersJsonObjectDefaultInPropertyMetadata(StructProperty->GetName(), 
						ParameterDefault, PropertyMetadata, NumberValueNames);
				}
				else if (ScriptStruct == TBaseStructure<FVector2D>::Get() ||
					ScriptStruct == TBaseStructure<FIntPoint>::Get())
				{
					static const TArray<FString> NumberValueNames{"x", "y"}; 
					bSuccess = SetNamedNumbersJsonObjectDefaultInPropertyMetadata(StructProperty->GetName(),
						ParameterDefault, PropertyMetadata, NumberValueNames);
				}
				else if (ScriptStruct == TBaseStructure<FVector4>::Get() ||
					ScriptStruct == TBaseStructure<FQuat>::Get())
				{
					static const TArray<FString> NumberValueNames{"x", "y", "z", "w"}; 
					bSuccess = SetNamedNumbersJsonObjectDefaultInPropertyMetadata(StructProperty->GetName(),
						ParameterDefault, PropertyMetadata, NumberValueNames);
				}
				else if (ScriptStruct == TBaseStructure<FRotator>::Get())
				{
					static const TArray<FString> NumberValueNames{"yaw", "pitch", "roll"}; 
					bSuccess = SetNamedNumbersJsonObjectDefaultInPropertyMetadata(StructProperty->GetName(),
						ParameterDefault, PropertyMetadata, NumberValueNames);
				}
				else if (ScriptStruct == TBaseStructure<FLinearColor>::Get() ||
					ScriptStruct == TBaseStructure<FColor>::Get())
				{
					static const TArray<FString> NumberValueNames{"r", "g", "b", "a"}; 
					bSuccess = SetNamedNumbersJsonObjectDefaultInPropertyMetadata(StructProperty->GetName(),
						ParameterDefault, PropertyMetadata, NumberValueNames);
				}
				else
				{
					UE_LOG(LogJsonUtilities, Error, TEXT(
						"Unable to set default value in metadata for Struct Property '%s'. "
						"Reason: Property's ScriptStruct type '%s' is currently unsupported."),
						*StructProperty->GetName(), 
						*ScriptStruct->GetName());
				}
			}
		}
		else
		{
			UE_LOG(LogJsonUtilities, Error, TEXT(
				"Unable to set default value in metadata for Struct Property '%s'. "
				"Struct Property has no underlying ScriptStruct. "
				"It may be part of an unloaded module, or reflection data may be incomplete."), 
				*StructProperty->GetName());
		}
		
		return bSuccess;
	}	

	void SetFunctionPropertyDefaultInPropertyMetadata(const UFunction* PropertyOwnerFunction, const FProperty* Property, 
		const TSharedRef<FJsonObject>& PropertyMetadata)
	{
		FString ParameterDefault;
		UEdGraphSchema_K2::FindFunctionParameterDefaultValue(PropertyOwnerFunction, Property, ParameterDefault);
		if (!ParameterDefault.IsEmpty())
		{
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				if (const UEnum* Enum = EnumProperty->GetEnum())
				{
					if (int64 Value = 0;
						LexTryParseString(Value, *ParameterDefault))
					{
						const FString Name = Enum->GetNameStringByValue(Value);
						PropertyMetadata->SetStringField(TEXT("default"), (Name.IsEmpty() ? ParameterDefault : Name));
					}
					else
					{
						PropertyMetadata->SetStringField(TEXT("default"), ParameterDefault);
					}
				}
				else
				{
					UE_LOG(LogJsonUtilities, Error, TEXT(
						"Unable to set default value in metadata for Enum Property '%s'. "
						"Reason: Property has no underlying enum field. "
						"It may be part of an unloaded module, or reflection data may be incomplete."), 
						*Property->GetName());
				}
			}
			else if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
			{
				if (const UEnum* Enum = NumericProperty->GetIntPropertyEnum())
				{
					if (int64 Value = 0;
						LexTryParseString(Value, *ParameterDefault))
					{
						const FString Name = Enum->GetNameStringByValue(Value);
						PropertyMetadata->SetStringField(TEXT("default"), (Name.IsEmpty() ? ParameterDefault : Name));
					}
					else
					{
						UE_LOG(LogJsonUtilities, Error, TEXT(
							"Unable to set default value in metadata for Numeric Enum Property '%s'. "
							"Reason: The default string for the Property is not numeric, and cannot be resolved into an Enum entry.\n"
							"Default string: \"%s\""), 
							*Property->GetName(),
							*ParameterDefault);
					}
				}
				else
				{
					// This is a normal numeric property. Convert default string to double (ints will end up being rounded in the JSON.)
					PropertyMetadata->SetNumberField(TEXT("default"), FCString::Atod(*ParameterDefault));
				}
			}
			else if (Property->IsA<FBoolProperty>())
			{
				// Default string will be either 'true' or 'false' only, and needs to become a bool.
				PropertyMetadata->SetBoolField(TEXT("default"), (ParameterDefault.Compare(TEXT("true"), ESearchCase::IgnoreCase) == 0));
			}
			else if (Property->IsA<FStrProperty>() || Property->IsA<FNameProperty>() || Property->IsA<FTextProperty>())
			{
				// Default is one of the string properties, and we can use the default as-is.
				PropertyMetadata->SetStringField(TEXT("default"), ParameterDefault);
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				// This is an struct property. This needs to become a JSON object, which 
				// requires some special handling.
				SetFunctionStructPropertyDefaultInPropertyMetadata(StructProperty, ParameterDefault, PropertyMetadata);
			}
			else if (Property->IsA<FObjectProperty>())
			{
				// Do not attempt to set defaults for this property type.
			}
			else
			{
				UE_LOG(LogJsonUtilities, Error, TEXT(
					"Unable to set default value in metadata for Property '%s'. "
					"Reason: Property type '%s' is not recognized."), 
					*Property->GetName(),
					*Property->GetClass()->GetName());
			}
		}
	}
};

//
// Internal FJsonSchemaMetadataVisitor
//

class FJsonSchemaMetadataVisitor
{
public:

	explicit FJsonSchemaMetadataVisitor(FJsonSchemaEditorMetadata& InOutputEditorMetadata,
			const FJsonSchemaPropertyFilter& InPropertyFilter = FJsonSchemaPropertyFilter()) :
		OutputEditorMetadata(InOutputEditorMetadata)
	{
	}
		
	void VisitRoot(const FVisitorTarget& VisitorTarget, 
		const FJsonSchemaMemberPath& MemberPath, const FJsonSchemaPropertyFilter& PropertyFilter)
	{
		const EVisitorStackElementFlags Flags = (VisitorTarget.IsType<FValidConstUStruct>() ? 
			EVisitorStackElementFlags::IsRootStruct : EVisitorStackElementFlags::None);
    
		VisitorStack.Empty(); // Precaution.

		const FVisitorStackElement RootStackElement(VisitorTarget, Flags, MemberPath, PropertyFilter, nullptr); 
		VisitorStack.Add(RootStackElement);
		
		while (!VisitorStack.IsEmpty())
		{
			const FVisitorStackElement StackElement = VisitorStack.Pop();
			
			if (StackElement.VisitorTarget.IsType<FValidConstUStruct>())
			{
				VisitUStruct(StackElement.VisitorTarget.Get<FValidConstUStruct>(), 
					StackElement.MemberPath, StackElement.PropertyFilter, 
					StackElement.Flags);
			}
			else if (StackElement.VisitorTarget.IsType<FValidConstFProperty>())
			{
				VisitFProperty(StackElement.VisitorTarget.Get<FValidConstFProperty>(),
					StackElement.MemberPath, StackElement.PropertyFilter, StackElement.Flags);
			}
		}
	}

	void VisitFProperty(const FValidConstFProperty Property, 
		const FJsonSchemaMemberPath& MemberPath, const FJsonSchemaPropertyFilter& PropertyFilter,
		const EVisitorStackElementFlags Flags)
	{
		OutputEditorMetadata.CurrentPropertyMemberPath = MemberPath;
		
		const UFunction* PropertyOwnerFunction = Cast<UFunction>(Property->GetOwnerStruct());
			
		// Check to see if we should ignore this property.
		if (PropertyFilter.IsPropertyIgnored(Property))
		{
			return;
		}
		
		const TSharedRef<FJsonObject> PropertyMetadata = MakeShared<FJsonObject>();
		
		const FString PropertyName = Property->GetAuthoredName();
		
		if (const FText PropertyToolTip = Property->GetToolTipText(); 
			!PropertyToolTip.IsEmpty())
		{
			PropertyMetadata->SetStringField(TEXT("description"), PropertyToolTip.ToString());
		}
		else if (PropertyOwnerFunction)
		{
			const FString FunctionParamTooltip = (Property->HasAnyPropertyFlags(CPF_ReturnParm) ?
				ObjectTools::GetDefaultTooltipForFunctionReturn(PropertyOwnerFunction) :
				ObjectTools::GetDefaultTooltipForFunctionParam(PropertyOwnerFunction, PropertyName));
			if (!FunctionParamTooltip.IsEmpty())
			{
				PropertyMetadata->SetStringField(TEXT("description"), FunctionParamTooltip);
			}
		}

		// Add minimum/maximum for numeric properties.
		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			if (NumericProperty->HasMetaData("ClampMin"))
			{
				PropertyMetadata->SetNumberField(TEXT("minimum"), NumericProperty->GetDoubleMetaData("ClampMin"));
			}
			if (NumericProperty->HasMetaData("ClampMax"))
			{
				PropertyMetadata->SetNumberField(TEXT("maximum"), NumericProperty->GetDoubleMetaData("ClampMax"));
			}
		}

		// If function, add any parameter defaults.
		if (PropertyOwnerFunction)
		{
			FJsonSchemaMetadataPropertyDefaults::SetFunctionPropertyDefaultInPropertyMetadata(PropertyOwnerFunction, Property, PropertyMetadata);
		}

		if (PropertyOwnerFunction && EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsFunctionWorldContextProperty))
		{
			PropertyMetadata->SetBoolField(TEXT("isWorldContext"), true);
		}
		
		if (PropertyMetadata->Values.Num())
		{
			OutputEditorMetadata.SetPropertyMetadataForCurrentPropertyMemberPath(PropertyMetadata);
		}

		// Recurse into inner properties.
		if (const UStruct* InnerStruct = GetFPropertyInnerStruct(*Property, *OutputEditorMetadata.CurrentPropertyMemberPath))
		{
			// See all NOTE_JSON_SCHEMA_CHECK_FLAGS_NO_PARMS.
			FJsonSchemaPropertyFilter NewPropertyFilter = PropertyFilter;
			NewPropertyFilter.CheckFlags &= ~CPF_ParmFlags;

			VisitorStack.Emplace(
				FVisitorTarget(TInPlaceType<FValidConstUStruct>(), InnerStruct), 
				EVisitorStackElementFlags::None, OutputEditorMetadata.CurrentPropertyMemberPath, NewPropertyFilter, nullptr);
		}
	}
	
	void VisitUStruct(const FValidConstUStruct Struct, 
		const FJsonSchemaMemberPath& MemberPath, const FJsonSchemaPropertyFilter& PropertyFilter,
		const EVisitorStackElementFlags Flags)
	{
		OutputEditorMetadata.CurrentPropertyMemberPath = MemberPath;
		
		const UFunction* StructAsFunction = Cast<UFunction>(Struct);
		
		const FString FunctionWorldContext =
			(StructAsFunction && StructAsFunction->HasMetaData(FBlueprintMetadata::MD_WorldContext)) ?
			StructAsFunction->GetMetaData(FBlueprintMetadata::MD_WorldContext) :
			"";
		
		if (EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsRootStruct))
		{
			OutputEditorMetadata.RootStructMetadata = MakeShared<FJsonObject>();
			
			if (const FString Description = (
					StructAsFunction ?
					ObjectTools::GetDefaultTooltipForFunction(StructAsFunction, false) :
					Struct->GetToolTipText().ToString());
				!Description.IsEmpty())
			{
				OutputEditorMetadata.RootStructMetadata->SetStringField(TEXT("description"), Description);
			}
			
			if (!FunctionWorldContext.IsEmpty())
			{
				OutputEditorMetadata.RootStructMetadata->SetStringField(TEXT("worldContext"), FunctionWorldContext);
			}
		}
		
		for (const FProperty* Property : TFieldRange<FProperty>(Struct))
		{
			const FString PropertyName = Property->GetAuthoredName();

			UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(OutputEditorMetadata.CurrentPropertyMemberPath, PropertyName, 
				!EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsRootStruct));
			
			const EVisitorStackElementFlags NewFlags = (FunctionWorldContext == PropertyName ?
				EVisitorStackElementFlags::IsFunctionWorldContextProperty : 
				EVisitorStackElementFlags::None);
			
			VisitorStack.Emplace(
				FVisitorTarget(TInPlaceType<FValidConstFProperty>(), Property), 
				NewFlags, OutputEditorMetadata.CurrentPropertyMemberPath, PropertyFilter, nullptr);
		}
	}
	
private:

	UStruct* GetFPropertyInnerStruct(const FProperty& Property, const TCHAR* PropertyPath) const
	{
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&Property))
		{
			if (const FStructProperty* InnerStructProperty = CastField<FStructProperty>(ArrayProperty->Inner))
			{
				return InnerStructProperty->Struct;
			}
		}
		else if (const FSetProperty* SetProperty = CastField<FSetProperty>(&Property) )
		{
			if (const FStructProperty *ElementStructProperty = CastField<FStructProperty>(SetProperty->ElementProp))
			{
				return ElementStructProperty->Struct;
			}
		}
		else if (const FMapProperty* MapProperty = CastField<FMapProperty>(&Property))
		{
			if (ensureMsgf(MapProperty->KeyProp->IsA<FStrProperty>(), 
				TEXT("GetFPropertyInnerStruct() - Unsupported map key type for %s. JSON-compatible map keys must be FString. Map will be skipped."), 
				PropertyPath))
			{
				if (const FStructProperty* ValueStructProperty = CastField<FStructProperty>(MapProperty->ValueProp))
				{
					return ValueStructProperty->Struct;
				}
			}
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			return StructProperty->Struct;
		}
		
		// @todo Push into FObjectProperty via struct instance?
		return nullptr;
	}
	
	FVisitorStack VisitorStack;
	FJsonSchemaEditorMetadata& OutputEditorMetadata; 
};

//
// FJsonSchemaGeneratorEditor
//

/*static*/ FJsonSchemaEditorMetadata FJsonSchemaGeneratorEditor::FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
	const FJsonSchemaPropertyFilter& PropertyFilter)
{
	FJsonSchemaEditorMetadata EditorMetadata;
	
	FJsonSchemaMetadataVisitor JsonSchemaMetadataVisitor(EditorMetadata, PropertyFilter);
	JsonSchemaMetadataVisitor.VisitRoot(
		FVisitorTarget(TInPlaceType<FValidConstFProperty>(), Property), 
		FJsonSchemaMemberPath(*Property->GetAuthoredName()),
		PropertyFilter);
	
	return EditorMetadata;
}

/*static*/ FJsonSchemaEditorMetadata FJsonSchemaGeneratorEditor::UStructToJsonSchemaMetadata(TNotNull<const UStruct*> Struct,
	const FJsonSchemaPropertyFilter& PropertyFilter)
{
	FJsonSchemaEditorMetadata EditorMetadata;
	
	FJsonSchemaMetadataVisitor JsonSchemaMetadataVisitor(EditorMetadata, PropertyFilter);
	JsonSchemaMetadataVisitor.VisitRoot(
		FVisitorTarget(TInPlaceType<FValidConstUStruct>(), Struct), 
		FJsonSchemaMemberPath(),
		PropertyFilter);
	
	return EditorMetadata;
}
