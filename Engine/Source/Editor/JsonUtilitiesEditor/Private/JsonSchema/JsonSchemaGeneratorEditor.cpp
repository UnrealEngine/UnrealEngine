// Copyright Epic Games, Inc. All Rights Reserved. 

#include "JsonSchema/JsonSchemaGeneratorEditor.h"

#include "UObject/UnrealType.h"
#include "EdGraphSchema_K2.h"
#include "ObjectTools.h"
#include "JsonSchema/JsonSchemaVisitorStack.h"
#include "JsonSchema/JsonSchemaGenerator.h"

using namespace UE::JsonSchema;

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
			FString ParameterDefault;
			UEdGraphSchema_K2::FindFunctionParameterDefaultValue(PropertyOwnerFunction, Property, ParameterDefault);
			if (!ParameterDefault.IsEmpty())
			{
				if (Property->IsA<FNumericProperty>())
				{
					// Convert default string to double, ints will end up being rounded in the JSON.
					PropertyMetadata->SetNumberField(TEXT("default"), FCString::Atod(*ParameterDefault));
				}
				else if (Property->IsA<FBoolProperty>())
				{
					// Default string will be either 'true' or 'false' only.
					PropertyMetadata->SetBoolField(TEXT("default"), ParameterDefault.Equals("true"));
				}
				else
				{
					// Default string works for both strings and enums.
					PropertyMetadata->SetStringField(TEXT("default"), ParameterDefault);
				}
			}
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
