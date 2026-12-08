// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MaterialExpression.cpp: The material expression base class, its comment and reroute base subclasses, and helpers.
=============================================================================*/

#include "Materials/MaterialExpression.h"

#include "Editor/IEditorMaterialGraphProvider.h"
#include "MaterialCompiler.h"
#include "MaterialExpressionSettings.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialCookDeterminism.h"
#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionParameter.h"
#include "Materials/MaterialExpressionRerouteBase.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialSharedBuild.h"
#include "Materials/SubstrateTranslatorDataInterface.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "UObject/Package.h"
#include "UObject/RenderingObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"

#if WITH_EDITOR
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialExpression)

#define LOCTEXT_NAMESPACE "MaterialExpression"

#if WITH_EDITOR
IEditorMaterialGraphProvider* GEditorMaterialGraphProvider = nullptr;
#endif

/** Parses a string into multiple lines, for use with tooltips. */
void ConvertToMultilineToolTip(const FString& InToolTip, const int32 TargetLineLength, TArray<FString>& OutToolTip)
{
	OutToolTip.Empty(1);
	TArray<FString> SourceLines;
	InToolTip.ParseIntoArrayLines(SourceLines, /*InCullEmpty = */false);

	for (const FString& SourceLine : SourceLines)
	{
		const int32 Len = SourceLine.Len();
		if (Len == 0)
		{
			OutToolTip.Add(SourceLine);
			continue;
		}

		int32 LineStart = 0;
		while (LineStart < Len)
		{
			int32 LineEnd = LineStart + TargetLineLength;
			if (LineEnd < Len)
			{
				// Extend to the next space (inclusive), or the end of the string
				while (LineEnd < Len && SourceLine[LineEnd] != TCHAR(' '))
				{
					++LineEnd;
				}
				if (LineEnd < Len)
				{
					++LineEnd;
				}
			}
			LineEnd = FMath::Min(LineEnd, Len);

			OutToolTip.Add(SourceLine.Mid(LineStart, LineEnd - LineStart));
			LineStart = LineEnd;
		}
	}
}

void GetMaterialValueTypeDescriptions(const uint32 MaterialValueType, TArray<FText>& OutDescriptions)
{
	return GetMaterialValueTypeDescriptions(static_cast<EMaterialValueType>(MaterialValueType), OutDescriptions);
}

void GetMaterialValueTypeDescriptions(const EMaterialValueType MaterialValueType, TArray<FText>& OutDescriptions)
{
	// Get exact float type if possible
	EMaterialValueType MaskedFloatType = static_cast<EMaterialValueType>(MaterialValueType & MCT_Float);
	if (MaskedFloatType)
	{
		switch (MaskedFloatType)
		{
			case MCT_Float:
			case MCT_Float1: OutDescriptions.Add(LOCTEXT("Float", "Float")); break;
			case MCT_Float2: OutDescriptions.Add(LOCTEXT("Float2", "Float 2")); break;
			case MCT_Float3: OutDescriptions.Add(LOCTEXT("Float3", "Float 3")); break;
			case MCT_Float4: OutDescriptions.Add(LOCTEXT("Float4", "Float 4")); break;
			default: break;
		}
	}

	// Get exact int type if possible
	EMaterialValueType MaskedUIntType = static_cast<EMaterialValueType>(MaterialValueType & MCT_UInt);
	if (MaskedUIntType)
	{
		switch (MaskedUIntType)
		{
			case MCT_UInt:
			case MCT_UInt1: OutDescriptions.Add(LOCTEXT("UInt", "UInt")); break;
			case MCT_UInt2: OutDescriptions.Add(LOCTEXT("UInt2", "UInt 2")); break;
			case MCT_UInt3: OutDescriptions.Add(LOCTEXT("UInt3", "UInt 3")); break;
			case MCT_UInt4: OutDescriptions.Add(LOCTEXT("UInt4", "UInt 4")); break;
			default: break;
		}
	}
	// Get exact texture type if possible
	EMaterialValueType MaskedTextureType = static_cast<EMaterialValueType>(MaterialValueType & MCT_Texture);
	if (MaskedTextureType)
	{
		switch (MaskedTextureType)
		{
			case MCT_Texture2D:
				OutDescriptions.Add(LOCTEXT("Texture2D", "Texture 2D"));
				break;
			case MCT_TextureCube:
				OutDescriptions.Add(LOCTEXT("TextureCube", "Texture Cube"));
				break;
			case MCT_Texture2DArray:
				OutDescriptions.Add(LOCTEXT("Texture2DArray", "Texture 2D Array"));
				break;
			case MCT_TextureCubeArray:
				OutDescriptions.Add(LOCTEXT("TextureCubeArray", "Texture Cube Array"));
				break;
			case MCT_VolumeTexture:
				OutDescriptions.Add(LOCTEXT("VolumeTexture", "Volume Texture"));
				break;
			case MCT_Texture:
				OutDescriptions.Add(LOCTEXT("Texture", "Texture"));
				break;
			default:
				break;
		}
	}

	if (MaterialValueType & MCT_StaticBool)
		OutDescriptions.Add(LOCTEXT("StaticBool", "Bool"));
	if (MaterialValueType & MCT_Bool)
		OutDescriptions.Add(LOCTEXT("Bool", "Bool"));
	if (MaterialValueType & MCT_MaterialAttributes)
		OutDescriptions.Add(LOCTEXT("MaterialAttributes", "Material Attributes"));
	if (MaterialValueType & MCT_ShadingModel)
		OutDescriptions.Add(LOCTEXT("ShadingModel", "Shading Model"));
	if (MaterialValueType & MCT_Substrate)
		OutDescriptions.Add(LOCTEXT("Substrate", "Substrate Material"));
	if (MaterialValueType & MCT_ToonProfileId)
		OutDescriptions.Add(LOCTEXT("ToonProfileId", "Toon Profile Id"));
	if (MaterialValueType & MCT_TextureCollection)
		OutDescriptions.Add(LOCTEXT("TextureCollection", "Texture Collection"));
	if (MaterialValueType & MCT_Unknown)
		OutDescriptions.Add(LOCTEXT("Unknown", "Unknown"));
}

bool CanConnectMaterialValueTypes(const uint32 InputType, const uint32 OutputType)
{
	return CanConnectMaterialValueTypes(static_cast<EMaterialValueType>(InputType), static_cast<EMaterialValueType>(OutputType));
}

bool CanConnectMaterialValueTypes(const EMaterialValueType InputType, const EMaterialValueType OutputType)
{
	if ((InputType & MCT_Execution) || (OutputType & MCT_Execution))
	{
		// exec pins can only connect to other exec pins
		return InputType == OutputType;
	}

	if (InputType & MCT_Unknown)
	{
		// can plug anything into unknown inputs
		return true;
	}
	if (OutputType & MCT_Unknown)
	{
		// TODO: Decide whether these should connect to everything
		// Usually means that inputs haven't been connected yet so makes workflow easier
		return true;
	}
	if (InputType & OutputType)
	{
		return true;
	}
	// Need to do more checks here to see whether types can be cast
	// just check if both are float for now
	if ((InputType & MCT_Numeric) && (OutputType & MCT_Numeric))
	{
		return true;
	}
	if (InputType == MCT_Bool && OutputType == MCT_StaticBool)
	{
		// StaticBool is allowed to connect to Bool (but not the other way around)
		return true;
	}
	return false;
}

void FMaterialExpressionCollection::AddExpression(UMaterialExpression* InExpression)
{
	Expressions.AddUnique(InExpression);
}

void FMaterialExpressionCollection::RemoveExpression(UMaterialExpression* InExpression)
{
	Expressions.Remove(InExpression);
}

