// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialExpressionEditorFunctions.h"

#if WITH_EDITOR

#include "Editor/IEditorMaterialGraphProvider.h"
#include "MaterialCompiler.h"
#include "MaterialExpressionIO.h"
#include "MaterialShared.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionGraphData.h"
#include "UObject/UnrealType.h"

FMaterialExpressionEditorFunctions::~FMaterialExpressionEditorFunctions() = default;

TArray<FProperty*> FMaterialExpressionEditorFunctions::GetPropertyInputs() const
{
	const UMaterialExpression& Expression = GetOwner();
	TArray<FProperty*> PropertyInputs;

	static FName OverridingInputPropertyMetaData("OverridingInputProperty");
	static FName ShowAsInputPinMetaData("ShowAsInputPin");
	for (TFieldIterator<FProperty> InputIt(Expression.GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
	{
		bool bCreateInput = false;
		FProperty* Property = *InputIt;
		// Don't create an expression input if the property is already associated with one explicitly declared
		bool bOverridingInputProperty = Property->HasMetaData(OverridingInputPropertyMetaData);
		// It needs to have the 'EditAnywhere' specifier
		const bool bEditAnywhere = Property->HasAnyPropertyFlags(CPF_Edit);
		// It needs to be marked with a valid pin category meta data
		const FString ShowAsInputPin = Property->GetMetaData(ShowAsInputPinMetaData);
		const bool bShowAsInputPin = ShowAsInputPin == TEXT("Primary") || ShowAsInputPin == TEXT("Advanced");

		if (!bOverridingInputProperty && bEditAnywhere && bShowAsInputPin)
		{
			// Check if the property type fits within the allowed widget types
			FFieldClass* PropertyClass = Property->GetClass();
			if (PropertyClass == FFloatProperty::StaticClass()
				|| PropertyClass == FDoubleProperty::StaticClass()
				|| PropertyClass == FIntProperty::StaticClass()
				|| PropertyClass == FUInt32Property::StaticClass()
				|| PropertyClass == FByteProperty::StaticClass()
				|| PropertyClass == FBoolProperty::StaticClass()
				)
			{
				bCreateInput = true;
			}
			else if (PropertyClass == FNameProperty::StaticClass())
			{
				if (Property->HasMetaData(TEXT("GetOptions")))
				{
					bCreateInput = true;
				}
			}
			else if (PropertyClass == FStructProperty::StaticClass())
			{
				FStructProperty* StructProperty = CastField<FStructProperty>(Property);
				UScriptStruct* Struct = StructProperty->Struct;
				if (Struct == TBaseStructure<FLinearColor>::Get()
					|| Struct == TBaseStructure<FVector4>::Get()
					|| Struct == TVariantStructure<FVector4d>::Get()
					|| Struct == TBaseStructure<FVector>::Get()
					|| Struct == TVariantStructure<FVector3f>::Get()
					|| Struct == TBaseStructure<FVector2D>::Get()
					)
				{
					bCreateInput = true;
				}
			}
		}
		if (bCreateInput)
		{
			PropertyInputs.Add(Property);
		}
	}

	return PropertyInputs;
}

TArray<FProperty*> FMaterialExpressionEditorFunctions::GetInputPinProperty(int32 PinIndex)
{
	UMaterialExpression& Expression = GetOwner();

	// Find all UPROPERTYs associated with this input pin
	TArray<FProperty*> Properties;

	// Explicit input pins are before property input pins
	TArray<FProperty*> PropertyInputs = GetPropertyInputs();

	
	if (FExpressionInput* Input = Expression.GetInput(PinIndex))
	{
		// Find the UPROPERTYs that have OverridingInputProperty meta data pointing to the expression input.
		// There can be multiple scalar entries together forming a vector parameter, e.g. DecalMipmapLevel node has FExpressionInput TextureSize <-> float ConstWidth/ConstHeight.
		static FName OverridingInputPropertyMetaData("OverridingInputProperty");
		for (TFieldIterator<FProperty> InputIt(Expression.GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
		{
			FProperty* Property = *InputIt;
			if (Property->HasMetaData(OverridingInputPropertyMetaData))
			{
				const FString& OverridingPropertyName = Property->GetMetaData(OverridingInputPropertyMetaData);
				FStructProperty* StructProp = FindFProperty<FStructProperty>(Expression.GetClass(), *OverridingPropertyName);
				if (ensure(StructProp != nullptr))
				{
					if (Input == StructProp->ContainerPtrToValuePtr<FExpressionInput>(&Expression))
					{
						Properties.Add(Property);
					}
				}
			}
		}
	}
	else
	{
		int32 NumInputs = Expression.CountInputs();
		if (PinIndex < NumInputs + PropertyInputs.Num())
		{
			FName PropertyName = PropertyInputs[PinIndex - NumInputs]->GetFName();
			for (TFieldIterator<FProperty> InputIt(Expression.GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
			{
				FProperty* Property = *InputIt;
				if (PropertyName == Property->GetFName())
				{
					Properties.Add(Property);
				}
			}
		}
	}
	return Properties;
}

UObject* FMaterialExpressionEditorFunctions::GetInputPinSubCategoryObject(int32 PinIndex)
{
	UObject* PinSubCategoryObject = nullptr;
	TArray<FProperty*> Properties = GetInputPinProperty(PinIndex);
	if (Properties.Num() > 0)
	{
		if (FByteProperty* ByteProperty = CastField<FByteProperty>(Properties[0]))
		{
			PinSubCategoryObject = ByteProperty->GetIntPropertyEnum();
		}
	}
	return PinSubCategoryObject;
}

FString FMaterialExpressionEditorFunctions::GetInputPinDefaultValue(int32 PinIndex)
{
	UMaterialExpression& Expression = GetOwner();
	TArray<FString> PropertyValues;

	// Find the UPROPERTYs for the input pin, retrieve their values.
	TArray<FProperty*> Properties = GetInputPinProperty(PinIndex);
	for (int32 i = 0; i < Properties.Num(); ++i)
	{
		// This is the UPROPERTY matching with the target input
		FProperty* Property = Properties[i];
		FString PropertyValue;
		FFieldClass* PropertyClass = Property->GetClass();
		if (PropertyClass == FFloatProperty::StaticClass())
		{
			FFloatProperty* FloatProperty = CastField<FFloatProperty>(Property);
			float Value = FloatProperty->GetPropertyValue_InContainer(&Expression);
			PropertyValue = FString::SanitizeFloat(Value);
		}
		else if (PropertyClass == FDoubleProperty::StaticClass())
		{
			FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property);
			double Value = DoubleProperty->GetPropertyValue_InContainer(&Expression);
			PropertyValue = LexToString(Value);
		}
		else if (PropertyClass == FIntProperty::StaticClass())
		{
			FIntProperty* IntProperty = CastField<FIntProperty>(Property);
			int32 Value = IntProperty->GetPropertyValue_InContainer(&Expression);
			PropertyValue = FString::FromInt(Value);
		}
		else if (PropertyClass == FUInt32Property::StaticClass())
		{
			FUInt32Property* UInt32Property = CastField<FUInt32Property>(Property);
			uint32 Value = UInt32Property->GetPropertyValue_InContainer(&Expression);
			PropertyValue = FString::FromInt((int32)Value);
		}
		else if (PropertyClass == FByteProperty::StaticClass())
		{
			FByteProperty* ByteProperty = CastField<FByteProperty>(Property);
			uint8 Value = ByteProperty->GetPropertyValue_InContainer(&Expression);
			PropertyValue = (ByteProperty->Enum ? ByteProperty->Enum->GetDisplayNameTextByValue(Value).ToString() : FString::FromInt(Value));
		}
		else if (PropertyClass == FBoolProperty::StaticClass())
		{
			FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property);
			bool Value = BoolProperty->GetPropertyValue_InContainer(&Expression);
			PropertyValue = (Value ? TEXT("true") : TEXT("false"));
		}
		else if (PropertyClass == FNameProperty::StaticClass())
		{
			FNameProperty* NameProperty = CastField<FNameProperty>(Property);
			PropertyValue = NameProperty->GetPropertyValue_InContainer(&Expression).ToString();
		}
		else if (PropertyClass == FStructProperty::StaticClass())
		{
			UScriptStruct* Struct = ((FStructProperty*)Property)->Struct;
			if (Struct == TBaseStructure<FLinearColor>::Get())
			{
				FLinearColor Value = *Property->ContainerPtrToValuePtr<FLinearColor>(&Expression);
				if (Property->HasMetaData(TEXT("HideAlphaChannel")))
				{
					// This is a 3 element vector
					PropertyValue = FString::SanitizeFloat(Value.R) + FString(",") + FString::SanitizeFloat(Value.G) + FString(",") + FString::SanitizeFloat(Value.B);
				}
				else
				{
					// This is a 4 element vector
					PropertyValue = Value.ToString();
				}
			}
			else if (Struct == TBaseStructure<FVector4>::Get())
			{
				FVector4 Value = *Property->ContainerPtrToValuePtr<FVector4>(&Expression);		
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z) + FString(",") + FString::SanitizeFloat(Value.W);
			}
			else if (Struct == TVariantStructure<FVector4d>::Get())
			{
				FVector4d Value = *Property->ContainerPtrToValuePtr<FVector4d>(&Expression);		
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z) + FString(",") + FString::SanitizeFloat(Value.W);
			}
			else if (Struct == TBaseStructure<FVector>::Get())
			{
				FVector Value = *Property->ContainerPtrToValuePtr<FVector>(&Expression);
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z);
			}
			else if (Struct == TVariantStructure<FVector3f>::Get())
			{
				FVector3f Value = *Property->ContainerPtrToValuePtr<FVector3f>(&Expression);
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z);
			}
			else if (Struct == TBaseStructure<FVector2D>::Get())
			{
				FVector2D* Value = Property->ContainerPtrToValuePtr<FVector2D>(&Expression);
				PropertyValue = Value->ToString();
			}
		}

		PropertyValues.Add(PropertyValue);
	}

	check(PropertyValues.Num() == Properties.Num());
	if (Properties.Num() == 1)
	{
		return PropertyValues[0];
	}
	else if (Properties.Num() == 2)
	{
		// Vector2 is formatted as (X=0.0, Y=0.0)
		float X = FCString::Atof(*PropertyValues[0]);
		float Y = FCString::Atof(*PropertyValues[1]);
		FVector2D Value(X, Y);
		return Value.ToString();
	}
	// Vector3/4 are formatted as numbers separated by commas
	else if (Properties.Num() == 3)
	{
		return PropertyValues[0] + TEXT(",") + PropertyValues[1] + TEXT(",") + PropertyValues[2];
	}
	else if (Properties.Num() == 4)
	{
		return PropertyValues[0] + TEXT(",") + PropertyValues[1] + TEXT(",") + PropertyValues[2] + TEXT(",") + PropertyValues[3];
	}

	return TEXT("");
}

