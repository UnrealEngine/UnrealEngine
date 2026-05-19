// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LabelReference.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/Attributes/EngineAttributes.h"

#include "LabelBinding.generated.h"

USTRUCT()
struct FUAFLabelBinding
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Default)
	FUAFLabelReference LabelReference;

	UPROPERTY(EditAnywhere, Category=Default)
	TObjectPtr<const UScriptStruct> LabelRequiredType;
};

USTRUCT()
struct FUAFFloatLabelBinding : public FUAFLabelBinding
{
	GENERATED_BODY()
	
	FUAFFloatLabelBinding()
	{
		LabelRequiredType = FFloatAnimationAttribute::StaticStruct();
	}
};

USTRUCT()
struct FUAFIntegerLabelBinding : public FUAFLabelBinding
{
	GENERATED_BODY()

	FUAFIntegerLabelBinding()
	{
		LabelRequiredType = FIntegerAnimationAttribute::StaticStruct();
	}
};

USTRUCT()
struct FUAFTransformLabelBinding : public FUAFLabelBinding
{
	GENERATED_BODY()

	FUAFTransformLabelBinding()
	{
		LabelRequiredType = FTransformAnimationAttribute::StaticStruct();
	}
};

USTRUCT()
struct FUAFVectorLabelBinding : public FUAFLabelBinding
{
	GENERATED_BODY()

	FUAFVectorLabelBinding()
	{
		LabelRequiredType = FVectorAnimationAttribute::StaticStruct();
	}
};

USTRUCT()
struct FUAFQuaternionLabelBinding : public FUAFLabelBinding
{
	GENERATED_BODY()

	FUAFQuaternionLabelBinding()
	{
		LabelRequiredType = FQuaternionAnimationAttribute::StaticStruct();
	}
};

USTRUCT()
struct FUAFBoneTransformLabelBinding : public FUAFLabelBinding
{
	GENERATED_BODY()

	FUAFBoneTransformLabelBinding()
	{
		LabelRequiredType = FBoneTransformAnimationAttribute::StaticStruct();
	}
};