void FMaterialExpressionCollection::AddComment(UMaterialExpressionComment* InExpression)
{
	EditorComments.AddUnique(InExpression);
}

void FMaterialExpressionCollection::RemoveComment(UMaterialExpressionComment* InExpression)
{
	EditorComments.Remove(InExpression);
}

void FMaterialExpressionCollection::Empty()
{
	Expressions.Empty();
	EditorComments.Empty();
}

UMaterialExpression::UMaterialExpression(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
#if WITH_EDITORONLY_DATA
	, GraphNode(nullptr)
	, SubgraphExpression(nullptr)
#endif // WITH_EDITORONLY_DATA
{
#if WITH_EDITORONLY_DATA
	Outputs.Add(FExpressionOutput(TEXT("")));

	bShowInputs = true;
	bShowOutputs = true;
	bCollapsed = true;
	bShowMaskColorsOnPin = true;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	// Iterate over the properties of derived expression struct, searching for properties of type FExpressionInput, and add them to the list of cached inputs.
	for (TFieldIterator<FStructProperty> InputIt(GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
	{
		FStructProperty* StructProp = *InputIt;
		if (StructProp->Struct->GetFName() == NAME_ExpressionInput)
		{
			for (int32 ArrayIndex = 0; ArrayIndex < StructProp->ArrayDim; ArrayIndex++)
			{
				CachedInputs.Add(StructProp->ContainerPtrToValuePtr<FExpressionInput>(this, ArrayIndex));
			}
		}
	}
	CachedInputs.Shrink();

	// Initialize the input names from GetInputName())
	for (FExpressionInputIterator It{ this }; It; ++It)
	{
		It.Input->InputName = GetInputName(It.Index);
	}

	#endif
}

UObject* UMaterialExpression::GetAssetOwner() const
{
	return Function ? (UObject*)Function : (UObject*)Material;
}

FString UMaterialExpression::GetAssetPathName() const
{
	UObject* Asset = GetAssetOwner();
	return Asset ? Asset->GetPathName() : FString();
}

#if WITH_EDITOR

int32 UMaterialExpression::Compile(class FMaterialCompiler* Compiler, int32 OutputIndex)
{
	if (GetClass()->HasMetaData("NewMaterialTranslator"))
	{
		Compiler->Errorf(TEXT("Unsupported expression '%s'."), *GetName());
	}
	return INDEX_NONE;
}

EMaterialValueType UMaterialExpression::GetCompositeOutput(int32 OutputIndex)
{
	// Material attributes need to be tested first to work when plugged in main root node (to not return MCT_Substrate when Substrate mateiral is fed)
	if (IsResultMaterialAttributes(OutputIndex, {}))
	{
		return MCT_MaterialAttributes;
	}

	if (IsResultSubstrateMaterial(OutputIndex, {}))
	{
		return MCT_Substrate;
	}

	return MCT_Unknown;
}
#endif // WITH_EDITOR

void UMaterialExpression::Serialize(FStructuredArchive::FRecord Record)
{
	SCOPED_LOADTIMER(UMaterialExpression_Serialize);
	Super::Serialize(Record);

	FArchive& Archive = Record.GetUnderlyingArchive();

	Archive.UsingCustomVersion(FRenderingObjectVersion::GUID);
	Archive.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);

#if WITH_EDITORONLY_DATA
	const FPackageFileVersion UEVer = Archive.UEVer();
	const int32 RenderVer = Archive.CustomVer(FRenderingObjectVersion::GUID);
	const int32 UE5Ver = Archive.CustomVer(FUE5MainStreamObjectVersion::GUID);

	for (FExpressionInputIterator It{ this }; It; ++It)
	{
		DoMaterialAttributeReorder(It.Input, UEVer, RenderVer, UE5Ver);
	}
#endif // WITH_EDITORONLY_DATA
}

void UMaterialExpression::PostInitProperties()
{
	Super::PostInitProperties();

	if (!IsTemplate())
	{
		UpdateParameterGuid(false, false);
	
		UpdateMaterialExpressionGuid(false, false);
	}
}

void UMaterialExpression::PostLoad()
{
	SCOPED_LOADTIMER(UMaterialExpression_PostLoad);
	Super::PostLoad();

	if (!Material && GetOuter()->IsA(UMaterial::StaticClass()))
	{
		Material = CastChecked<UMaterial>(GetOuter());
	}

	if (!Function && GetOuter()->IsA(UMaterialFunction::StaticClass()))
	{
		Function = CastChecked<UMaterialFunction>(GetOuter());
	}

	UpdateParameterGuid(false, false);
	
	UpdateMaterialExpressionGuid(false, false);
}

void UMaterialExpression::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	// We do not force a guid regen here because this function is used when the Material Editor makes a copy of a material to edit.
	// If we forced a GUID regen, it would cause all of the guids for a material to change everytime a material was edited.
	UpdateParameterGuid(false, true);
	UpdateMaterialExpressionGuid(false, true);
}

#if WITH_EDITOR

TArray<FProperty*> UMaterialExpression::GetInputPinProperty(int32 PinIndex)
{
	// Find all UPROPERTYs associated with this input pin
	TArray<FProperty*> Properties;

	// Explicit input pins are before property input pins
	TArray<FProperty*> PropertyInputs = GetPropertyInputs();

	
	if (FExpressionInput* Input = GetInput(PinIndex))
	{
		// Find the UPROPERTYs that have OverridingInputProperty meta data pointing to the expression input.
		// There can be multiple scalar entries together forming a vector parameter, e.g. DecalMipmapLevel node has FExpressionInput TextureSize <-> float ConstWidth/ConstHeight.
		static FName OverridingInputPropertyMetaData("OverridingInputProperty");
		for (TFieldIterator<FProperty> InputIt(GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
		{
			FProperty* Property = *InputIt;
			if (Property->HasMetaData(OverridingInputPropertyMetaData))
			{
				const FString& OverridingPropertyName = Property->GetMetaData(OverridingInputPropertyMetaData);
				FStructProperty* StructProp = FindFProperty<FStructProperty>(GetClass(), *OverridingPropertyName);
				if (ensure(StructProp != nullptr))
				{
					if (Input == StructProp->ContainerPtrToValuePtr<FExpressionInput>(this))
					{
						Properties.Add(Property);
					}
				}
			}
		}
	}
	else
	{
		int32 NumInputs = CountInputs();
		if (PinIndex < NumInputs + PropertyInputs.Num())
		{
			FName PropertyName = PropertyInputs[PinIndex - NumInputs]->GetFName();
			for (TFieldIterator<FProperty> InputIt(GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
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

FName UMaterialExpression::GetInputPinSubCategory(int32 PinIndex)
{
	EMaterialGraphPinSubCategory PinSubCategory = EMaterialGraphPinSubCategory::None;

	// Find the UPROPERTY associated with the pin
	TArray<FProperty*> Properties = GetInputPinProperty(PinIndex);
	if (Properties.Num() == 1)
	{
		// This is the UPROPERTY matching with the target input
		FProperty* Property = Properties[0];
		FFieldClass* PropertyClass = Property->GetClass();
		if (PropertyClass == FFloatProperty::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Red;
		}
		else if (PropertyClass == FDoubleProperty::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Red;
		}
		else if (PropertyClass == FIntProperty::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Int;
		}
		else if (PropertyClass == FUInt32Property::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Int;
		}
		else if (PropertyClass == FByteProperty::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Byte;
		}
		else if (PropertyClass == FBoolProperty::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Bool;
		}
		else if (PropertyClass == FNameProperty::StaticClass())
		{
			PinSubCategory = EMaterialGraphPinSubCategory::Name;
		}
		else if (PropertyClass == FStructProperty::StaticClass())
		{
			UScriptStruct* Struct = CastField<FStructProperty>(Property)->Struct;
			if (Struct == TBaseStructure<FLinearColor>::Get())
			{
				PinSubCategory = Property->HasMetaData(TEXT("HideAlphaChannel")) ? EMaterialGraphPinSubCategory::RGB : EMaterialGraphPinSubCategory::RGBA;
			}
			else if (Struct == TBaseStructure<FVector4>::Get() || Struct == TVariantStructure<FVector4d>::Get())
			{
				PinSubCategory = EMaterialGraphPinSubCategory::Vector4;
			}
			else if (Struct == TBaseStructure<FVector>::Get() || Struct == TVariantStructure<FVector3f>::Get())
			{
				PinSubCategory = EMaterialGraphPinSubCategory::RGB;
			}
			else if (Struct == TBaseStructure<FVector2D>::Get())
			{
				PinSubCategory = EMaterialGraphPinSubCategory::RG;
			}
		}
	}
	// There can be multiple scalar entries together forming a vector2/3/4.
	else if (Properties.Num() == 2)
	{
		PinSubCategory = EMaterialGraphPinSubCategory::RG;
	}
	else if (Properties.Num() == 3)
	{
		PinSubCategory = EMaterialGraphPinSubCategory::RGB;
	}
	else if (Properties.Num() == 4)
	{
		PinSubCategory = EMaterialGraphPinSubCategory::Vector4;
	}

	return GEditorMaterialGraphProvider->GetPinSubCategory(PinSubCategory);
}

UObject* UMaterialExpression::GetInputPinSubCategoryObject(int32 PinIndex)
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

void UMaterialExpression::PinDefaultValueChanged(int32 PinIndex, const FString& DefaultValue)
{
	// Update the default value of the expression input when pin value changes
	// Find the UPROPERTYs that have OverridingInputProperty meta data pointing to the input, override their values.
	TArray<FProperty*> Properties = GetInputPinProperty(PinIndex);
	if (Properties.IsEmpty())
	{
		return;
	}

	Modify();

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
			FloatProperty->SetPropertyValue_InContainer(this, Value);
		}
		else if (PropertyClass == FDoubleProperty::StaticClass())
		{
			double Value = FCString::Atod(*PropertyValue);
			Value = ClampMin.Len() ? (FMath::Max<double>(FCString::Atod(*ClampMin), Value)) : Value;
			Value = ClampMax.Len() ? (FMath::Min<double>(FCString::Atod(*ClampMax), Value)) : Value;
			FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property);
			DoubleProperty->SetPropertyValue_InContainer(this, Value);
		}
		else if (PropertyClass == FIntProperty::StaticClass())
		{
			int32 Value = FCString::Atoi(*PropertyValue);
			Value = ClampMin.Len() ? (FMath::Max<int32>(FCString::Atoi(*ClampMin), Value)) : Value;
			Value = ClampMax.Len() ? (FMath::Min<int32>(FCString::Atoi(*ClampMax), Value)) : Value;
			FIntProperty* IntProperty = CastField<FIntProperty>(Property);
			IntProperty->SetPropertyValue_InContainer(this, Value);
		}
		else if (PropertyClass == FUInt32Property::StaticClass())
		{
			int32 IntValue = FCString::Atoi(*PropertyValue);
			IntValue = ClampMin.Len() ? (FMath::Max<int32>(FCString::Atoi(*ClampMin), IntValue)) : IntValue;
			IntValue = ClampMax.Len() ? (FMath::Min<int32>(FCString::Atoi(*ClampMax), IntValue)) : IntValue;
			// Make sure the value is not negative
			uint32 Value = (uint32)FMath::Max(IntValue, 0);
			FUInt32Property* UInt32Property = CastField<FUInt32Property>(Property);
			UInt32Property->SetPropertyValue_InContainer(this, Value);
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
			ByteProperty->SetPropertyValue_InContainer(this, Value);
		}
		else if (PropertyClass == FBoolProperty::StaticClass())
		{
			bool Value = FCString::ToBool(*PropertyValue);
			FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property);
			BoolProperty->SetPropertyValue_InContainer(this, Value);
		}
		else if (PropertyClass == FNameProperty::StaticClass())
		{
			FNameProperty* NameProperty = CastField<FNameProperty>(Property);
			NameProperty->SetPropertyValue_InContainer(this, FName(*PropertyValue));
		}
		else if (PropertyClass == FStructProperty::StaticClass())
		{
			UScriptStruct* Struct = ((FStructProperty*)Property)->Struct;
			if (Struct == TBaseStructure<FLinearColor>::Get())
			{
				FLinearColor* ColorProperty = Property->ContainerPtrToValuePtr<FLinearColor>(this);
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
				FVector4* Value = Property->ContainerPtrToValuePtr<FVector4>(this);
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
				FVector4d* Value = Property->ContainerPtrToValuePtr<FVector4d>(this);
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
				FVector* Value = Property->ContainerPtrToValuePtr<FVector>(this);
				Value->X = FCString::Atod(*Elements[0]);
				Value->Y = FCString::Atod(*Elements[1]);
				Value->Z = FCString::Atod(*Elements[2]);
			}
			else if (Struct == TVariantStructure<FVector3f>::Get())
			{
				TArray<FString> Elements;
				PropertyValue.ParseIntoArray(Elements, TEXT(","), true);
				check(Elements.Num() == 3);
				FVector3f* Value = Property->ContainerPtrToValuePtr<FVector3f>(this);
				Value->X = FCString::Atof(*Elements[0]);
				Value->Y = FCString::Atof(*Elements[1]);
				Value->Z = FCString::Atof(*Elements[2]);
			}
			else if (Struct == TBaseStructure<FVector2D>::Get())
			{
				FVector2D* Value = Property->ContainerPtrToValuePtr<FVector2D>(this);
				Value->InitFromString(PropertyValue);
			}
		}

		FPropertyChangedEvent Event(Property);
		PostEditChangeProperty(Event);
	}

	RefreshNode();
}

void UMaterialExpression::ForcePropertyValueChanged(FProperty* Property, bool bUpdatePreview)
{
	Modify();

	FPropertyChangedEvent Event(Property);
	PostEditChangeProperty(Event);

	RefreshNode(bUpdatePreview);
}

void UMaterialExpression::RefreshNode(bool bUpdatePreview)
{
	GEditorMaterialGraphProvider->RefreshMaterialGraphNode(GraphNode, bUpdatePreview);
}

FString UMaterialExpression::GetInputPinDefaultValue(int32 PinIndex)
{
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
			float Value = FloatProperty->GetPropertyValue_InContainer(this);
			PropertyValue = FString::SanitizeFloat(Value);
		}
		else if (PropertyClass == FDoubleProperty::StaticClass())
		{
			FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property);
			double Value = DoubleProperty->GetPropertyValue_InContainer(this);
			PropertyValue = LexToString(Value);
		}
		else if (PropertyClass == FIntProperty::StaticClass())
		{
			FIntProperty* IntProperty = CastField<FIntProperty>(Property);
			int32 Value = IntProperty->GetPropertyValue_InContainer(this);
			PropertyValue = FString::FromInt(Value);
		}
		else if (PropertyClass == FUInt32Property::StaticClass())
		{
			FUInt32Property* UInt32Property = CastField<FUInt32Property>(Property);
			uint32 Value = UInt32Property->GetPropertyValue_InContainer(this);
			PropertyValue = FString::FromInt((int32)Value);
		}
		else if (PropertyClass == FByteProperty::StaticClass())
		{
			FByteProperty* ByteProperty = CastField<FByteProperty>(Property);
			uint8 Value = ByteProperty->GetPropertyValue_InContainer(this);
			PropertyValue = (ByteProperty->Enum ? ByteProperty->Enum->GetDisplayNameTextByValue(Value).ToString() : FString::FromInt(Value));
		}
		else if (PropertyClass == FBoolProperty::StaticClass())
		{
			FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property);
			bool Value = BoolProperty->GetPropertyValue_InContainer(this);
			PropertyValue = (Value ? TEXT("true") : TEXT("false"));
		}
		else if (PropertyClass == FNameProperty::StaticClass())
		{
			FNameProperty* NameProperty = CastField<FNameProperty>(Property);
			PropertyValue = NameProperty->GetPropertyValue_InContainer(this).ToString();
		}
		else if (PropertyClass == FStructProperty::StaticClass())
		{
			UScriptStruct* Struct = ((FStructProperty*)Property)->Struct;
			if (Struct == TBaseStructure<FLinearColor>::Get())
			{
				FLinearColor Value = *Property->ContainerPtrToValuePtr<FLinearColor>(this);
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
				FVector4 Value = *Property->ContainerPtrToValuePtr<FVector4>(this);		
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z) + FString(",") + FString::SanitizeFloat(Value.W);
			}
			else if (Struct == TVariantStructure<FVector4d>::Get())
			{
				FVector4d Value = *Property->ContainerPtrToValuePtr<FVector4d>(this);		
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z) + FString(",") + FString::SanitizeFloat(Value.W);
			}
			else if (Struct == TBaseStructure<FVector>::Get())
			{
				FVector Value = *Property->ContainerPtrToValuePtr<FVector>(this);
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z);
			}
			else if (Struct == TVariantStructure<FVector3f>::Get())
			{
				FVector3f Value = *Property->ContainerPtrToValuePtr<FVector3f>(this);
				PropertyValue = FString::SanitizeFloat(Value.X) + FString(",") + FString::SanitizeFloat(Value.Y) + FString(",") + FString::SanitizeFloat(Value.Z);
			}
			else if (Struct == TBaseStructure<FVector2D>::Get())
			{
				FVector2D* Value = Property->ContainerPtrToValuePtr<FVector2D>(this);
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

TArray<FProperty*> UMaterialExpression::GetPropertyInputs() const
{
	TArray<FProperty*> PropertyInputs;

	static FName OverridingInputPropertyMetaData("OverridingInputProperty");
	static FName ShowAsInputPinMetaData("ShowAsInputPin");
	for (TFieldIterator<FProperty> InputIt(GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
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

void UMaterialExpression::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (!GIsImportingT3D && !GIsTransacting && PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive )
	{
		FPropertyChangedEvent SubPropertyChangedEvent(nullptr, PropertyChangedEvent.ChangeType);

		// Don't recompile the outer material if we are in the middle of a transaction or interactively changing properties
		// as there may be many expressions in the transaction buffer and we would just be recompiling over and over again.
		if (Material && !(Material->bIsPreviewMaterial || Material->bIsFunctionPreviewMaterial))
		{
			Material->PreEditChange(nullptr);
			Material->PostEditChangeProperty(SubPropertyChangedEvent);
		}
		else if (Function)
		{
			Function->PreEditChange(nullptr);
			Function->PostEditChangeProperty(SubPropertyChangedEvent);
		}
	}

	// PropertyChangedEvent.MemberProperty is the owner of PropertyChangedEvent.Property so check for MemberProperty
	FProperty* MemberPropertyThatChanged = PropertyChangedEvent.MemberProperty;
	if (MemberPropertyThatChanged != nullptr && GraphNode)
	{
		int32 PinIndex = -1;

		// Find the expression input this UPROPERTY points to with OverridingInputProperty meta data
		static FName OverridingInputPropertyMetaData("OverridingInputProperty");
		if (MemberPropertyThatChanged->HasMetaData(OverridingInputPropertyMetaData))
		{
			const FString& OverridingPropertyName = MemberPropertyThatChanged->GetMetaData(OverridingInputPropertyMetaData);
			FStructProperty* StructProp = FindFProperty<FStructProperty>(GetClass(), *OverridingPropertyName);
			if (StructProp)
			{
				const FExpressionInput* TargetInput = StructProp->ContainerPtrToValuePtr<FExpressionInput>(this);
				for (FExpressionInputIterator It{ this }; It; ++It)
				{
					if (TargetInput == It.Input)
					{
						PinIndex = It.Index;
						break;
					}
				}
			}
		}
		else
		{
			// Not found in explicit expression inputs, so search in property inputs.
			const int32 NumInputs = CountInputs();
			TArray<FProperty*> PropertyInputs = GetPropertyInputs();
			for (int32 i = 0; i < PropertyInputs.Num(); ++i)
			{
				if (MemberPropertyThatChanged->GetFName() == PropertyInputs[i]->GetFName())
				{
					PinIndex = NumInputs + i;
				}
			}
		}

		if (PinIndex > -1)
		{
			const FString& NewDefaultValue = GetInputPinDefaultValue(PinIndex);

			// Update the pin value of the expression input
			if (UEdGraphPin* Pin = GraphNode->GetPinAt(PinIndex))
			{
				Pin->Modify();
				Pin->DefaultValue = NewDefaultValue;

				// If this expression refers to a parameter, we need to keep the pin state in sync with all other nodes of the same type as this node.
				if (IsA<UMaterialExpressionParameter>())
				{
					// Remember this expression parameter name.
					const FName& ParameterName = static_cast<UMaterialExpressionParameter*>(this)->ParameterName;

					// Fetch all nodes in the material that refer to a parameter.
					TArray<UMaterialExpressionParameter*> ParameterExpressions;
					Material->GetPartial<FMaterialBuildData>().GetAllExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionParameter>(ParameterExpressions);

					for (UMaterialExpressionParameter* ExpressionParameter : ParameterExpressions)
					{
						// If the other expression type and parameter name are the same as this expression's...
						if (ExpressionParameter->GraphNode && ExpressionParameter->GetArchetype() == GetArchetype() && ExpressionParameter->ParameterName == ParameterName)
						{
							// ...modify the pin on other parameter expression node with the new value.
							UEdGraphPin* OtherPin = ExpressionParameter->GraphNode->GetPinAt(PinIndex);
							if (ensure(OtherPin && Pin && OtherPin->GetName() == Pin->GetName()))
							{
								OtherPin->Modify();
								OtherPin->DefaultValue = NewDefaultValue;
							}
						}
					}

					// Propagate he parameter value change so that it updates the other caches.
					// Note: since this could create a transaction, avoid creating a secondary nested transition.
					if (!GIsTransacting)
					{
						Material->GetPartial<FMaterialBuildData>().PropagateExpressionParameterChanges(this);
					}
				}
			}

			// If the property is linked as inline toggle to another property, both pins need updating to reflect the change.
			bool bInlineEditConditionToggle = MemberPropertyThatChanged->HasMetaData(TEXT("InlineEditConditionToggle"));
			bool bEditCondition = MemberPropertyThatChanged->HasMetaData(TEXT("EditCondition"));
			if (bInlineEditConditionToggle || bEditCondition)
			{
				GEditorMaterialGraphProvider->RecreateAndLinkMaterialGraphNode(GraphNode);
			}
		}
	}

	FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	if( PropertyThatChanged != nullptr )
	{
		// Update the preview for this node if we adjusted a property
		bNeedToUpdatePreview = true;

		const FName PropertyName = PropertyThatChanged->GetFName();

		const FName ParameterName = "ParameterName";
		if (PropertyName == ParameterName)
		{
			ValidateParameterName();
		}

		if (PropertyName == GET_MEMBER_NAME_CHECKED(UMaterialExpression, Desc) && !IsA(UMaterialExpressionComment::StaticClass()))
		{
			// Match the Material Editor, which shows the bubble whenever a note is typed and hides it when cleared.
			bCommentBubbleVisible = !Desc.IsEmpty();
			if (GraphNode)
			{
				GraphNode->Modify();
				GraphNode->NodeComment = Desc;
				GraphNode->bCommentBubbleVisible = bCommentBubbleVisible;
			}
			// Don't need to update preview after changing description
			bNeedToUpdatePreview = false;
		}
	}
}

void UMaterialExpression::PostEditImport()
{
	Super::PostEditImport();

	UpdateParameterGuid(true, true);
}

bool UMaterialExpression::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);
	if (bIsEditable && InProperty != nullptr)
	{
		// Automatically set property as non-editable if it has OverridingInputProperty metadata
		// pointing to an FExpressionInput property which is hooked up as an input.
		//
		// e.g. in the below snippet, meta=(OverridingInputProperty = "A") indicates that ConstA will
		// be overridden by an FExpressionInput property named 'A' if one is connected, and will thereby
		// be set as non-editable.
		//
		//	UPROPERTY(meta = (RequiredInput = "false", ToolTip = "Defaults to 'ConstA' if not specified"))
		//	FExpressionInput A;
		//
		//	UPROPERTY(EditAnywhere, Category = MaterialExpressionAdd, meta = (OverridingInputProperty = "A"))
		//	float ConstA;
		//

		static FName OverridingInputPropertyMetaData("OverridingInputProperty");

		if (InProperty->HasMetaData(OverridingInputPropertyMetaData))
		{
			const FString& OverridingPropertyName = InProperty->GetMetaData(OverridingInputPropertyMetaData);

			FStructProperty* StructProp = FindFProperty<FStructProperty>(GetClass(), *OverridingPropertyName);
			if (ensure(StructProp != nullptr))
			{
				static FName RequiredInputMetaData("RequiredInput");

				// Must be a single FExpressionInput member, not an array, and must be tagged with metadata RequiredInput="false"
				if (ensure(	StructProp->Struct->GetFName() == NAME_ExpressionInput &&
							StructProp->ArrayDim == 1 &&
							StructProp->HasMetaData(RequiredInputMetaData) &&
							!StructProp->GetBoolMetaData(RequiredInputMetaData)))
				{
					const FExpressionInput* Input = StructProp->ContainerPtrToValuePtr<FExpressionInput>(this);

					if (Input->Expression != nullptr && Input->GetTracedInput().Expression != nullptr)
					{
						bIsEditable = false;
					}
				}
			}
		}

		if (bIsEditable)
		{
			// If the property has EditCondition metadata, then whether it's editable depends on the other EditCondition property
			const FString EditConditionPropertyName = InProperty->GetMetaData(TEXT("EditCondition"));
			if (!EditConditionPropertyName.IsEmpty())
			{
				FBoolProperty* EditConditionProperty = FindFProperty<FBoolProperty>(GetClass(), *EditConditionPropertyName);
				if (EditConditionProperty)
				{
					bIsEditable = *EditConditionProperty->ContainerPtrToValuePtr<bool>(this);
				}
			}
		}
	}

	return bIsEditable;
}

TArray<FExpressionOutput>& UMaterialExpression::GetOutputs() 
{
	return Outputs;
}

TArrayView<FExpressionInput*> UMaterialExpression::GetInputsView()
{
	return CachedInputs;
}

int32 UMaterialExpression::CountInputs() const
{
	int32 Index = 0;
	while (const FExpressionInput* Input = GetInput(Index))
	{
		Index += 1;
	}
	return Index;
}

FExpressionInput* UMaterialExpression::GetInput(int32 InputIndex)
{
	return InputIndex < CachedInputs.Num() ? CachedInputs[InputIndex] : nullptr;
}

FName UMaterialExpression::GetInputName(int32 InputIndex) const
{
	int32 Index = 0;
	for (TFieldIterator<FStructProperty> InputIt(GetClass(), EFieldIteratorFlags::IncludeSuper, EFieldIteratorFlags::ExcludeDeprecated); InputIt; ++InputIt)
	{
		FStructProperty* StructProp = *InputIt;
		if (StructProp->Struct->GetFName() == NAME_ExpressionInput)
		{
			for (int32 ArrayIndex = 0; ArrayIndex < StructProp->ArrayDim; ArrayIndex++)
			{
				if (Index == InputIndex)
				{
					FExpressionInput const* Input = StructProp->ContainerPtrToValuePtr<FExpressionInput>(this, ArrayIndex);
		
					if (!Input->InputName.IsNone())
					{
						return Input->InputName;
					}
					else
					{
						FName StructName = StructProp->GetFName();

						if (StructProp->ArrayDim > 1)
						{
							StructName = *FString::Printf(TEXT("%s_%d"), *StructName.ToString(), ArrayIndex);
						}

						return StructName;
					}
				}
				Index++;
			}
		}
	}
	return NAME_None;
}

FText UMaterialExpression::GetCreationDescription() const
{
	return FText::GetEmpty();
}

FText UMaterialExpression::GetCreationName() const
{
	return FText::GetEmpty();
}

void UMaterialExpression::GetExpressionToolTip(TArray<FString>& OutToolTip)
{
	if (Desc.Len() > 0)
	{
		if (GraphNode)
		{
			GraphNode->GetNodeTitle(ENodeTitleType::FullTitle).ToString().ParseIntoArrayLines(OutToolTip, false);
		}

		TArray<FString> Multiline = TArray<FString>();
		Desc.ParseIntoArrayLines(Multiline, false);

		TArray<FString> CurrentLines = TArray<FString>();
		for (FString Line : Multiline)
		{
			if (Line.IsEmpty())
			{
				OutToolTip.Add(Line);
			}
			else
			{
				ConvertToMultilineToolTip(Line, 40, CurrentLines);
				OutToolTip.Append(CurrentLines);
			}
		}
	}
}

bool UMaterialExpression::IsInputConnectionRequired(int32 InputIndex) const
{
	int32 Index = 0;
	for( TFieldIterator<FStructProperty> InputIt(GetClass(), EFieldIteratorFlags::IncludeSuper,  EFieldIteratorFlags::ExcludeDeprecated) ; InputIt ; ++InputIt )
	{
		FStructProperty* StructProp = *InputIt;
		if( StructProp->Struct->GetFName() == NAME_ExpressionInput)
		{
			for (int32 ArrayIndex = 0; ArrayIndex < StructProp->ArrayDim; ArrayIndex++)
			{
				if( Index == InputIndex )
				{
					FExpressionInput const* Input = StructProp->ContainerPtrToValuePtr<FExpressionInput>(this, ArrayIndex);
					const TCHAR* MetaKey = TEXT("RequiredInput");

					if( StructProp->HasMetaData(MetaKey) )
					{
						return StructProp->GetBoolMetaData(MetaKey);
					}
				}
				Index++;
			}
		}
	}
	return true;
}

uint32 UMaterialExpression::GetInputType(int32 InputIndex)
{
	// different inputs should be defined by sub classed expressions
	return MCT_Float;
}

uint32 UMaterialExpression::GetOutputType(int32 OutputIndex)
{
	// different outputs should be defined by sub classed expressions 

	EMaterialValueType CompositeResultOutput = GetCompositeOutput(OutputIndex);
	if (CompositeResultOutput != MCT_Unknown)
	{
		return CompositeResultOutput;
	}

	TArray<FExpressionOutput>& CurrentOutputs = GetOutputs();
	if (!CurrentOutputs.IsValidIndex(OutputIndex))
	{
		return MCT_Unknown;
	}

	FExpressionOutput& Output = CurrentOutputs[OutputIndex];
	if (Output.Mask)
	{
		int32 MaskChannelCount = (Output.MaskR ? 1 : 0)
								+ (Output.MaskG ? 1 : 0)
								+ (Output.MaskB ? 1 : 0)
								+ (Output.MaskA ? 1 : 0);
		switch (MaskChannelCount)
		{
		case 1:
			return MCT_Float;
		case 2:
			return MCT_Float2;
		case 3:
			return MCT_Float3;
		case 4:
			return MCT_Float4;
		default:
			return MCT_Unknown;
		}
	}
	else
	{
		return MCT_Float;
	}
}

int32 UMaterialExpression::GetWidth() const
{
	return ME_STD_THUMBNAIL_SZ+(ME_STD_BORDER*2);
}

int32 UMaterialExpression::GetHeight() const
{
	return FMath::Max(ME_CAPTION_HEIGHT + (Outputs.Num() * ME_STD_TAB_HEIGHT),ME_CAPTION_HEIGHT+ME_STD_THUMBNAIL_SZ+(ME_STD_BORDER*2));
}


bool UMaterialExpression::UsesLeftGutter() const
{
	return 0;
}



bool UMaterialExpression::UsesRightGutter() const
{
	return 0;
}

void UMaterialExpression::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(TEXT("Expression"));
}

