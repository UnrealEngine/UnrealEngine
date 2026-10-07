// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MaterialEditor/DEditorParameterValue.h"
#include "DEditorMaterialCacheFieldParameterValue.generated.h"

UCLASS(hidecategories=Object, collapsecategories, MinimalAPI)
class UDEditorMaterialCacheFieldParameterValue : public UDEditorParameterValue
{
	GENERATED_UCLASS_BODY()

	virtual FName GetDefaultGroupName() const override
	{
		return TEXT("Material Cache Field Parameter Values");
	}

	virtual bool GetValue(FMaterialParameterMetadata& OutResult) const override
	{
		UDEditorParameterValue::GetValue(OutResult);
		OutResult.Value = ParameterValue;

		return true;
	}

	virtual bool SetValue(const FMaterialParameterValue& Value) override
	{
		if (Value.Type == EMaterialParameterType::MaterialCacheField)
		{
			ParameterValue = Value.MaterialCacheField;
			return true;
		}

		return false;
	}

	UPROPERTY(VisibleAnywhere, Category=DEditorMaterialCacheFieldParameterValue)
	TObjectPtr<class UMaterialCacheField> ParameterValue;
};
