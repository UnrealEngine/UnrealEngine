// Copyright Epic Games, Inc. All Rights Reserved. 

#include "JsonSchema/JsonSchemaGeneratorEditor.h"

#include "UObject/UnrealType.h"
#include "EdGraphSchema_K2.h"
#include "ObjectTools.h"

#include "JsonSchema/JsonSchemaGenerator.h"

//
// Internal FJsonSchemaMetadataVisitor
//

class FJsonSchemaMetadataVisitor
{
public:

	explicit FJsonSchemaMetadataVisitor(
			FJsonSchemaEditorMetadata& InEditorMetadata,
			const FJsonSchemaPropertyFilter& InPropertyFilter = FJsonSchemaPropertyFilter()) :
		EditorMetadata(InEditorMetadata),
		PropertyFilter(InPropertyFilter)
	{
	}
	
	void VisitFProperty(TNotNull<const FProperty*> Property,
		const bool bIsPropertyFunctionWorldContext = false)
	{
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

		if (PropertyOwnerFunction)
		{
			FString ParameterDefault;
			UEdGraphSchema_K2::FindFunctionParameterDefaultValue(PropertyOwnerFunction, Property, ParameterDefault);
			if (!ParameterDefault.IsEmpty())
			{
				PropertyMetadata->SetStringField(TEXT("defaultValue"), ParameterDefault);
			}
		}

		if (PropertyOwnerFunction && bIsPropertyFunctionWorldContext)
		{
			PropertyMetadata->SetBoolField(TEXT("isWorldContext"), true);
		}
		
		if (PropertyMetadata->Values.Num())
		{
			EditorMetadata.SetPropertyMetadataForCurrentPropertyMemberPath(PropertyMetadata);
		}

		// Recurse into inner properties
		if (const UStruct* InnerStruct = GetFPropertyInnerStruct(*Property, *EditorMetadata.CurrentPropertyMemberPath))
		{
			// See all NOTE_JSON_SCHEMA_CHECK_FLAGS_NO_PARMS.
			TGuardValue CheckFlagsGuard(PropertyFilter.CheckFlags, PropertyFilter.CheckFlags & ~CPF_ParmFlags);

			UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(EditorMetadata.CurrentPropertyMemberPath, FJsonSchemaMemberPath::Delimiter, false);
			
			VisitUStruct(InnerStruct, false);
		}
	}
	
	void VisitUStruct(const TNotNull<const UStruct*> Struct, const bool bIsRootStruct)
	{
		const UFunction* StructAsFunction = Cast<UFunction>(Struct);
		
		const FString FunctionWorldContext =
			(StructAsFunction && StructAsFunction->HasMetaData(FBlueprintMetadata::MD_WorldContext)) ?
			StructAsFunction->GetMetaData(FBlueprintMetadata::MD_WorldContext) :
			"";
		
		if (bIsRootStruct)
		{
			EditorMetadata.RootStructMetadata = MakeShared<FJsonObject>();
			
			if (const FString Description = (
					StructAsFunction ?
					ObjectTools::GetDefaultTooltipForFunction(StructAsFunction, false) :
					Struct->GetToolTipText().ToString());
				!Description.IsEmpty())
			{
				EditorMetadata.RootStructMetadata->SetStringField(TEXT("description"), Description);
			}
			
			if (!FunctionWorldContext.IsEmpty())
			{
				EditorMetadata.RootStructMetadata->SetStringField(TEXT("worldContext"), FunctionWorldContext);
			}
		}
		
		for (const FProperty* Property : TFieldRange<FProperty>(Struct))
		{
			const FString PropertyName = Property->GetAuthoredName();

			UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(EditorMetadata.CurrentPropertyMemberPath, PropertyName, false);
			
			const bool bIsPropertyFunctionWorldContext = (FunctionWorldContext == PropertyName);
			
			VisitFProperty(Property,	bIsPropertyFunctionWorldContext);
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

	FJsonSchemaEditorMetadata& EditorMetadata; 
	
	FJsonSchemaPropertyFilter PropertyFilter;
};

//
// FJsonSchemaGeneratorEditor
//

/*static*/ void FJsonSchemaGeneratorEditor::FPropertyToJsonSchemaMetadata(TNotNull<const FProperty*> Property,
	FJsonSchemaEditorMetadata& OutEditorMetadata,
	const FJsonSchemaPropertyFilter& PropertyFilter)
{
	UE_JSON_SCHEMA_SCOPED_MEMBER_PATH_PUSH(OutEditorMetadata.CurrentPropertyMemberPath, Property->GetAuthoredName(), false);

	FJsonSchemaMetadataVisitor JsonSchemaMetadataVisitor(OutEditorMetadata, PropertyFilter);
	JsonSchemaMetadataVisitor.VisitFProperty(Property);
}

/*static*/ void FJsonSchemaGeneratorEditor::UStructToJsonSchemaMetadata(TNotNull<const UStruct*> Struct,
	FJsonSchemaEditorMetadata& OutEditorMetadata,
	const FJsonSchemaPropertyFilter& PropertyFilter)
{
	FJsonSchemaMetadataVisitor JsonSchemaMetadataVisitor(OutEditorMetadata, PropertyFilter);
	JsonSchemaMetadataVisitor.VisitUStruct(Struct, true);
}
