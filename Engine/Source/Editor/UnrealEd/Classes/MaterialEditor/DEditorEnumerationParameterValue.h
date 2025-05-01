// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MaterialEditor/DEditorParameterValue.h"
#include "Materials/MaterialEnumeration.h"

#include "DEditorEnumerationParameterValue.generated.h"

UCLASS(hidecategories = Object, collapsecategories, editinlinenew, MinimalAPI)
class UDEditorEnumerationParameterValue : public UDEditorParameterValue
{
	GENERATED_UCLASS_BODY()

public:
	UPROPERTY(Transient)
	TSoftObjectPtr<UObject> Enumeration = nullptr;

	UPROPERTY(EditAnywhere, Category = DEnumerationParameter, Meta = (GetOptions = "GetEntryOptions"))
	FName ParameterValue{};

	UFUNCTION()
	TArray<FString> GetEntryOptions() const;

	virtual FName GetDefaultGroupName() const override
	{
		return TEXT("Enumeration Parameter Values");
	}

	virtual bool GetValue(FMaterialParameterMetadata& OutResult) const override
	{
		UDEditorParameterValue::GetValue(OutResult);
		OutResult.Enumeration = Enumeration.Get();
		OutResult.Value = FMaterialParameterValue(ParameterValue);
		return true;
	}

	virtual bool SetValue(const FMaterialParameterValue& Value) override
	{
		if (Value.Type == EMaterialParameterType::Enumeration)
		{
			ParameterValue = Value.EnumEntry;
			return true;
		}
		return false;
	}
};