FText UMaterialExpression::GetConfigurationWarning() const
{
	return FText::GetEmpty();
}

FString UMaterialExpression::GetDescription() const
{
	// Combined captions sufficient for most expressions
	TArray<FString> Captions;
	GetCaption(Captions);

	// Guard against GetCaption() implementations not populating the array
	if (Captions.IsEmpty())
	{
		UMaterialExpression::GetCaption(Captions);
		check(!Captions.IsEmpty());
	}

	if (Captions.Num() > 1)
	{
		FString Result = Captions[0];
		for (int32 Index = 1; Index < Captions.Num(); ++Index)
		{
			Result += TEXT(" ");
			Result += Captions[Index];
		}

		return Result;
	}
	else
	{
		return Captions[0];
	}
}

void UMaterialExpression::GetConnectorToolTip(int32 InputIndex, int32 OutputIndex, TArray<FString>& OutToolTip)
{
	if (InputIndex != INDEX_NONE)
	{
		for( TFieldIterator<FStructProperty> InputIt(GetClass()) ; InputIt ; ++InputIt )
		{
			FStructProperty* StructProp = *InputIt;
			if( StructProp->Struct->GetFName() == NAME_ExpressionInput )
			{
				for (int32 ArrayIndex = 0; ArrayIndex < StructProp->ArrayDim; ArrayIndex++)
				{
					if (!InputIndex)
					{
						if (StructProp->HasMetaData(TEXT("tooltip")))
						{
							// Set the tooltip from the .h comments
							ConvertToMultilineToolTip(StructProp->GetToolTipText().ToString(), 40, OutToolTip);
						}
						return;
					}
					InputIndex--;
				}
			}
		}
	}
}