void FMaterialExpressionEditorFunctions::RefreshNode(bool bUpdatePreview)
{
	GEditorMaterialGraphProvider->RefreshMaterialGraphNode(GetOwner().GetPartial<FMaterialExpressionGraphData>().GraphNode, bUpdatePreview);
}

void FMaterialExpressionEditorFunctions::PinDefaultValueChanged(int32 PinIndex, const FString& DefaultValue)
{
	UMaterialExpression& Expression = GetOwner();

	// Update the default value of the expression input when pin value changes
	// Find the UPROPERTYs that have OverridingInputProperty meta data pointing to the input, override their values.
	TArray<FProperty*> Properties = GetInputPinProperty(PinIndex);
	if (Properties.IsEmpty())
	{
		return;
	}

	Expression.Modify();

	TArray<FString> PropertyValues;
	if (Properties.Num() == 1)
	{
		PropertyValues.Add(DefaultValue);
	}
	else if (Properties.Num() == 2)
	{
		// Vector2 is formatted as (X=0.0, Y=0.0)
		FVector2D Value;
		Value.InitFromString(DefaultValue);
		PropertyValues.Add(FString::SanitizeFloat(Value.X));
		PropertyValues.Add(FString::SanitizeFloat(Value.Y));
	}
	else
	{
		// Vector3/4 are formatted as numbers separated by commas
		DefaultValue.ParseIntoArray(PropertyValues, TEXT(","), true);
		check(PropertyValues.Num() == Properties.Num());
	}

	for (int32 i = 0; i < Properties.Num(); ++i)
	{
		FProperty* Property = Properties[i];
		const FString& ClampMin = Property->GetMetaData(TEXT("ClampMin"));
		const FString& ClampMax = Property->GetMetaData(TEXT("ClampMax"));

		FString PropertyValue = PropertyValues[i];
		FFieldClass* PropertyClass = Property->GetClass();
		if (PropertyClass == FFloatProperty::StaticClass())
		{
			float Value = FCString::Atof(*PropertyValue);
			Value = ClampMin.Len() ? (FMath::Max<float>(FCString::Atof(*ClampMin), Value)) : Value;
			Value = ClampMax.Len() ? (FMath::Min<float>(FCString::Atof(*ClampMax), Value)) : Value;
			FFloatProperty* FloatProperty = CastField<FFloatProperty>(Property);
			FloatProperty->SetPropertyValue_InContainer(&Expression, Value);
		}
		else if (PropertyClass == FDoubleProperty::StaticClass())
		{
			double Value = FCString::Atod(*PropertyValue);
			Value = ClampMin.Len() ? (FMath::Max<double>(FCString::Atod(*ClampMin), Value)) : Value;
			Value = ClampMax.Len() ? (FMath::Min<double>(FCString::Atod(*ClampMax), Value)) : Value;
			FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property);
			DoubleProperty->SetPropertyValue_InContainer(&Expression, Value);
		}
		else if (PropertyClass == FIntProperty::StaticClass())
		{
			int32 Value = FCString::Atoi(*PropertyValue);
			Value = ClampMin.Len() ? (FMath::Max<int32>(FCString::Atoi(*ClampMin), Value)) : Value;
			Value = ClampMax.Len() ? (FMath::Min<int32>(FCString::Atoi(*ClampMax), Value)) : Value;
			FIntProperty* IntProperty = CastField<FIntProperty>(Property);
			IntProperty->SetPropertyValue_InContainer(&Expression, Value);
		}
		else if (PropertyClass == FUInt32Property::StaticClass())
		{
			int32 IntValue = FCString::Atoi(*PropertyValue);
			IntValue = ClampMin.Len() ? (FMath::Max<int32>(FCString::Atoi(*ClampMin), IntValue)) : IntValue;
			IntValue = ClampMax.Len() ? (FMath::Min<int32>(FCString::Atoi(*ClampMax), IntValue)) : IntValue;
			// Make sure the value is not negative
			uint32 Value = (uint32)FMath::Max(IntValue, 0);
			FUInt32Property* UInt32Property = CastField<FUInt32Property>(Property);
			UInt32Property->SetPropertyValue_InContainer(&Expression, Value);
		}
		else if (PropertyClass == FByteProperty::StaticClass())
		{
			FByteProperty* ByteProperty = CastField<FByteProperty>(Property);
			uint8 Value;
			UEnum* Enum = ByteProperty->GetIntPropertyEnum();
			if (Enum)
			{
				Value = (uint8)Enum->GetValueByName(FName(PropertyValue));
			}
			else
			{
				int32 IntValue = FCString::Atoi(*PropertyValue);
				IntValue = ClampMin.Len() ? (FMath::Max<int32>(FCString::Atoi(*ClampMin), IntValue)) : IntValue;
				IntValue = ClampMax.Len() ? (FMath::Min<int32>(FCString::Atoi(*ClampMax), IntValue)) : IntValue;
				// Make sure the value doesn't exceed byte limit
				Value = (uint8)FMath::Max(FMath::Min(IntValue, 255), 0);
			}
			ByteProperty->SetPropertyValue_InContainer(&Expression, Value);
		}
		else if (PropertyClass == FBoolProperty::StaticClass())
		{
			bool Value = FCString::ToBool(*PropertyValue);
			FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property);
			BoolProperty->SetPropertyValue_InContainer(&Expression, Value);
		}
		else if (PropertyClass == FNameProperty::StaticClass())
		{
			FNameProperty* NameProperty = CastField<FNameProperty>(Property);
			NameProperty->SetPropertyValue_InContainer(&Expression, FName(*PropertyValue));
		}
		else if (PropertyClass == FStructProperty::StaticClass())
		{
			UScriptStruct* Struct = ((FStructProperty*)Property)->Struct;
			if (Struct == TBaseStructure<FLinearColor>::Get())
			{
				FLinearColor* ColorProperty = Property->ContainerPtrToValuePtr<FLinearColor>(&Expression);
				if (Property->HasMetaData(TEXT("HideAlphaChannel")))
				{
					// This is a 3 element vector
					TArray<FString> Elements;
					PropertyValue.ParseIntoArray(Elements, TEXT(","), true);
					check(Elements.Num() == 3);
					ColorProperty->R = FCString::Atof(*Elements[0]);
					ColorProperty->G = FCString::Atof(*Elements[1]);
					ColorProperty->B = FCString::Atof(*Elements[2]);
				}
				else
				{
					// This is a 4 element vector
					ColorProperty->InitFromString(PropertyValue);
				}
			}
			else if (Struct == TBaseStructure<FVector4>::Get())
			{
				TArray<FString> Elements;
				PropertyValue.ParseIntoArray(Elements, TEXT(","), true);
				check(Elements.Num() == 4);
				FVector4* Value = Property->ContainerPtrToValuePtr<FVector4>(&Expression);
				Value->X = FCString::Atod(*Elements[0]);
				Value->Y = FCString::Atod(*Elements[1]);
				Value->Z = FCString::Atod(*Elements[2]);
				Value->W = FCString::Atod(*Elements[3]);
			}
			else if (Struct == TVariantStructure<FVector4d>::Get())
			{
				TArray<FString> Elements;
				PropertyValue.ParseIntoArray(Elements, TEXT(","), true);
				check(Elements.Num() == 4);
				FVector4d* Value = Property->ContainerPtrToValuePtr<FVector4d>(&Expression);
				Value->X = FCString::Atod(*Elements[0]);
				Value->Y = FCString::Atod(*Elements[1]);
				Value->Z = FCString::Atod(*Elements[2]);
				Value->W = FCString::Atod(*Elements[3]);
			}
			else if (Struct == TBaseStructure<FVector>::Get())
			{
				TArray<FString> Elements;
				PropertyValue.ParseIntoArray(Elements, TEXT(","), true);
				check(Elements.Num() == 3);
				FVector* Value = Property->ContainerPtrToValuePtr<FVector>(&Expression);
				Value->X = FCString::Atod(*Elements[0]);
				Value->Y = FCString::Atod(*Elements[1]);
				Value->Z = FCString::Atod(*Elements[2]);
			}
			else if (Struct == TVariantStructure<FVector3f>::Get())
			{
				TArray<FString> Elements;
				PropertyValue.ParseIntoArray(Elements, TEXT(","), true);
				check(Elements.Num() == 3);
				FVector3f* Value = Property->ContainerPtrToValuePtr<FVector3f>(&Expression);
				Value->X = FCString::Atof(*Elements[0]);
				Value->Y = FCString::Atof(*Elements[1]);
				Value->Z = FCString::Atof(*Elements[2]);
			}
			else if (Struct == TBaseStructure<FVector2D>::Get())
			{
				FVector2D* Value = Property->ContainerPtrToValuePtr<FVector2D>(&Expression);
				Value->InitFromString(PropertyValue);
			}
		}

		FPropertyChangedEvent Event(Property);
		Expression.PostEditChangeProperty(Event);
	}

	RefreshNode();
}

