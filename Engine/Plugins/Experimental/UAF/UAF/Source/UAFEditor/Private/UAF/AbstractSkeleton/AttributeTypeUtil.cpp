// Copyright Epic Games, Inc. All Rights Reserved.

#include "AttributeTypeUtil.h"

#include "GraphEditorSettings.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/Attributes/EngineAttributes.h"

#define LOCTEXT_NAMESPACE "UE::UAF::Editor::GetAttributeDisplayText"

namespace UE::UAF::Editor
{
	FText GetAttributeDisplayText(const UScriptStruct* InStruct)
	{
		if (!InStruct)
		{
			return FText::FromName(NAME_None);
		}
		if (InStruct == FFloatAnimationAttribute::StaticStruct())
		{
			return LOCTEXT("Float", "Float");
		}
		if (InStruct == FIntegerAnimationAttribute::StaticStruct())
		{
			return LOCTEXT("Integer", "Integer");
		}
		if (InStruct == FTransformAnimationAttribute::StaticStruct())
		{
			return LOCTEXT("Transform", "Transform");
		}
		if (InStruct == FVectorAnimationAttribute::StaticStruct())
		{
			return LOCTEXT("Vector", "Vector");
		}
		if (InStruct == FQuaternionAnimationAttribute::StaticStruct())
		{
			return LOCTEXT("Quaternion", "Quaternion");
		}
		if (InStruct == FBoneTransformAnimationAttribute::StaticStruct())
		{
			return LOCTEXT("BoneTransform", "Bone");
		}
		else
		{
			return FText::FromString(InStruct->GetName());
		}
	}

	FLinearColor GetAttributeDisplayColor(const UScriptStruct* InStruct)
	{
		const UGraphEditorSettings* Settings = GetDefault<UGraphEditorSettings>();
		
		if (!InStruct)
		{
			return Settings->WildcardPinTypeColor;
		}
		if (InStruct == FFloatAnimationAttribute::StaticStruct())
		{
			return Settings->FloatPinTypeColor;
		}
		if (InStruct == FIntegerAnimationAttribute::StaticStruct())
		{
			return Settings->Int64PinTypeColor;
		}
		if (InStruct == FTransformAnimationAttribute::StaticStruct())
		{
			return Settings->TransformPinTypeColor;
		}
		if (InStruct == FVectorAnimationAttribute::StaticStruct())
		{
			return Settings->VectorPinTypeColor;
		}
		if (InStruct == FQuaternionAnimationAttribute::StaticStruct())
		{
			return Settings->StructPinTypeColor;
		}
		if (InStruct == FBoneTransformAnimationAttribute::StaticStruct())
		{
			return FLinearColor::White;
		}
		
		return FLinearColor::White;
	}
}

#undef LOCTEXT_NAMESPACE