int32 UMaterialExpression::CompilerError(FMaterialCompiler* Compiler, const TCHAR* pcMessage)
{
	TArray<FString> Captions;
	GetCaption(Captions);
	return Compiler->Errorf(TEXT("%s> %s"), Desc.Len() > 0 ? *Desc : *Captions[0], pcMessage);
}

bool UMaterialExpression::Modify( bool bAlwaysMarkDirty/*=true*/ )
{
	bNeedToUpdatePreview = true;
	
	return Super::Modify(bAlwaysMarkDirty);
}

bool UMaterialExpression::GetInnerParameter(const FGuid& Guid, FName* OutName, FMaterialParameterMetadata* OutMeta) const
{
	TArray<TPair<FName, FMaterialParameterMetadata>> InnerParameters;
	GetInnerParameters(InnerParameters);
	TPair<FName, FMaterialParameterMetadata>* InnerParameter = InnerParameters.FindByPredicate([&Guid](const TPair<FName, FMaterialParameterMetadata>& Candidate) { return Candidate.Value.ExpressionGuid == Guid; });
	if (!InnerParameter)
	{
		return false;
	}
	if (OutName)
	{
		*OutName = InnerParameter->Key;
	}
	if (OutMeta)
	{
		*OutMeta = MoveTemp(InnerParameter->Value);
	}
	return true;
}