void FMaterialExpressionEditorFunctions::ForcePropertyValueChanged(FProperty* Property, bool bUpdatePreview)
{
	UMaterialExpression& Expression = GetOwner();
	Expression.Modify();

	FPropertyChangedEvent Event(Property);
	Expression.PostEditChangeProperty(Event);

	RefreshNode(bUpdatePreview);
}

int32 FMaterialExpressionEditorFunctions::GetHeight() const
{
	return FMath::Max(ME_CAPTION_HEIGHT + (GetOwner().Outputs.Num() * ME_STD_TAB_HEIGHT),ME_CAPTION_HEIGHT+ME_STD_THUMBNAIL_SZ+(ME_STD_BORDER*2));
}

namespace UE::Materials
{

int32 CompilerError(const UMaterialExpression& Expression, FMaterialCompiler* Compiler, const TCHAR* pcMessage)
{
	TArray<FString> Captions;
	Expression.GetCaption(Captions);
	// Goes through Errorf rather than Error so that the message is capped at Errorf's 2048-character buffer, the same as
	// the errors expressions report through Errorf directly.
	return Compiler->Errorf(TEXT("%s> %s"), Expression.Desc.Len() > 0 ? *Expression.Desc : *Captions[0], pcMessage);
}

} // namespace UE::Materials

#endif // WITH_EDITOR
