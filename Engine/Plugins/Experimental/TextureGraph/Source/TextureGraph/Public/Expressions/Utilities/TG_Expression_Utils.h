// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "Expressions/TG_Expression.h"
#include "TG_Texture.h"
#include "Transform/Expressions/T_ExtractMaterialIds.h"

#include "TG_Expression_Utils.generated.h"

//////////////////////////////////////////////////////////
UCLASS()
class TEXTUREGRAPH_API UTG_Expression_Utils_GetWidth : public UTG_Expression
{
	GENERATED_BODY()
public:
	TG_DECLARE_EXPRESSION(TG_Category::Utilities)
	virtual void Evaluate(FTG_EvaluationContext* InContext) override;

	UPROPERTY(meta = (TGType = "TG_Input", PinDisplayName = ""))
	FTG_Texture Input;

	/// The width of the texture
	UPROPERTY(meta = (TGType = "TG_Output", HideInnerPropertiesInNode))
	float Width;
public:
	virtual FTG_Name GetDefaultName() const override { return TEXT("GetWidth"); }
	virtual FText GetTooltipText() const override { return FText::FromString(TEXT("Extracts the width from an input texture. Useful for doing maths on image dimensions.")); }
};

//////////////////////////////////////////////////////////
UCLASS()
class TEXTUREGRAPH_API UTG_Expression_Utils_GetHeight : public UTG_Expression
{
	GENERATED_BODY()
public:
	TG_DECLARE_EXPRESSION(TG_Category::Utilities)
	virtual void Evaluate(FTG_EvaluationContext* InContext) override;

	UPROPERTY(meta = (TGType = "TG_Input", PinDisplayName = ""))
	FTG_Texture Input;

	/// The height of the texture
	UPROPERTY(meta = (TGType = "TG_Output", HideInnerPropertiesInNode))
	float Height;
public:
	virtual FTG_Name GetDefaultName() const override { return TEXT("GetHeight"); }
	virtual FText GetTooltipText() const override { return FText::FromString(TEXT("Extracts the height from an input texture. Useful for doing maths on image dimensions.")); }
};