bool UMaterialExpression::MatchesSearchQuery( const TCHAR* SearchQuery )
{
	if (FCString::Stristr(SearchQuery, TEXT("NAME=")) != nullptr)
	{
		FString SearchString(SearchQuery);
		SearchString.RightInline(SearchString.Len() - 5, EAllowShrinking::No);
		return (GetName().Contains(SearchString) );
	}
	return Desc.Contains(SearchQuery);
}

bool UMaterialExpression::DeepSearchQuery(const TCHAR* SearchQuery, bool& bInOutEmbeddedViaNode)
{
	// Base implementation only name-matches; it deliberately leaves bInOutEmbeddedViaNode unchanged
	// (only function-call expressions set it during recursion).
	//Unlike the matches call above, we always want to check the expression names in a deep search.
	return GetName().Contains(SearchQuery) || MatchesSearchQuery(SearchQuery);
}

static TMap<TObjectPtr<UClass>, UMaterialExpression::FCustomGraphNodeWidgetFactory> GMaterialExpressionCustomWidgetFactories;

void UMaterialExpression::RegisterCustomGraphNodeWidgetFactory(UClass* ExpressionClass, FCustomGraphNodeWidgetFactory Factory)
{
	if (ExpressionClass)
	{
		GMaterialExpressionCustomWidgetFactories.Add(ExpressionClass, MoveTemp(Factory));
	}
}

void UMaterialExpression::UnregisterCustomGraphNodeWidgetFactory(UClass* ExpressionClass)
{
	if (ExpressionClass)
	{
		GMaterialExpressionCustomWidgetFactories.Remove(ExpressionClass);
	}
}

TSharedPtr<SGraphNodeMaterialBase> UMaterialExpression::CreateCustomGraphNodeWidget()
{
	if (FCustomGraphNodeWidgetFactory* Factory = GMaterialExpressionCustomWidgetFactories.Find(GetClass()))
	{
		return (*Factory)(this);
	}
	return nullptr;
}

bool UMaterialExpression::IsExpressionConnected( FExpressionInput* Input, int32 OutputIndex )
{
	return Input->OutputIndex == OutputIndex && Input->Expression == this;
}

void UMaterialExpression::ConnectExpression( FExpressionInput* Input, int32 OutputIndex )
{
	if( Input && OutputIndex >= 0 && OutputIndex < Outputs.Num() )
	{
		FExpressionOutput& Output = Outputs[OutputIndex];
		Input->Expression = this;
		Input->OutputIndex = OutputIndex;
		Input->Mask = Output.Mask;
		Input->MaskR = Output.MaskR;
		Input->MaskG = Output.MaskG;
		Input->MaskB = Output.MaskB;
		Input->MaskA = Output.MaskA;
	}
}
#endif // WITH_EDITOR

void UMaterialExpression::UpdateMaterialExpressionGuid(bool bForceGeneration, bool bAllowMarkingPackageDirty)
{
	// If we are in the editor, and we don't have a valid GUID yet, generate one.
	if (GIsEditor && !IsRunningGame() && !GetPackage()->HasAnyPackageFlags(PKG_PlayInEditor))
	{
		FGuid& Guid = GetMaterialExpressionId();

		if (bForceGeneration || !Guid.IsValid())
		{
			Guid = CookDeterminism::NewGuid(GetPathName(), CookDeterminism::ESeed::Expression);

			if (bAllowMarkingPackageDirty)
			{
				MarkPackageDirty();
			}
		}
	}
}


void UMaterialExpression::UpdateParameterGuid(bool bForceGeneration, bool bAllowMarkingPackageDirty)
{
	if (bIsParameterExpression)
	{
		// If we are in the editor, and we don't have a valid GUID yet, generate one.
		if (GIsEditor && !IsRunningGame())
		{
			if (GetPackage()->HasAnyPackageFlags(PKG_PlayInEditor))
			{
				return;
			}

			FGuid& Guid = GetParameterExpressionId();

			if (bForceGeneration || !Guid.IsValid())
			{
				Guid = CookDeterminism::NewGuid(GetPathName(), CookDeterminism::ESeed::Parameter);

				if (bAllowMarkingPackageDirty)
				{
					MarkPackageDirty();
				}
			}
		}
	}
}

void UMaterialExpression::ValidateState()
{
}

#if WITH_EDITOR

bool UMaterialExpression::ShouldShowPreview() const
{
	return !bHidePreviewWindow && !bCollapsed;
}

bool UMaterialExpression::GetAllInputExpressions(TArray<UMaterialExpression*>& InputExpressions)
{
	// Make sure we don't end up in a loop
	if (!InputExpressions.Contains(this))
	{
		bool bFoundRepeat = false;
		InputExpressions.Add(this);

		for (FExpressionInputIterator It{ this }; It; ++It)
		{
			if (It->Expression && It->Expression->GetAllInputExpressions(InputExpressions))
			{
				bFoundRepeat = true;
			}
		}

		return bFoundRepeat;
	}
	else
	{
		return true;
	}
}

bool UMaterialExpression::CanRenameNode() const
{
	return false;
}

FString UMaterialExpression::GetEditableName() const
{
	// This function is only safe to call in a class that has implemented CanRenameNode() to return true
	check(false);
	return TEXT("");
}

void UMaterialExpression::SetEditableName(const FString& NewName)
{
	// This function is only safe to call in a class that has implemented CanRenameNode() to return true
	check(false);
}

EMaterialParameterType UMaterialExpression::GetParameterType() const
{
	FMaterialParameterMetadata Meta;
	if (GetParameterValue(Meta))
	{
		return Meta.Value.Type;
	}
	return EMaterialParameterType::None;
}

void UMaterialExpression::ValidateParameterName(const bool bAllowDuplicateName)
{
	// Incrementing the name is now handled in UMaterialExpressionParameter::ValidateParameterName
}

bool UMaterialExpression::HasClassAndNameCollision(UMaterialExpression* OtherExpression) const
{
	return GetClass() == OtherExpression->GetClass();
}


bool UMaterialExpression::HasConnectedOutputs() const
{
	bool bIsConnected = !GraphNode;
	if (GraphNode)
	{
		bIsConnected = GEditorMaterialGraphProvider->MaterialGraphNodeHasConnectedOutputs(GraphNode);
	}
	return bIsConnected;
}

struct UMaterialExpression::FContainsInputLoopInternalExpressionStack
{
	const UMaterialExpression* Expression;
	const FContainsInputLoopInternalExpressionStack* Previous;

	FContainsInputLoopInternalExpressionStack(const UMaterialExpression* Expression, const FContainsInputLoopInternalExpressionStack* Previous)
		: Expression{ Expression }
		, Previous{ Previous }
	{}

	bool Contains(const UMaterialExpression* OtherExpression) const
	{
		const FContainsInputLoopInternalExpressionStack* Node = this;
		while (Node->Expression)
		{
			if (Node->Expression == OtherExpression)
			{
				return true;
			}
			Node = Node->Previous;
		}
		return false;
	}
};

bool UMaterialExpression::ContainsInputLoop(const bool bStopOnFunctionCall /*= true*/)
{
	FContainsInputLoopInternalExpressionStack ExpressionStack{ nullptr, nullptr };
	TSet<UMaterialExpression*> VisitedExpressions;
	return ContainsInputLoopInternal(ExpressionStack, VisitedExpressions, bStopOnFunctionCall);
}

bool UMaterialExpression::ContainsInputLoop(TSet<UMaterialExpression*>& VisitedExpressions, const bool bStopOnFunctionCall)
{
	if (VisitedExpressions.Contains(this))
	{
		return false;
	}
	FContainsInputLoopInternalExpressionStack ExpressionStack{ nullptr, nullptr };
	return ContainsInputLoopInternal(ExpressionStack, VisitedExpressions, bStopOnFunctionCall);
}

bool UMaterialExpression::ContainsInputLoopInternal(const FContainsInputLoopInternalExpressionStack& ExpressionStack, TSet<UMaterialExpression*>& VisitedExpressions, const bool bStopOnFunctionCall)
{
	for (FExpressionInputIterator It{ this }; It; ++It)
	{
		UMaterialExpression* InputExpression = It->Expression;
		if (!InputExpression)
		{
			continue;
		}

		// ContainsInputLoop primarily used to detect safe traversal path for IsResultMaterialAttributes.
		// In those cases we can bail on a function as the inputs are strongly typed
		UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(InputExpression);
		UMaterialExpressionMaterialAttributeLayers* Layers = Cast<UMaterialExpressionMaterialAttributeLayers>(InputExpression);
		if (bStopOnFunctionCall && (FunctionCall || Layers))
		{
			continue;
		}

		// A cycle is detected if one of this node's inputs leads back to a node we're coming from.
		if (ExpressionStack.Contains(InputExpression))
		{
			return true;
		}

		// Add this expression to the visited set. If it was already there, we do not need to explore it again.
		bool bAlreadyVisited = false;
		VisitedExpressions.Add(InputExpression, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			continue;
		}

		// Push this expression onto the stack and carry on crawling through this expression.
		FContainsInputLoopInternalExpressionStack ExpressionStackWithThisInput{ InputExpression, &ExpressionStack };
		if (InputExpression->ContainsInputLoopInternal(ExpressionStackWithThisInput, VisitedExpressions, bStopOnFunctionCall))
		{
			return true;
		}
	}

	return false;
}

bool UMaterialExpression::IsUsingNewHLSLGenerator() const
{
	if (Material)
	{
		return Material->IsUsingNewHLSLGenerator();
	}
	if (Function)
	{
		return Function->IsUsingNewHLSLGenerator();
	}
	return false;
}

FSubstrateOperator* UMaterialExpression::SubstrateGenerateMaterialTopologyTree(class FMaterialCompiler* Compiler, class UMaterialExpression* Parent, int32 OutputIndex)
{
	// Deprecated so call the general version.
	return SubstrateGenerateMaterialTopologyTree(Compiler->GetSubstrateTranslatorData(), Parent, OutputIndex);
}

FSubstrateOperator* UMaterialExpression::SubstrateGenerateMaterialTopologyTree(struct FSubstrateTranslatorDataInterface& SubstrateTranslatorData, class UMaterialExpression* Parent, int32 OutputIndex)
{
	SubstrateTranslatorData.Errorf(FString::Printf(TEXT("%s nodes type does not support generating/processing/flowing Substrate data.\nPlease reach out to your development team for implementation, if it is supported and can be implemented."), *GetClass()->GetName()));
	return nullptr;
}

#endif // WITH_EDITOR

bool UMaterialExpression::IsAllowedIn(const UObject* MaterialOrFunction) const
{
	// Custom HLSL expressions are not allowed for client generated materials in certain UE editor configuration
	return IsExpressionClassPermitted(GetClass());
}

///////////////////////////////////////////////////////////////////////////////
// UMaterialExpressionComment
///////////////////////////////////////////////////////////////////////////////

#if WITH_EDITOR

void UMaterialExpressionComment::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	IEditorMaterialGraphProvider* MaterialGraphProvider = GEditorMaterialGraphProvider;

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Text))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			GraphNode->NodeComment = Text;
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CommentColor))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeColor(GraphNode, CommentColor);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, FontSize))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeFontSize(GraphNode, FontSize);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bColorCommentBubble))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeColorBubble(GraphNode, bColorCommentBubble);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bCommentBubbleVisible_InDetailsPanel))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeBubbleVisible(GraphNode, bCommentBubbleVisible_InDetailsPanel);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bGroupMode))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeGroupMode(GraphNode, bGroupMode);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bLocked))
	{
		if (GraphNode)
		{
			GraphNode->Modify();
			MaterialGraphProvider->SetMaterialCommentNodeLocked(GraphNode, bLocked);
		}
	}

	// Don't need to update preview after changing comments
	bNeedToUpdatePreview = false;
}

bool UMaterialExpressionComment::Modify( bool bAlwaysMarkDirty/*=true*/ )
{
	bool bResult = Super::Modify(bAlwaysMarkDirty);

	// Don't need to update preview after changing comments
	bNeedToUpdatePreview = false;

	return bResult;
}

void UMaterialExpressionComment::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(TEXT("Comment"));
}

bool UMaterialExpressionComment::MatchesSearchQuery( const TCHAR* SearchQuery )
{
	if( Text.Contains(SearchQuery) )
	{
		return true;
	}

	return Super::MatchesSearchQuery(SearchQuery);
}
#endif // WITH_EDITOR

///////////////////////////////////////////////////////////////////////////////
// UMaterialExpressionRerouteBase
///////////////////////////////////////////////////////////////////////////////

UMaterialExpression* UMaterialExpressionRerouteBase::TraceInputsToRealExpression(int32& OutputIndex) const
{
#if WITH_EDITORONLY_DATA
	TSet<FMaterialExpressionKey> VisitedExpressions;
	FExpressionInput RealInput = TraceInputsToRealExpressionInternal(VisitedExpressions);
	OutputIndex = RealInput.OutputIndex;
	return RealInput.Expression;
#else
	OutputIndex = 0;
	return nullptr;
#endif
}

FExpressionInput UMaterialExpressionRerouteBase::TraceInputsToRealInput() const
{
	TSet<FMaterialExpressionKey> VisitedExpressions;
	FExpressionInput RealInput = TraceInputsToRealExpressionInternal(VisitedExpressions);
	return RealInput;
}

FExpressionInput UMaterialExpressionRerouteBase::TraceInputsToRealExpressionInternal(TSet<FMaterialExpressionKey>& VisitedExpressions) const
{
#if WITH_EDITORONLY_DATA
	FExpressionInput Input;
	if (GetRerouteInput(Input))
	{
		// First check to see if this is a terminal node, if it is then we have a reroute to nowhere.
		if (Input.Expression != nullptr)
		{
			// Now check to see if we're also connected to another reroute. If we are, then keep going unless we hit a loop condition.
			UMaterialExpressionRerouteBase* RerouteInput = Cast<UMaterialExpressionRerouteBase>(Input.Expression);
			if (RerouteInput != nullptr)
			{
				FMaterialExpressionKey InputExpressionKey(Input.Expression, Input.OutputIndex);
				// prevent recurring visits to expressions we've already checked
				if (VisitedExpressions.Contains(InputExpressionKey))
				{
					// We have a loop! This should result in not finding the value!
					return FExpressionInput();
				}
				else
				{
					VisitedExpressions.Add(InputExpressionKey);
					FExpressionInput OutputExpressionInput = RerouteInput->TraceInputsToRealExpressionInternal(VisitedExpressions);
					return OutputExpressionInput;
				}
			}
			else
			{
				// We aren't connected to another Reroute, so we are good.
				return Input;
			}
		}
	}
#endif // WITH_EDITORONLY_DATA
	// We went to nowhere, so bail out.
	return FExpressionInput();
}

#if WITH_EDITOR
EMaterialValueType UMaterialExpressionRerouteBase::GetInputValueType(int32 InputIndex)
{
	FExpressionInput Input;
	if (GetRerouteInput(Input))
	{
		// Our input type should match the node that we are ultimately connected to, no matter how many reroute nodes lie between us.
		if (InputIndex == 0 && Input.IsConnected() && Input.Expression != nullptr)
		{
			int32 RealExpressionOutputIndex = -1;
			UMaterialExpression* RealExpression = TraceInputsToRealExpression(RealExpressionOutputIndex);

			// If we found a valid connection to a real output, then our type becomes that type.
			if (RealExpression != nullptr && RealExpressionOutputIndex != -1 && RealExpression->Outputs.Num() > RealExpressionOutputIndex && RealExpressionOutputIndex >= 0)
			{
				return RealExpression->GetOutputValueType(RealExpressionOutputIndex);
			}
		}
	}
	return MCT_Unknown;
}

EMaterialValueType UMaterialExpressionRerouteBase::GetOutputValueType(int32 OutputIndex)
{
	// Our node is a passthrough so input and output types must match.
	return GetInputValueType(0);
}

UMaterialExpression* UMaterialExpressionRerouteBase::ResolveRerouteTarget(int32 OutputIndex, int32& OutRealOutputIndex)
{
	FExpressionInput Input;
	if (GetRerouteInput(Input))
	{
		if (Input.IsConnected() && Input.Expression != nullptr && OutputIndex == 0)
		{
			// Guard against cycles that pass through non-reroute expressions (e.g. Reroute -> StaticSwitch -> Reroute).
			if (ContainsInputLoop())
			{
				return nullptr;
			}

			OutRealOutputIndex = -1;
			return TraceInputsToRealExpression(OutRealOutputIndex);
		}
	}
	return nullptr;
}

bool UMaterialExpressionRerouteBase::IsResultMaterialAttributes(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard)
{
	if (RecursionGuard.Contains(this))
	{
		return false;
	}
	RecursionGuard.Set(this);

	int32 RealOutputIndex = -1;
	if (UMaterialExpression* RealExpression = ResolveRerouteTarget(OutputIndex, RealOutputIndex))
	{
		return RealExpression->IsResultMaterialAttributes(RealOutputIndex, RecursionGuard);
	}
	return false;
}

bool UMaterialExpressionRerouteBase::IsResultSubstrateMaterial(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard)
{
	if (RecursionGuard.Contains(this))
	{
		return false;
	}
	RecursionGuard.Set(this);

	int32 RealOutputIndex = -1;
	if (UMaterialExpression* RealExpression = ResolveRerouteTarget(OutputIndex, RealOutputIndex))
	{
		return RealExpression->IsResultSubstrateMaterial(RealOutputIndex, RecursionGuard);
	}
	return false;
}

void UMaterialExpressionRerouteBase::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	int32 RealOutputIndex = -1;
	if (UMaterialExpression* RealExpression = ResolveRerouteTarget(OutputIndex, RealOutputIndex))
	{
		RealExpression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, RealOutputIndex);
	}
}

FSubstrateOperator* UMaterialExpressionRerouteBase::SubstrateGenerateMaterialTopologyTree(struct FSubstrateTranslatorDataInterface& SubstrateTranslatorData, class UMaterialExpression* Parent, int32 OutputIndex)
{
	int32 RealOutputIndex = -1;
	if (UMaterialExpression* RealExpression = ResolveRerouteTarget(OutputIndex, RealOutputIndex))
	{
		return RealExpression->SubstrateGenerateMaterialTopologyTree(SubstrateTranslatorData, Parent, RealOutputIndex);
	}
	return nullptr;
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
